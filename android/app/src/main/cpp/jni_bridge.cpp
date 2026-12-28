#include <GLES3/gl3.h>
#include <android/log.h>
#include <jni.h>

#include "hardware/input_state.hpp"
#include "hardware/machine.hpp"
#include "rom/rom_set.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#define LOG_TAG "SpaceHarrier"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace {

constexpr int kDefaultFbW = 320;
constexpr int kDefaultFbH = 224;

// Lock-free stereo ring buffer (16384 stereo frames ~ 370 ms max latency)
constexpr size_t kRingFrames = 16384;
constexpr size_t kRingMask = kRingFrames - 1;

struct AudioRing {
    std::array<int16_t, kRingFrames * 2> data{};
    std::atomic<size_t> write_pos{0};
    std::atomic<size_t> read_pos{0};

    void clear() {
        write_pos.store(0, std::memory_order_relaxed);
        read_pos.store(0, std::memory_order_relaxed);
        data.fill(0);
    }

    void push(const int16_t* stereo, size_t frames) {
        size_t w = write_pos.load(std::memory_order_relaxed);
        const size_t r = read_pos.load(std::memory_order_acquire);
        const size_t used = w - r;
        const size_t free_sp = (used < kRingFrames) ? (kRingFrames - used) : 0;
        const size_t n = std::min(frames, free_sp);
        for (size_t i = 0; i < n; ++i) {
            const size_t idx = (w & kRingMask) * 2;
            data[idx + 0] = stereo[i * 2 + 0];
            data[idx + 1] = stereo[i * 2 + 1];
            ++w;
        }
        write_pos.store(w, std::memory_order_release);
    }

    size_t pull(int16_t* out, size_t frames) {
        size_t r = read_pos.load(std::memory_order_relaxed);
        const size_t w = write_pos.load(std::memory_order_acquire);
        const size_t avail = w - r;
        const size_t n = std::min(frames, avail);
        for (size_t i = 0; i < n; ++i) {
            const size_t idx = (r & kRingMask) * 2;
            out[i * 2 + 0] = data[idx + 0];
            out[i * 2 + 1] = data[idx + 1];
            ++r;
        }
        if (n < frames) {
            std::memset(out + n * 2, 0, (frames - n) * 2 * sizeof(int16_t));
        }
        read_pos.store(r, std::memory_order_release);
        return n;
    }
};

struct GlConfig {
    int view_w = 1;
    int view_h = 1;
    int game_x = 0;
    int game_y = 0;
    int game_w = 1;
    int game_h = 1;
    int bezel_x = 0;
    int bezel_y = 0;
    int bezel_w = 1;
    int bezel_h = 1;
    bool nearest_filter = true;
    int crt_mode = 1; // 0=OFF, 1=CRT_LOTTES, 2=CRT_GEOM, 3=CRT_SCANLINES
    bool bezel_glow = true;
};

struct NativeState {
    std::mutex emu_mutex;
    std::mutex fb_mutex;
    std::mutex cfg_mutex;
    std::unique_ptr<sh::rom::RomSet> roms;
    std::unique_ptr<sh::hw::Machine> machine;
    std::vector<uint32_t> fb_front = std::vector<uint32_t>(kDefaultFbW * kDefaultFbH, 0xFF000000u);
    int fb_w = kDefaultFbW;
    int fb_h = kDefaultFbH;
    int tex_w = 0;
    int tex_h = 0;
    int logical_w = kDefaultFbW;
    int render_scale = 1;
    std::atomic<bool> fb_dirty{false};
    AudioRing audio;
    sh::hw::AudioMixConfig audio_cfg{};
    std::atomic<uint32_t> bgm_packed{0}; // (seq << 8) | static_cast<uint8_t>(BgmState)
    std::atomic<bool> in_game{false};
    bool initialized = false;

    GlConfig cfg{};

    // OpenGL ES 3.0 state (owned by GL thread)
    GLuint prog_crt = 0;
    GLuint prog_glow = 0;
    GLuint tex = 0;
    GLuint vao = 0;
    GLuint vbo = 0;

    GLint loc_crt_tex = -1;
    GLint loc_crt_mode = -1;
    GLint loc_crt_out = -1;
    GLint loc_crt_src = -1;
    GLint loc_crt_scan = -1;

    GLint loc_glow_tex = -1;
    GLint loc_glow_inner = -1;
};

static void sync_bgm_packed_locked(NativeState& st) {
    if (!st.machine) {
        st.bgm_packed.store(0u, std::memory_order_release);
        return;
    }
    const uint32_t seq = st.machine->bgm_state_seq() & 0x00FFFFFFu;
    const uint32_t state = static_cast<uint32_t>(st.machine->bgm_state()) & 0xFFu;
    st.bgm_packed.store((seq << 8) | state, std::memory_order_release);
}

static void copy_machine_fb_locked(NativeState& st) {
    if (!st.machine) return;
    const int fw = st.machine->framebuffer_width();
    const int fh = st.machine->framebuffer_height();
    const size_t n = static_cast<size_t>(fw) * static_cast<size_t>(fh);
    const auto vc = st.machine->video_config();
    std::lock_guard<std::mutex> fblock(st.fb_mutex);
    if (st.fb_front.size() != n) {
        st.fb_front.resize(n);
    }
    std::memcpy(st.fb_front.data(), st.machine->framebuffer(), n * sizeof(uint32_t));
    st.fb_w = fw;
    st.fb_h = fh;
    st.logical_w = vc.logical_width;
    st.render_scale = vc.scale;
    st.fb_dirty.store(true, std::memory_order_release);
}

NativeState g_state;

const char* kVertSrc = R"(#version 300 es
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
out vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

// Combined RetroArch-inspired CRT shader suite (GLSL ES 3.00 strict typing)
//   0 = OFF (direct sample)
//   1 = CRT-Lottes (Timothy Lottes public domain Gaussian/Scanline/Mask/Bloom)
//   2 = CRT-Geom (arcade Nanao MS8 / Trinitron luminance-modulated beam + glass sheen)
//   3 = CRT-Scanlines (flat sharp-bilinear + crisp scanlines)
const char* kCrtFragSrc = R"(#version 300 es
precision highp float;

in vec2 vUv;
uniform sampler2D uTex;
uniform int uCrtMode;
uniform vec2 uOutputSize;
uniform vec2 uSourceSize;
uniform vec2 uScanSize;

out vec4 fragColor;

float toLinear1(float c) {
    return (c <= 0.04045) ? (c / 12.92) : pow(max((c + 0.055) / 1.055, 0.0), 2.4);
}

vec3 toLinear(vec3 c) {
    return vec3(toLinear1(c.r), toLinear1(c.g), toLinear1(c.b));
}

float toSrgb1(float c) {
    return (c < 0.0031308) ? (c * 12.92) : (1.055 * pow(max(c, 0.0), 0.41666) - 0.055);
}

vec3 toSrgb(vec3 c) {
    return vec3(toSrgb1(c.r), toSrgb1(c.g), toSrgb1(c.b));
}

vec2 warpUv(vec2 uv, vec2 warp) {
    vec2 p = uv * 2.0 - 1.0;
    p *= vec2(1.0 + (p.y * p.y) * warp.x, 1.0 + (p.x * p.x) * warp.y);
    return p * 0.5 + 0.5;
}

float cornerMask(vec2 uv, float radius, float smoothAmt) {
    vec2 q = abs(uv - 0.5) - (vec2(0.5) - vec2(radius));
    float d = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - radius;
    return 1.0 - smoothstep(-smoothAmt, smoothAmt, d);
}

vec3 fetchTexel(vec2 pos, vec2 off) {
    vec2 p = (floor(pos * uSourceSize + off) + vec2(0.5)) / uSourceSize;
    if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0) {
        return vec3(0.0);
    }
    return toLinear(texture(uTex, p).rgb);
}

vec2 texDist(vec2 pos) {
    vec2 p = pos * uSourceSize;
    return -((p - floor(p)) - vec2(0.5));
}

float gaus(float pos, float scale) {
    return exp2(scale * pos * pos);
}

vec3 horz3(vec2 pos, float off, float hardPix) {
    vec3 b = fetchTexel(pos, vec2(-1.0, off));
    vec3 c = fetchTexel(pos, vec2( 0.0, off));
    vec3 d = fetchTexel(pos, vec2( 1.0, off));
    float dst = texDist(pos).x;
    float wb = gaus(dst - 1.0, hardPix);
    float wc = gaus(dst + 0.0, hardPix);
    float wd = gaus(dst + 1.0, hardPix);
    return (b * wb + c * wc + d * wd) / (wb + wc + wd);
}

vec3 horz5(vec2 pos, float off, float hardPix) {
    vec3 a = fetchTexel(pos, vec2(-2.0, off));
    vec3 b = fetchTexel(pos, vec2(-1.0, off));
    vec3 c = fetchTexel(pos, vec2( 0.0, off));
    vec3 d = fetchTexel(pos, vec2( 1.0, off));
    vec3 e = fetchTexel(pos, vec2( 2.0, off));
    float dst = texDist(pos).x;
    float wa = gaus(dst - 2.0, hardPix);
    float wb = gaus(dst - 1.0, hardPix);
    float wc = gaus(dst + 0.0, hardPix);
    float wd = gaus(dst + 1.0, hardPix);
    float we = gaus(dst + 2.0, hardPix);
    return (a * wa + b * wb + c * wc + d * wd + e * we) / (wa + wb + wc + wd + we);
}

float scanWeight(vec2 pos, float off, float hardScan) {
    float dst = texDist(pos).y;
    return gaus(dst + off, hardScan);
}

vec3 triScan(vec2 pos, float hardScan, float hardPix) {
    vec3 a = horz3(pos, -1.0, hardPix);
    vec3 b = horz5(pos,  0.0, hardPix);
    vec3 c = horz3(pos,  1.0, hardPix);
    float wa = scanWeight(pos, -1.0, hardScan);
    float wb = scanWeight(pos,  0.0, hardScan);
    float wc = scanWeight(pos,  1.0, hardScan);
    return a * wa + b * wb + c * wc;
}

vec3 triBloom(vec2 pos) {
    vec3 a = horz5(pos, -1.0, -1.4);
    vec3 b = horz5(pos,  0.0, -1.4);
    vec3 c = horz5(pos,  1.0, -1.4);
    float wa = scanWeight(pos, -1.0, -3.2);
    float wb = scanWeight(pos,  0.0, -3.2);
    float wc = scanWeight(pos,  1.0, -3.2);
    return a * wa + b * wb + c * wc;
}

vec3 apertureMask(vec2 fragPos, float maskDark, float maskLight) {
    // High-DPI friendly scaling to prevent AMOLED moire
    float scale = max(1.0, floor(uOutputSize.x / 640.0 + 0.5));
    float mx = mod(floor(fragPos.x / scale), 3.0);
    vec3 m = vec3(maskDark);
    if (mx < 1.0) m.r = maskLight;
    else if (mx < 2.0) m.g = maskLight;
    else m.b = maskLight;
    return m;
}

vec3 shadowMask(vec2 fragPos, float maskDark, float maskLight) {
    float scale = max(1.0, floor(uOutputSize.x / 640.0 + 0.5));
    float p = floor(fragPos.x / scale) + floor(fragPos.y / scale) * 1.5;
    float mx = mod(p, 3.0);
    vec3 m = vec3(maskDark);
    if (mx < 1.0) m.r = maskLight;
    else if (mx < 2.0) m.g = maskLight;
    else m.b = maskLight;
    return m;
}

void main() {
    if (uCrtMode == 0) {
        fragColor = texture(uTex, vUv);
        return;
    }

    // Hi-Res path (2x/3x internal resolution): avoid coarse 224p texel snapping so
    // crisp perspective road lines and Hi-Res sprites shine while keeping classic CRT feel.
    bool isHiRes = (uSourceSize.y > 240.0);

    if (uCrtMode == 1) {
        // CRT-Lottes (RetroArch classic look)
        vec2 uv = warpUv(vUv, vec2(0.024, 0.036));
        float cm = cornerMask(uv, 0.030, 0.004);
        if (cm <= 0.001) {
            fragColor = vec4(0.0, 0.0, 0.0, 1.0);
            return;
        }
        vec3 col;
        if (isHiRes) {
            vec2 tx = vec2(0.65 / uSourceSize.x, 0.0);
            vec3 cL = toLinear(texture(uTex, clamp(uv - tx, vec2(0.0), vec2(1.0))).rgb);
            vec3 cC = toLinear(texture(uTex, clamp(uv, vec2(0.0), vec2(1.0))).rgb);
            vec3 cR = toLinear(texture(uTex, clamp(uv + tx, vec2(0.0), vec2(1.0))).rgb);
            col = cL * 0.20 + cC * 0.60 + cR * 0.20;
            float scan = 0.84 + 0.16 * cos(uv.y * uScanSize.y * 6.2831853);
            col *= scan;
            col += cC * 0.06;
        } else {
            col = triScan(uv, -8.0, -2.8);
            vec3 bloom = triBloom(uv);
            col += bloom * 0.14;
        }
        col *= shadowMask(gl_FragCoord.xy, 0.78, 1.12);
        // Gentle vignette
        vec2 vigPos = uv * 2.0 - 1.0;
        float vig = 1.0 - dot(vigPos * vigPos, vec2(0.09, 0.12));
        col *= clamp(vig, 0.75, 1.0);
        // Slight warmth & brightness compensation for mask + scanlines
        col *= (isHiRes ? 1.12 : 1.18);
        fragColor = vec4(toSrgb(clamp(col, 0.0, 1.0)) * cm, 1.0);
        return;
    }

    if (uCrtMode == 2) {
        // CRT-Geom (curved Sega Nanao MS8 / Trinitron arcade tube)
        vec2 uv = warpUv(vUv, vec2(0.035, 0.048));
        float cm = cornerMask(uv, 0.040, 0.005);
        if (cm <= 0.001) {
            fragColor = vec4(0.0, 0.0, 0.0, 1.0);
            return;
        }
        vec3 col;
        if (isHiRes) {
            vec2 tx = vec2(0.75 / uSourceSize.x, 0.0);
            vec3 cL = toLinear(texture(uTex, clamp(uv - tx, vec2(0.0), vec2(1.0))).rgb);
            vec3 cC = toLinear(texture(uTex, clamp(uv, vec2(0.0), vec2(1.0))).rgb);
            vec3 cR = toLinear(texture(uTex, clamp(uv + tx, vec2(0.0), vec2(1.0))).rgb);
            col = cL * 0.22 + cC * 0.56 + cR * 0.22;
            float lum = dot(col, vec3(0.299, 0.587, 0.114));
            float scanDepth = mix(0.24, 0.07, clamp(lum, 0.0, 1.0));
            float scan = (1.0 - scanDepth) + scanDepth * cos(uv.y * uScanSize.y * 6.2831853);
            col *= scan;
            col += cC * 0.08;
        } else {
            vec3 c0 = horz5(uv, 0.0, -2.6);
            vec3 cu = horz3(uv, -1.0, -2.6);
            vec3 cd = horz3(uv,  1.0, -2.6);
            float dy = texDist(uv).y;
            float lum0 = dot(c0, vec3(0.299, 0.587, 0.114));
            float lumU = dot(cu, vec3(0.299, 0.587, 0.114));
            float lumD = dot(cd, vec3(0.299, 0.587, 0.114));
            float w0 = exp(-pow(abs(dy) / (0.28 + 0.34 * pow(lum0, 0.7)), 2.2));
            float wu = exp(-pow(abs(dy - 1.0) / (0.28 + 0.34 * pow(lumU, 0.7)), 2.2));
            float wd = exp(-pow(abs(dy + 1.0) / (0.28 + 0.34 * pow(lumD, 0.7)), 2.2));
            col = c0 * w0 + cu * wu + cd * wd;
            col += triBloom(uv) * 0.18;
        }
        col *= apertureMask(gl_FragCoord.xy, 0.76, 1.14);
        // Subtle vignette
        vec2 vp = uv * 2.0 - 1.0;
        float vig = 1.0 - dot(vp * vp, vec2(0.11, 0.15));
        col *= clamp(vig, 0.72, 1.0);
        // Very subtle top-left curved glass sheen
        vec2 glintPos = uv - vec2(0.16, 0.12);
        float glint = exp(-dot(glintPos * vec2(1.4, 2.2), glintPos * vec2(1.4, 2.2)) * 9.0) * 0.028;
        vec3 outCol = toSrgb(clamp(col * (isHiRes ? 1.10 : 1.16), 0.0, 1.0)) + vec3(glint * 0.9, glint * 0.96, glint * 1.0);
        fragColor = vec4(outCol * cm, 1.0);
        return;
    }

    // uCrtMode == 3: CRT-Scanlines (flat, crisp scanlines on logical 224p grid)
    vec3 col;
    if (isHiRes) {
        col = texture(uTex, clamp(vUv, vec2(0.0), vec2(1.0))).rgb;
    } else {
        vec2 p = vUv * uSourceSize;
        vec2 f = fract(p);
        vec2 sharp = (floor(p) + smoothstep(0.0, 1.0, clamp((f - 0.5) * 2.5 + 0.5, 0.0, 1.0))) / uSourceSize;
        col = texture(uTex, clamp(sharp, vec2(0.0), vec2(1.0))).rgb;
    }
    float scan = 0.84 + 0.16 * sin(vUv.y * uScanSize.y * 6.2831853 + 1.5707963);
    col *= scan;
    col *= apertureMask(gl_FragCoord.xy, 0.93, 1.05);
    fragColor = vec4(clamp(col * 1.06, 0.0, 1.0), 1.0);
}
)";

// Real-time diffuse bezel reflection shader (Mega Bezel style)
const char* kGlowFragSrc = R"(#version 300 es
precision highp float;

in vec2 vUv;
uniform sampler2D uTex;
uniform vec4 uInnerNorm; // (left, top, right, bottom) in [0..1] top-down UV

out vec4 fragColor;

void main() {
    vec2 innerSize = max(uInnerNorm.zw - uInnerNorm.xy, vec2(0.001));
    vec2 gUv = (vUv - uInnerNorm.xy) / innerSize;
    vec2 clamped = clamp(gUv, vec2(0.0), vec2(1.0));
    vec2 outside = gUv - clamped;
    float dist = length(outside);

    // Inside the screen area leave black (CRT pass draws on top)
    if (dist <= 0.0001) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    // Wide 9-tap blur along the nearest edge of the active game frame
    vec2 r = vec2(0.055, 0.070);
    vec3 sum = vec3(0.0);
    sum += texture(uTex, clamp(clamped + vec2(-r.x, -r.y), vec2(0.0), vec2(1.0))).rgb;
    sum += texture(uTex, clamp(clamped + vec2( 0.0, -r.y), vec2(0.0), vec2(1.0))).rgb;
    sum += texture(uTex, clamp(clamped + vec2( r.x, -r.y), vec2(0.0), vec2(1.0))).rgb;
    sum += texture(uTex, clamp(clamped + vec2(-r.x,  0.0), vec2(0.0), vec2(1.0))).rgb;
    sum += texture(uTex, clamped).rgb * 2.0;
    sum += texture(uTex, clamp(clamped + vec2( r.x,  0.0), vec2(0.0), vec2(1.0))).rgb;
    sum += texture(uTex, clamp(clamped + vec2(-r.x,  r.y), vec2(0.0), vec2(1.0))).rgb;
    sum += texture(uTex, clamp(clamped + vec2( 0.0,  r.y), vec2(0.0), vec2(1.0))).rgb;
    sum += texture(uTex, clamp(clamped + vec2( r.x,  r.y), vec2(0.0), vec2(1.0))).rgb;
    vec3 avg = sum / 10.0;

    float maxDist = max(max(uInnerNorm.x / innerSize.x, uInnerNorm.y / innerSize.y), 0.03);
    float normD = clamp(dist / maxDist, 0.0, 1.0);
    float falloff = pow(1.0 - normD, 1.6);
    fragColor = vec4(avg * (0.55 * falloff), 1.0);
}
)";

GLuint compile_shader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        LOGE("Shader compile error: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint link_program(GLuint vs, const char* frag_src) {
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, frag_src);
    if (!fs) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        LOGE("Program link error: %s", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

} // namespace

extern "C" {

JNIEXPORT jstring JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeInit(JNIEnv* env, jobject, jbyteArray rom_zip_bytes) {
    if (!rom_zip_bytes) {
        return env->NewStringUTF("EMPTY");
    }
    const jsize len = env->GetArrayLength(rom_zip_bytes);
    if (len <= 0) {
        return env->NewStringUTF("EMPTY");
    }
    std::vector<uint8_t> buf(static_cast<size_t>(len));
    env->GetByteArrayRegion(rom_zip_bytes, 0, len, reinterpret_cast<jbyte*>(buf.data()));

    auto res = sh::rom::RomLoader::load_from_zip_memory(buf, true);
    if (!res.ok) {
        std::string msg;
        for (size_t i = 0; i < std::min<size_t>(res.errors.size(), 4); ++i) {
            msg += "- " + res.errors[i] + "\n";
        }
        return env->NewStringUTF(msg.c_str());
    }

    std::lock_guard<std::mutex> lock(g_state.emu_mutex);
    g_state.roms = std::make_unique<sh::rom::RomSet>(std::move(res.roms));
    g_state.machine = std::make_unique<sh::hw::Machine>();
    if (!g_state.machine->load_rom(*g_state.roms)) {
        g_state.initialized = false;
        return env->NewStringUTF("INIT");
    }
    g_state.machine->set_audio_config(g_state.audio_cfg);
    sync_bgm_packed_locked(g_state);
    g_state.in_game.store(false, std::memory_order_relaxed);
    g_state.audio.clear();
    {
        std::lock_guard<std::mutex> fblock(g_state.fb_mutex);
        g_state.fb_w = kDefaultFbW;
        g_state.fb_h = kDefaultFbH;
        g_state.logical_w = kDefaultFbW;
        g_state.render_scale = 1;
        g_state.fb_front.assign(kDefaultFbW * kDefaultFbH, 0xFF000000u);
        g_state.fb_dirty.store(true, std::memory_order_release);
    }
    g_state.initialized = true;
    LOGI("Space Harrier initialized (%zu/%zu ROMs verified)", res.matched_count, res.total_expected);
    return env->NewStringUTF("");
}

JNIEXPORT void JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeSetVideoConfig(JNIEnv*, jobject,
                                                         jint logical_w, jint scale,
                                                         jboolean widescreen, jboolean cull_fix) {
    std::lock_guard<std::mutex> lock(g_state.emu_mutex);
    if (!g_state.initialized || !g_state.machine) return;
    sh::video::VideoConfig cfg;
    cfg.widescreen = (widescreen == JNI_TRUE);
    cfg.logical_width = static_cast<int>(logical_w);
    cfg.scale = static_cast<int>(scale);
    g_state.machine->set_widescreen_culling_fix(cull_fix == JNI_TRUE);
    g_state.machine->set_video_config(cfg);
    copy_machine_fb_locked(g_state);
}

JNIEXPORT void JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeRenderInterpolated(JNIEnv*, jobject, jfloat alpha) {
    std::lock_guard<std::mutex> lock(g_state.emu_mutex);
    if (!g_state.initialized || !g_state.machine) return;
    g_state.machine->render_interpolated(static_cast<float>(alpha));
    copy_machine_fb_locked(g_state);
}

JNIEXPORT void JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeStepFrame(JNIEnv*, jobject,
                                                    jint stick_x, jint stick_y,
                                                    jint buttons_mask, jboolean render_video) {
    std::lock_guard<std::mutex> lock(g_state.emu_mutex);
    if (!g_state.initialized || !g_state.machine) return;

    auto& inp = g_state.machine->input();
    inp.stick_x = static_cast<uint8_t>(std::clamp(static_cast<int>(stick_x), 0x20, 0xE0));
    inp.stick_y = static_cast<uint8_t>(std::clamp(static_cast<int>(stick_y), 0x20, 0xE0));
    const uint32_t mask = static_cast<uint32_t>(buttons_mask);
    inp.fire    = (mask & sh::hw::kBtnFire) != 0;
    inp.start   = (mask & sh::hw::kBtnStart) != 0;
    inp.coin1   = (mask & sh::hw::kBtnCoin1) != 0;
    inp.service = (mask & sh::hw::kBtnService) != 0;
    inp.test    = (mask & sh::hw::kBtnTest) != 0;

    const bool do_render = (render_video == JNI_TRUE);
    g_state.machine->step_frame(do_render);
    g_state.in_game.store(g_state.machine->is_in_game(), std::memory_order_relaxed);
    sync_bgm_packed_locked(g_state);
    g_state.audio.push(g_state.machine->audio_buffer(), g_state.machine->audio_frame_count());
    if (do_render) {
        copy_machine_fb_locked(g_state);
    }
}

JNIEXPORT void JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeSetAudioConfig(JNIEnv*, jobject,
                                                         jfloat master, jfloat fm,
                                                         jfloat ssg, jfloat pcm,
                                                         jint custom_bgm_mode,
                                                         jint custom_bgm_slots_mask) {
    std::lock_guard<std::mutex> lock(g_state.emu_mutex);
    sh::hw::AudioMixConfig cfg;
    cfg.master_gain = static_cast<float>(master);
    cfg.fm_gain = static_cast<float>(fm);
    cfg.ssg_gain = static_cast<float>(ssg);
    cfg.pcm_gain = static_cast<float>(pcm);
    const int m = std::clamp(static_cast<int>(custom_bgm_mode), 0, 2);
    cfg.custom_bgm_mode = static_cast<sh::hw::CustomBgmMode>(m);
    cfg.custom_bgm_slots_mask = static_cast<uint8_t>(custom_bgm_slots_mask & 0x07);
    g_state.audio_cfg = cfg;
    if (g_state.initialized && g_state.machine) {
        g_state.machine->set_audio_config(cfg);
        sync_bgm_packed_locked(g_state);
    }
}

JNIEXPORT jint JNICALL
Java_de_klaus_sharrier_NativeBridge_nativePollBgmState(JNIEnv*, jobject) {
    return static_cast<jint>(g_state.bgm_packed.load(std::memory_order_acquire));
}

JNIEXPORT jboolean JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeIsInGame(JNIEnv*, jobject) {
    return g_state.in_game.load(std::memory_order_relaxed) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jint JNICALL
Java_de_klaus_sharrier_NativeBridge_nativePullAudio(JNIEnv* env, jobject,
                                                    jshortArray out_buf, jint num_stereo_frames) {
    if (!out_buf || num_stereo_frames <= 0) return 0;
    std::vector<int16_t> tmp(static_cast<size_t>(num_stereo_frames) * 2);
    const size_t got = g_state.audio.pull(tmp.data(), static_cast<size_t>(num_stereo_frames));
    env->SetShortArrayRegion(out_buf, 0, num_stereo_frames * 2, tmp.data());
    return static_cast<jint>(got);
}

JNIEXPORT void JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeReset(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_state.emu_mutex);
    if (g_state.machine) {
        g_state.machine->reset();
        g_state.machine->set_audio_config(g_state.audio_cfg);
        g_state.in_game.store(false, std::memory_order_relaxed);
        sync_bgm_packed_locked(g_state);
        g_state.audio.clear();
    }
}

JNIEXPORT jbyteArray JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeSaveState(JNIEnv* env, jobject) {
    std::lock_guard<std::mutex> lock(g_state.emu_mutex);
    if (!g_state.initialized || !g_state.machine) return nullptr;
    auto state = g_state.machine->save_state();
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(state.size()));
    if (!arr) return nullptr;
    env->SetByteArrayRegion(arr, 0, static_cast<jsize>(state.size()),
                            reinterpret_cast<const jbyte*>(state.data()));
    return arr;
}

JNIEXPORT jboolean JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeLoadState(JNIEnv* env, jobject, jbyteArray state_bytes) {
    if (!state_bytes) return JNI_FALSE;
    const jsize len = env->GetArrayLength(state_bytes);
    if (len <= 0) return JNI_FALSE;
    std::vector<uint8_t> buf(static_cast<size_t>(len));
    env->GetByteArrayRegion(state_bytes, 0, len, reinterpret_cast<jbyte*>(buf.data()));

    std::lock_guard<std::mutex> lock(g_state.emu_mutex);
    if (!g_state.initialized || !g_state.machine) return JNI_FALSE;
    if (!g_state.machine->load_state(buf)) return JNI_FALSE;
    g_state.in_game.store(g_state.machine->is_in_game(), std::memory_order_relaxed);
    sync_bgm_packed_locked(g_state);
    g_state.audio.clear();
    copy_machine_fb_locked(g_state);
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeShutdown(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_state.emu_mutex);
    g_state.machine.reset();
    g_state.roms.reset();
    g_state.initialized = false;
    g_state.audio.clear();
}

JNIEXPORT jstring JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeGetStats(JNIEnv* env, jobject) {
    std::lock_guard<std::mutex> lock(g_state.emu_mutex);
    if (!g_state.machine) return env->NewStringUTF("");
    const auto st = g_state.machine->stats();
    char buf[160];
    std::snprintf(buf, sizeof(buf), "F:%llu  MainFB:%llu  SubFB:%llu  SND:%u",
                  static_cast<unsigned long long>(st.frames),
                  static_cast<unsigned long long>(st.main_fallbacks),
                  static_cast<unsigned long long>(st.sub_fallbacks),
                  st.sound_cmds);
    return env->NewStringUTF(buf);
}

JNIEXPORT void JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeGlInit(JNIEnv*, jobject) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, kVertSrc);
    if (vs) {
        g_state.prog_crt = link_program(vs, kCrtFragSrc);
        g_state.prog_glow = link_program(vs, kGlowFragSrc);
        glDeleteShader(vs);
    }

    if (g_state.prog_crt) {
        g_state.loc_crt_tex  = glGetUniformLocation(g_state.prog_crt, "uTex");
        g_state.loc_crt_mode = glGetUniformLocation(g_state.prog_crt, "uCrtMode");
        g_state.loc_crt_out  = glGetUniformLocation(g_state.prog_crt, "uOutputSize");
        g_state.loc_crt_src  = glGetUniformLocation(g_state.prog_crt, "uSourceSize");
        g_state.loc_crt_scan = glGetUniformLocation(g_state.prog_crt, "uScanSize");
    }
    if (g_state.prog_glow) {
        g_state.loc_glow_tex   = glGetUniformLocation(g_state.prog_glow, "uTex");
        g_state.loc_glow_inner = glGetUniformLocation(g_state.prog_glow, "uInnerNorm");
    }

    // Fullscreen quad (x, y, u, v) with top-down UV orientation (v=0 top, v=1 bottom)
    static const float kQuad[] = {
        -1.0f, -1.0f, 0.0f, 1.0f,
         1.0f, -1.0f, 1.0f, 1.0f,
        -1.0f,  1.0f, 0.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 0.0f,
    };
    glGenVertexArrays(1, &g_state.vao);
    glGenBuffers(1, &g_state.vbo);
    glBindVertexArray(g_state.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_state.vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<void*>(2 * sizeof(float)));

    glGenTextures(1, &g_state.tex);
    glBindTexture(GL_TEXTURE_2D, g_state.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    {
        std::lock_guard<std::mutex> fblock(g_state.fb_mutex);
        g_state.tex_w = g_state.fb_w;
        g_state.tex_h = g_state.fb_h;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, g_state.tex_w, g_state.tex_h, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, g_state.fb_front.data());
    }
}

JNIEXPORT void JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeGlSetConfig(
    JNIEnv*, jobject,
    jint view_w, jint view_h,
    jint game_x, jint game_y, jint game_w, jint game_h,
    jint bezel_x, jint bezel_y, jint bezel_w, jint bezel_h,
    jboolean nearest_filter,
    jint crt_mode,
    jboolean bezel_glow) {
    std::lock_guard<std::mutex> lock(g_state.cfg_mutex);
    g_state.cfg.view_w = std::max(1, static_cast<int>(view_w));
    g_state.cfg.view_h = std::max(1, static_cast<int>(view_h));
    g_state.cfg.game_x = static_cast<int>(game_x);
    g_state.cfg.game_y = static_cast<int>(game_y);
    g_state.cfg.game_w = std::max(1, static_cast<int>(game_w));
    g_state.cfg.game_h = std::max(1, static_cast<int>(game_h));
    g_state.cfg.bezel_x = static_cast<int>(bezel_x);
    g_state.cfg.bezel_y = static_cast<int>(bezel_y);
    g_state.cfg.bezel_w = std::max(1, static_cast<int>(bezel_w));
    g_state.cfg.bezel_h = std::max(1, static_cast<int>(bezel_h));
    g_state.cfg.nearest_filter = (nearest_filter == JNI_TRUE);
    g_state.cfg.crt_mode = std::clamp(static_cast<int>(crt_mode), 0, 3);
    g_state.cfg.bezel_glow = (bezel_glow == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_de_klaus_sharrier_NativeBridge_nativeGlRender(JNIEnv*, jobject) {
    GlConfig cfg;
    {
        std::lock_guard<std::mutex> lock(g_state.cfg_mutex);
        cfg = g_state.cfg;
    }

    glViewport(0, 0, cfg.view_w, cfg.view_h);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (g_state.tex == 0 || g_state.prog_crt == 0) return;

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_state.tex);

    int cur_fb_w = kDefaultFbW;
    int cur_fb_h = kDefaultFbH;
    int cur_logical_w = kDefaultFbW;
    if (g_state.fb_dirty.exchange(false, std::memory_order_acq_rel)) {
        std::lock_guard<std::mutex> fblock(g_state.fb_mutex);
        cur_fb_w = g_state.fb_w;
        cur_fb_h = g_state.fb_h;
        cur_logical_w = g_state.logical_w;
        if (cur_fb_w != g_state.tex_w || cur_fb_h != g_state.tex_h) {
            g_state.tex_w = cur_fb_w;
            g_state.tex_h = cur_fb_h;
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, cur_fb_w, cur_fb_h, 0,
                         GL_RGBA, GL_UNSIGNED_BYTE, g_state.fb_front.data());
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, cur_fb_w, cur_fb_h,
                            GL_RGBA, GL_UNSIGNED_BYTE, g_state.fb_front.data());
        }
    } else {
        std::lock_guard<std::mutex> fblock(g_state.fb_mutex);
        cur_fb_w = g_state.fb_w;
        cur_fb_h = g_state.fb_h;
        cur_logical_w = g_state.logical_w;
    }

    glBindVertexArray(g_state.vao);

    // Pass 1: Real-time diffuse bezel glow inside the translucent bezel lip
    if (cfg.bezel_glow && g_state.prog_glow != 0 &&
        cfg.bezel_w > cfg.game_w && cfg.bezel_h > cfg.game_h) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

        const int glBezelY = cfg.view_h - (cfg.bezel_y + cfg.bezel_h);
        glViewport(cfg.bezel_x, glBezelY, cfg.bezel_w, cfg.bezel_h);
        glUseProgram(g_state.prog_glow);
        glUniform1i(g_state.loc_glow_tex, 0);
        const float bw = static_cast<float>(cfg.bezel_w);
        const float bh = static_cast<float>(cfg.bezel_h);
        const float il = static_cast<float>(cfg.game_x - cfg.bezel_x) / bw;
        const float it = static_cast<float>(cfg.game_y - cfg.bezel_y) / bh;
        const float ir = static_cast<float>(cfg.game_x + cfg.game_w - cfg.bezel_x) / bw;
        const float ib = static_cast<float>(cfg.game_y + cfg.game_h - cfg.bezel_y) / bh;
        glUniform4f(g_state.loc_glow_inner, il, it, ir, ib);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    // Pass 2: Main game screen with selected RetroArch CRT shader
    const GLint filter = (cfg.crt_mode == 0 && cfg.nearest_filter) ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);

    const int glGameY = cfg.view_h - (cfg.game_y + cfg.game_h);
    glViewport(cfg.game_x, glGameY, cfg.game_w, cfg.game_h);
    glUseProgram(g_state.prog_crt);
    glUniform1i(g_state.loc_crt_tex, 0);
    glUniform1i(g_state.loc_crt_mode, cfg.crt_mode);
    glUniform2f(g_state.loc_crt_out, static_cast<float>(cfg.game_w), static_cast<float>(cfg.game_h));
    glUniform2f(g_state.loc_crt_src, static_cast<float>(cur_fb_w), static_cast<float>(cur_fb_h));
    glUniform2f(g_state.loc_crt_scan, static_cast<float>(cur_logical_w), static_cast<float>(kDefaultFbH));
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

} // extern "C"
