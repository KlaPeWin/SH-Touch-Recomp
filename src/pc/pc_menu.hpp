#pragma once

#include "pc/pc_config.hpp"
#include "pc/pc_input.hpp"
#include "pc/pc_renderer.hpp"

#include <array>
#include <functional>
#include <string>

namespace sh::pc {

struct MenuCallbacks {
    std::function<void()> on_resume;
    std::function<void()> on_reset;
    std::function<void()> on_quit;
    std::function<void()> on_display_changed;
    std::function<void()> on_audio_changed;
    std::function<bool(int slot)> on_save_state;
    std::function<bool(int slot)> on_load_state;
    std::function<void(int slot)> on_pick_bgm;
    std::function<void(int slot)> on_clear_bgm;
    std::function<void()> on_pick_rom;
    std::function<bool(int slot)> has_bgm_slot;
    std::function<void(const std::string&)> on_toast;
};

class PcMenu {
public:
    enum class Tab : int {
        Controls = 0,
        Display  = 1,
        Audio    = 2,
        States   = 3,
        Count    = 4
    };

    void open(Tab initial = Tab::Controls);
    void close();
    bool is_open() const { return open_; }

    void handle_event(const SDL_Event& ev,
                      int view_w, int view_h,
                      PcConfig& cfg,
                      PcInputManager& input,
                      const MenuCallbacks& cb);

    void update(const MenuNavEvents& nav,
                PcConfig& cfg,
                PcInputManager& input,
                const MenuCallbacks& cb);

    void render(PcRenderer& r,
                int view_w, int view_h,
                const PcConfig& cfg,
                const PcInputManager& input,
                const MenuCallbacks& cb,
                const std::string& stats_line);

private:
    struct Rect { float x, y, w, h; };
    struct Item {
        std::string label;
        std::string value;
        bool is_slider = false;
        float slider_norm = 0.0f;
        bool highlight = false;
        std::function<void(int dir)> adjust; // dir: -1 left, +1 right, 0 confirm/click
        std::function<void(float norm)> set_norm;
    };

    void build_items(PcConfig& cfg, PcInputManager& input, const MenuCallbacks& cb,
                     std::vector<Item>& out_items);
    void refresh_slot_labels();
    Rect panel_rect(int view_w, int view_h) const;
    Rect tab_rect(const Rect& p, int idx) const;
    Rect item_rect(const Rect& p, int idx, int total, bool has_viz) const;

    bool open_ = false;
    Tab tab_ = Tab::Controls;
    int selected_ = 0;
    int scroll_ = 0;
    bool dragging_slider_ = false;
    int drag_item_idx_ = -1;
    std::array<std::string, 4> slot_info_{};
};

} // namespace sh::pc
