#include "pc/pc_menu.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>

namespace sh::pc {

namespace {

constexpr int kCaptureAxisX    = 10;
constexpr int kCaptureAxisY    = 11;
constexpr int kCaptureFire     = 20;
constexpr int kCaptureAutoFire = 21;
constexpr int kCaptureCoin     = 22;
constexpr int kCaptureStart    = 23;
constexpr int kCaptureMenu     = 24;
constexpr int kCaptureMode     = 25;

struct PresetDef {
    const char* name;
    float fm;
    float ssg;
    float pcm;
    float bgm;
};

constexpr PresetDef kPresets[4] = {
    {"ARCADE ORIGINAL", 1.00f, 1.00f, 1.00f, 0.85f},
    {"VOCAL / CUSTOM",  0.85f, 0.85f, 1.15f, 1.00f},
    {"MUSIC FOCUS",     1.35f, 1.20f, 0.75f, 1.00f},
    {"SFX & VOICES",    0.65f, 0.65f, 1.40f, 0.55f},
};

bool preset_matches(const PcConfig& cfg, const PresetDef& p) {
    auto near_eq = [](float a, float b) {
        return std::abs(static_cast<int>(a * 100.0f + 0.5f) - static_cast<int>(b * 100.0f + 0.5f)) <= 0;
    };
    return near_eq(cfg.vol_fm, p.fm) && near_eq(cfg.vol_ssg, p.ssg) &&
           near_eq(cfg.vol_pcm, p.pcm) && near_eq(cfg.vol_custom_bgm, p.bgm);
}

std::string btn_str(int idx) {
    return (idx < 0) ? "UNBOUND" : ("BTN " + std::to_string(idx));
}

std::string pct_str(float v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(v * 100.0f + 0.5f));
    return buf;
}

std::string sens_str(float v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.2fx", v);
    return buf;
}

bool hit(float mx, float my, float x, float y, float w, float h) {
    return mx >= x && mx <= x + w && my >= y && my <= y + h;
}

} // namespace

void PcMenu::open(Tab initial) {
    open_ = true;
    tab_ = initial;
    selected_ = 0;
    scroll_ = 0;
    dragging_slider_ = false;
    drag_item_idx_ = -1;
    refresh_slot_labels();
}

void PcMenu::close() {
    open_ = false;
    dragging_slider_ = false;
    drag_item_idx_ = -1;
}

void PcMenu::refresh_slot_labels() {
    for (int s = 1; s <= 4; ++s) {
        const std::string path = savestate_slot_path(s);
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
            const std::string mtime = format_file_mtime(path);
            slot_info_[static_cast<size_t>(s - 1)] = mtime.empty() ? "SAVED" : mtime;
        } else {
            slot_info_[static_cast<size_t>(s - 1)] = "EMPTY";
        }
    }
}

PcMenu::Rect PcMenu::panel_rect(int view_w, int view_h) const {
    const float w = std::min(static_cast<float>(view_w) - 40.0f, 1020.0f);
    const float h = std::min(static_cast<float>(view_h) - 40.0f, 660.0f);
    return {(static_cast<float>(view_w) - w) * 0.5f,
            (static_cast<float>(view_h) - h) * 0.5f,
            std::max(320.0f, w), std::max(320.0f, h)};
}

PcMenu::Rect PcMenu::tab_rect(const Rect& p, int idx) const {
    const float tw = (p.w - 32.0f - 18.0f) / 4.0f;
    return {p.x + 16.0f + static_cast<float>(idx) * (tw + 6.0f), p.y + 52.0f, tw, 34.0f};
}

PcMenu::Rect PcMenu::item_rect(const Rect& p, int idx, int /*total*/, bool has_viz) const {
    const float list_w = has_viz ? (p.w - 296.0f) : (p.w - 32.0f);
    const float row_h = 30.0f;
    const float y = p.y + 100.0f + static_cast<float>(idx - scroll_) * (row_h + 4.0f);
    return {p.x + 16.0f, y, list_w, row_h};
}

void PcMenu::build_items(PcConfig& cfg, PcInputManager& input, const MenuCallbacks& cb,
                         std::vector<Item>& items) {
    items.clear();
    const bool capturing = input.is_capturing();
    const int cap_id = input.capture_target_id();

    auto cap_lbl = [&](int id, const std::string& normal) -> std::string {
        if (capturing && cap_id == id) return "PRESS / MOVE...";
        return normal;
    };

    if (tab_ == Tab::Controls) {
        // Device selector
        Item dev;
        dev.label = "DEVICE";
        dev.value = input.device_count() > 0
                        ? ("[" + std::to_string(input.active_device_index() + 1) + "/" +
                           std::to_string(input.device_count()) + "] " + input.active_device_name().substr(0, 22))
                        : "NO JOYSTICK (KB/MOUSE)";
        dev.adjust = [&](int d) {
            if (input.device_count() > 0) input.cycle_device(cfg, (d == 0) ? 1 : d);
            else input.refresh_devices(cfg);
        };
        items.push_back(dev);

        // Control mode
        static const char* kModeNames[4] = {
            "ABSOLUTE (ARCADE 1:1)", "RELATIVE (MEGA DRIVE)", "MOUSE DIRECT", "MOUSE RELATIVE"
        };
        items.push_back({"CONTROL MODE", kModeNames[static_cast<int>(cfg.control_mode)], false, 0.0f, true,
            [&](int d) {
                int m = static_cast<int>(cfg.control_mode);
                m = (m + ((d == 0) ? 1 : d) + 4) % 4;
                cfg.control_mode = static_cast<PcControlMode>(m);
                if (cb.on_toast) cb.on_toast(std::string("CONTROL: ") + kModeNames[m]);
            }, nullptr});

        // Fire mode
        static const char* kFireNames[3] = {"MANUAL", "HOLD AUTO (15 HZ)", "ALWAYS AUTO"};
        items.push_back({"FIRE MODE", kFireNames[static_cast<int>(cfg.fire_mode)], false, 0.0f, false,
            [&](int d) {
                int m = (static_cast<int>(cfg.fire_mode) + ((d == 0) ? 1 : d) + 3) % 3;
                cfg.fire_mode = static_cast<PcFireMode>(m);
            }, nullptr});

        // Deadzone
        items.push_back({"DEADZONE", pct_str(cfg.deadzone), true, cfg.deadzone / 0.30f, false,
            [&](int d) { cfg.deadzone = std::clamp(cfg.deadzone + (d == 0 ? 0.02f : d * 0.01f), 0.0f, 0.30f); },
            [&](float n) { cfg.deadzone = std::clamp(n * 0.30f, 0.0f, 0.30f); }});

        // Sensitivity
        items.push_back({"SENSITIVITY", sens_str(cfg.sensitivity), true, (cfg.sensitivity - 0.30f) / 2.70f, false,
            [&](int d) { cfg.sensitivity = std::clamp(cfg.sensitivity + (d == 0 ? 0.10f : d * 0.05f), 0.30f, 3.00f); },
            [&](float n) { cfg.sensitivity = std::clamp(0.30f + n * 2.70f, 0.30f, 3.00f); }});

        // Expo curve
        items.push_back({"EXPO CURVE", pct_str(cfg.expo), true, cfg.expo / 0.80f, false,
            [&](int d) { cfg.expo = std::clamp(cfg.expo + (d == 0 ? 0.05f : d * 0.05f), 0.0f, 0.80f); },
            [&](float n) { cfg.expo = std::clamp(n * 0.80f, 0.0f, 0.80f); }});

        // Invert X / Y
        items.push_back({"INVERT X", cfg.invert_x ? "ON" : "OFF", false, 0.0f, cfg.invert_x,
            [&](int) { cfg.invert_x = !cfg.invert_x; }, nullptr});
        items.push_back({"INVERT Y", cfg.invert_y ? "ON" : "OFF", false, 0.0f, cfg.invert_y,
            [&](int) { cfg.invert_y = !cfg.invert_y; }, nullptr});

        // Axis remaps
        items.push_back({"AXIS X", cap_lbl(kCaptureAxisX, "AXIS " + std::to_string(cfg.axis_x)),
            false, 0.0f, (capturing && cap_id == kCaptureAxisX),
            [&](int d) {
                if (d == 0) input.begin_capture_axis(kCaptureAxisX);
                else cfg.axis_x = std::max(0, cfg.axis_x + d);
            }, nullptr});
        items.push_back({"AXIS Y", cap_lbl(kCaptureAxisY, "AXIS " + std::to_string(cfg.axis_y)),
            false, 0.0f, (capturing && cap_id == kCaptureAxisY),
            [&](int d) {
                if (d == 0) input.begin_capture_axis(kCaptureAxisY);
                else cfg.axis_y = std::max(0, cfg.axis_y + d);
            }, nullptr});

        // Button remaps
        auto add_btn = [&](const char* lbl, int cap, int& ref) {
            items.push_back({lbl, cap_lbl(cap, input.format_button_label(ref)), false, 0.0f, (capturing && cap_id == cap),
                [&, cap](int d) {
                    if (d == 0) input.begin_capture_button(cap);
                    else ref = std::max(-1, ref + d);
                }, nullptr});
        };
        add_btn("BTN FIRE (+RT)",  kCaptureFire,     cfg.btn_fire);
        add_btn("BTN AUTO-FIRE",   kCaptureAutoFire, cfg.btn_autofire);
        add_btn("BTN COIN",        kCaptureCoin,     cfg.btn_coin);
        add_btn("BTN START",       kCaptureStart,    cfg.btn_start);
        add_btn("BTN MENU",        kCaptureMenu,     cfg.btn_menu);
        add_btn("BTN MODE TOGGLE", kCaptureMode,     cfg.btn_mode_toggle);

        items.push_back({"RESET BINDINGS", input.is_game_controller() ? "XINPUT" : "FLIGHTSTICK", false, 0.0f, false,
            [&](int) {
                if (input.is_game_controller()) {
                    cfg.apply_xinput_defaults();
                    if (cb.on_toast) cb.on_toast("XINPUT DEFAULTS APPLIED");
                } else {
                    cfg.reset_bindings();
                    if (cb.on_toast) cb.on_toast("FLIGHTSTICK DEFAULTS APPLIED");
                }
            }, nullptr});
    } else if (tab_ == Tab::Display) {
        items.push_back({"FULLSCREEN (ALT+ENTER)", cfg.fullscreen ? "ON" : "OFF", false, 0.0f, cfg.fullscreen,
            [&](int) {
                cfg.fullscreen = !cfg.fullscreen;
                if (cb.on_display_changed) cb.on_display_changed();
            }, nullptr});
        items.push_back({"AUTO WIDESCREEN (21:9)", cfg.widescreen ? "ON" : "OFF", false, 0.0f, cfg.widescreen,
            [&](int) {
                cfg.widescreen = !cfg.widescreen;
                if (cb.on_display_changed) cb.on_display_changed();
            }, nullptr});
        items.push_back({"WIDESCREEN POP-IN FIX", cfg.widescreen_cull_fix ? "ON" : "OFF", false, 0.0f, cfg.widescreen_cull_fix,
            [&](int) {
                cfg.widescreen_cull_fix = !cfg.widescreen_cull_fix;
                if (cb.on_display_changed) cb.on_display_changed();
            }, nullptr});
        items.push_back({"HI-RES SCALE", std::to_string(cfg.render_scale) + "X", false, 0.0f, false,
            [&](int d) {
                int s = cfg.render_scale + (d == 0 ? 1 : d);
                if (s > 3) s = 1;
                if (s < 1) s = 3;
                cfg.render_scale = s;
                if (cb.on_display_changed) cb.on_display_changed();
            }, nullptr});

        static const PcFpsMode kFpsList[] = {
            PcFpsMode::Auto, PcFpsMode::Fps60, PcFpsMode::Fps90,
            PcFpsMode::Fps120, PcFpsMode::Fps144, PcFpsMode::Fps240
        };
        static const char* kFpsNames[] = {
            "AUTO (DISPLAY HZ)", "60 FPS (ORIGINAL)", "90 FPS", "120 FPS", "144 FPS", "240 FPS"
        };
        int fidx = 0;
        for (int i = 0; i < 6; ++i) if (kFpsList[i] == cfg.fps_mode) fidx = i;
        items.push_back({"FRAME RATE", kFpsNames[fidx], false, 0.0f, false,
            [&, fidx](int d) {
                int ni = (fidx + (d == 0 ? 1 : d) + 6) % 6;
                cfg.fps_mode = kFpsList[ni];
                if (cb.on_display_changed) cb.on_display_changed();
            }, nullptr});

        static const char* kCrtNames[4] = {"OFF", "CRT-LOTTES", "CRT-GEOM", "CRT-SCANLINES"};
        items.push_back({"CRT SHADER", kCrtNames[static_cast<int>(cfg.crt_mode)], false, 0.0f, false,
            [&](int d) {
                int m = (static_cast<int>(cfg.crt_mode) + (d == 0 ? 1 : d) + 4) % 4;
                cfg.crt_mode = static_cast<PcCrtMode>(m);
            }, nullptr});

        items.push_back({"SCALING (CRT OFF)", cfg.nearest_filter ? "NEAREST" : "LINEAR", false, 0.0f, false,
            [&](int) { cfg.nearest_filter = !cfg.nearest_filter; }, nullptr});
    } else if (tab_ == Tab::Audio) {
        // 4 One-Tap Presets
        for (int i = 0; i < 4; ++i) {
            const auto& p = kPresets[i];
            const bool active = preset_matches(cfg, p);
            items.push_back({std::string("PRESET: ") + p.name, active ? "ACTIVE" : "APPLY", false, 0.0f, active,
                [&, p](int) {
                    cfg.vol_fm = p.fm;
                    cfg.vol_ssg = p.ssg;
                    cfg.vol_pcm = p.pcm;
                    cfg.vol_custom_bgm = p.bgm;
                    if (cb.on_audio_changed) cb.on_audio_changed();
                    if (cb.on_toast) cb.on_toast(std::string("PRESET: ") + p.name);
                }, nullptr});
        }

        // 5 Volume sliders
        auto add_vol = [&](const char* lbl, float& ref, float max_v) {
            items.push_back({lbl, pct_str(ref), true, ref / max_v, false,
                [&, max_v](int d) {
                    ref = std::clamp(ref + (d == 0 ? 0.05f : d * 0.05f), 0.0f, max_v);
                    if (cb.on_audio_changed) cb.on_audio_changed();
                },
                [&, max_v](float n) {
                    ref = std::clamp(n * max_v, 0.0f, max_v);
                    if (cb.on_audio_changed) cb.on_audio_changed();
                }});
        };
        add_vol("MASTER VOLUME",     cfg.vol_master,     1.0f);
        add_vol("FM MUSIC (YM2203)", cfg.vol_fm,         1.5f);
        add_vol("SSG SYNTH",         cfg.vol_ssg,        1.5f);
        add_vol("PCM VOICES & SFX",  cfg.vol_pcm,        1.5f);
        add_vol("CUSTOM BGM VOL",    cfg.vol_custom_bgm, 1.0f);

        static const char* kBgmModeNames[3] = {
            "OFF (ARCADE)", "PER SLOT", "ALL BGM"
        };
        items.push_back({"CUSTOM BGM MODE", kBgmModeNames[static_cast<int>(cfg.custom_bgm_mode)], false, 0.0f,
            (cfg.custom_bgm_mode != sh::hw::CustomBgmMode::Off),
            [&](int d) {
                int m = (static_cast<int>(cfg.custom_bgm_mode) + (d == 0 ? 1 : d) + 3) % 3;
                cfg.custom_bgm_mode = static_cast<sh::hw::CustomBgmMode>(m);
                if (cb.on_audio_changed) cb.on_audio_changed();
            }, nullptr});

        auto add_slot = [&](int slot, const char* lbl, const std::string& path) {
            const bool loaded = cb.has_bgm_slot && cb.has_bgm_slot(slot);
            const std::string val = loaded ? file_basename(path).substr(0, 26) : "EMPTY (PICK...)";
            items.push_back({lbl, val, false, 0.0f, loaded,
                [&, slot](int d) {
                    if (d < 0) {
                        if (cb.on_clear_bgm) cb.on_clear_bgm(slot);
                    } else {
                        if (cb.on_pick_bgm) cb.on_pick_bgm(slot);
                    }
                }, nullptr});
        };
        add_slot(0, "SLOT MAIN (L=CLEAR)",  cfg.bgm_path_main);
        add_slot(1, "SLOT BOSS (L=CLEAR)",  cfg.bgm_path_boss);
        add_slot(2, "SLOT BONUS (L=CLEAR)", cfg.bgm_path_bonus);
    } else if (tab_ == Tab::States) {
        for (int s = 1; s <= 4; ++s) {
            const std::string info = slot_info_[static_cast<size_t>(s - 1)];
            items.push_back({"SAVE SLOT " + std::to_string(s), info, false, 0.0f, (info != "EMPTY"),
                [&, s](int d) {
                    if (d <= 0) {
                        if (cb.on_save_state && cb.on_save_state(s)) {
                            refresh_slot_labels();
                            if (cb.on_toast) cb.on_toast("SAVED SLOT " + std::to_string(s));
                        } else if (cb.on_toast) {
                            cb.on_toast("SAVE FAILED");
                        }
                    } else {
                        if (cb.on_load_state && cb.on_load_state(s)) {
                            if (cb.on_toast) cb.on_toast("LOADED SLOT " + std::to_string(s));
                            close();
                            if (cb.on_resume) cb.on_resume();
                        } else if (cb.on_toast) {
                            cb.on_toast("INVALID / EMPTY SLOT");
                        }
                    }
                }, nullptr});
        }
        items.push_back({"ROM ARCHIVE", file_basename(cfg.rom_path).substr(0, 26), false, 0.0f, false,
            [&](int) { if (cb.on_pick_rom) cb.on_pick_rom(); }, nullptr});
        items.push_back({"RESET GAME", "ENTER", false, 0.0f, false,
            [&](int) {
                if (cb.on_reset) cb.on_reset();
                close();
                if (cb.on_resume) cb.on_resume();
            }, nullptr});
        items.push_back({"RESUME GAME", "ESC", false, 0.0f, true,
            [&](int) {
                close();
                if (cb.on_resume) cb.on_resume();
            }, nullptr});
        items.push_back({"QUIT", "EXIT", false, 0.0f, false,
            [&](int) { if (cb.on_quit) cb.on_quit(); }, nullptr});
    }
}

void PcMenu::handle_event(const SDL_Event& ev, int view_w, int view_h,
                          PcConfig& cfg, PcInputManager& input, const MenuCallbacks& cb) {
    if (!open_) return;
    const Rect p = panel_rect(view_w, view_h);
    const bool has_viz = (tab_ == Tab::Controls);
    std::vector<Item> items;
    build_items(cfg, input, cb, items);
    const int vis_rows = std::max(1, static_cast<int>((p.h - 148.0f) / 34.0f));

    if (ev.type == SDL_MOUSEWHEEL) {
        if (static_cast<int>(items.size()) > vis_rows) {
            scroll_ = std::clamp(scroll_ - ev.wheel.y, 0, static_cast<int>(items.size()) - vis_rows);
        }
        return;
    }

    if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
        dragging_slider_ = false;
        drag_item_idx_ = -1;
        return;
    }

    if (ev.type == SDL_MOUSEMOTION) {
        const float mx = static_cast<float>(ev.motion.x);
        const float my = static_cast<float>(ev.motion.y);
        if (dragging_slider_ && drag_item_idx_ >= 0 && drag_item_idx_ < static_cast<int>(items.size())) {
            const Rect ir = item_rect(p, drag_item_idx_, static_cast<int>(items.size()), has_viz);
            const float sx = ir.x + ir.w * 0.56f;
            const float sw = ir.w * 0.30f;
            if (items[drag_item_idx_].set_norm) {
                items[drag_item_idx_].set_norm(std::clamp((mx - sx) / std::max(1.0f, sw), 0.0f, 1.0f));
            }
            return;
        }
        for (int i = scroll_; i < static_cast<int>(items.size()) && i < scroll_ + vis_rows; ++i) {
            const Rect ir = item_rect(p, i, static_cast<int>(items.size()), has_viz);
            if (hit(mx, my, ir.x, ir.y, ir.w, ir.h)) {
                selected_ = i;
                break;
            }
        }
        return;
    }

    if (ev.type == SDL_MOUSEBUTTONDOWN && (ev.button.button == SDL_BUTTON_LEFT || ev.button.button == SDL_BUTTON_RIGHT)) {
        const float mx = static_cast<float>(ev.button.x);
        const float my = static_cast<float>(ev.button.y);
        if (input.is_capturing()) {
            input.cancel_capture();
            return;
        }

        // Check tabs
        for (int t = 0; t < static_cast<int>(Tab::Count); ++t) {
            const Rect tr = tab_rect(p, t);
            if (hit(mx, my, tr.x, tr.y, tr.w, tr.h)) {
                tab_ = static_cast<Tab>(t);
                selected_ = 0;
                scroll_ = 0;
                if (tab_ == Tab::States) refresh_slot_labels();
                return;
            }
        }

        // Check items
        for (int i = scroll_; i < static_cast<int>(items.size()) && i < scroll_ + vis_rows; ++i) {
            const Rect ir = item_rect(p, i, static_cast<int>(items.size()), has_viz);
            if (!hit(mx, my, ir.x, ir.y, ir.w, ir.h)) continue;
            selected_ = i;
            auto& it = items[i];
            if (it.is_slider && it.set_norm && ev.button.button == SDL_BUTTON_LEFT) {
                const float sx = ir.x + ir.w * 0.56f;
                const float sw = ir.w * 0.30f;
                if (mx >= sx - 6.0f && mx <= sx + sw + 6.0f) {
                    dragging_slider_ = true;
                    drag_item_idx_ = i;
                    it.set_norm(std::clamp((mx - sx) / std::max(1.0f, sw), 0.0f, 1.0f));
                    return;
                }
            }
            if (it.adjust) {
                const int dir = (ev.button.button == SDL_BUTTON_RIGHT)
                                    ? -1
                                    : ((tab_ == Tab::States && i < 4 && mx > ir.x + ir.w * 0.72f) ? 1 : 0);
                it.adjust(dir);
            }
            return;
        }
    }
}

void PcMenu::update(const MenuNavEvents& nav, PcConfig& cfg, PcInputManager& input, const MenuCallbacks& cb) {
    if (!open_) return;

    // Handle completed remapping capture
    PcInputManager::CaptureKind kind = PcInputManager::CaptureKind::None;
    int target_id = -1;
    int idx = -1;
    if (input.consume_capture_result(kind, target_id, idx)) {
        if (kind == PcInputManager::CaptureKind::Axis) {
            if (target_id == kCaptureAxisX) cfg.axis_x = idx;
            else if (target_id == kCaptureAxisY) cfg.axis_y = idx;
            if (cb.on_toast) cb.on_toast("BOUND AXIS " + std::to_string(idx));
        } else if (kind == PcInputManager::CaptureKind::Button) {
            switch (target_id) {
                case kCaptureFire:     cfg.btn_fire = idx; break;
                case kCaptureAutoFire: cfg.btn_autofire = idx; break;
                case kCaptureCoin:     cfg.btn_coin = idx; break;
                case kCaptureStart:    cfg.btn_start = idx; break;
                case kCaptureMenu:     cfg.btn_menu = idx; break;
                case kCaptureMode:     cfg.btn_mode_toggle = idx; break;
                default: break;
            }
            if (cb.on_toast) cb.on_toast("BOUND BTN " + std::to_string(idx));
        }
    }

    if (nav.back) {
        close();
        if (cb.on_resume) cb.on_resume();
        return;
    }

    if (nav.tab_prev) {
        tab_ = static_cast<Tab>((static_cast<int>(tab_) + 3) % 4);
        selected_ = 0;
        scroll_ = 0;
        if (tab_ == Tab::States) refresh_slot_labels();
        return;
    }
    if (nav.tab_next) {
        tab_ = static_cast<Tab>((static_cast<int>(tab_) + 1) % 4);
        selected_ = 0;
        scroll_ = 0;
        if (tab_ == Tab::States) refresh_slot_labels();
        return;
    }

    std::vector<Item> items;
    build_items(cfg, input, cb, items);
    if (items.empty()) return;
    selected_ = std::clamp(selected_, 0, static_cast<int>(items.size()) - 1);

    if (nav.up)   selected_ = (selected_ + static_cast<int>(items.size()) - 1) % static_cast<int>(items.size());
    if (nav.down) selected_ = (selected_ + 1) % static_cast<int>(items.size());

    if (nav.left && items[selected_].adjust)    items[selected_].adjust(-1);
    if (nav.right && items[selected_].adjust)   items[selected_].adjust(1);
    if (nav.confirm && items[selected_].adjust) items[selected_].adjust(0);
}

void PcMenu::render(PcRenderer& r, int view_w, int view_h,
                    const PcConfig& cfg, const PcInputManager& input,
                    const MenuCallbacks& cb, const std::string& stats_line) {
    if (!open_) return;

    // Dim backdrop
    r.draw_rect(0, 0, static_cast<float>(view_w), static_cast<float>(view_h), rgba(4, 7, 14, 210));

    const Rect p = panel_rect(view_w, view_h);
    r.draw_rect(p.x, p.y, p.w, p.h, rgba(16, 22, 38, 245));
    r.draw_border(p.x, p.y, p.w, p.h, 2.0f, rgba(64, 152, 240, 220));

    // Header
    r.draw_text(p.x + 18.0f, p.y + 16.0f, "PAUSED - SH TOUCH RECOMP PC", rgba(255, 216, 72), 2.5f);
    if (!stats_line.empty()) {
        const float sw = r.measure_text(stats_line, 1.5f);
        r.draw_text(p.x + p.w - sw - 18.0f, p.y + 20.0f, stats_line, rgba(155, 175, 210), 1.5f);
    }

    // Tabs
    static const char* kTabNames[4] = {"CONTROLS", "DISPLAY", "AUDIO & BGM", "STATES & SYS"};
    for (int t = 0; t < 4; ++t) {
        const Rect tr = tab_rect(p, t);
        const bool active = (static_cast<int>(tab_) == t);
        r.draw_rect(tr.x, tr.y, tr.w, tr.h, active ? rgba(42, 118, 198) : rgba(28, 38, 60));
        r.draw_border(tr.x, tr.y, tr.w, tr.h, 1.0f, active ? rgba(120, 210, 255) : rgba(58, 76, 112));
        const float tw = r.measure_text(kTabNames[t], 1.7f);
        r.draw_text(tr.x + (tr.w - tw) * 0.5f, tr.y + 11.0f, kTabNames[t],
                    active ? rgba(255, 255, 255) : rgba(185, 200, 226), 1.7f);
    }

    // Items list
    PcConfig& mut_cfg = const_cast<PcConfig&>(cfg);
    PcInputManager& mut_inp = const_cast<PcInputManager&>(input);
    std::vector<Item> items;
    build_items(mut_cfg, mut_inp, cb, items);

    const bool has_viz = (tab_ == Tab::Controls);
    const int vis_rows = std::max(1, static_cast<int>((p.h - 148.0f) / 34.0f));
    if (selected_ < scroll_) scroll_ = selected_;
    if (selected_ >= scroll_ + vis_rows) scroll_ = selected_ - vis_rows + 1;
    if (static_cast<int>(items.size()) <= vis_rows) scroll_ = 0;

    for (int i = scroll_; i < static_cast<int>(items.size()) && i < scroll_ + vis_rows; ++i) {
        const auto& it = items[i];
        const Rect ir = item_rect(p, i, static_cast<int>(items.size()), has_viz);
        const bool sel = (i == selected_);
        const uint32_t bg = sel ? rgba(38, 92, 152, 240)
                                : (it.highlight ? rgba(28, 56, 86, 220) : rgba(24, 32, 52, 220));
        r.draw_rect(ir.x, ir.y, ir.w, ir.h, bg);
        if (sel) r.draw_border(ir.x, ir.y, ir.w, ir.h, 1.5f, rgba(120, 220, 255));

        r.draw_text(ir.x + 10.0f, ir.y + 9.0f, it.label,
                    sel ? rgba(255, 255, 255) : rgba(215, 226, 244), 1.6f);

        if (it.is_slider) {
            const float sx = ir.x + ir.w * 0.56f;
            const float sw = ir.w * 0.30f;
            const float sy = ir.y + 10.0f;
            const float sh = 10.0f;
            r.draw_rect(sx, sy, sw, sh, rgba(12, 18, 30));
            r.draw_rect(sx, sy, sw * std::clamp(it.slider_norm, 0.0f, 1.0f), sh,
                        sel ? rgba(80, 200, 255) : rgba(50, 148, 224));
            r.draw_border(sx, sy, sw, sh, 1.0f, rgba(90, 128, 178));
            const float vw = r.measure_text(it.value, 1.5f);
            r.draw_text(ir.x + ir.w - vw - 10.0f, ir.y + 9.0f, it.value, rgba(255, 232, 128), 1.5f);
        } else {
            const float vw = r.measure_text(it.value, 1.5f);
            r.draw_text(ir.x + ir.w - vw - 10.0f, ir.y + 9.0f, it.value,
                        it.highlight ? rgba(120, 245, 190) : rgba(255, 224, 110), 1.5f);
        }
    }

    // Live 2D Flightstick visualizer on Controls tab
    if (has_viz) {
        const float box_s = 232.0f;
        const float bx = p.x + p.w - box_s - 24.0f;
        const float by = p.y + 104.0f;
        const float cx = bx + box_s * 0.5f;
        const float cy = by + box_s * 0.5f;
        const float rad = box_s * 0.44f;

        r.draw_rect(bx, by, box_s, box_s + 96.0f, rgba(12, 18, 30, 245));
        r.draw_border(bx, by, box_s, box_s + 96.0f, 1.5f, rgba(64, 140, 210));
        r.draw_text(bx + 12.0f, by + 10.0f, "LIVE STICK MONITOR", rgba(120, 210, 255), 1.5f);

        // Crosshair axes
        r.draw_line(cx - rad, cy + 10.0f, cx + rad, cy + 10.0f, 1.0f, rgba(58, 78, 110));
        r.draw_line(cx, cy + 10.0f - rad, cx, cy + 10.0f + rad, 1.0f, rgba(58, 78, 110));
        r.draw_circle_outline(cx, cy + 10.0f, rad, 1.5f, rgba(72, 122, 180), 36);
        // Deadzone ring
        if (cfg.deadzone > 0.005f) {
            r.draw_circle_outline(cx, cy + 10.0f, rad * cfg.deadzone, 1.0f, rgba(255, 180, 60, 180), 24);
        }

        const auto& tel = input.telemetry();
        // Yellow dot: raw stick input
        const float raw_dx = cx + std::clamp(tel.raw_x, -1.0f, 1.0f) * rad;
        const float raw_dy = cy + 10.0f + std::clamp(tel.raw_y, -1.0f, 1.0f) * rad;
        r.draw_rect(raw_dx - 5.0f, raw_dy - 5.0f, 10.0f, 10.0f, rgba(255, 220, 64));

        // Cyan dot: curved/final pilot target
        const float cur_dx = cx + std::clamp(tel.pilot_x, -1.0f, 1.0f) * rad;
        const float cur_dy = cy + 10.0f + std::clamp(tel.pilot_y, -1.0f, 1.0f) * rad;
        r.draw_rect(cur_dx - 6.0f, cur_dy - 6.0f, 12.0f, 12.0f, rgba(64, 240, 255));

        char line1[64], line2[64], line3[64];
        std::snprintf(line1, sizeof(line1), "RAW  X:%+.2f Y:%+.2f", tel.raw_x, tel.raw_y);
        std::snprintf(line2, sizeof(line2), "CURV X:%+.2f Y:%+.2f", tel.curved_x, tel.curved_y);
        std::snprintf(line3, sizeof(line3), "ADC  X:0x%02X  Y:0x%02X", tel.adc_x, tel.adc_y);
        r.draw_text(bx + 12.0f, by + box_s + 16.0f, line1, rgba(255, 220, 96), 1.45f);
        r.draw_text(bx + 12.0f, by + box_s + 36.0f, line2, rgba(96, 238, 255), 1.45f);
        r.draw_text(bx + 12.0f, by + box_s + 56.0f, line3, rgba(175, 200, 232), 1.45f);
        r.draw_text(bx + 12.0f, by + box_s + 76.0f, "YELLOW=RAW  CYAN=OUT", rgba(130, 150, 185), 1.25f);
    }

    // Footer hint
    const std::string hint = input.is_capturing()
                                 ? "MOVE AXIS / PRESS BUTTON TO BIND  |  ESC CANCEL"
                                 : (input.is_game_controller()
                                        ? "LB/RB OR Q/E TABS  |  DPAD/STICK MOVE  |  A CONFIRM  |  B/ESC RESUME"
                                        : "Q/E TABS  |  ARROWS/STICK MOVE  |  ENTER CONFIRM  |  ESC RESUME");
    r.draw_text(p.x + 18.0f, p.y + p.h - 28.0f, hint, rgba(150, 175, 210), 1.45f);
}

} // namespace sh::pc
