#pragma once

#include "hardware/machine.hpp"

#include <cstdint>
#include <string>

namespace sh::pc {

enum class PcControlMode : int {
    AbsoluteArcade    = 0,
    RelativeMegaDrive = 1,
    MouseDirect       = 2,
    MouseRelative     = 3
};

enum class PcFireMode : int {
    Manual     = 0,
    HoldAuto   = 1,
    AlwaysAuto = 2
};

enum class PcCrtMode : int {
    Off       = 0,
    Lottes    = 1,
    Geom      = 2,
    Scanlines = 3
};

enum class PcFpsMode : int {
    Auto   = 0,
    Fps60  = 60,
    Fps90  = 90,
    Fps120 = 120,
    Fps144 = 144,
    Fps240 = 240
};

struct PcConfig {
    // Controls
    PcControlMode control_mode = PcControlMode::AbsoluteArcade;
    PcFireMode    fire_mode    = PcFireMode::HoldAuto;
    int   joystick_index       = -1; // -1 = auto (first connected)
    int   axis_x               = 0;
    int   axis_y               = 1;
    float deadzone             = 0.08f; // 0.00 .. 0.30
    float sensitivity          = 1.00f; // 0.30 .. 3.00
    float expo                 = 0.25f; // 0.00 .. 0.80
    bool  invert_x             = false;
    bool  invert_y             = false;

    // Remappable joystick button indices (-1 = unbound; Fire/A also acts as Start outside gameplay)
    int btn_fire        = 0;
    int btn_autofire    = 1;
    int btn_coin        = 2;
    int btn_start       = -1;
    int btn_menu        = 3;
    int btn_mode_toggle = 4;

    // Display
    bool      fullscreen           = false;
    bool      widescreen           = true;
    bool      widescreen_cull_fix  = true;
    int       render_scale         = 2; // 1..3
    PcFpsMode fps_mode             = PcFpsMode::Auto;
    PcCrtMode crt_mode             = PcCrtMode::Lottes;
    bool      nearest_filter       = true;

    // Audio
    float vol_master     = 1.00f; // 0.00 .. 1.00
    float vol_fm         = 1.00f; // 0.00 .. 1.50
    float vol_ssg        = 1.00f; // 0.00 .. 1.50
    float vol_pcm        = 1.00f; // 0.00 .. 1.50
    float vol_custom_bgm = 0.85f; // 0.00 .. 1.00
    sh::hw::CustomBgmMode custom_bgm_mode = sh::hw::CustomBgmMode::Off;
    std::string bgm_path_main;
    std::string bgm_path_boss;
    std::string bgm_path_bonus;

    // System
    std::string rom_path = R"(C:\emulation\roms\arcade\sharrier.zip)";

    void reset_bindings();
    void apply_xinput_defaults();
};

// Returns UTF-8 directory containing sh_pc.exe (no trailing slash)
std::string exe_directory();
std::string config_file_path();
std::string savestate_dir_path();
std::string savestate_slot_path(int slot); // slot 1..4
std::string file_basename(const std::string& utf8_path);
std::string format_file_mtime(const std::string& utf8_path);

bool load_config(const std::string& utf8_path, PcConfig& cfg);
bool save_config(const std::string& utf8_path, const PcConfig& cfg);

// Opens native Windows file picker (UTF-8 path out, empty string if cancelled)
// filter uses Win32 double-null-terminated format, e.g. L"ROM Zip\0*.zip\0All\0*.*\0"
std::string pick_open_file(void* owner_hwnd, const wchar_t* title, const wchar_t* filter);

} // namespace sh::pc
