#include "hardware/machine.hpp"
#include "rom/rom_set.hpp"

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

bool save_ppm(const std::string& path, const uint32_t* fb, int w, int h) {
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;
    ofs << "P6\n" << w << " " << h << "\n255\n";
    for (int i = 0; i < w * h; ++i) {
        const uint32_t px = fb[i];
        const char rgb[3] = {
            static_cast<char>(px & 0xFFu),
            static_cast<char>((px >> 8) & 0xFFu),
            static_cast<char>((px >> 16) & 0xFFu)
        };
        ofs.write(rgb, 3);
    }
    return true;
}

bool save_wav(const std::string& path, const std::vector<int16_t>& stereo, uint32_t sample_rate) {
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;
    const uint32_t data_bytes = static_cast<uint32_t>(stereo.size() * sizeof(int16_t));
    const uint32_t riff_size = 36u + data_bytes;
    const uint16_t channels = 2;
    const uint16_t bits = 16;
    const uint32_t byte_rate = sample_rate * channels * (bits / 8);
    const uint16_t block_align = channels * (bits / 8);
    const uint32_t fmt_sz = 16;
    const uint16_t pcm = 1;

    ofs.write("RIFF", 4); ofs.write(reinterpret_cast<const char*>(&riff_size), 4);
    ofs.write("WAVEfmt ", 8); ofs.write(reinterpret_cast<const char*>(&fmt_sz), 4);
    ofs.write(reinterpret_cast<const char*>(&pcm), 2);
    ofs.write(reinterpret_cast<const char*>(&channels), 2);
    ofs.write(reinterpret_cast<const char*>(&sample_rate), 4);
    ofs.write(reinterpret_cast<const char*>(&byte_rate), 4);
    ofs.write(reinterpret_cast<const char*>(&block_align), 2);
    ofs.write(reinterpret_cast<const char*>(&bits), 2);
    ofs.write("data", 4); ofs.write(reinterpret_cast<const char*>(&data_bytes), 4);
    ofs.write(reinterpret_cast<const char*>(stereo.data()), static_cast<std::streamsize>(data_bytes));
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::string rom_path = R"(C:\emulation\roms\arcade\sharrier.zip)";
    int headless_frames = 0;
    int coin_frame = -1;
    int start_frame = -1;
    int fire_frame = -1;
    int fire_frames = 60;
    int stick_x_opt = -1;
    int stick_y_opt = -1;
    std::string dump_frame;
    std::string dump_audio;
    std::string dump_main_fb;
    std::string dump_sub_fb;
    std::string dump_vram;
    bool force_interp = false;
    int ws_width = 0;
    int render_scale = 1;
    bool no_cull_fix = false;
    float interp_alpha = -1.0f;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--rom" && i + 1 < argc) rom_path = argv[++i];
        else if (a == "--headless-frames" && i + 1 < argc) headless_frames = std::atoi(argv[++i]);
        else if (a == "--dump-frame" && i + 1 < argc) dump_frame = argv[++i];
        else if (a == "--dump-audio" && i + 1 < argc) dump_audio = argv[++i];
        else if (a == "--dump-main-fallback" && i + 1 < argc) dump_main_fb = argv[++i];
        else if (a == "--dump-sub-fallback" && i + 1 < argc) dump_sub_fb = argv[++i];
        else if (a == "--dump-vram" && i + 1 < argc) dump_vram = argv[++i];
        else if (a == "--coin-frame" && i + 1 < argc) coin_frame = std::atoi(argv[++i]);
        else if (a == "--start-frame" && i + 1 < argc) start_frame = std::atoi(argv[++i]);
        else if (a == "--fire-frame" && i + 1 < argc) fire_frame = std::atoi(argv[++i]);
        else if (a == "--fire-frames" && i + 1 < argc) fire_frames = std::atoi(argv[++i]);
        else if (a == "--stick-x" && i + 1 < argc) stick_x_opt = static_cast<int>(std::strtol(argv[++i], nullptr, 0));
        else if (a == "--stick-y" && i + 1 < argc) stick_y_opt = static_cast<int>(std::strtol(argv[++i], nullptr, 0));
        else if (a == "--widescreen" && i + 1 < argc) ws_width = std::atoi(argv[++i]);
        else if (a == "--scale" && i + 1 < argc) render_scale = std::atoi(argv[++i]);
        else if (a == "--no-cull-fix") no_cull_fix = true;
        else if (a == "--interp" && i + 1 < argc) interp_alpha = static_cast<float>(std::atof(argv[++i]));
        else if (a == "--interpreter") force_interp = true;
    }

    auto rom_res = sh::rom::RomLoader::load_from_zip_file(rom_path, true);
    if (!rom_res.ok) {
        for (const auto& e : rom_res.errors) std::cerr << "[ERR] " << e << "\n";
        return 1;
    }

    sh::hw::Machine machine;
    machine.set_use_recompiled(!force_interp);
    if (!machine.load_rom(rom_res.roms)) {
        std::cerr << "[ERR] Failed to initialize machine\n";
        return 1;
    }
    if (ws_width > 0 || render_scale != 1 || no_cull_fix) {
        sh::video::VideoConfig vcfg;
        vcfg.widescreen = (ws_width > 320);
        vcfg.logical_width = (ws_width > 320) ? ws_width : 320;
        vcfg.scale = render_scale;
        machine.set_video_config(vcfg);
        machine.set_widescreen_culling_fix(!no_cull_fix);
    }

    // Headless verification mode
    if (headless_frames > 0) {
        std::vector<int16_t> audio_rec;
        if (!dump_audio.empty()) audio_rec.reserve(headless_frames * sh::hw::Machine::kSamplesPerFrame * 2);

        const int stick_apply_from = (start_frame >= 0) ? (start_frame + 60) : 0;
        for (int f = 0; f < headless_frames; ++f) {
            machine.input().coin1 = (coin_frame >= 0 && f >= coin_frame && f < coin_frame + 12);
            machine.input().start = (start_frame >= 0 && f >= start_frame && f < start_frame + 12);
            if (fire_frame >= 0 && f >= fire_frame && f < fire_frame + fire_frames) {
                // 2 frames ON / 2 frames OFF pulse (matches Android Auto-Fire)
                machine.input().fire = (((f - fire_frame) & 3) < 2);
            } else {
                machine.input().fire = false;
            }
            if (f >= stick_apply_from) {
                if (stick_x_opt >= 0) machine.input().stick_x = static_cast<uint8_t>(std::clamp(stick_x_opt, 0x20, 0xE0));
                if (stick_y_opt >= 0) machine.input().stick_y = static_cast<uint8_t>(std::clamp(stick_y_opt, 0x60, 0xA0));
            } else {
                machine.input().stick_x = 0x80;
                machine.input().stick_y = 0x80;
            }
            machine.step_frame();
            if (!dump_audio.empty()) {
                audio_rec.insert(audio_rec.end(), machine.audio_buffer(),
                                 machine.audio_buffer() + machine.audio_frame_count() * 2);
            }
        }

        const auto st = machine.stats();
        std::printf("Headless done: frames=%llu main_pc=0x%06X sub_pc=0x%06X z80_pc=0x%04X "
                    "main_fb=%llu(%zu uniq) sub_fb=%llu(%zu uniq) snd_cmds=%u(last=0x%02X) pcm_ticks=%llu disp=%d\n",
                    static_cast<unsigned long long>(st.frames), st.main_pc, st.sub_pc, st.z80_pc,
                    static_cast<unsigned long long>(st.main_fallbacks), st.unique_main_fallback_pcs,
                    static_cast<unsigned long long>(st.sub_fallbacks), st.unique_sub_fallback_pcs,
                    st.sound_cmds, st.last_sound_cmd,
                    static_cast<unsigned long long>(st.pcm_active_ticks),
                    machine.memory().display_enable ? 1 : 0);

        if (!dump_frame.empty()) {
            if (interp_alpha >= 0.0f) {
                machine.render_interpolated(interp_alpha);
            }
            const int fw = machine.framebuffer_width();
            const int fh = machine.framebuffer_height();
            if (save_ppm(dump_frame, machine.framebuffer(), fw, fh)) {
                std::cout << "Saved frame: " << dump_frame << " (" << fw << "x" << fh << ")\n";
            }
        }
        if (!dump_audio.empty()) {
            int64_t peak = 0;
            double sum_sq = 0.0;
            for (int16_t s : audio_rec) {
                peak = std::max<int64_t>(peak, std::abs(int(s)));
                sum_sq += double(s) * double(s);
            }
            const double rms = audio_rec.empty() ? 0.0 : std::sqrt(sum_sq / double(audio_rec.size()));
            if (save_wav(dump_audio, audio_rec, sh::hw::Machine::kSampleRate)) {
                std::cout << "Saved audio: " << dump_audio << " (samples=" << audio_rec.size() / 2
                          << ", peak=" << peak << ", rms=" << static_cast<int>(rms) << ")\n";
            }
        }
        if (!dump_main_fb.empty() || !dump_sub_fb.empty()) {
            machine.dump_fallback_pcs(dump_main_fb, dump_sub_fb);
        }
        if (!dump_vram.empty()) {
            const auto& m = machine.memory();
            std::ofstream ofs(dump_vram, std::ios::binary);
            if (ofs) {
                ofs.write(reinterpret_cast<const char*>(m.tile_ram.data()), m.tile_ram.size());
                ofs.write(reinterpret_cast<const char*>(m.text_ram.data()), m.text_ram.size());
                ofs.write(reinterpret_cast<const char*>(m.palette_ram.data()), m.palette_ram.size());
                ofs.write(reinterpret_cast<const char*>(m.sprite_ram.data()), m.sprite_ram.size());
                ofs.write(reinterpret_cast<const char*>(m.road_ram.data()), m.road_ram.size());
                std::cout << "Saved vram: " << dump_vram << "\n";
            }
        }
        return 0;
    }

    // Interactive SDL2 window
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        return 1;
    }

    SDL_Window* win = SDL_CreateWindow("Space Harrier Recomp (BYOR)",
                                       SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       960, 720, SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0"); // nearest-neighbor default
    int tex_w = machine.framebuffer_width();
    int tex_h = machine.framebuffer_height();
    SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, tex_w, tex_h);

    SDL_AudioSpec want{}, have{};
    want.freq = sh::hw::Machine::kSampleRate;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    SDL_AudioDeviceID adev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (adev != 0) SDL_PauseAudioDevice(adev, 0);

    bool running = true;
    bool linear = false;
    bool mouse_stick = false;
    bool widescreen_on = (ws_width > 320);
    int cur_scale = std::clamp(render_scale, 1, 3);
    bool cull_fix_on = !no_cull_fix;
    uint32_t fps_timer = SDL_GetTicks();
    uint32_t fps_frames = 0;

    auto sync_video_to_window = [&]() {
        int ww = 0, wh = 0;
        SDL_GetRendererOutputSize(ren, &ww, &wh);
        sh::video::VideoConfig vcfg;
        vcfg.widescreen = widescreen_on;
        vcfg.scale = cur_scale;
        if (widescreen_on && ww > 0 && wh > 0) {
            const float ar = std::clamp(static_cast<float>(ww) / static_cast<float>(wh), 4.0f / 3.0f, 21.0f / 9.0f);
            vcfg.logical_width = (static_cast<int>(std::lround(320.0f * (ar / (4.0f / 3.0f)))) / 2) * 2;
        } else {
            vcfg.logical_width = 320;
        }
        machine.set_video_config(vcfg);
        machine.set_widescreen_culling_fix(cull_fix_on);
    };

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) running = false;
            else if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                if (widescreen_on) sync_video_to_window();
            }
            else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
                switch (ev.key.keysym.sym) {
                    case SDLK_ESCAPE: running = false; break;
                    case SDLK_m: mouse_stick = !mouse_stick; break;
                    case SDLK_w:
                        widescreen_on = !widescreen_on;
                        sync_video_to_window();
                        break;
                    case SDLK_h:
                        cur_scale = (cur_scale % 3) + 1;
                        sync_video_to_window();
                        break;
                    case SDLK_c:
                        cull_fix_on = !cull_fix_on;
                        machine.set_widescreen_culling_fix(cull_fix_on);
                        break;
                    case SDLK_f:
                        linear = !linear;
                        SDL_SetTextureScaleMode(tex, linear ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
                        break;
                    case SDLK_F1:
                        machine.layers().road = !machine.layers().road;
                        break;
                    case SDLK_F2:
                        save_ppm("screenshot.ppm", machine.framebuffer(),
                                 machine.framebuffer_width(), machine.framebuffer_height());
                        std::cout << "Saved screenshot.ppm\n";
                        break;
                    case SDLK_F3:
                        machine.set_use_recompiled(!machine.use_recompiled());
                        break;
                    case SDLK_F4:
                        machine.dump_fallback_pcs("fallback_main.txt", "fallback_sub.txt");
                        std::cout << "Dumped fallback PCs\n";
                        break;
                    case SDLK_r:
                        machine.reset();
                        break;
                }
            }
        }

        const uint8_t* keys = SDL_GetKeyboardState(nullptr);
        auto& inp = machine.input();
        inp.coin1 = keys[SDL_SCANCODE_5] != 0;
        inp.start = keys[SDL_SCANCODE_1] != 0;
        inp.fire  = (keys[SDL_SCANCODE_SPACE] != 0) || (keys[SDL_SCANCODE_Z] != 0);
        inp.service = keys[SDL_SCANCODE_9] != 0;
        inp.test = keys[SDL_SCANCODE_F9] != 0;

        if (mouse_stick) {
            int mx = 0, my = 0, ww = 1, wh = 1;
            const uint32_t mb = SDL_GetMouseState(&mx, &my);
            SDL_GetWindowSize(win, &ww, &wh);
            // Verified polarity: X 0xE0=left..0x20=right, Y 0xA0=top..0x60=bottom
            inp.stick_x = static_cast<uint8_t>(std::clamp(0xE0 - (mx * 192) / std::max(1, ww), 0x20, 0xE0));
            inp.stick_y = static_cast<uint8_t>(std::clamp(0xA0 - (my * 64) / std::max(1, wh), 0x60, 0xA0));
            if (mb & SDL_BUTTON(SDL_BUTTON_LEFT)) inp.fire = true;
        } else {
            int sx = 0x80, sy = 0x80;
            if (keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A])  sx = 0xE0;
            if (keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D]) sx = 0x20;
            if (keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W])    sy = 0xA0;
            if (keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S])  sy = 0x60;
            inp.stick_x = static_cast<uint8_t>(sx);
            inp.stick_y = static_cast<uint8_t>(sy);
        }

        machine.step_frame();
        if (adev != 0 && SDL_GetQueuedAudioSize(adev) < 44100 * 4 / 6) {
            SDL_QueueAudio(adev, machine.audio_buffer(),
                           static_cast<uint32_t>(machine.audio_frame_count() * 2 * sizeof(int16_t)));
        }

        const int fw = machine.framebuffer_width();
        const int fh = machine.framebuffer_height();
        if (fw != tex_w || fh != tex_h) {
            SDL_DestroyTexture(tex);
            tex_w = fw;
            tex_h = fh;
            tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, tex_w, tex_h);
            SDL_SetTextureScaleMode(tex, linear ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
        }
        SDL_UpdateTexture(tex, nullptr, machine.framebuffer(), fw * sizeof(uint32_t));
        int ww = 0, wh = 0;
        SDL_GetRendererOutputSize(ren, &ww, &wh);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        // Aspect fit using logical aspect ratio (supports both 4:3 and auto-widescreen up to 21:9)
        const float target_ar = (static_cast<float>(machine.video_config().logical_width) / 224.0f) *
                                (224.0f * (4.0f / 3.0f) / 320.0f);
        SDL_Rect dst{};
        if (static_cast<float>(ww) > static_cast<float>(wh) * target_ar) {
            dst.h = wh;
            dst.w = static_cast<int>(std::lround(static_cast<float>(wh) * target_ar));
            dst.x = (ww - dst.w) / 2;
            dst.y = 0;
        } else {
            dst.w = ww;
            dst.h = static_cast<int>(std::lround(static_cast<float>(ww) / target_ar));
            dst.x = 0;
            dst.y = (wh - dst.h) / 2;
        }
        SDL_RenderCopy(ren, tex, nullptr, &dst);
        SDL_RenderPresent(ren);

        ++fps_frames;
        const uint32_t now = SDL_GetTicks();
        if (now - fps_timer >= 1000) {
            const auto st = machine.stats();
            char title[200];
            std::snprintf(title, sizeof(title),
                          "Space Harrier Recomp | %u FPS | %dx%d | %s | Main FB:%llu Sub FB:%llu | SND:%u",
                          fps_frames, fw, fh, machine.use_recompiled() ? "RECOMP" : "INTERP",
                          static_cast<unsigned long long>(st.main_fallbacks),
                          static_cast<unsigned long long>(st.sub_fallbacks), st.sound_cmds);
            SDL_SetWindowTitle(win, title);
            fps_frames = 0;
            fps_timer = now;
        }
    }

    if (adev != 0) SDL_CloseAudioDevice(adev);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
