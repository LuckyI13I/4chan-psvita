// TrueType text through FreeType.
//
// vita2d's own font loader caches every glyph once, at whatever pixel size
// first asked for it, and then stretches that bitmap for every other size
// (linear filtered, packed tightly into one 512x512 atlas with no padding).
// That is what made the text look smeared, with fragments of neighbouring
// glyphs at the edges.
//
// This renderer keeps a glyph for every (character, pixel size) pair, always
// rasterized at the exact size and drawn at whole-pixel positions, so nothing
// is ever scaled or sampled between texels.
#pragma once

#include <string>

#include <vita2d.h>

class FontFace {
public:
    FontFace() = default;
    ~FontFace();

    FontFace(const FontFace &) = delete;
    FontFace &operator=(const FontFace &) = delete;

    // Loads a .ttf into one alpha atlas. Safe to call once after vita2d_init().
    bool load(const char *path, int atlas_width = 1024, int atlas_height = 1024);
    void release();
    bool ready() const;

    // Distance between two baselines / top of the line box to the baseline.
    int line_height(int px);
    int ascent(int px);

    // Advance width of a UTF-8 string, without drawing it.
    float width(int px, const std::string &text);

    // Draws at the given baseline and returns the pen position after the text.
    float draw(int px, float x, float baseline, unsigned int color, const std::string &text);

    // Call once per frame. If the atlas ran out of room during the previous
    // frame it is wiped here, while nothing reads it.
    void begin_frame();

private:
    float run(int px, float x, float baseline, unsigned int color, const std::string &text,
              bool paint);

    struct Impl;
    Impl *impl_ = nullptr;
};
