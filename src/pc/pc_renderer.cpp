#include "pc/pc_renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace sh::pc {

namespace {

// Compact 5x7 uppercase/ASCII glyphs packed into 7 bytes per char (chars 32..126)
// Stored directly in a 128x64 font atlas (16x8 cells of 8x8 px; pixel (0,0) of cell 0 is white solid!)
const uint8_t* glyph_5x7(char c) {
    static constexpr uint8_t kSpace[7] = {0,0,0,0,0,0,0};
    static constexpr struct { char ch; uint8_t rows[7]; } kTable[] = {
        {'!',{0x04,0x04,0x04,0x04,0x04,0x00,0x04}}, {'"',{0x0A,0x0A,0x00,0x00,0x00,0x00,0x00}},
        {'#',{0x0A,0x1F,0x0A,0x0A,0x1F,0x0A,0x00}}, {'$',{0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04}},
        {'%',{0x19,0x19,0x02,0x04,0x08,0x13,0x13}}, {'&',{0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}},
        {'\'',{0x04,0x04,0x00,0x00,0x00,0x00,0x00}}, {'(',{0x02,0x04,0x08,0x08,0x08,0x04,0x02}},
        {')',{0x08,0x04,0x02,0x02,0x02,0x04,0x08}}, {'*',{0x00,0x0A,0x04,0x1F,0x04,0x0A,0x00}},
        {'+',{0x00,0x04,0x04,0x1F,0x04,0x04,0x00}}, {',',{0x00,0x00,0x00,0x00,0x04,0x04,0x08}},
        {'-',{0x00,0x00,0x00,0x1F,0x00,0x00,0x00}}, {'.',{0x00,0x00,0x00,0x00,0x00,0x04,0x04}},
        {'/',{0x01,0x02,0x02,0x04,0x08,0x08,0x10}},
        {'0',{0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}}, {'1',{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
        {'2',{0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}}, {'3',{0x1F,0x02,0x04,0x06,0x01,0x11,0x0E}},
        {'4',{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}}, {'5',{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}},
        {'6',{0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}}, {'7',{0x1F,0x01,0x02,0x04,0x08,0x08,0x08}},
        {'8',{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}}, {'9',{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}},
        {':',{0x00,0x04,0x04,0x00,0x04,0x04,0x00}}, {';',{0x00,0x04,0x04,0x00,0x04,0x04,0x08}},
        {'<',{0x02,0x04,0x08,0x10,0x08,0x04,0x02}}, {'=',{0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}},
        {'>',{0x08,0x04,0x02,0x01,0x02,0x04,0x08}}, {'?',{0x0E,0x11,0x01,0x02,0x04,0x00,0x04}},
        {'@',{0x0E,0x11,0x17,0x15,0x17,0x10,0x0E}},
        {'A',{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}}, {'B',{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}},
        {'C',{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}}, {'D',{0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}},
        {'E',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}}, {'F',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}},
        {'G',{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}}, {'H',{0x11,0x11,0x11,0x1F,0x11,0x11,0x11}},
        {'I',{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}}, {'J',{0x07,0x02,0x02,0x02,0x02,0x12,0x0C}},
        {'K',{0x11,0x12,0x14,0x18,0x14,0x12,0x11}}, {'L',{0x10,0x10,0x10,0x10,0x10,0x10,0x1F}},
        {'M',{0x11,0x1B,0x15,0x15,0x11,0x11,0x11}}, {'N',{0x11,0x19,0x15,0x13,0x11,0x11,0x11}},
        {'O',{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}}, {'P',{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
        {'Q',{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}}, {'R',{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}},
        {'S',{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}}, {'T',{0x1F,0x04,0x04,0x04,0x04,0x04,0x04}},
        {'U',{0x11,0x11,0x11,0x11,0x11,0x11,0x0E}}, {'V',{0x11,0x11,0x11,0x11,0x11,0x0A,0x04}},
        {'W',{0x11,0x11,0x11,0x15,0x15,0x1B,0x11}}, {'X',{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}},
        {'Y',{0x11,0x11,0x0A,0x04,0x04,0x04,0x04}}, {'Z',{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}},
        {'[',{0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}}, {'\\',{0x10,0x08,0x08,0x04,0x02,0x02,0x01}},
        {']',{0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}}, {'^',{0x04,0x0A,0x11,0x00,0x00,0x00,0x00}},
        {'_',{0x00,0x00,0x00,0x00,0x00,0x00,0x1F}}, {'|',{0x04,0x04,0x04,0x04,0x04,0x04,0x04}},
    };
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - ('a' - 'A'));
    for (const auto& e : kTable) {
        if (e.ch == c) return e.rows;
    }
    return kSpace;
}

const char* kCrtVert = R"(#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
out vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

// OpenGL 3.3 Core port of the Android RetroArch-inspired CRT shader suite
const char* kCrtFrag = R"(#version 330 core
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
vec3 toLinear(vec3 c) { return vec3(toLinear1(c.r), toLinear1(c.g), toLinear1(c.b)); }
float toSrgb1(float c) {
    return (c < 0.0031308) ? (c * 12.92) : (1.055 * pow(max(c, 0.0), 0.41666) - 0.055);
}
vec3 toSrgb(vec3 c) { return vec3(toSrgb1(c.r), toSrgb1(c.g), toSrgb1(c.b)); }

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
    if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0) return vec3(0.0);
    return toLinear(texture(uTex, p).rgb);
}
vec2 texDist(vec2 pos) {
    vec2 p = pos * uSourceSize;
    return -((p - floor(p)) - vec2(0.5));
}
float gaus(float pos, float scale) { return exp2(scale * pos * pos); }
vec3 horz3(vec2 pos, float off, float hardPix) {
    vec3 b = fetchTexel(pos, vec2(-1.0, off));
    vec3 c = fetchTexel(pos, vec2( 0.0, off));
    vec3 d = fetchTexel(pos, vec2( 1.0, off));
    float dst = texDist(pos).x;
    float wb = gaus(dst - 1.0, hardPix), wc = gaus(dst, hardPix), wd = gaus(dst + 1.0, hardPix);
    return (b * wb + c * wc + d * wd) / (wb + wc + wd);
}
vec3 horz5(vec2 pos, float off, float hardPix) {
    vec3 a = fetchTexel(pos, vec2(-2.0, off));
    vec3 b = fetchTexel(pos, vec2(-1.0, off));
    vec3 c = fetchTexel(pos, vec2( 0.0, off));
    vec3 d = fetchTexel(pos, vec2( 1.0, off));
    vec3 e = fetchTexel(pos, vec2( 2.0, off));
    float dst = texDist(pos).x;
    float wa = gaus(dst - 2.0, hardPix), wb = gaus(dst - 1.0, hardPix), wc = gaus(dst, hardPix),
          wd = gaus(dst + 1.0, hardPix), we = gaus(dst + 2.0, hardPix);
    return (a * wa + b * wb + c * wc + d * wd + e * we) / (wa + wb + wc + wd + we);
}
float scanWeight(vec2 pos, float off, float hardScan) { return gaus(texDist(pos).y + off, hardScan); }
vec3 triScan(vec2 pos, float hardScan, float hardPix) {
    return horz3(pos, -1.0, hardPix) * scanWeight(pos, -1.0, hardScan)
         + horz5(pos,  0.0, hardPix) * scanWeight(pos,  0.0, hardScan)
         + horz3(pos,  1.0, hardPix) * scanWeight(pos,  1.0, hardScan);
}
vec3 triBloom(vec2 pos) {
    return horz5(pos, -1.0, -1.4) * scanWeight(pos, -1.0, -3.2)
         + horz5(pos,  0.0, -1.4) * scanWeight(pos,  0.0, -3.2)
         + horz5(pos,  1.0, -1.4) * scanWeight(pos,  1.0, -3.2);
}
vec3 apertureMask(vec2 fragPos, float maskDark, float maskLight) {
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
    float mx = mod(floor(fragPos.x / scale) + floor(fragPos.y / scale) * 1.5, 3.0);
    vec3 m = vec3(maskDark);
    if (mx < 1.0) m.r = maskLight;
    else if (mx < 2.0) m.g = maskLight;
    else m.b = maskLight;
    return m;
}

void main() {
    if (uCrtMode == 0) {
        fragColor = vec4(texture(uTex, vUv).rgb, 1.0);
        return;
    }
    bool isHiRes = (uSourceSize.y > 240.0);
    if (uCrtMode == 1) {
        vec2 uv = warpUv(vUv, vec2(0.022, 0.032));
        float cm = cornerMask(uv, 0.026, 0.004);
        if (cm <= 0.001) { fragColor = vec4(0.0, 0.0, 0.0, 1.0); return; }
        vec3 col;
        if (isHiRes) {
            vec2 tx = vec2(0.65 / uSourceSize.x, 0.0);
            vec3 cL = toLinear(texture(uTex, clamp(uv - tx, vec2(0.0), vec2(1.0))).rgb);
            vec3 cC = toLinear(texture(uTex, clamp(uv, vec2(0.0), vec2(1.0))).rgb);
            vec3 cR = toLinear(texture(uTex, clamp(uv + tx, vec2(0.0), vec2(1.0))).rgb);
            col = cL * 0.20 + cC * 0.60 + cR * 0.20;
            col *= (0.84 + 0.16 * cos(uv.y * uScanSize.y * 6.2831853));
            col += cC * 0.06;
        } else {
            col = triScan(uv, -8.0, -2.8) + triBloom(uv) * 0.14;
        }
        col *= shadowMask(gl_FragCoord.xy, 0.79, 1.12);
        vec2 vp = uv * 2.0 - 1.0;
        col *= clamp(1.0 - dot(vp * vp, vec2(0.08, 0.11)), 0.75, 1.0);
        col *= (isHiRes ? 1.12 : 1.18);
        fragColor = vec4(toSrgb(clamp(col, 0.0, 1.0)) * cm, 1.0);
        return;
    }
    if (uCrtMode == 2) {
        vec2 uv = warpUv(vUv, vec2(0.032, 0.044));
        float cm = cornerMask(uv, 0.036, 0.005);
        if (cm <= 0.001) { fragColor = vec4(0.0, 0.0, 0.0, 1.0); return; }
        vec3 col;
        if (isHiRes) {
            vec2 tx = vec2(0.75 / uSourceSize.x, 0.0);
            vec3 cL = toLinear(texture(uTex, clamp(uv - tx, vec2(0.0), vec2(1.0))).rgb);
            vec3 cC = toLinear(texture(uTex, clamp(uv, vec2(0.0), vec2(1.0))).rgb);
            vec3 cR = toLinear(texture(uTex, clamp(uv + tx, vec2(0.0), vec2(1.0))).rgb);
            col = cL * 0.22 + cC * 0.56 + cR * 0.22;
            float lum = dot(col, vec3(0.299, 0.587, 0.114));
            float scanDepth = mix(0.24, 0.07, clamp(lum, 0.0, 1.0));
            col *= ((1.0 - scanDepth) + scanDepth * cos(uv.y * uScanSize.y * 6.2831853));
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
            col = c0 * w0 + cu * wu + cd * wd + triBloom(uv) * 0.18;
        }
        col *= apertureMask(gl_FragCoord.xy, 0.76, 1.14);
        vec2 vp = uv * 2.0 - 1.0;
        col *= clamp(1.0 - dot(vp * vp, vec2(0.10, 0.14)), 0.72, 1.0);
        vec2 gp = uv - vec2(0.16, 0.12);
        float glint = exp(-dot(gp * vec2(1.4, 2.2), gp * vec2(1.4, 2.2)) * 9.0) * 0.025;
        vec3 outCol = toSrgb(clamp(col * (isHiRes ? 1.10 : 1.16), 0.0, 1.0)) + vec3(glint * 0.9, glint * 0.96, glint);
        fragColor = vec4(outCol * cm, 1.0);
        return;
    }
    vec3 col;
    if (isHiRes) {
        col = texture(uTex, clamp(vUv, vec2(0.0), vec2(1.0))).rgb;
    } else {
        vec2 p = vUv * uSourceSize;
        vec2 f = fract(p);
        vec2 sharp = (floor(p) + smoothstep(0.0, 1.0, clamp((f - 0.5) * 2.5 + 0.5, 0.0, 1.0))) / uSourceSize;
        col = texture(uTex, clamp(sharp, vec2(0.0), vec2(1.0))).rgb;
    }
    col *= (0.84 + 0.16 * sin(vUv.y * uScanSize.y * 6.2831853 + 1.5707963));
    col *= apertureMask(gl_FragCoord.xy, 0.93, 1.05);
    fragColor = vec4(clamp(col * 1.06, 0.0, 1.0), 1.0);
}
)";

const char* kUiVert = R"(#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aCol;
uniform vec2 uViewSize;
out vec2 vUv;
out vec4 vCol;
void main() {
    vec2 ndc = (aPos / uViewSize) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
    vUv = aUv;
    vCol = aCol;
}
)";

const char* kUiFrag = R"(#version 330 core
in vec2 vUv;
in vec4 vCol;
uniform sampler2D uFont;
out vec4 fragColor;
void main() {
    float a = texture(uFont, vUv).r;
    fragColor = vec4(vCol.rgb, vCol.a * a);
}
)";

GLuint compile(const gl::Procs& gl, GLenum type, const char* src, std::string* err_out) {
    GLuint s = gl.createShader(type);
    gl.shaderSource(s, 1, &src, nullptr);
    gl.compileShader(s);
    GLint ok = 0;
    gl.getShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]{};
        gl.getShaderInfoLog(s, sizeof(log), nullptr, log);
        if (err_out) *err_out = log;
        gl.deleteShader(s);
        return 0;
    }
    return s;
}

GLuint link(const gl::Procs& gl, const char* vs_src, const char* fs_src, std::string* err_out) {
    GLuint vs = compile(gl, GL_VERTEX_SHADER, vs_src, err_out);
    if (!vs) return 0;
    GLuint fs = compile(gl, GL_FRAGMENT_SHADER, fs_src, err_out);
    if (!fs) { gl.deleteShader(vs); return 0; }
    GLuint p = gl.createProgram();
    gl.attachShader(p, vs);
    gl.attachShader(p, fs);
    gl.linkProgram(p);
    gl.deleteShader(vs);
    gl.deleteShader(fs);
    GLint ok = 0;
    gl.getProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024]{};
        gl.getProgramInfoLog(p, sizeof(log), nullptr, log);
        if (err_out) *err_out = log;
        gl.deleteProgram(p);
        return 0;
    }
    return p;
}

} // namespace

PcRenderer::PcRenderer() = default;

PcRenderer::~PcRenderer() {
    shutdown();
}

void PcRenderer::create_font_texture() {
    constexpr int kAtlasW = 128;
    constexpr int kAtlasH = 64;
    std::vector<uint8_t> atlas(kAtlasW * kAtlasH, 0);

    // Cell (0,0) -> solid white block for solid rects/lines
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            atlas[y * kAtlasW + x] = 255;
        }
    }

    // Characters 33..126 packed into cells 1..94
    for (int code = 33; code <= 126; ++code) {
        const int cell = code - 32;
        const int cx = (cell % 16) * 8;
        const int cy = (cell / 16) * 8;
        const uint8_t* rows = glyph_5x7(static_cast<char>(code));
        for (int r = 0; r < 7; ++r) {
            const uint8_t bits = rows[r];
            for (int c = 0; c < 5; ++c) {
                if (bits & (1u << (4 - c))) {
                    atlas[(cy + r) * kAtlasW + (cx + c)] = 255;
                }
            }
        }
    }

    glGenTextures(1, &font_tex_);
    glBindTexture(GL_TEXTURE_2D, font_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RED, kAtlasW, kAtlasH, 0, GL_RED, GL_UNSIGNED_BYTE, atlas.data());
}

bool PcRenderer::init(std::string* err_out) {
    if (ready_) return true;
    if (!gl_.load()) {
        if (err_out) *err_out = "OpenGL 3.3 Core functions unavailable";
        return false;
    }

    prog_crt_ = link(gl_, kCrtVert, kCrtFrag, err_out);
    if (!prog_crt_) return false;
    loc_crt_tex_  = gl_.getUniformLocation(prog_crt_, "uTex");
    loc_crt_mode_ = gl_.getUniformLocation(prog_crt_, "uCrtMode");
    loc_crt_out_  = gl_.getUniformLocation(prog_crt_, "uOutputSize");
    loc_crt_src_  = gl_.getUniformLocation(prog_crt_, "uSourceSize");
    loc_crt_scan_ = gl_.getUniformLocation(prog_crt_, "uScanSize");

    prog_ui_ = link(gl_, kUiVert, kUiFrag, err_out);
    if (!prog_ui_) return false;
    loc_ui_size_ = gl_.getUniformLocation(prog_ui_, "uViewSize");
    loc_ui_tex_  = gl_.getUniformLocation(prog_ui_, "uFont");

    static const float kQuad[] = {
        -1.0f, -1.0f, 0.0f, 1.0f,
         1.0f, -1.0f, 1.0f, 1.0f,
        -1.0f,  1.0f, 0.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 0.0f,
    };
    gl_.genVertexArrays(1, &game_vao_);
    gl_.genBuffers(1, &game_vbo_);
    gl_.bindVertexArray(game_vao_);
    gl_.bindBuffer(GL_ARRAY_BUFFER, game_vbo_);
    gl_.bufferData(GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, GL_STATIC_DRAW);
    gl_.enableVertexAttribArray(0);
    gl_.vertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    gl_.enableVertexAttribArray(1);
    gl_.vertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));

    glGenTextures(1, &game_tex_);
    glBindTexture(GL_TEXTURE_2D, game_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    gl_.genVertexArrays(1, &ui_vao_);
    gl_.genBuffers(1, &ui_vbo_);
    gl_.bindVertexArray(ui_vao_);
    gl_.bindBuffer(GL_ARRAY_BUFFER, ui_vbo_);
    gl_.bufferData(GL_ARRAY_BUFFER, 0, nullptr, GL_DYNAMIC_DRAW);
    gl_.enableVertexAttribArray(0);
    gl_.vertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(UiVert), reinterpret_cast<void*>(offsetof(UiVert, x)));
    gl_.enableVertexAttribArray(1);
    gl_.vertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(UiVert), reinterpret_cast<void*>(offsetof(UiVert, u)));
    gl_.enableVertexAttribArray(2);
    gl_.vertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(UiVert), reinterpret_cast<void*>(offsetof(UiVert, r)));

    create_font_texture();
    ready_ = true;
    return true;
}

void PcRenderer::shutdown() {
    if (!ready_) return;
    if (prog_crt_) { gl_.deleteProgram(prog_crt_); prog_crt_ = 0; }
    if (prog_ui_)  { gl_.deleteProgram(prog_ui_);  prog_ui_ = 0; }
    if (game_vao_) { gl_.deleteVertexArrays(1, &game_vao_); game_vao_ = 0; }
    if (game_vbo_) { gl_.deleteBuffers(1, &game_vbo_); game_vbo_ = 0; }
    if (ui_vao_)   { gl_.deleteVertexArrays(1, &ui_vao_); ui_vao_ = 0; }
    if (ui_vbo_)   { gl_.deleteBuffers(1, &ui_vbo_); ui_vbo_ = 0; }
    if (game_tex_) { glDeleteTextures(1, &game_tex_); game_tex_ = 0; }
    if (font_tex_) { glDeleteTextures(1, &font_tex_); font_tex_ = 0; }
    ready_ = false;
}

void PcRenderer::render_game_frame(int view_w, int view_h,
                                   const uint32_t* fb_rgba, int fb_w, int fb_h,
                                   int logical_w,
                                   PcCrtMode crt_mode, bool nearest_filter) {
    if (!ready_) return;
    glDisable(GL_BLEND);
    glViewport(0, 0, std::max(1, view_w), std::max(1, view_h));
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!fb_rgba || fb_w <= 0 || fb_h <= 0) return;

    gl_.activeTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, game_tex_);
    if (fb_w != tex_w_ || fb_h != tex_h_) {
        tex_w_ = fb_w;
        tex_h_ = fb_h;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, fb_w, fb_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, fb_rgba);
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, fb_w, fb_h, GL_RGBA, GL_UNSIGNED_BYTE, fb_rgba);
    }

    const GLint filter = (crt_mode == PcCrtMode::Off && nearest_filter) ? GL_NEAREST : GL_LINEAR;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);

    const float target_ar = (static_cast<float>(logical_w) / 224.0f) * (224.0f * (4.0f / 3.0f) / 320.0f);
    int gw = view_w, gh = view_h;
    if (static_cast<float>(view_w) > static_cast<float>(view_h) * target_ar) {
        gh = view_h;
        gw = static_cast<int>(std::lround(static_cast<float>(view_h) * target_ar));
    } else {
        gw = view_w;
        gh = static_cast<int>(std::lround(static_cast<float>(view_w) / target_ar));
    }
    const int gx = (view_w - gw) / 2;
    const int gy = (view_h - gh) / 2;

    glViewport(gx, gy, std::max(1, gw), std::max(1, gh));
    gl_.useProgram(prog_crt_);
    gl_.uniform1i(loc_crt_tex_, 0);
    gl_.uniform1i(loc_crt_mode_, static_cast<int>(crt_mode));
    gl_.uniform2f(loc_crt_out_, static_cast<float>(gw), static_cast<float>(gh));
    gl_.uniform2f(loc_crt_src_, static_cast<float>(fb_w), static_cast<float>(fb_h));
    gl_.uniform2f(loc_crt_scan_, static_cast<float>(logical_w), 224.0f);
    gl_.bindVertexArray(game_vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void PcRenderer::begin_ui(int view_w, int view_h) {
    ui_w_ = std::max(1, view_w);
    ui_h_ = std::max(1, view_h);
    ui_verts_.clear();
}

void PcRenderer::push_quad(float x, float y, float w, float h,
                           float u0, float v0, float u1, float v1, uint32_t col) {
    const float r = static_cast<float>((col >> 24) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((col >> 16) & 0xFFu) / 255.0f;
    const float b = static_cast<float>((col >>  8) & 0xFFu) / 255.0f;
    const float a = static_cast<float>( col        & 0xFFu) / 255.0f;
    ui_verts_.push_back({x,     y,     u0, v0, r, g, b, a});
    ui_verts_.push_back({x + w, y,     u1, v0, r, g, b, a});
    ui_verts_.push_back({x + w, y + h, u1, v1, r, g, b, a});
    ui_verts_.push_back({x,     y,     u0, v0, r, g, b, a});
    ui_verts_.push_back({x + w, y + h, u1, v1, r, g, b, a});
    ui_verts_.push_back({x,     y + h, u0, v1, r, g, b, a});
}

void PcRenderer::draw_rect(float x, float y, float w, float h, uint32_t col) {
    constexpr float u = 4.0f / 128.0f;
    constexpr float v = 4.0f / 64.0f;
    push_quad(x, y, w, h, u, v, u, v, col);
}

void PcRenderer::draw_border(float x, float y, float w, float h, float t, uint32_t col) {
    draw_rect(x, y, w, t, col);
    draw_rect(x, y + h - t, w, t, col);
    draw_rect(x, y + t, t, std::max(0.0f, h - 2.0f * t), col);
    draw_rect(x + w - t, y + t, t, std::max(0.0f, h - 2.0f * t), col);
}

void PcRenderer::draw_line(float x0, float y0, float x1, float y1, float t, uint32_t col) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.001f) return;
    const float nx = (-dy / len) * (t * 0.5f);
    const float ny = ( dx / len) * (t * 0.5f);
    constexpr float u = 4.0f / 128.0f;
    constexpr float v = 4.0f / 64.0f;
    const float r = static_cast<float>((col >> 24) & 0xFFu) / 255.0f;
    const float g = static_cast<float>((col >> 16) & 0xFFu) / 255.0f;
    const float b = static_cast<float>((col >>  8) & 0xFFu) / 255.0f;
    const float a = static_cast<float>( col        & 0xFFu) / 255.0f;
    ui_verts_.push_back({x0 + nx, y0 + ny, u, v, r, g, b, a});
    ui_verts_.push_back({x1 + nx, y1 + ny, u, v, r, g, b, a});
    ui_verts_.push_back({x1 - nx, y1 - ny, u, v, r, g, b, a});
    ui_verts_.push_back({x0 + nx, y0 + ny, u, v, r, g, b, a});
    ui_verts_.push_back({x1 - nx, y1 - ny, u, v, r, g, b, a});
    ui_verts_.push_back({x0 - nx, y0 - ny, u, v, r, g, b, a});
}

void PcRenderer::draw_circle_outline(float cx, float cy, float r, float t, uint32_t col, int segments) {
    if (segments < 8 || r <= 0.5f) return;
    const float step = 6.2831853f / static_cast<float>(segments);
    for (int i = 0; i < segments; ++i) {
        const float a0 = step * static_cast<float>(i);
        const float a1 = step * static_cast<float>(i + 1);
        draw_line(cx + std::cos(a0) * r, cy + std::sin(a0) * r,
                  cx + std::cos(a1) * r, cy + std::sin(a1) * r, t, col);
    }
}

void PcRenderer::draw_text(float x, float y, const std::string& text, uint32_t col, float scale) {
    float cx = x;
    const float adv = 6.0f * scale;
    const float gw = 5.0f * scale;
    const float gh = 7.0f * scale;
    for (char ch : text) {
        if (ch == '\n') {
            cx = x;
            y += 9.0f * scale;
            continue;
        }
        unsigned char uc = static_cast<unsigned char>(ch);
        if (uc > 32 && uc <= 126) {
            const int cell = uc - 32;
            const float u0 = static_cast<float>((cell % 16) * 8) / 128.0f;
            const float v0 = static_cast<float>((cell / 16) * 8) / 64.0f;
            const float u1 = u0 + 5.0f / 128.0f;
            const float v1 = v0 + 7.0f / 64.0f;
            push_quad(cx, y, gw, gh, u0, v0, u1, v1, col);
        }
        cx += adv;
    }
}

float PcRenderer::measure_text(const std::string& text, float scale) const {
    if (text.empty()) return 0.0f;
    return static_cast<float>(text.size()) * 6.0f * scale - scale;
}

void PcRenderer::flush_ui() {
    if (!ready_ || ui_verts_.empty()) return;
    glViewport(0, 0, ui_w_, ui_h_);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    gl_.activeTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, font_tex_);
    gl_.useProgram(prog_ui_);
    gl_.uniform2f(loc_ui_size_, static_cast<float>(ui_w_), static_cast<float>(ui_h_));
    gl_.uniform1i(loc_ui_tex_, 0);
    gl_.bindVertexArray(ui_vao_);
    gl_.bindBuffer(GL_ARRAY_BUFFER, ui_vbo_);
    gl_.bufferData(GL_ARRAY_BUFFER,
                   static_cast<ptrdiff_t>(ui_verts_.size() * sizeof(UiVert)),
                   ui_verts_.data(), GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(ui_verts_.size()));
    glDisable(GL_BLEND);
    ui_verts_.clear();
}

} // namespace sh::pc
