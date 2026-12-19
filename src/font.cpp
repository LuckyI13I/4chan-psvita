#include "font.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include <ft2build.h>
#include FT_FREETYPE_H

namespace {

// Decodes one UTF-8 code point; invalid bytes become U+FFFD.
unsigned int next_codepoint(const std::string &text, std::size_t &pos)
{
    const unsigned char lead = static_cast<unsigned char>(text[pos]);
    if ((lead & 0x80) == 0) {
        ++pos;
        return lead;
    }
    unsigned int cp = lead;
    int extra = 0;
    if ((lead & 0xE0) == 0xC0) {
        cp = lead & 0x1Fu;
        extra = 1;
    } else if ((lead & 0xF0) == 0xE0) {
        cp = lead & 0x0Fu;
        extra = 2;
    } else if ((lead & 0xF8) == 0xF0) {
        cp = lead & 0x07u;
        extra = 3;
    } else {
        ++pos;
        return 0xFFFDu;
    }
    ++pos;
    for (int i = 0; i < extra; ++i) {
        if (pos >= text.size()) {
            return 0xFFFDu;
        }
        const unsigned char c = static_cast<unsigned char>(text[pos]);
        if ((c & 0xC0) != 0x80) {
            return 0xFFFDu;
        }
        cp = (cp << 6) | (c & 0x3Fu);
        ++pos;
    }
    return cp;
}

constexpr int kMinPx = 6;
constexpr int kMaxPx = 96;

} // namespace

struct FontFace::Impl {
    FT_Library library = nullptr;
    FT_Face face = nullptr;
    vita2d_texture *atlas = nullptr;
    unsigned char *atlas_data = nullptr;
    int atlas_w = 0;
    int atlas_h = 0;
    int stride = 0;

    // Shelf packer state; every glyph gets one transparent pixel of padding.
    int pen_x = 1;
    int pen_y = 1;
    int row_h = 0;
    bool full = false;

    int current_px = 0;

    struct Glyph {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        float left = 0.f;
        float top = 0.f;
        float advance = 0.f;
        bool bitmap = false;
    };

    std::unordered_map<unsigned long long, Glyph> glyphs;
    // px -> (line height, ascent)
    std::unordered_map<int, std::pair<int, int>> metrics;

    void clear()
    {
        if (atlas_data) {
            std::memset(atlas_data, 0, static_cast<std::size_t>(stride) * atlas_h);
        }
        glyphs.clear();
        pen_x = 1;
        pen_y = 1;
        row_h = 0;
        full = false;
    }

    void set_size(int px)
    {
        if (current_px == px || !face) {
            return;
        }
        FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(px));
        current_px = px;
    }

    const Glyph &glyph(int px, unsigned int cp, FT_UInt index)
    {
        static const Glyph empty;
        const unsigned long long key =
            (static_cast<unsigned long long>(px) << 32) | static_cast<unsigned long long>(cp);
        const auto found = glyphs.find(key);
        if (found != glyphs.end()) {
            return found->second;
        }

        Glyph glyph;
        set_size(px);

        if (index == 0) {
            // The font has no glyph for this code point (emoji, rare symbols).
            // Skip it instead of drawing a row of .notdef boxes.
            glyph.advance = std::round(static_cast<float>(px) * 0.34f);
            return glyphs.emplace(key, glyph).first->second;
        }

        if (FT_Load_Glyph(face, index, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL) != 0) {
            return glyphs.emplace(key, glyph).first->second;
        }

        const FT_GlyphSlot slot = face->glyph;
        const int w = static_cast<int>(slot->bitmap.width);
        const int h = static_cast<int>(slot->bitmap.rows);
        glyph.advance = static_cast<float>(slot->advance.x) / 64.f;

        if (w <= 0 || h <= 0 || !atlas_data) {
            return glyphs.emplace(key, glyph).first->second;
        }
        if (slot->bitmap.pixel_mode != FT_PIXEL_MODE_GRAY &&
            slot->bitmap.pixel_mode != FT_PIXEL_MODE_MONO) {
            return glyphs.emplace(key, glyph).first->second;
        }

        if (pen_x + w + 1 > atlas_w) {
            pen_x = 1;
            pen_y += row_h + 1;
            row_h = 0;
        }
        if (pen_y + h + 1 > atlas_h) {
            full = true; // wiped at the start of the next frame
            return glyphs.emplace(key, glyph).first->second;
        }

        const int px_pos = pen_x;
        const int py_pos = pen_y;
        pen_x += w + 1;
        row_h = std::max(row_h, h);

        if (slot->bitmap.pixel_mode == FT_PIXEL_MODE_MONO) {
            for (int row = 0; row < h; ++row) {
                const unsigned char *src = slot->bitmap.buffer + row * slot->bitmap.pitch;
                unsigned char *dst = atlas_data + (py_pos + row) * stride + px_pos;
                for (int col = 0; col < w; ++col) {
                    dst[col] = (src[col >> 3] & (0x80u >> (col & 7))) ? 0xFF : 0x00;
                }
            }
        } else {
            for (int row = 0; row < h; ++row) {
                std::memcpy(atlas_data + (py_pos + row) * stride + px_pos,
                            slot->bitmap.buffer + row * slot->bitmap.pitch,
                            static_cast<std::size_t>(w));
            }
        }

        glyph.x = px_pos;
        glyph.y = py_pos;
        glyph.w = w;
        glyph.h = h;
        glyph.left = static_cast<float>(slot->bitmap_left);
        glyph.top = static_cast<float>(slot->bitmap_top);
        glyph.bitmap = true;
        return glyphs.emplace(key, glyph).first->second;
    }
};

FontFace::~FontFace()
{
    release();
}

bool FontFace::load(const char *path, int atlas_width, int atlas_height)
{
    release();
    Impl *im = new Impl();

    if (FT_Init_FreeType(&im->library) != 0) {
        delete im;
        return false;
    }
    if (FT_New_Face(im->library, path, 0, &im->face) != 0 || !im->face) {
        FT_Done_FreeType(im->library);
        delete im;
        return false;
    }
    FT_Select_Charmap(im->face, FT_ENCODING_UNICODE);

    // 8-bit single channel: the same kind of texture vita2d's own font uses.
    im->atlas_w = std::max(64, (atlas_width + 7) & ~7);
    im->atlas_h = std::max(64, atlas_height);
    im->atlas = vita2d_create_empty_texture_format(static_cast<unsigned int>(im->atlas_w),
                                                   static_cast<unsigned int>(im->atlas_h),
                                                   SCE_GXM_TEXTURE_FORMAT_U8_R111);
    if (!im->atlas) {
        FT_Done_Face(im->face);
        FT_Done_FreeType(im->library);
        delete im;
        return false;
    }
    // One texel per pixel, whole-pixel positions: point sampling is exact and
    // cannot pull in a neighbour from the atlas.
    vita2d_texture_set_filters(im->atlas, SCE_GXM_TEXTURE_FILTER_POINT,
                               SCE_GXM_TEXTURE_FILTER_POINT);
    im->atlas_data = static_cast<unsigned char *>(vita2d_texture_get_datap(im->atlas));
    im->stride = static_cast<int>(vita2d_texture_get_stride(im->atlas));

    impl_ = im;
    return true;
}

void FontFace::release()
{
    if (!impl_) {
        return;
    }
    if (impl_->atlas) {
        vita2d_free_texture(impl_->atlas);
    }
    if (impl_->face) {
        FT_Done_Face(impl_->face);
    }
    if (impl_->library) {
        FT_Done_FreeType(impl_->library);
    }
    delete impl_;
    impl_ = nullptr;
}

bool FontFace::ready() const
{
    return impl_ != nullptr;
}

int FontFace::line_height(int px)
{
    if (!impl_) {
        return std::max(px, 12);
    }
    px = std::max(kMinPx, std::min(px, kMaxPx));
    const auto found = impl_->metrics.find(px);
    if (found != impl_->metrics.end()) {
        return found->second.first;
    }
    impl_->set_size(px);
    const auto *face = impl_->face;
    int height = 0;
    int ascent = 0;
    if (face && face->size) {
        height = static_cast<int>(std::ceil(static_cast<float>(face->size->metrics.height) / 64.f));
        ascent = static_cast<int>(std::ceil(static_cast<float>(face->size->metrics.ascender) / 64.f));
    }
    if (height <= 0) {
        height = px;
    }
    if (ascent <= 0 || ascent > height) {
        ascent = height;
    }
    impl_->metrics[px] = std::make_pair(std::max(height, px), ascent);
    return std::max(height, px);
}

int FontFace::ascent(int px)
{
    if (!impl_) {
        return px;
    }
    px = std::max(kMinPx, std::min(px, kMaxPx));
    line_height(px); // fills the cache
    const auto found = impl_->metrics.find(px);
    return found != impl_->metrics.end() ? found->second.second : px;
}

float FontFace::width(int px, const std::string &text)
{
    if (!impl_ || text.empty()) {
        return 0.f;
    }
    return run(px, 0.f, 0.f, 0, text, false);
}

float FontFace::draw(int px, float x, float baseline, unsigned int color, const std::string &text)
{
    if (!impl_ || text.empty()) {
        return x;
    }
    return run(px, x, baseline, color, text, true);
}

float FontFace::run(int px, float x, float baseline, unsigned int color, const std::string &text,
                    bool paint)
{
    Impl &im = *impl_;
    px = std::max(kMinPx, std::min(px, kMaxPx));
    im.set_size(px);

    const bool kerning = im.face && FT_HAS_KERNING(im.face);
    FT_UInt previous = 0;
    float pen = x;
    std::size_t pos = 0;

    while (pos < text.size()) {
        const unsigned int cp = next_codepoint(text, pos);
        if (cp == '\n' || cp == '\r') {
            continue; // the layout owns baselines; never let a run move it
        }
        const FT_UInt index = im.face ? FT_Get_Char_Index(im.face, cp) : 0;

        if (kerning && previous != 0 && index != 0) {
            FT_Vector delta;
            std::memset(&delta, 0, sizeof(delta));
            if (FT_Get_Kerning(im.face, previous, index, FT_KERNING_DEFAULT, &delta) == 0) {
                pen += static_cast<float>(delta.x) / 64.f;
            }
        }

        const Impl::Glyph &glyph = im.glyph(px, cp, index);
        if (paint && glyph.bitmap) {
            const float gx = std::floor(pen + glyph.left + 0.5f);
            const float gy = std::floor(baseline - glyph.top + 0.5f);
            vita2d_draw_texture_tint_part_scale(im.atlas, gx, gy,
                                                static_cast<float>(glyph.x),
                                                static_cast<float>(glyph.y),
                                                static_cast<float>(glyph.w),
                                                static_cast<float>(glyph.h), 1.f, 1.f, color);
        }
        pen += glyph.advance;
        previous = index;
    }
    return pen - x;
}

void FontFace::begin_frame()
{
    if (impl_ && impl_->full) {
        impl_->clear();
    }
}
