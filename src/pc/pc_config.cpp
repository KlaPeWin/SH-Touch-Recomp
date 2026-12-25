#include "pc/pc_config.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace sh::pc {

namespace {

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                                      nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                        out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                                      nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                        out.data(), n);
    return out;
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool parse_bool(const std::string& v, bool fallback) {
    if (v == "1" || v == "true" || v == "TRUE" || v == "yes") return true;
    if (v == "0" || v == "false" || v == "FALSE" || v == "no") return false;
    return fallback;
}

int clamp_fps_mode(int v) {
    switch (v) {
        case 0: case 60: case 90: case 120: case 144: case 240: return v;
        default: return 0;
    }
}

} // namespace

void PcConfig::reset_bindings() {
    axis_x = 0;
    axis_y = 1;
    deadzone = 0.08f;
    sensitivity = 1.00f;
    expo = 0.25f;
    invert_x = false;
    invert_y = false;
    btn_fire = 0;        // Trigger (also acts as Start on title screen)
    btn_autofire = 1;
    btn_coin = 2;
    btn_start = -1;
    btn_menu = 3;
    btn_mode_toggle = 4;
}

void PcConfig::apply_xinput_defaults() {
    axis_x = 0;
    axis_y = 1;
    deadzone = 0.10f;
    sensitivity = 1.00f;
    expo = 0.25f;
    invert_x = false;
    invert_y = false;
    btn_fire = 0;        // A (plus analog RT trigger; also acts as Start on title screen)
    btn_autofire = 2;    // X
    btn_coin = 6;        // Back / View
    btn_start = -1;      // Auto via A/Fire
    btn_menu = 7;        // Start / Menu
    btn_mode_toggle = 5; // RB
}

std::string exe_directory() {
    wchar_t buf[MAX_PATH * 2]{};
    const DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (len == 0) return ".";
    std::wstring path(buf, len);
    const size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        path.resize(slash);
    }
    return wide_to_utf8(path);
}

std::string config_file_path() {
    return exe_directory() + "\\sh_pc.ini";
}

std::string savestate_dir_path() {
    return exe_directory() + "\\savestates";
}

std::string savestate_slot_path(int slot) {
    return savestate_dir_path() + "\\slot_" + std::to_string(std::clamp(slot, 1, 4)) + ".shss";
}

std::string file_basename(const std::string& utf8_path) {
    const size_t pos = utf8_path.find_last_of("\\/");
    return (pos == std::string::npos) ? utf8_path : utf8_path.substr(pos + 1);
}

std::string format_file_mtime(const std::string& utf8_path) {
    const std::wstring wpath = utf8_to_wide(utf8_path);
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(wpath.c_str(), GetFileExInfoStandard, &data)) {
        return {};
    }
    FILETIME local_ft{};
    SYSTEMTIME st{};
    FileTimeToLocalFileTime(&data.ftLastWriteTime, &local_ft);
    FileTimeToSystemTime(&local_ft, &st);
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%02u.%02u.%04u %02u:%02u",
                  st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute);
    return buf;
}

bool load_config(const std::string& utf8_path, PcConfig& cfg) {
    const std::wstring wpath = utf8_to_wide(utf8_path);
    std::ifstream ifs(std::filesystem::path(wpath), std::ios::in);
    if (!ifs) return false;

    std::string line;
    while (std::getline(ifs, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = trim(line.substr(0, eq));
        const std::string v = trim(line.substr(eq + 1));

        if (k == "control_mode") cfg.control_mode = static_cast<PcControlMode>(std::clamp(std::atoi(v.c_str()), 0, 3));
        else if (k == "fire_mode") cfg.fire_mode = static_cast<PcFireMode>(std::clamp(std::atoi(v.c_str()), 0, 2));
        else if (k == "joystick_index") cfg.joystick_index = std::atoi(v.c_str());
        else if (k == "axis_x") cfg.axis_x = std::max(0, std::atoi(v.c_str()));
        else if (k == "axis_y") cfg.axis_y = std::max(0, std::atoi(v.c_str()));
        else if (k == "deadzone") cfg.deadzone = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.0f, 0.30f);
        else if (k == "sensitivity") cfg.sensitivity = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.30f, 3.00f);
        else if (k == "expo") cfg.expo = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.0f, 0.80f);
        else if (k == "invert_x") cfg.invert_x = parse_bool(v, cfg.invert_x);
        else if (k == "invert_y") cfg.invert_y = parse_bool(v, cfg.invert_y);
        else if (k == "btn_fire") cfg.btn_fire = std::atoi(v.c_str());
        else if (k == "btn_autofire") cfg.btn_autofire = std::atoi(v.c_str());
        else if (k == "btn_coin") cfg.btn_coin = std::atoi(v.c_str());
        else if (k == "btn_start") cfg.btn_start = std::atoi(v.c_str());
        else if (k == "btn_menu") cfg.btn_menu = std::atoi(v.c_str());
        else if (k == "btn_mode_toggle") cfg.btn_mode_toggle = std::atoi(v.c_str());
        else if (k == "fullscreen") cfg.fullscreen = parse_bool(v, cfg.fullscreen);
        else if (k == "widescreen") cfg.widescreen = parse_bool(v, cfg.widescreen);
        else if (k == "widescreen_cull_fix") cfg.widescreen_cull_fix = parse_bool(v, cfg.widescreen_cull_fix);
        else if (k == "render_scale") cfg.render_scale = std::clamp(std::atoi(v.c_str()), 1, 3);
        else if (k == "fps_mode") cfg.fps_mode = static_cast<PcFpsMode>(clamp_fps_mode(std::atoi(v.c_str())));
        else if (k == "crt_mode") cfg.crt_mode = static_cast<PcCrtMode>(std::clamp(std::atoi(v.c_str()), 0, 3));
        else if (k == "nearest_filter") cfg.nearest_filter = parse_bool(v, cfg.nearest_filter);
        else if (k == "vol_master") cfg.vol_master = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.0f, 1.0f);
        else if (k == "vol_fm") cfg.vol_fm = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.0f, 1.5f);
        else if (k == "vol_ssg") cfg.vol_ssg = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.0f, 1.5f);
        else if (k == "vol_pcm") cfg.vol_pcm = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.0f, 1.5f);
        else if (k == "vol_custom_bgm") cfg.vol_custom_bgm = std::clamp(static_cast<float>(std::atof(v.c_str())), 0.0f, 1.0f);
        else if (k == "custom_bgm_mode") {
            cfg.custom_bgm_mode = static_cast<sh::hw::CustomBgmMode>(std::clamp(std::atoi(v.c_str()), 0, 2));
        }
        else if (k == "bgm_path_main") cfg.bgm_path_main = v;
        else if (k == "bgm_path_boss") cfg.bgm_path_boss = v;
        else if (k == "bgm_path_bonus") cfg.bgm_path_bonus = v;
        else if (k == "rom_path") cfg.rom_path = v;
    }
    return true;
}

bool save_config(const std::string& utf8_path, const PcConfig& cfg) {
    const std::wstring wpath = utf8_to_wide(utf8_path);
    std::ofstream ofs(std::filesystem::path(wpath), std::ios::out | std::ios::trunc);
    if (!ofs) return false;

    ofs << "# SH Touch Recomp - PC Port Configuration\n";
    ofs << "\n[controls]\n";
    ofs << "control_mode=" << static_cast<int>(cfg.control_mode) << "\n";
    ofs << "fire_mode=" << static_cast<int>(cfg.fire_mode) << "\n";
    ofs << "joystick_index=" << cfg.joystick_index << "\n";
    ofs << "axis_x=" << cfg.axis_x << "\n";
    ofs << "axis_y=" << cfg.axis_y << "\n";
    ofs << "deadzone=" << cfg.deadzone << "\n";
    ofs << "sensitivity=" << cfg.sensitivity << "\n";
    ofs << "expo=" << cfg.expo << "\n";
    ofs << "invert_x=" << (cfg.invert_x ? 1 : 0) << "\n";
    ofs << "invert_y=" << (cfg.invert_y ? 1 : 0) << "\n";
    ofs << "btn_fire=" << cfg.btn_fire << "\n";
    ofs << "btn_autofire=" << cfg.btn_autofire << "\n";
    ofs << "btn_coin=" << cfg.btn_coin << "\n";
    ofs << "btn_start=" << cfg.btn_start << "\n";
    ofs << "btn_menu=" << cfg.btn_menu << "\n";
    ofs << "btn_mode_toggle=" << cfg.btn_mode_toggle << "\n";

    ofs << "\n[display]\n";
    ofs << "fullscreen=" << (cfg.fullscreen ? 1 : 0) << "\n";
    ofs << "widescreen=" << (cfg.widescreen ? 1 : 0) << "\n";
    ofs << "widescreen_cull_fix=" << (cfg.widescreen_cull_fix ? 1 : 0) << "\n";
    ofs << "render_scale=" << cfg.render_scale << "\n";
    ofs << "fps_mode=" << static_cast<int>(cfg.fps_mode) << "\n";
    ofs << "crt_mode=" << static_cast<int>(cfg.crt_mode) << "\n";
    ofs << "nearest_filter=" << (cfg.nearest_filter ? 1 : 0) << "\n";

    ofs << "\n[audio]\n";
    ofs << "vol_master=" << cfg.vol_master << "\n";
    ofs << "vol_fm=" << cfg.vol_fm << "\n";
    ofs << "vol_ssg=" << cfg.vol_ssg << "\n";
    ofs << "vol_pcm=" << cfg.vol_pcm << "\n";
    ofs << "vol_custom_bgm=" << cfg.vol_custom_bgm << "\n";
    ofs << "custom_bgm_mode=" << static_cast<int>(cfg.custom_bgm_mode) << "\n";
    ofs << "bgm_path_main=" << cfg.bgm_path_main << "\n";
    ofs << "bgm_path_boss=" << cfg.bgm_path_boss << "\n";
    ofs << "bgm_path_bonus=" << cfg.bgm_path_bonus << "\n";

    ofs << "\n[system]\n";
    ofs << "rom_path=" << cfg.rom_path << "\n";
    return ofs.good();
}

std::string pick_open_file(void* owner_hwnd, const wchar_t* title, const wchar_t* filter) {
    wchar_t file_buf[MAX_PATH * 4]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = static_cast<HWND>(owner_hwnd);
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(file_buf));
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        return wide_to_utf8(file_buf);
    }
    return {};
}

} // namespace sh::pc
