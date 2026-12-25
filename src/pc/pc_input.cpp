#include "pc/pc_input.hpp"

#include <algorithm>
#include <cmath>

namespace sh::pc {

PcInputManager::PcInputManager() = default;

PcInputManager::~PcInputManager() {
    close_joystick();
}

void PcInputManager::close_joystick() {
    if (gc_) {
        SDL_GameControllerClose(gc_);
        gc_ = nullptr;
        js_ = nullptr;
    } else if (js_) {
        SDL_JoystickClose(js_);
        js_ = nullptr;
    }
    active_js_index_ = -1;
    telemetry_.joystick_connected = false;
    telemetry_.device_name = "None";
    telemetry_.axis_count = 0;
    telemetry_.button_count = 0;
}

void PcInputManager::open_joystick(int index) {
    close_joystick();
    const int n = SDL_NumJoysticks();
    if (index < 0 || index >= n) return;
    if (SDL_IsGameController(index)) {
        gc_ = SDL_GameControllerOpen(index);
        if (gc_) {
            js_ = SDL_GameControllerGetJoystick(gc_);
        }
    }
    if (!js_) {
        js_ = SDL_JoystickOpen(index);
    }
    if (!js_) return;
    active_js_index_ = index;
    const char* name = gc_ ? SDL_GameControllerName(gc_) : SDL_JoystickName(js_);
    telemetry_.joystick_connected = true;
    telemetry_.device_name = (name && name[0]) ? std::string(name) : ("Joystick " + std::to_string(index));
    telemetry_.axis_count = SDL_JoystickNumAxes(js_);
    telemetry_.button_count = SDL_JoystickNumButtons(js_);
}

std::string PcInputManager::format_button_label(int btn) const {
    if (btn < 0) return "UNBOUND";
    if (!gc_) return "BTN " + std::to_string(btn);
    switch (btn) {
        case 0: return "BTN 0 (A)";
        case 1: return "BTN 1 (B)";
        case 2: return "BTN 2 (X)";
        case 3: return "BTN 3 (Y)";
        case 4: return "BTN 4 (LB)";
        case 5: return "BTN 5 (RB)";
        case 6: return "BTN 6 (BACK)";
        case 7: return "BTN 7 (START)";
        case 8: return "BTN 8 (LS)";
        case 9: return "BTN 9 (RS)";
        default: return "BTN " + std::to_string(btn);
    }
}

void PcInputManager::refresh_devices(const PcConfig& cfg) {
    device_names_.clear();
    const int n = SDL_NumJoysticks();
    for (int i = 0; i < n; ++i) {
        const char* nm = SDL_JoystickNameForIndex(i);
        device_names_.push_back((nm && nm[0]) ? std::string(nm) : ("Joystick " + std::to_string(i)));
    }
    if (n <= 0) {
        close_joystick();
        return;
    }
    int target = cfg.joystick_index;
    if (target < 0 || target >= n) {
        target = 0;
    }
    if (!js_ || active_js_index_ != target) {
        open_joystick(target);
    }
}

void PcInputManager::select_device(PcConfig& cfg, int index) {
    const int n = SDL_NumJoysticks();
    if (n <= 0) {
        cfg.joystick_index = -1;
        close_joystick();
        return;
    }
    cfg.joystick_index = std::clamp(index, 0, n - 1);
    open_joystick(cfg.joystick_index);
}

void PcInputManager::cycle_device(PcConfig& cfg, int delta) {
    const int n = SDL_NumJoysticks();
    if (n <= 0) {
        close_joystick();
        return;
    }
    int cur = (active_js_index_ >= 0 && active_js_index_ < n) ? active_js_index_ : 0;
    int next = (cur + delta) % n;
    if (next < 0) next += n;
    select_device(cfg, next);
}

void PcInputManager::begin_capture_axis(int target_id) {
    capture_kind_ = CaptureKind::Axis;
    capture_target_id_ = target_id;
    capture_ready_ = false;
    capture_axis_baseline_.clear();
    if (js_) {
        const int axes = SDL_JoystickNumAxes(js_);
        capture_axis_baseline_.resize(static_cast<size_t>(axes), 0.0f);
        for (int a = 0; a < axes; ++a) {
            capture_axis_baseline_[static_cast<size_t>(a)] = read_axis_norm(a);
        }
    }
}

void PcInputManager::begin_capture_button(int target_id) {
    capture_kind_ = CaptureKind::Button;
    capture_target_id_ = target_id;
    capture_ready_ = false;
}

void PcInputManager::cancel_capture() {
    capture_kind_ = CaptureKind::None;
    capture_target_id_ = -1;
    capture_axis_baseline_.clear();
}

bool PcInputManager::consume_capture_result(CaptureKind& out_kind, int& out_target_id, int& out_index) {
    if (!capture_ready_) return false;
    capture_ready_ = false;
    out_kind = capture_done_kind_;
    out_target_id = capture_done_target_;
    out_index = capture_done_index_;
    return true;
}

void PcInputManager::reset_pilot() {
    pilot_x_ = 0.0f;
    pilot_y_ = 0.2f;
    autofire_phase_ = 0;
    pilot_to_adc(pilot_x_, pilot_y_, telemetry_.adc_x, telemetry_.adc_y);
}

void PcInputManager::set_mouse_relative_mode(bool enabled) {
    SDL_SetRelativeMouseMode(enabled ? SDL_TRUE : SDL_FALSE);
    rel_mouse_dx_ = 0;
    rel_mouse_dy_ = 0;
}

float PcInputManager::read_axis_norm(int axis) const {
    if (!js_ || axis < 0 || axis >= SDL_JoystickNumAxes(js_)) return 0.0f;
    const Sint16 raw = SDL_JoystickGetAxis(js_, axis);
    return std::clamp(static_cast<float>(raw) / 32767.0f, -1.0f, 1.0f);
}

bool PcInputManager::read_button(int btn) const {
    if (!js_ || btn < 0 || btn >= SDL_JoystickNumButtons(js_)) return false;
    return SDL_JoystickGetButton(js_, btn) != 0;
}

void PcInputManager::handle_event(const SDL_Event& ev, PcConfig& cfg) {
    if (ev.type == SDL_JOYDEVICEADDED || ev.type == SDL_JOYDEVICEREMOVED) {
        refresh_devices(cfg);
        return;
    }

    if (ev.type == SDL_MOUSEMOTION) {
        rel_mouse_dx_ += ev.motion.xrel;
        rel_mouse_dy_ += ev.motion.yrel;
        return;
    }

    if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
        const SDL_Keycode sym = ev.key.keysym.sym;
        const bool alt = (ev.key.keysym.mod & KMOD_ALT) != 0;
        if (capture_kind_ != CaptureKind::None) {
            if (sym == SDLK_ESCAPE) {
                cancel_capture();
            }
            return;
        }
        if (sym == SDLK_ESCAPE) {
            pending_edges_.menu_toggle = true;
            pending_back_ = true;
        } else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
            if (alt) pending_edges_.fullscreen_toggle = true;
            else pending_confirm_ = true;
        } else if (sym == SDLK_F11) {
            pending_edges_.fullscreen_toggle = true;
        } else if (sym == SDLK_F2) {
            pending_edges_.mode_toggle = true;
        } else if (sym == SDLK_TAB) {
            pending_edges_.autofire_toggle = true;
        } else if (sym == SDLK_F5) {
            pending_edges_.quick_save = true;
            pending_qsave_ = true;
        } else if (sym == SDLK_F9) {
            pending_edges_.quick_load = true;
            pending_qload_ = true;
        } else if (sym == SDLK_r) {
            pending_edges_.reset = true;
        } else if (sym == SDLK_q || sym == SDLK_PAGEUP) {
            pending_tprev_ = true;
        } else if (sym == SDLK_e || sym == SDLK_PAGEDOWN) {
            pending_tnext_ = true;
        }
        return;
    }

    if (capture_kind_ == CaptureKind::Axis && ev.type == SDL_JOYAXISMOTION && js_) {
        if (ev.jaxis.which == SDL_JoystickInstanceID(js_)) {
            const int a = ev.jaxis.axis;
            if (a >= 0 && static_cast<size_t>(a) < capture_axis_baseline_.size()) {
                const float cur = std::clamp(static_cast<float>(ev.jaxis.value) / 32767.0f, -1.0f, 1.0f);
                if (std::fabs(cur - capture_axis_baseline_[static_cast<size_t>(a)]) > 0.45f) {
                    capture_done_kind_ = CaptureKind::Axis;
                    capture_done_target_ = capture_target_id_;
                    capture_done_index_ = a;
                    capture_ready_ = true;
                    cancel_capture();
                }
            }
        }
    } else if (capture_kind_ == CaptureKind::Button && ev.type == SDL_JOYBUTTONDOWN && js_) {
        if (ev.jbutton.which == SDL_JoystickInstanceID(js_)) {
            capture_done_kind_ = CaptureKind::Button;
            capture_done_target_ = capture_target_id_;
            capture_done_index_ = ev.jbutton.button;
            capture_ready_ = true;
            cancel_capture();
        }
    }
}

void PcInputManager::update_menu_nav(const PcConfig& cfg, float dt, MenuNavEvents& nav) {
    nav = MenuNavEvents{};
    const uint8_t* keys = SDL_GetKeyboardState(nullptr);

    const float rx = read_axis_norm(cfg.axis_x);
    const float ry = read_axis_norm(cfg.axis_y);
    telemetry_.raw_x = rx;
    telemetry_.raw_y = ry;
    float cx = apply_deadzone_and_expo(rx, cfg.deadzone, cfg.expo);
    float cy = apply_deadzone_and_expo(ry, cfg.deadzone, cfg.expo);
    if (cfg.invert_x) cx = -cx;
    if (cfg.invert_y) cy = -cy;
    telemetry_.curved_x = cx;
    telemetry_.curved_y = cy;
    telemetry_.pilot_x = cx;
    telemetry_.pilot_y = cy;
    pilot_to_adc(cx, cy, telemetry_.adc_x, telemetry_.adc_y);

    Uint8 hat = 0;
    if (js_ && SDL_JoystickNumHats(js_) > 0) {
        hat = SDL_JoystickGetHat(js_, 0);
    }
    const bool gc_up    = gc_ && SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_DPAD_UP) != 0;
    const bool gc_down  = gc_ && SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_DPAD_DOWN) != 0;
    const bool gc_left  = gc_ && SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_DPAD_LEFT) != 0;
    const bool gc_right = gc_ && SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) != 0;

    const bool cur_up    = (keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W])    || (hat & SDL_HAT_UP)    || gc_up    || (ry < -0.55f);
    const bool cur_down  = (keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S])  || (hat & SDL_HAT_DOWN)  || gc_down  || (ry > 0.55f);
    const bool cur_left  = (keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A])  || (hat & SDL_HAT_LEFT)  || gc_left  || (rx < -0.55f);
    const bool cur_right = (keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D]) || (hat & SDL_HAT_RIGHT) || gc_right || (rx > 0.55f);

    const bool cur_confirm = gc_ ? (SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_A) != 0 || read_button(cfg.btn_fire))
                                 : read_button(cfg.btn_fire);
    const bool cur_back    = gc_ ? (SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_B) != 0 || read_button(cfg.btn_menu))
                                 : (read_button(cfg.btn_menu) || read_button(cfg.btn_coin));
    const bool cur_tprev   = gc_ && SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_LEFTSHOULDER) != 0;
    const bool cur_tnext   = gc_ && SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) != 0;

    auto edge_or_repeat = [&](bool cur, bool& prev, float& timer, bool& out) {
        if (cur && !prev) {
            out = true;
            timer = 0.36f;
        } else if (cur) {
            timer -= dt;
            if (timer <= 0.0f) {
                out = true;
                timer = 0.09f;
            }
        }
        prev = cur;
    };

    if (!is_capturing()) {
        edge_or_repeat(cur_up, prev_nav_up_, hold_timer_v_, nav.up);
        edge_or_repeat(cur_down, prev_nav_down_, hold_timer_v_, nav.down);
        edge_or_repeat(cur_left, prev_nav_left_, hold_timer_h_, nav.left);
        edge_or_repeat(cur_right, prev_nav_right_, hold_timer_h_, nav.right);

        nav.confirm  = pending_confirm_ || (cur_confirm && !prev_nav_confirm_);
        nav.back     = pending_back_    || (cur_back && !prev_nav_back_);
        nav.tab_prev = pending_tprev_   || (cur_tprev && !prev_nav_tprev_);
        nav.tab_next = pending_tnext_   || (cur_tnext && !prev_nav_tnext_);
        nav.quick_save = pending_qsave_;
        nav.quick_load = pending_qload_;
    }

    prev_nav_confirm_ = cur_confirm;
    prev_nav_back_ = cur_back;
    prev_nav_tprev_ = cur_tprev;
    prev_nav_tnext_ = cur_tnext;
    pending_confirm_ = pending_back_ = pending_tprev_ = pending_tnext_ = false;
    pending_qsave_ = pending_qload_ = false;
    pending_edges_ = ActionEdges{};
}

void PcInputManager::sample_gameplay(PcConfig& cfg,
                                     int win_w, int win_h,
                                     float dt,
                                     bool in_game,
                                     sh::hw::InputState& out_input,
                                     ActionEdges& out_edges) {
    out_edges = pending_edges_;
    pending_edges_ = ActionEdges{};
    pending_confirm_ = pending_back_ = pending_tprev_ = pending_tnext_ = false;
    pending_qsave_ = pending_qload_ = false;

    const bool b_menu = read_button(cfg.btn_menu);
    const bool b_mode = read_button(cfg.btn_mode_toggle);
    const bool b_af   = read_button(cfg.btn_autofire);
    if (b_menu && !prev_btn_menu_) out_edges.menu_toggle = true;
    if (b_mode && !prev_btn_mode_) out_edges.mode_toggle = true;
    if (b_af && !prev_btn_af_)     out_edges.autofire_toggle = true;
    prev_btn_menu_ = b_menu;
    prev_btn_mode_ = b_mode;
    prev_btn_af_   = b_af;

    if (out_edges.autofire_toggle) {
        autofire_latched_ = !autofire_latched_;
    }

    const uint8_t* keys = SDL_GetKeyboardState(nullptr);

    // Joystick raw + curved axes
    float rx = read_axis_norm(cfg.axis_x);
    float ry = read_axis_norm(cfg.axis_y);
    if (js_ && SDL_JoystickNumHats(js_) > 0) {
        const Uint8 hat = SDL_JoystickGetHat(js_, 0);
        if (hat & SDL_HAT_LEFT)  rx = -1.0f;
        if (hat & SDL_HAT_RIGHT) rx =  1.0f;
        if (hat & SDL_HAT_UP)    ry = -1.0f;
        if (hat & SDL_HAT_DOWN)  ry =  1.0f;
    }
    if (gc_) {
        if (SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_DPAD_LEFT))  rx = -1.0f;
        if (SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) rx =  1.0f;
        if (SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_DPAD_UP))    ry = -1.0f;
        if (SDL_GameControllerGetButton(gc_, SDL_CONTROLLER_BUTTON_DPAD_DOWN))  ry =  1.0f;
    }

    float kb_x = 0.0f, kb_y = 0.0f;
    if (keys[SDL_SCANCODE_LEFT]  || keys[SDL_SCANCODE_A]) kb_x -= 1.0f;
    if (keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D]) kb_x += 1.0f;
    if (keys[SDL_SCANCODE_UP]    || keys[SDL_SCANCODE_W]) kb_y -= 1.0f;
    if (keys[SDL_SCANCODE_DOWN]  || keys[SDL_SCANCODE_S]) kb_y += 1.0f;

    telemetry_.raw_x = rx;
    telemetry_.raw_y = ry;
    float cx = apply_deadzone_and_expo(rx, cfg.deadzone, cfg.expo);
    float cy = apply_deadzone_and_expo(ry, cfg.deadzone, cfg.expo);
    if (cfg.invert_x) cx = -cx;
    if (cfg.invert_y) cy = -cy;
    telemetry_.curved_x = cx;
    telemetry_.curved_y = cy;

    int mx = 0, my = 0;
    const uint32_t mbtn = SDL_GetMouseState(&mx, &my);
    const bool mouse_fire = (mbtn & SDL_BUTTON(SDL_BUTTON_LEFT)) != 0;

    switch (cfg.control_mode) {
        case PcControlMode::AbsoluteArcade: {
            if (kb_x != 0.0f || kb_y != 0.0f) {
                step_relative_pilot(pilot_x_, pilot_y_, kb_x, kb_y, cfg.sensitivity, dt);
            } else {
                pilot_x_ = std::clamp(cx * cfg.sensitivity, -1.0f, 1.0f);
                pilot_y_ = std::clamp(cy * cfg.sensitivity, -1.0f, 1.0f);
            }
            break;
        }
        case PcControlMode::RelativeMegaDrive: {
            const float in_x = (std::fabs(cx) > 0.0f) ? cx : kb_x;
            const float in_y = (std::fabs(cy) > 0.0f) ? cy : kb_y;
            step_relative_pilot(pilot_x_, pilot_y_, in_x, in_y, cfg.sensitivity, dt);
            break;
        }
        case PcControlMode::MouseDirect: {
            const float nx = (static_cast<float>(mx) / static_cast<float>(std::max(1, win_w))) * 2.0f - 1.0f;
            const float ny = (static_cast<float>(my) / static_cast<float>(std::max(1, win_h))) * 2.0f - 1.0f;
            pilot_x_ = std::clamp(nx * cfg.sensitivity, -1.0f, 1.0f);
            pilot_y_ = std::clamp((cfg.invert_y ? -ny : ny) * cfg.sensitivity, -1.0f, 1.0f);
            break;
        }
        case PcControlMode::MouseRelative: {
            const float scale = (2.0f / static_cast<float>(std::max(240, win_h))) * cfg.sensitivity;
            pilot_x_ = std::clamp(pilot_x_ + static_cast<float>(rel_mouse_dx_) * scale, -1.0f, 1.0f);
            const float dy = static_cast<float>(rel_mouse_dy_) * scale;
            pilot_y_ = std::clamp(pilot_y_ + (cfg.invert_y ? -dy : dy), -1.0f, 1.0f);
            if (kb_x != 0.0f || kb_y != 0.0f) {
                step_relative_pilot(pilot_x_, pilot_y_, kb_x, kb_y, cfg.sensitivity, dt);
            }
            break;
        }
    }
    rel_mouse_dx_ = 0;
    rel_mouse_dy_ = 0;

    telemetry_.pilot_x = pilot_x_;
    telemetry_.pilot_y = pilot_y_;
    pilot_to_adc(pilot_x_, pilot_y_, out_input.stick_x, out_input.stick_y);
    telemetry_.adc_x = out_input.stick_x;
    telemetry_.adc_y = out_input.stick_y;

    out_input.coin1   = (keys[SDL_SCANCODE_5] != 0) || read_button(cfg.btn_coin);
    out_input.service = (keys[SDL_SCANCODE_9] != 0);
    out_input.test    = false; // F9 reserved for Quick-Load

    const bool rt_fire = gc_ && (SDL_GameControllerGetAxis(gc_, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 10000);
    const bool raw_fire = (keys[SDL_SCANCODE_SPACE] != 0) ||
                          (keys[SDL_SCANCODE_Z] != 0) ||
                          read_button(cfg.btn_fire) ||
                          rt_fire ||
                          ((cfg.control_mode == PcControlMode::MouseDirect ||
                            cfg.control_mode == PcControlMode::MouseRelative) && mouse_fire);

    // Fire / A automatically acts as Start when not yet in active gameplay
    out_input.start = (keys[SDL_SCANCODE_1] != 0) || read_button(cfg.btn_start) || (!in_game && raw_fire);

    // 15 Hz pulse (2 frames ON / 2 frames OFF at 60 Hz) matches arcade max fire rate
    const bool pulse = ((autofire_phase_++ & 3u) < 2u);
    if (cfg.fire_mode == PcFireMode::AlwaysAuto || autofire_latched_) {
        out_input.fire = pulse;
    } else if (cfg.fire_mode == PcFireMode::HoldAuto) {
        out_input.fire = raw_fire && pulse;
    } else {
        out_input.fire = raw_fire;
    }
}

} // namespace sh::pc
