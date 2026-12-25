#pragma once

#include "hardware/input_state.hpp"
#include "pc/pc_config.hpp"
#include "pc/pc_input_math.hpp"

#include <SDL.h>

#include <cstdint>
#include <string>
#include <vector>

namespace sh::pc {

struct StickTelemetry {
    float raw_x = 0.0f;       // -1 .. +1 (before deadzone/expo/invert)
    float raw_y = 0.0f;       // -1 .. +1
    float curved_x = 0.0f;    // -1 .. +1 (after deadzone/expo/invert)
    float curved_y = 0.0f;    // -1 .. +1
    float pilot_x = 0.0f;     // -1 (left) .. +1 (right)
    float pilot_y = 0.0f;     // -1 (top)  .. +1 (bottom)
    uint8_t adc_x = 0x80u;
    uint8_t adc_y = 0x80u;
    bool joystick_connected = false;
    std::string device_name = "None";
    int axis_count = 0;
    int button_count = 0;
};

struct MenuNavEvents {
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool confirm = false;
    bool back = false;
    bool tab_prev = false;
    bool tab_next = false;
    bool quick_save = false;
    bool quick_load = false;
};

struct ActionEdges {
    bool menu_toggle = false;
    bool mode_toggle = false;
    bool autofire_toggle = false;
    bool quick_save = false;
    bool quick_load = false;
    bool fullscreen_toggle = false;
    bool reset = false;
};

class PcInputManager {
public:
    PcInputManager();
    ~PcInputManager();

    void refresh_devices(const PcConfig& cfg);
    void select_device(PcConfig& cfg, int index);
    void cycle_device(PcConfig& cfg, int delta);
    int device_count() const { return static_cast<int>(device_names_.size()); }
    const std::string& active_device_name() const { return telemetry_.device_name; }
    int active_device_index() const { return active_js_index_; }
    bool is_game_controller() const { return gc_ != nullptr; }
    std::string format_button_label(int btn) const;

    // Call for every SDL_Event; returns true if consumed by active capture or hot-plug
    void handle_event(const SDL_Event& ev, PcConfig& cfg);

    // Live remapping capture
    enum class CaptureKind { None, Axis, Button };
    void begin_capture_axis(int target_id);
    void begin_capture_button(int target_id);
    void cancel_capture();
    bool is_capturing() const { return capture_kind_ != CaptureKind::None; }
    CaptureKind capture_kind() const { return capture_kind_; }
    int capture_target_id() const { return capture_target_id_; }
    // Poll completed capture; returns true once when an axis or button was captured
    bool consume_capture_result(CaptureKind& out_kind, int& out_target_id, int& out_index);

    void reset_pilot();
    void set_mouse_relative_mode(bool enabled);

    // Sample inputs once per 60 Hz frame (or menu tick)
    void update_menu_nav(const PcConfig& cfg, float dt, MenuNavEvents& nav);
    void sample_gameplay(PcConfig& cfg,
                         int win_w, int win_h,
                         float dt,
                         bool in_game,
                         sh::hw::InputState& out_input,
                         ActionEdges& out_edges);

    const StickTelemetry& telemetry() const { return telemetry_; }
    bool autofire_latched() const { return autofire_latched_; }

private:
    void open_joystick(int index);
    void close_joystick();
    float read_axis_norm(int axis) const;
    bool read_button(int btn) const;

    SDL_GameController* gc_ = nullptr;
    SDL_Joystick* js_ = nullptr;
    int active_js_index_ = -1;
    std::vector<std::string> device_names_;
    std::vector<float> capture_axis_baseline_;

    CaptureKind capture_kind_ = CaptureKind::None;
    int capture_target_id_ = -1;
    bool capture_ready_ = false;
    CaptureKind capture_done_kind_ = CaptureKind::None;
    int capture_done_target_ = -1;
    int capture_done_index_ = -1;

    float pilot_x_ = 0.0f;
    float pilot_y_ = 0.2f;
    uint32_t autofire_phase_ = 0;
    bool autofire_latched_ = false;

    // Edge-tracking for joystick buttons
    bool prev_btn_menu_ = false;
    bool prev_btn_mode_ = false;
    bool prev_btn_af_ = false;

    // Edge-tracking for menu nav repeat
    bool prev_nav_up_ = false;
    bool prev_nav_down_ = false;
    bool prev_nav_left_ = false;
    bool prev_nav_right_ = false;
    bool prev_nav_confirm_ = false;
    bool prev_nav_back_ = false;
    bool prev_nav_tprev_ = false;
    bool prev_nav_tnext_ = false;
    float hold_timer_v_ = 0.0f;
    float hold_timer_h_ = 0.0f;

    // Mouse delta accumulator for MouseRelative mode
    int rel_mouse_dx_ = 0;
    int rel_mouse_dy_ = 0;

    // Pending keyboard edges from handle_event
    ActionEdges pending_edges_{};
    bool pending_confirm_ = false;
    bool pending_back_ = false;
    bool pending_tprev_ = false;
    bool pending_tnext_ = false;
    bool pending_qsave_ = false;
    bool pending_qload_ = false;

    StickTelemetry telemetry_{};
};

} // namespace sh::pc
