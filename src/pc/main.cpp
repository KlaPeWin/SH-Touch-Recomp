#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_syswm.h>

#include "hardware/machine.hpp"
#include "pc/pc_bgm_player.hpp"
#include "pc/pc_config.hpp"
#include "pc/pc_input.hpp"
#include "pc/pc_menu.hpp"
#include "pc/pc_renderer.hpp"
#include "rom/rom_set.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

void* get_sdl_hwnd(SDL_Window* win) {
    if (!win) return nullptr;
    SDL_SysWMinfo wm{};
    SDL_VERSION(&wm.version);
    if (SDL_GetWindowWMInfo(win, &wm)) {
        return wm.info.win.window;
    }
    return nullptr;
}

int query_display_hz(SDL_Window* win) {
    SDL_DisplayMode dm{};
    const int idx = win ? SDL_GetWindowDisplayIndex(win) : 0;
    if (SDL_GetCurrentDisplayMode(std::max(0, idx), &dm) == 0 && dm.refresh_rate > 0) {
        return dm.refresh_rate;
    }
    return 60;
}

bool save_file_bytes(const std::string& path, const std::vector<uint8_t>& bytes) {
    std::error_code ec;
    const std::filesystem::path dst(path);
    std::filesystem::create_directories(dst.parent_path(), ec);
    const std::filesystem::path tmp = path + ".tmp";
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!ofs.good()) return false;
    }
    std::filesystem::rename(tmp, dst, ec);
    if (ec) {
        std::filesystem::remove(dst, ec);
        ec.clear();
        std::filesystem::rename(tmp, dst, ec);
    }
    return !ec;
}

std::vector<uint8_t> load_file_bytes(const std::string& path) {
    std::ifstream ifs(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    if (!ifs) return {};
    const auto sz = ifs.tellg();
    if (sz <= 0) return {};
    std::vector<uint8_t> out(static_cast<size_t>(sz));
    ifs.seekg(0);
    ifs.read(reinterpret_cast<char*>(out.data()), sz);
    return out;
}

} // namespace

int main(int argc, char** argv) {
    bool smoke_test = false;
    std::string rom_override;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--smoke-test") smoke_test = true;
        else if (a == "--rom" && i + 1 < argc) rom_override = argv[++i];
    }

    sh::pc::PcConfig cfg;
    const std::string ini_path = sh::pc::config_file_path();
    const bool had_ini = sh::pc::load_config(ini_path, cfg);
    if (!rom_override.empty()) {
        cfg.rom_path = rom_override;
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) != 0) {
        std::cerr << "[ERR] SDL_Init failed: " << SDL_GetError() << "\n";
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    Uint32 win_flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE |
                       (smoke_test ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN);
    if (!smoke_test && cfg.fullscreen) {
        win_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    }

    SDL_Window* win = SDL_CreateWindow("SH Touch Recomp - PC",
                                       SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       1280, 720, win_flags);
    if (!win) {
        std::cerr << "[ERR] SDL_CreateWindow failed: " << SDL_GetError() << "\n";
        SDL_Quit();
        return 1;
    }

    SDL_GLContext gl_ctx = SDL_GL_CreateContext(win);
    if (!gl_ctx) {
        std::cerr << "[ERR] SDL_GL_CreateContext (3.3 Core) failed: " << SDL_GetError() << "\n";
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }
    SDL_GL_SetSwapInterval(smoke_test ? 0 : 1);

    sh::pc::PcRenderer renderer;
    std::string gl_err;
    if (!renderer.init(&gl_err)) {
        std::cerr << "[ERR] Renderer init failed: " << gl_err << "\n";
        SDL_GL_DeleteContext(gl_ctx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }

    sh::pc::PcBgmPlayer bgm_player;
    const bool bgm_ok = bgm_player.init();
    if (!bgm_ok) {
        std::cerr << "[WARN] Windows Media Foundation unavailable; custom BGM disabled.\n";
    }

    sh::hw::Machine machine;
    sh::rom::RomSet roms;
    bool rom_loaded = false;
    std::string rom_status = "Select your own sharrier.zip (Rev A, 51 files)";

    auto try_load_rom = [&](const std::string& path) -> bool {
        if (path.empty()) return false;
        auto res = sh::rom::RomLoader::load_from_zip_file(path, true);
        if (!res.ok) {
            rom_status = res.errors.empty() ? "Invalid ROM zip" : res.errors[0];
            return false;
        }
        roms = std::move(res.roms);
        if (!machine.load_rom(roms)) {
            rom_status = "Machine init failed";
            return false;
        }
        cfg.rom_path = path;
        rom_loaded = true;
        return true;
    };

    try_load_rom(cfg.rom_path);

    auto apply_audio_cfg = [&]() {
        sh::hw::AudioMixConfig ac;
        ac.master_gain = cfg.vol_master;
        ac.fm_gain = cfg.vol_fm;
        ac.ssg_gain = cfg.vol_ssg;
        ac.pcm_gain = cfg.vol_pcm;
        ac.custom_bgm_slots_mask = bgm_player.slots_mask();
        ac.custom_bgm_mode = (ac.custom_bgm_slots_mask != 0) ? cfg.custom_bgm_mode : sh::hw::CustomBgmMode::Off;
        machine.set_audio_config(ac);
    };

    auto apply_display_cfg = [&]() {
        SDL_SetWindowFullscreen(win, cfg.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
        int ww = 0, wh = 0;
        SDL_GL_GetDrawableSize(win, &ww, &wh);
        sh::video::VideoConfig vc;
        vc.widescreen = cfg.widescreen;
        vc.scale = std::clamp(cfg.render_scale, 1, 3);
        if (cfg.widescreen && ww > 0 && wh > 0) {
            const float ar = std::clamp(static_cast<float>(ww) / static_cast<float>(wh), 4.0f / 3.0f, 21.0f / 9.0f);
            vc.logical_width = (static_cast<int>(std::lround(320.0f * (ar / (4.0f / 3.0f)))) / 2) * 2;
        } else {
            vc.logical_width = 320;
        }
        machine.set_video_config(vc);
        machine.set_widescreen_culling_fix(cfg.widescreen_cull_fix);
    };

    if (rom_loaded) {
        if (!cfg.bgm_path_main.empty())  bgm_player.load_slot(sh::pc::PcBgmPlayer::kSlotMain,  cfg.bgm_path_main);
        if (!cfg.bgm_path_boss.empty())  bgm_player.load_slot(sh::pc::PcBgmPlayer::kSlotBoss,  cfg.bgm_path_boss);
        if (!cfg.bgm_path_bonus.empty()) bgm_player.load_slot(sh::pc::PcBgmPlayer::kSlotBonus, cfg.bgm_path_bonus);
        apply_audio_cfg();
        apply_display_cfg();
    }

    if (smoke_test) {
        if (rom_loaded) {
            for (int f = 0; f < 10; ++f) {
                machine.step_frame(true);
            }
            int ww = 1, wh = 1;
            SDL_GL_GetDrawableSize(win, &ww, &wh);
            renderer.render_game_frame(ww, wh, machine.framebuffer(),
                                       machine.framebuffer_width(), machine.framebuffer_height(),
                                       machine.video_config().logical_width,
                                       cfg.crt_mode, cfg.nearest_filter);
            renderer.begin_ui(ww, wh);
            renderer.draw_text(10, 10, "SMOKE OK", sh::pc::rgba(255, 255, 255), 2.0f);
            renderer.flush_ui();
        }
        std::cout << "[SMOKE] GL 3.3 Core OK, CRT+UI shaders OK, BGM_MF=" << (bgm_ok ? 1 : 0)
                  << ", ROM=" << (rom_loaded ? 1 : 0) << "\n";
        bgm_player.shutdown();
        renderer.shutdown();
        SDL_GL_DeleteContext(gl_ctx);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return rom_loaded ? 0 : 1;
    }

    // Audio device
    SDL_AudioSpec want{}, have{};
    want.freq = sh::hw::Machine::kSampleRate;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    SDL_AudioDeviceID adev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (adev != 0) SDL_PauseAudioDevice(adev, 0);

    sh::pc::PcInputManager input;
    input.refresh_devices(cfg);
    if (!had_ini) {
        if (input.is_game_controller()) cfg.apply_xinput_defaults();
        else cfg.reset_bindings();
    }

    sh::pc::PcMenu menu;
    std::string toast_msg;
    double toast_until = 0.0;
    bool running = true;
    const double perf_freq = static_cast<double>(SDL_GetPerformanceFrequency());
    auto now_sec = [&]() { return static_cast<double>(SDL_GetPerformanceCounter()) / perf_freq; };

    auto show_toast = [&](const std::string& msg) {
        toast_msg = msg;
        toast_until = now_sec() + 2.4;
    };

    sh::pc::MenuCallbacks mcb;
    mcb.on_toast = show_toast;
    mcb.on_display_changed = [&]() {
        apply_display_cfg();
        sh::pc::save_config(ini_path, cfg);
    };
    mcb.on_audio_changed = [&]() {
        apply_audio_cfg();
        bgm_player.sync_bgm_state(machine.bgm_state(), cfg.custom_bgm_mode, !menu.is_open() && rom_loaded);
        sh::pc::save_config(ini_path, cfg);
    };
    mcb.on_resume = [&]() {
        input.set_mouse_relative_mode(rom_loaded && cfg.control_mode == sh::pc::PcControlMode::MouseRelative);
        apply_audio_cfg();
        bgm_player.sync_bgm_state(machine.bgm_state(), cfg.custom_bgm_mode, rom_loaded);
        sh::pc::save_config(ini_path, cfg);
    };
    mcb.on_reset = [&]() {
        if (!rom_loaded) return;
        machine.reset();
        apply_audio_cfg();
        bgm_player.reset_position();
        bgm_player.sync_bgm_state(machine.bgm_state(), cfg.custom_bgm_mode, true);
        input.reset_pilot();
        show_toast("GAME RESET");
    };
    mcb.on_quit = [&]() { running = false; };
    mcb.on_save_state = [&](int slot) {
        if (!rom_loaded) return false;
        return save_file_bytes(sh::pc::savestate_slot_path(slot), machine.save_state());
    };
    mcb.on_load_state = [&](int slot) {
        if (!rom_loaded) return false;
        const auto bytes = load_file_bytes(sh::pc::savestate_slot_path(slot));
        if (bytes.empty()) return false;
        if (!machine.load_state(bytes)) return false;
        apply_audio_cfg();
        bgm_player.sync_bgm_state(machine.bgm_state(), cfg.custom_bgm_mode, true);
        return true;
    };
    mcb.has_bgm_slot = [&](int slot) { return bgm_player.has_slot(slot); };
    mcb.on_pick_bgm = [&](int slot) {
        const std::string p = sh::pc::pick_open_file(
            get_sdl_hwnd(win), L"Select Custom BGM Audio",
            L"Audio Files\0*.mp3;*.m4a;*.wav;*.flac;*.ogg;*.wma\0All Files\0*.*\0");
        if (p.empty()) return;
        std::string err;
        if (!bgm_player.load_slot(slot, p, &err)) {
            show_toast("AUDIO ERROR: " + err);
            return;
        }
        if (slot == 0) cfg.bgm_path_main = p;
        else if (slot == 1) cfg.bgm_path_boss = p;
        else if (slot == 2) cfg.bgm_path_bonus = p;
        if (cfg.custom_bgm_mode == sh::hw::CustomBgmMode::Off) {
            cfg.custom_bgm_mode = sh::hw::CustomBgmMode::MainTheme;
        }
        apply_audio_cfg();
        sh::pc::save_config(ini_path, cfg);
        show_toast("LOADED: " + sh::pc::file_basename(p).substr(0, 28));
    };
    mcb.on_clear_bgm = [&](int slot) {
        bgm_player.clear_slot(slot);
        if (slot == 0) cfg.bgm_path_main.clear();
        else if (slot == 1) cfg.bgm_path_boss.clear();
        else if (slot == 2) cfg.bgm_path_bonus.clear();
        if (bgm_player.slots_mask() == 0) cfg.custom_bgm_mode = sh::hw::CustomBgmMode::Off;
        apply_audio_cfg();
        sh::pc::save_config(ini_path, cfg);
        show_toast("SLOT CLEARED");
    };
    mcb.on_pick_rom = [&]() {
        const std::string p = sh::pc::pick_open_file(
            get_sdl_hwnd(win), L"Select sharrier.zip (Rev A)",
            L"ROM Archive (*.zip)\0*.zip\0All Files\0*.*\0");
        if (p.empty()) return;
        if (try_load_rom(p)) {
            apply_audio_cfg();
            apply_display_cfg();
            sh::pc::save_config(ini_path, cfg);
            show_toast("ROM LOADED");
        } else {
            show_toast("ROM ERROR: " + rom_status.substr(0, 32));
        }
    };

    double last_sec = now_sec();
    double logic_acc = 0.0;
    constexpr double kLogicDt = 1.0 / 60.0;
    std::vector<int16_t> mix_buf;

    while (running) {
        const double t_now = now_sec();
        const double dt = std::clamp(t_now - last_sec, 0.0, 0.10);
        last_sec = t_now;

        SDL_Event ev;
        int ww = 1, wh = 1;
        SDL_GL_GetDrawableSize(win, &ww, &wh);
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                if (rom_loaded && cfg.widescreen) apply_display_cfg();
            } else {
                input.handle_event(ev, cfg);
                if (menu.is_open()) {
                    menu.handle_event(ev, ww, wh, cfg, input, mcb);
                } else if (!rom_loaded && ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                    mcb.on_pick_rom();
                }
            }
        }

        const int target_hz = (cfg.fps_mode == sh::pc::PcFpsMode::Auto)
                                  ? query_display_hz(win)
                                  : static_cast<int>(cfg.fps_mode);
        const bool use_interp = (target_hz > 60);

        if (menu.is_open()) {
            sh::pc::MenuNavEvents nav;
            input.update_menu_nav(cfg, static_cast<float>(dt), nav);
            menu.update(nav, cfg, input, mcb);
            bgm_player.sync_bgm_state(machine.bgm_state(), cfg.custom_bgm_mode, false);
        } else if (rom_loaded) {
            logic_acc += dt;
            int steps = 0;
            while (logic_acc >= kLogicDt && steps < 3) {
                sh::pc::ActionEdges edges;
                input.sample_gameplay(cfg, ww, wh, static_cast<float>(kLogicDt), machine.is_in_game(), machine.input(), edges);
                if (edges.fullscreen_toggle) {
                    cfg.fullscreen = !cfg.fullscreen;
                    apply_display_cfg();
                }
                if (edges.mode_toggle) {
                    cfg.control_mode = (cfg.control_mode == sh::pc::PcControlMode::AbsoluteArcade)
                                           ? sh::pc::PcControlMode::RelativeMegaDrive
                                           : sh::pc::PcControlMode::AbsoluteArcade;
                    input.set_mouse_relative_mode(cfg.control_mode == sh::pc::PcControlMode::MouseRelative);
                    show_toast(cfg.control_mode == sh::pc::PcControlMode::AbsoluteArcade
                                   ? "CONTROL: ABSOLUTE (ARCADE 1:1)"
                                   : "CONTROL: RELATIVE (MEGA DRIVE)");
                }
                if (edges.autofire_toggle) {
                    show_toast(input.autofire_latched() ? "AUTO-FIRE: ON" : "AUTO-FIRE: OFF");
                }
                if (edges.quick_save) {
                    if (mcb.on_save_state(1)) show_toast("QUICK-SAVED SLOT 1");
                }
                if (edges.quick_load) {
                    if (mcb.on_load_state(1)) show_toast("QUICK-LOADED SLOT 1");
                }
                if (edges.reset) {
                    mcb.on_reset();
                }
                if (edges.menu_toggle) {
                    input.set_mouse_relative_mode(false);
                    menu.open(sh::pc::PcMenu::Tab::Controls);
                    bgm_player.sync_bgm_state(machine.bgm_state(), cfg.custom_bgm_mode, false);
                    break;
                }

                const double next_acc = logic_acc - kLogicDt;
                const bool render_now = !use_interp && (steps == 2 || next_acc < kLogicDt);
                machine.step_frame(render_now);
                bgm_player.sync_bgm_state(machine.bgm_state(), cfg.custom_bgm_mode, true);

                if (adev != 0 && SDL_GetQueuedAudioSize(adev) < sh::hw::Machine::kSampleRate * 4 / 5) {
                    const size_t nframes = machine.audio_frame_count();
                    mix_buf.assign(machine.audio_buffer(), machine.audio_buffer() + nframes * 2);
                    bgm_player.mix_into(mix_buf.data(), nframes, cfg.vol_master * cfg.vol_custom_bgm);
                    SDL_QueueAudio(adev, mix_buf.data(), static_cast<uint32_t>(nframes * 2 * sizeof(int16_t)));
                }
                logic_acc = next_acc;
                ++steps;
            }
            if (logic_acc > kLogicDt * 3.0) logic_acc = 0.0;
            if (!menu.is_open() && use_interp) {
                const float alpha = std::clamp(static_cast<float>(logic_acc / kLogicDt), 0.0f, 1.0f);
                machine.render_interpolated(alpha);
            }
        }

        // Render game frame + UI overlay
        if (rom_loaded) {
            renderer.render_game_frame(ww, wh, machine.framebuffer(),
                                       machine.framebuffer_width(), machine.framebuffer_height(),
                                       machine.video_config().logical_width,
                                       cfg.crt_mode, cfg.nearest_filter);
        } else {
            renderer.render_game_frame(ww, wh, nullptr, 0, 0, 320, sh::pc::PcCrtMode::Off, true);
        }

        renderer.begin_ui(ww, wh);
        if (!rom_loaded) {
            const float cx = static_cast<float>(ww) * 0.5f;
            const float cy = static_cast<float>(wh) * 0.5f;
            const std::string t1 = "SH TOUCH RECOMP - PC";
            const std::string t2 = "CLICK ANYWHERE TO SELECT SHARRIER.ZIP (REV A)";
            renderer.draw_text(cx - renderer.measure_text(t1, 3.0f) * 0.5f, cy - 48.0f, t1, sh::pc::rgba(255, 216, 72), 3.0f);
            renderer.draw_text(cx - renderer.measure_text(t2, 1.8f) * 0.5f, cy + 4.0f, t2, sh::pc::rgba(205, 220, 245), 1.8f);
            renderer.draw_text(cx - renderer.measure_text(rom_status, 1.5f) * 0.5f, cy + 36.0f, rom_status, sh::pc::rgba(255, 140, 120), 1.5f);
        }
        if (menu.is_open()) {
            const auto st = machine.stats();
            char stats_buf[128];
            std::snprintf(stats_buf, sizeof(stats_buf), "F:%llu  MFB:%llu  SFB:%llu  %dX",
                          static_cast<unsigned long long>(st.frames),
                          static_cast<unsigned long long>(st.main_fallbacks),
                          static_cast<unsigned long long>(st.sub_fallbacks),
                          machine.video_config().scale);
            menu.render(renderer, ww, wh, cfg, input, mcb, stats_buf);
        }
        if (t_now < toast_until && !toast_msg.empty()) {
            const float tw = renderer.measure_text(toast_msg, 1.8f);
            const float tx = (static_cast<float>(ww) - tw) * 0.5f;
            const float ty = 22.0f;
            renderer.draw_rect(tx - 14.0f, ty - 8.0f, tw + 28.0f, 30.0f, sh::pc::rgba(14, 24, 44, 230));
            renderer.draw_border(tx - 14.0f, ty - 8.0f, tw + 28.0f, 30.0f, 1.5f, sh::pc::rgba(80, 190, 255));
            renderer.draw_text(tx, ty, toast_msg, sh::pc::rgba(255, 255, 255), 1.8f);
        }
        renderer.flush_ui();
        SDL_GL_SwapWindow(win);
    }

    sh::pc::save_config(ini_path, cfg);
    if (adev != 0) SDL_CloseAudioDevice(adev);
    bgm_player.shutdown();
    renderer.shutdown();
    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
