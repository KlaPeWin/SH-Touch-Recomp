#pragma once

#include "pc/gl_loader.hpp"
#include "pc/pc_config.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace sh::pc {

// OpenGL 3.3 Core renderer providing:
//   1. RetroArch-inspired CRT shader suite (Lottes / Geom / Scanlines / Off)
//      with Hi-Res safe (2x/3x) branch matching the Android GLES 3.0 shaders.
//   2. Crisp GPU-batched 2D UI primitives & embedded 8x8 ASCII bitmap font.
class PcRenderer {
public:
    PcRenderer();
    ~PcRenderer();

    bool init(std::string* err_out = nullptr);
    void shutdown();

    void render_game_frame(int view_w, int view_h,
                           const uint32_t* fb_rgba, int fb_w, int fb_h,
                           int logical_w,
                           PcCrtMode crt_mode, bool nearest_filter);

    // 2D UI batcher (pixel coordinates, origin top-left)
    void begin_ui(int view_w, int view_h);
    void draw_rect(float x, float y, float w, float h, uint32_t rgba);
    void draw_border(float x, float y, float w, float h, float thickness, uint32_t rgba);
    void draw_line(float x0, float y0, float x1, float y1, float thickness, uint32_t rgba);
    void draw_circle_outline(float cx, float cy, float r, float thickness, uint32_t rgba, int segments = 32);
    void draw_text(float x, float y, const std::string& text, uint32_t rgba, float scale = 2.0f);
    float measure_text(const std::string& text, float scale = 2.0f) const;
    void flush_ui();

private:
    struct UiVert {
        float x, y;
        float u, v;
        float r, g, b, a;
    };

    void push_quad(float x, float y, float w, float h,
                   float u0, float v0, float u1, float v1, uint32_t rgba);
    void create_font_texture();

    gl::Procs gl_{};
    bool ready_ = false;

    // Game pass
    GLuint prog_crt_ = 0;
    GLuint game_vao_ = 0;
    GLuint game_vbo_ = 0;
    GLuint game_tex_ = 0;
    int tex_w_ = 0;
    int tex_h_ = 0;
    GLint loc_crt_tex_ = -1;
    GLint loc_crt_mode_ = -1;
    GLint loc_crt_out_ = -1;
    GLint loc_crt_src_ = -1;
    GLint loc_crt_scan_ = -1;

    // UI pass
    GLuint prog_ui_ = 0;
    GLuint ui_vao_ = 0;
    GLuint ui_vbo_ = 0;
    GLuint font_tex_ = 0;
    GLint loc_ui_size_ = -1;
    GLint loc_ui_tex_ = -1;
    int ui_w_ = 1;
    int ui_h_ = 1;
    std::vector<UiVert> ui_verts_;
};

// Convenience RGBA8 packer (R in low byte, A in high byte? Here: 0xRRGGBBAA)
constexpr uint32_t rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (uint32_t(r) << 24) | (uint32_t(g) << 16) | (uint32_t(b) << 8) | uint32_t(a);
}

} // namespace sh::pc
