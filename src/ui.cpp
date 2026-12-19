#include "ui.h"

// The VitaSDK ships FreeType without libbz2; our TTF (Arial) is not bzip2-compressed,
// so these stubs are never exercised at runtime.
extern "C" int BZ2_bzDecompressInit(void *) { return -1; }
extern "C" int BZ2_bzDecompress(void *) { return -1; }
extern "C" int BZ2_bzDecompressEnd(void *) { return -1; }

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

#include <psp2/kernel/processmgr.h>
#include <vita2d.h>

#include "banner.h"
#include "font.h"
#include "image_cache.h"

// vita2d.h defines RGBA8 as a signed expression; ours must be unsigned.
#undef RGBA8
#define RGBA8(r, g, b, a) ((static_cast<unsigned int>((a) & 0xFF) << 24) | \
                           (static_cast<unsigned int>((b) & 0xFF) << 16) | \
                           (static_cast<unsigned int>((g) & 0xFF) << 8) | \
                           static_cast<unsigned int>((r) & 0xFF))

namespace {

FontFace g_font;      // app0:/arial.ttf (main text)
FontFace g_font_bold; // app0:/arialbd.ttf (header wordmark only)
FontFace g_ps_font;   // app0:/psbuttons.ttf (face button icons only)
vita2d_pgf *g_pgf = nullptr;       // system PGF, kept as a fallback
vita2d_texture *g_icon = nullptr;  // assets/4chanicon1-1.png (100x100)
vita2d_texture *g_bg = nullptr;    // assets/BG.png (960x544, board selection background)

// ---- palette -----------------------------------------------------------------------
// Yotsuba is the classic beige 4chan theme; Tomorrow night is the dark one.
struct Palette {
    unsigned int bg;
    unsigned int bar;
    unsigned int card;
    unsigned int card_op;
    unsigned int card_focus;
    unsigned int border;
    unsigned int text;
    unsigned int dim;
    unsigned int subject;
    unsigned int name;
    unsigned int quote;
    unsigned int link;
    unsigned int greentext;
    unsigned int dead;
    unsigned int accent;
    unsigned int error;
    unsigned int error_bg;
    unsigned int thumb_bg;
    unsigned int safe;
    unsigned int nsfw;
    unsigned int tab_line;
    unsigned int scroll_track;
    unsigned int scroll_thumb;
    unsigned int shade;      // full screen dim behind an overlay
    unsigned int btn_cross;
    unsigned int btn_circle;
    unsigned int btn_square;
    unsigned int btn_triangle;
    unsigned int btn_face;   // fill behind a button symbol
};

const Palette kYotsuba = {
    RGBA8(255, 255, 238, 255), // bg          #FFFFEE
    RGBA8(240, 224, 214, 255), // bar         #F0E0D6
    RGBA8(240, 224, 214, 255), // card        #F0E0D6
    RGBA8(255, 255, 238, 255), // card_op     #FFFFEE
    RGBA8(249, 236, 230, 255), // card_focus  #F9ECE6
    RGBA8(217, 191, 183, 255), // border      #D9BFB7
    RGBA8(128, 0, 0, 255),     // text        #800000
    RGBA8(112, 112, 112, 255), // dim
    RGBA8(175, 10, 15, 255),   // subject     #AF0A0F
    RGBA8(17, 119, 67, 255),   // name        #117743
    RGBA8(0, 0, 128, 255),     // quote       #000080
    RGBA8(0, 0, 128, 255),     // link        #000080
    RGBA8(120, 153, 34, 255),  // greentext   #789922
    RGBA8(153, 153, 153, 255), // dead
    RGBA8(221, 0, 0, 255),     // accent      #DD0000
    RGBA8(175, 10, 15, 255),   // error
    RGBA8(245, 221, 216, 255), // error_bg
    RGBA8(217, 191, 183, 255), // thumb_bg
    RGBA8(17, 119, 67, 255),   // safe
    RGBA8(175, 10, 15, 255),   // nsfw
    RGBA8(217, 191, 183, 255), // tab_line
    RGBA8(232, 216, 208, 255), // scroll_track
    RGBA8(204, 17, 5, 255),    // scroll_thumb
    RGBA8(0, 0, 0, 120),       // shade
    RGBA8(43, 90, 190, 255),   // btn_cross
    RGBA8(200, 50, 50, 255),   // btn_circle
    RGBA8(190, 60, 160, 255),  // btn_square
    RGBA8(40, 150, 90, 255),   // btn_triangle
    RGBA8(240, 224, 214, 255), // btn_face
};

const Palette kTomorrow = {
    RGBA8(29, 31, 33, 255),    // bg          #1D1F21
    RGBA8(40, 42, 46, 255),    // bar         #282A2E
    RGBA8(40, 42, 46, 255),    // card
    RGBA8(29, 31, 33, 255),    // card_op
    RGBA8(51, 55, 59, 255),    // card_focus
    RGBA8(55, 59, 65, 255),    // border      #373B41
    RGBA8(197, 200, 198, 255), // text        #C5C8C6
    RGBA8(150, 152, 150, 255), // dim
    RGBA8(222, 147, 95, 255),  // subject     #DE935F
    RGBA8(138, 190, 183, 255), // name        #8ABEB7
    RGBA8(129, 162, 190, 255), // quote       #81A2BE
    RGBA8(129, 162, 190, 255), // link
    RGBA8(181, 189, 104, 255), // greentext   #B5BD68
    RGBA8(110, 110, 110, 255), // dead
    RGBA8(222, 147, 95, 255),  // accent
    RGBA8(204, 102, 102, 255), // error
    RGBA8(58, 43, 43, 255),    // error_bg
    RGBA8(55, 59, 65, 255),    // thumb_bg
    RGBA8(181, 189, 104, 255), // safe
    RGBA8(204, 102, 102, 255), // nsfw
    RGBA8(55, 59, 65, 255),    // tab_line
    RGBA8(40, 42, 46, 255),    // scroll_track
    RGBA8(129, 162, 190, 255), // scroll_thumb
    RGBA8(0, 0, 0, 170),       // shade
    RGBA8(129, 162, 190, 255), // btn_cross
    RGBA8(204, 102, 102, 255), // btn_circle
    RGBA8(178, 148, 187, 255), // btn_square
    RGBA8(181, 189, 104, 255), // btn_triangle
    RGBA8(40, 42, 46, 255),    // btn_face
};

Palette P = kYotsuba;

// ---- metrics -------------------------------------------------------------------------
const float kMargin = 14.f;          // 12 * 1.15
const float kGap = 9.f;              // 8 * 1.15
const float kScrollbarGutter = 12.f; // 10 * 1.15
const float kPad = 14.f;             // 12 * 1.15
const float kThumb = 127.f;          // 110 * 1.15

// The system font is a little small on the Vita screen, so every scale went up.
const float kTinyScale = 0.78f;
const float kSmallScale = 0.84f;
const float kHeadScale = 0.92f;
const float kBodyScale = 1.00f;
const float kSubjectScale = 1.10f;
const float kTitleScale = 1.28f;
const float kTagScale = 1.35f;

// Arial's pixel sizes are derived from these float scales: 1.00 == 17 px.
const float kFontBase = 20.f; // 17 * 1.15

const int kLayoutBudget = 14; // posts wrapped per frame: a 1500-post thread must not stall one frame

// ---- wrapped comment text ---------------------------------------------------------------
struct WrappedBlock {
    std::vector<std::vector<Span>> lines;
};

std::unordered_map<long long, WrappedBlock> g_wrap_cache;
int g_new_wraps = 0;

// Everything the UI draws is snapped to whole pixels: fractional positions make
// FreeType's atlas glyphs land between texels, which is what causes smeared
// characters and horizontal "tearing" while the list scrolls.
int iround(float value)
{
    return static_cast<int>(std::lround(value));
}

float anim_time()
{
    return static_cast<float>(sceKernelGetProcessTimeWide() % 1000000000ULL) / 1000000.f;
}

unsigned int font_px(float scale)
{
    const int px = static_cast<int>(std::lround(scale * kFontBase));
    return static_cast<unsigned int>(std::max(6, std::min(px, 48)));
}

int line_h(float scale)
{
    if (g_font.ready()) {
        return g_font.line_height(static_cast<int>(font_px(scale)));
    }
    if (g_pgf) {
        const int height = vita2d_pgf_text_height(g_pgf, scale, "Ag");
        return height > 0 ? height : 20;
    }
    return 20;
}

float text_w(const std::string &text, float scale)
{
    if (text.empty()) {
        return 0.f;
    }
    if (g_font.ready()) {
        return g_font.width(static_cast<int>(font_px(scale)), text);
    }
    if (g_pgf) {
        return static_cast<float>(vita2d_pgf_text_width(g_pgf, scale, text.c_str()));
    }
    return 0.f;
}

void draw_text(float x, float y, unsigned int color, float scale, const std::string &text)
{
    if (text.empty()) {
        return;
    }
    if (g_font.ready()) {
        g_font.draw(static_cast<int>(font_px(scale)), x, y, color, text);
    } else if (g_pgf) {
        vita2d_pgf_draw_text(g_pgf, iround(x), iround(y), color, scale, text.c_str());
    }
}

void draw_text_right(float right, float y, unsigned int color, float scale, const std::string &text)
{
    draw_text(right - text_w(text, scale), y, color, scale, text);
}

std::size_t next_utf8(const std::string &text, std::size_t pos)
{
    if (pos >= text.size()) {
        return pos;
    }
    const unsigned char lead = static_cast<unsigned char>(text[pos]);
    std::size_t length = 1;
    if ((lead & 0xE0) == 0xC0) {
        length = 2;
    } else if ((lead & 0xF0) == 0xE0) {
        length = 3;
    } else if ((lead & 0xF8) == 0xF0) {
        length = 4;
    }
    return std::min(text.size(), pos + length);
}

std::string ellipsize(const std::string &text, float scale, float max_width)
{
    if (max_width <= 0.f) {
        return std::string();
    }
    if (text_w(text, scale) <= max_width) {
        return text;
    }
    const std::string dots = "...";
    if (text_w(dots, scale) > max_width) {
        return std::string(); // not even room for the ellipsis: leave the cell empty
    }
    std::string out;
    for (std::size_t pos = 0; pos < text.size();) {
        const std::size_t next = next_utf8(text, pos);
        const std::string candidate = out + text.substr(pos, next - pos) + dots;
        if (text_w(candidate, scale) > max_width) {
            break;
        }
        out += text.substr(pos, next - pos);
        pos = next;
    }
    return out + dots;
}

// One coloured run of a single text line.
struct TextSeg {
    std::string text;
    unsigned int color;
    float scale;
    float gap; // free space after this segment when another one follows
};

// Draws a line of coloured segments inside the hard bounds [left, right].
// Anything that does not fit is cut with "...", and the last segment (usually
// the post number) keeps a reservation so it is never pushed out of the card.
void draw_segments(const std::vector<TextSeg> &segs, float left, float right, float baseline)
{
    if (segs.empty() || right <= left) {
        return;
    }

    float total = 0.f;
    for (std::size_t i = 0; i < segs.size(); ++i) {
        total += text_w(segs[i].text, segs[i].scale);
        if (i + 1 < segs.size()) {
            total += segs[i].gap;
        }
    }

    float x = left;
    if (total <= right - left) {
        for (std::size_t i = 0; i < segs.size(); ++i) {
            draw_text(x, baseline, segs[i].color, segs[i].scale, segs[i].text);
            x += text_w(segs[i].text, segs[i].scale) + segs[i].gap;
        }
        return;
    }

    const TextSeg &last = segs.back();
    const float last_w = text_w(last.text, last.scale);
    const float limit = right - last_w; // where the leading segments must stop
    for (std::size_t i = 0; i + 1 < segs.size(); ++i) {
        const float avail = limit - x - segs[i].gap;
        if (avail < 24.f) {
            break;
        }
        const std::string fitted = ellipsize(segs[i].text, segs[i].scale, avail);
        if (fitted.empty()) {
            break;
        }
        draw_text(x, baseline, segs[i].color, segs[i].scale, fitted);
        x += text_w(fitted, segs[i].scale) + segs[i].gap;
    }
    if (x + last_w <= right + 1.f) {
        draw_text(x, baseline, last.color, last.scale, last.text);
    } else if (right - x >= 24.f) {
        draw_text(x, baseline, last.color, last.scale, ellipsize(last.text, last.scale, right - x));
    }
}

unsigned int style_color(SpanStyle style)
{
    switch (style) {
    case SpanStyle::Quote: return P.quote;
    case SpanStyle::Greentext: return P.greentext;
    case SpanStyle::Dead: return P.dead;
    case SpanStyle::Link: return P.link;
    case SpanStyle::Normal:
    default: return P.text;
    }
}

long long wrap_key(int id, bool catalog, float max_width)
{
    return (static_cast<long long>(id) << 12) | (static_cast<long long>(max_width) & 0xFFF) |
           (catalog ? (1LL << 56) : 0LL);
}

bool have_wrap(long long key)
{
    return g_wrap_cache.find(key) != g_wrap_cache.end();
}

// Word-wraps a parsed comment. Empty source lines stay as empty lines (paragraph gaps).
const WrappedBlock &wrap_text(long long key, const std::vector<TextLine> &comment, float max_width, float scale)
{
    const auto cached = g_wrap_cache.find(key);
    if (cached != g_wrap_cache.end()) {
        return cached->second;
    }
    ++g_new_wraps;

    WrappedBlock block;
    std::vector<Span> current;
    float current_width = 0.f;

    auto append_span = [&](const std::string &text, SpanStyle style, int quote_no) {
        if (text.empty()) {
            return;
        }
        if (!current.empty() && current.back().style == style && current.back().quote_no == quote_no) {
            current.back().text += text;
        } else {
            Span span;
            span.text = text;
            span.style = style;
            span.quote_no = quote_no;
            current.push_back(span);
        }
    };

    auto newline = [&]() {
        block.lines.push_back(current);
        current.clear();
        current_width = 0.f;
    };

    auto add_token = [&](const std::string &token, SpanStyle style, int quote_no) {
        const float width = text_w(token, scale);
        if (current_width > 0.f && current_width + width > max_width) {
            newline();
        }
        if (width <= max_width) {
            append_span(token, style, quote_no);
            current_width += width;
            return;
        }
        // Word longer than the line: break it between UTF-8 characters.
        std::string chunk;
        for (std::size_t pos = 0; pos < token.size();) {
            const std::size_t next = next_utf8(token, pos);
            const std::string piece = token.substr(pos, next - pos);
            if (!chunk.empty() && text_w(chunk + piece, scale) > max_width) {
                append_span(chunk, style, quote_no);
                newline();
                chunk = piece;
            } else {
                chunk += piece;
            }
            pos = next;
        }
        if (!chunk.empty()) {
            append_span(chunk, style, quote_no);
            current_width = text_w(chunk, scale);
        }
    };

    for (const TextLine &line : comment) {
        for (const Span &span : line.spans) {
            std::size_t pos = 0;
            while (pos < span.text.size()) {
                const std::size_t space = span.text.find(' ', pos);
                const std::size_t end = (space == std::string::npos) ? span.text.size() : space + 1;
                add_token(span.text.substr(pos, end - pos), span.style, span.quote_no);
                pos = end;
            }
        }
        newline(); // also pushes empty lines
    }

    return g_wrap_cache.emplace(key, std::move(block)).first->second;
}

// ---- primitives --------------------------------------------------------------------------
float g_content_origin = 0.f; // screen y of content coordinate 0

int push_hit(AppState &app, HitKind kind, const std::string &board, int no,
             float x, float screen_y, float w, float h)
{
    HitTarget hit;
    hit.kind = kind;
    hit.board = board;
    hit.no = no;
    hit.x = x;
    hit.y = screen_y - g_content_origin;
    hit.w = w;
    hit.h = h;
    app.hits.push_back(std::move(hit));
    return static_cast<int>(app.hits.size()) - 1;
}

// Filled rectangle snapped to whole pixels. Both edges are rounded from their
// own coordinates, so neighbouring rects always share a border without a 1 px
// seam and nothing shimmers while the list scrolls.
void fill_rect(float x, float y, float w, float h, unsigned int color)
{
    const int x0 = iround(x);
    const int y0 = iround(y);
    const int x1 = iround(x + w);
    const int y1 = iround(y + h);
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    vita2d_draw_rectangle(static_cast<float>(x0), static_cast<float>(y0),
                          static_cast<float>(x1 - x0), static_cast<float>(y1 - y0), color);
}

void draw_outline(float x, float y, float w, float h, unsigned int color, float thickness)
{
    fill_rect(x, y, w, thickness, color);
    fill_rect(x, y + h - thickness, w, thickness, color);
    fill_rect(x, y, thickness, h, color);
    fill_rect(x + w - thickness, y, thickness, h, color);
}

bool on_screen(float y, float h)
{
    return y + h >= TOP_BAR_H - 2.f && y <= SCREEN_H - FOOTER_H + 2.f;
}

enum class Glyph { Cross, Circle, Square, Triangle };

// The PlayStation face-button font (assets/PLAYB___.TTF) maps one latin key to
// one symbol: the capital letters X / C / S / T draw the face buttons (the
// lowercase ones draw a plain geometric variant), 1..8 are arrows, a/b are
// START and SELECT. Hints draw the symbol straight from this font.
char glyph_char(Glyph glyph)
{
    switch (glyph) {
    case Glyph::Cross: return 'X';
    case Glyph::Circle: return 'C';
    case Glyph::Square: return 'S';
    case Glyph::Triangle:
    default: return 'T';
    }
}

// Vector fallback used when the button font is missing from the package.
void draw_glyph_vector(Glyph glyph, float cx, float cy, float r)
{
    const unsigned int color = P.text;
    switch (glyph) {
    case Glyph::Cross:
        vita2d_draw_line(cx - r, cy - r, cx + r, cy + r, color);
        vita2d_draw_line(cx - r, cy + r, cx + r, cy - r, color);
        break;
    case Glyph::Circle:
        vita2d_draw_fill_circle(cx, cy, r + 1.f, color);
        vita2d_draw_fill_circle(cx, cy, r - 2.f, P.bg);
        break;
    case Glyph::Square:
        draw_outline(cx - r, cy - r, r * 2.f, r * 2.f, color, 2.f);
        break;
    case Glyph::Triangle:
        for (float o = 0.f; o <= 1.f; o += 1.f) {
            vita2d_draw_line(cx, cy - r + o, cx - r, cy + r - 1.f, color);
            vita2d_draw_line(cx, cy - r + o, cx + r, cy + r - 1.f, color);
            vita2d_draw_line(cx - r, cy + r - 1.f - o, cx + r, cy + r - 1.f - o, color);
        }
        break;
    }
}

// Width of a string in the button font (0 when the font is not available).
float ps_text_w(const std::string &text, int px)
{
    if (!g_ps_font.ready() || text.empty()) {
        return 0.f;
    }
    return g_ps_font.width(px, text);
}

// Same, for a raw character of the button font (arrows, face buttons).
float draw_button_char(char c, float cx, float cy, float size, unsigned int color)
{
    const int px = std::max(8, iround(size));
    if (g_ps_font.ready()) {
        const char text[2] = {c, '\0'};
        const float w = g_ps_font.width(px, text);
        // The glyphs stand on the baseline like letters, so the baseline goes
        // below the wanted centre by roughly a third of the em.
        g_ps_font.draw(px, cx - w * 0.5f, cy + static_cast<float>(px) * 0.35f, color, text);
        return w + 6.f;
    }
    // No button font: fall back to drawn arrows for the d-pad ones.
    switch (c) {
    case '1':
    case '2':
    case '3':
    case '4':
    case '5':
    case '6':
    case '7':
    case '8': {
        const float r = static_cast<float>(px) * 0.32f;
        float dx = 0.f, dy = 0.f;
        switch (c) {
        case '1': dx = 1.f; break;
        case '2': dx = -1.f; break;
        case '3': dy = -1.f; break;
        case '4': dy = 1.f; break;
        case '5': dx = 0.7f; dy = -0.7f; break;
        case '6': dx = -0.7f; dy = -0.7f; break;
        case '7': dx = 0.7f; dy = 0.7f; break;
        default: dx = -0.7f; dy = 0.7f; break;
        }
        vita2d_draw_line(cx - dx * r - dy * r * 0.5f, cy - dy * r + dx * r * 0.5f,
                         cx + dx * r, cy + dy * r, color);
        vita2d_draw_line(cx - dx * r + dy * r * 0.5f, cy - dy * r - dx * r * 0.5f,
                         cx + dx * r, cy + dy * r, color);
        vita2d_draw_line(cx - dx * r, cy - dy * r, cx + dx * r, cy + dy * r, color);
        return static_cast<float>(px);
    }
    case 'X':
    case 'x': draw_glyph_vector(Glyph::Cross, cx, cy, static_cast<float>(px) * 0.4f); break;
    case 'C':
    case 'c': draw_glyph_vector(Glyph::Circle, cx, cy, static_cast<float>(px) * 0.4f); break;
    case 'S':
    case 's': draw_glyph_vector(Glyph::Square, cx, cy, static_cast<float>(px) * 0.4f); break;
    case 'T':
    case 't': draw_glyph_vector(Glyph::Triangle, cx, cy, static_cast<float>(px) * 0.4f); break;
    default: break;
    }
    return static_cast<float>(px);
}

// Face button hint: the plain symbol from the PlayStation font (or its vector
// fallback), drawn in the normal text colour with no key cap, then the label.
float hint_glyph(float x, float baseline, Glyph glyph, const std::string &label)
{
    const char sym[2] = {glyph_char(glyph), '\0'};
    const float sym_w = g_ps_font.ready() ? ps_text_w(sym, 17) : 15.f;
    draw_button_char(glyph_char(glyph), x + sym_w * 0.5f, baseline - 7.f, 17.f, P.text);
    const float gap = 5.f;
    draw_text(x + sym_w + gap, baseline, P.text, kSmallScale, label);
    return sym_w + gap + text_w(label, kSmallScale) + 18.f;
}

float hint_key(float x, float baseline, const std::string &key, const std::string &label)
{
    const float key_w = text_w(key, kSmallScale) + 12.f;
    fill_rect(x, baseline - 16.f, key_w, 21.f, P.bg);
    draw_outline(x, baseline - 16.f, key_w, 21.f, P.border, 1.f);
    draw_text(x + 6.f, baseline, P.text, kSmallScale, key);
    draw_text(x + key_w + 7.f, baseline, P.text, kSmallScale, label);
    return key_w + 7.f + text_w(label, kSmallScale) + 21.f;
}

void draw_spinner(float cx, float cy, float radius, unsigned int color)
{
    const int dots = 8;
    const float t = anim_time() * 7.f;
    for (int i = 0; i < dots; ++i) {
        const float angle = (static_cast<float>(i) / dots) * 6.2831853f;
        const float phase = std::fmod(t - static_cast<float>(i), static_cast<float>(dots));
        const float fade = 1.f - (phase < 0.f ? phase + dots : phase) / dots;
        const int alpha = 60 + static_cast<int>(195.f * fade);
        const unsigned int c = (color & 0x00FFFFFF) | (static_cast<unsigned int>(alpha) << 24);
        vita2d_draw_fill_circle(cx + std::cos(angle) * radius, cy + std::sin(angle) * radius, 2.2f, c);
    }
}

void blit_fit(vita2d_texture *texture, float x, float y, float box_w, float box_h, bool upscale)
{
    const float tex_w = static_cast<float>(vita2d_texture_get_width(texture));
    const float tex_h = static_cast<float>(vita2d_texture_get_height(texture));
    if (tex_w <= 0.f || tex_h <= 0.f) {
        return;
    }
    float scale = std::min(box_w / tex_w, box_h / tex_h);
    if (!upscale) {
        scale = std::min(scale, 1.f);
    }
    const float draw_w = tex_w * scale;
    const float draw_h = tex_h * scale;
    vita2d_draw_texture_scale(texture, static_cast<float>(iround(x + (box_w - draw_w) * 0.5f)),
                              static_cast<float>(iround(y + (box_h - draw_h) * 0.5f)), scale, scale);
}

void draw_thumbnail(ImageCache &images, const std::string &board, const std::string &tim,
                    float x, float y, float box_w, float box_h)
{
    fill_rect(x, y, box_w, box_h, P.thumb_bg);
    vita2d_texture *texture = images.get(board, tim);
    if (!texture) {
        images.request(board, tim);
        const float t = anim_time();
        const int alpha = 70 + static_cast<int>(60.f * (0.5f + 0.5f * std::sin(t * 4.f)));
        vita2d_draw_fill_circle(x + box_w * 0.5f, y + box_h * 0.5f, 6.f,
                                RGBA8(112, 112, 112, static_cast<unsigned int>(alpha)));
        return;
    }
    blit_fit(texture, x, y, box_w, box_h, false);
}

// ---- thread posts ------------------------------------------------------------------------
struct PostMetrics {
    const WrappedBlock *block = nullptr;
    bool has_thumb = false;
    float text_width = 0.f;
    float head_h = 0.f;
    float subject_h = 0.f;
    float file_h = 0.f;
    float body_h = 0.f;
    float back_h = 0.f;
    float card_h = 0.f;
};

float post_text_width(const Post &post)
{
    float width = SCREEN_W - kMargin * 2.f - kScrollbarGutter - kPad * 2.f;
    if (post.has_image && !post.tim.empty()) {
        width -= kThumb + kPad;
    }
    return width;
}

const float kCardX = kMargin;
const float kCardW = SCREEN_W - kMargin * 2.f - kScrollbarGutter;

PostMetrics measure_post(const Post &post)
{
    PostMetrics m;
    m.has_thumb = post.has_image && !post.tim.empty();
    m.text_width = post_text_width(post);

    const int head_lh = line_h(kHeadScale);
    const int body_lh = line_h(kBodyScale);
    const int subject_lh = line_h(kSubjectScale);
    const int small_lh = line_h(kSmallScale);

    m.block = &wrap_text(wrap_key(post.no, false, m.text_width), post.comment, m.text_width, kBodyScale);
    m.head_h = static_cast<float>(head_lh) + 8.f;
    m.subject_h = post.subject.empty() ? 0.f : static_cast<float>(subject_lh) + 3.f;
    m.file_h = (m.has_thumb && !post.filename.empty()) ? static_cast<float>(small_lh) + 3.f : 0.f;
    m.body_h = static_cast<float>(m.block->lines.size() * static_cast<std::size_t>(body_lh));
    m.back_h = post.backlinks.empty() ? 0.f : static_cast<float>(small_lh) + 10.f;

    float content_h = m.subject_h + m.file_h + m.body_h;
    if (m.has_thumb) {
        content_h = std::max(content_h, kThumb + 2.f);
    }
    m.card_h = kPad + m.head_h + content_h + m.back_h + kPad - 2.f;
    return m;
}

std::vector<int> quote_list(const Post &post)
{
    std::vector<int> out;
    for (const TextLine &line : post.comment) {
        for (const Span &span : line.spans) {
            if (span.quote_no > 0) {
                out.push_back(span.quote_no);
            }
        }
    }
    return out;
}

void draw_post_card(const AppState &app, ImageCache &images, const Post &post, const PostMetrics &m,
                    float y, bool is_op, bool focused, int focused_quote)
{
    const int head_lh = line_h(kHeadScale);
    const int body_lh = line_h(kBodyScale);
    const int subject_lh = line_h(kSubjectScale);
    const int small_lh = line_h(kSmallScale);

    fill_rect(kCardX, y, kCardW, m.card_h,
                          focused ? P.card_focus : (is_op ? P.card_op : P.card));
    fill_rect(kCardX, y, 4.f, m.card_h, is_op ? P.subject : (focused ? P.accent : P.border));
    draw_outline(kCardX, y, kCardW, m.card_h, focused ? P.accent : P.border, focused ? 2.f : 1.f);

    // Header row: name, trip, capcode, OP flag and post number on the left, date
    // on the right. Hard bounds on both sides; anything too long ends in "...".
    const float head_baseline = y + kPad + static_cast<float>(head_lh) - 3.f;
    const float head_left = kCardX + kPad;
    const float date_right = kCardX + kCardW - kPad;
    const std::string date = post.now;
    const float date_w = date.empty() ? 0.f : text_w(date, kHeadScale);
    const float head_limit = date_right - date_w - (date.empty() ? 0.f : 16.f);

    std::vector<TextSeg> head;
    head.push_back({post.name.empty() ? std::string("Anonymous") : post.name, P.name, kHeadScale, 6.f});
    if (!post.tripcode.empty()) {
        head.push_back({post.tripcode, P.name, kHeadScale, 6.f});
    }
    if (!post.capcode.empty()) {
        head.push_back({"## " + post.capcode, P.subject, kHeadScale, 6.f});
    }
    if (is_op) {
        head.push_back({std::string("OP"), P.subject, kHeadScale, 8.f});
    }
    head.push_back({"No." + std::to_string(post.no), P.dim, kHeadScale, 0.f});
    draw_segments(head, head_left, head_limit, head_baseline);

    if (!date.empty()) {
        draw_text_right(date_right, head_baseline, P.dim, kHeadScale,
                        ellipsize(date, kHeadScale, date_right - head_left));
    }
    fill_rect(kCardX + kPad, y + kPad + m.head_h - 4.f, kCardW - kPad * 2.f, 1.f, P.border);

    // thumbnail on the left, text to the right
    const float top = y + kPad + m.head_h;
    float text_x = kCardX + kPad;
    if (m.has_thumb) {
        draw_thumbnail(images, app.board, post.tim, kCardX + kPad, top, kThumb, kThumb);
        text_x += kThumb + kPad;
    }

    float text_y = top;
    if (!post.subject.empty()) {
        draw_text(text_x, text_y + static_cast<float>(subject_lh) - 3.f, P.subject, kSubjectScale,
                  ellipsize(post.subject, kSubjectScale, m.text_width));
        text_y += m.subject_h;
    }
    if (m.file_h > 0.f) {
        draw_text(text_x, text_y + static_cast<float>(small_lh) - 3.f, P.dim, kSmallScale,
                  ellipsize(post.filename + post.ext, kSmallScale, m.text_width));
        text_y += m.file_h;
    }
    for (const std::vector<Span> &line : m.block->lines) {
        float line_x = text_x;
        const float baseline = text_y + static_cast<float>(body_lh) - 4.f;
        for (const Span &span : line) {
            if (focused && span.quote_no > 0 && span.quote_no == focused_quote) {
                const float w = text_w(span.text, kBodyScale);
                fill_rect(line_x - 2.f, baseline - static_cast<float>(body_lh) + 4.f, w + 4.f,
                                      static_cast<float>(body_lh), RGBA8(255, 224, 120, 90));
                fill_rect(line_x - 2.f, baseline + 2.f, w + 4.f, 1.f, P.accent);
            }
            draw_text(line_x, baseline, style_color(span.style), kBodyScale, span.text);
            line_x = static_cast<float>(iround(line_x + text_w(span.text, kBodyScale)));
        }
        text_y += static_cast<float>(body_lh);
    }

    if (m.back_h > 0.f) {
        std::string replies;
        for (int no : post.backlinks) {
            replies += ">>" + std::to_string(no) + "  ";
        }
        const float baseline = y + m.card_h - kPad + 2.f;
        const std::string label = "Replies:";
        draw_text(kCardX + kPad, baseline, P.dim, kSmallScale, label);
        const float replies_x = kCardX + kPad + text_w(label, kSmallScale) + 6.f;
        const float replies_limit = kCardX + kCardW - kPad - replies_x;
        draw_text(replies_x, baseline, P.quote, kSmallScale,
                  ellipsize(replies, kSmallScale, replies_limit));
    }
}

float draw_thread(AppState &app, ImageCache &images, float origin, bool &complete)
{
    complete = true;
    float y = origin;
    const std::size_t count = app.thread.posts.size();

    // One page holds kThreadPageSize comments; the rest waits for the page
    // block at the bottom. The cursor counts hits of this page only.
    const int pages =
        std::max(1, (static_cast<int>(count) + kThreadPageSize - 1) / kThreadPageSize);
    app.page = std::max(0, std::min(app.page, pages - 1));
    const std::size_t first = static_cast<std::size_t>(app.page) * kThreadPageSize;
    const std::size_t last = std::min(count, first + kThreadPageSize);

    int focused_quote = 0;
    const std::size_t focused = first + static_cast<std::size_t>(std::max(0, app.cursor));
    if (app.cursor >= 0 && focused < last) {
        const std::vector<int> quotes = quote_list(app.thread.posts[focused]);
        if (!quotes.empty()) {
            const int index = std::max(0, std::min(app.quote_focus, static_cast<int>(quotes.size()) - 1));
            focused_quote = quotes[static_cast<std::size_t>(index)];
        }
    }

    for (std::size_t i = first; i < last; ++i) {
        const Post &post = app.thread.posts[i];
        if (!have_wrap(wrap_key(post.no, false, post_text_width(post))) && g_new_wraps >= kLayoutBudget) {
            complete = false; // the rest is laid out over the next frames
            break;
        }
        const PostMetrics m = measure_post(post);
        const int index = push_hit(app, HitKind::Post, std::string(), post.no, kCardX, y, kCardW, m.card_h);
        if (on_screen(y, m.card_h)) {
            draw_post_card(app, images, post, m, y, i == 0, index == app.cursor, focused_quote);
        }
        y += m.card_h + 6.f;
    }
    return y;
}

// ---- boards screen --------------------------------------------------------------------------
const char *tab_label(BoardTab tab)
{
    switch (tab) {
    case BoardTab::Favorites: return "Favorites";
    case BoardTab::Bookmarks: return "Bookmarks";
    case BoardTab::All:
    default: return "All boards";
    }
}

bool is_favorite(const AppState &app, const std::string &board)
{
    return std::find(app.favorites.begin(), app.favorites.end(), board) != app.favorites.end();
}

void draw_board_tile(AppState &app, const Board &board, const std::string &board_tag,
                     float x, float y, float w, float h, bool focused)
{
    fill_rect(x, y, w, h, focused ? P.card_focus : P.card);
    draw_outline(x, y, w, h, focused ? P.accent : P.border, focused ? 2.f : 1.f);

    // Tag on top, title under it: two compact rows, no wasted space.
    const std::string tag = "/" + board_tag + "/";
    const int tag_lh = line_h(kSubjectScale);
    draw_text(x + 10.f, y + 5.f + static_cast<float>(tag_lh) - 2.f, P.link, kSubjectScale, tag);

    float badge_x = x + w - 9.f;
    if (is_favorite(app, board_tag)) {
        fill_rect(badge_x - 6.f, y + 9.f, 6.f, 6.f, P.accent);
        badge_x -= 12.f;
    }
    if (!board.work_safe) {
        draw_text_right(badge_x, y + 5.f + static_cast<float>(line_h(kTinyScale)), P.nsfw, kTinyScale, "NSFW");
    }

    draw_text(x + 10.f, y + h - 8.f, P.text, kTinyScale, ellipsize(board.title, kTinyScale, w - 21.f));
}

float draw_boards_favorites(AppState &app, float origin)
{
    const int cols = 4;
    const float card_w = (SCREEN_W - kMargin * 2.f - kGap * (cols - 1) - kScrollbarGutter) / cols;
    const float card_h = 67.f; // 58 * 1.15

    float y = origin;
    for (std::size_t i = 0; i < app.favorites.size(); i += cols) {
        for (int col = 0; col < cols; ++col) {
            const std::size_t index = i + static_cast<std::size_t>(col);
            if (index >= app.favorites.size()) {
                break;
            }
            const std::string &tag = app.favorites[index];
            Board board;
            board.board = tag;
            for (const Board &entry : app.boards) {
                if (entry.board == tag) {
                    board = entry;
                    break;
                }
            }
            const float x = kMargin + static_cast<float>(col) * (card_w + kGap);
            const int hit = push_hit(app, HitKind::Board, tag, 0, x, y, card_w, card_h);
            if (on_screen(y, card_h)) {
                draw_board_tile(app, board, tag, x, y, card_w, card_h, hit == app.cursor);
            }
        }
        y += card_h + kGap;
    }
    if (app.favorites.empty()) {
        draw_text(kMargin, origin + 28.f, P.dim, kBodyScale, "No favorites yet - press [] on a board to add it");
        y += 48.f;
    }
    return y;
}

float draw_boards_section(AppState &app, float origin, const char *title, bool work_safe)
{
    const int cols = 3;
    const float card_w = (SCREEN_W - kMargin * 2.f - kGap * (cols - 1) - kScrollbarGutter) / cols;
    const float card_h = 62.f; // 54 * 1.15

    float y = origin;
    draw_text(kMargin, y + 15.f, P.subject, kSmallScale, title);
    fill_rect(kMargin, y + 21.f, SCREEN_W - kMargin * 2.f - kScrollbarGutter, 1.f, P.border);
    y += 28.f;

    std::vector<const Board *> list;
    for (const Board &entry : app.boards) {
        if (entry.work_safe == work_safe) {
            list.push_back(&entry);
        }
    }
    for (std::size_t i = 0; i < list.size(); i += cols) {
        for (int col = 0; col < cols; ++col) {
            const std::size_t index = i + static_cast<std::size_t>(col);
            if (index >= list.size()) {
                break;
            }
            const Board &board = *list[index];
            const float x = kMargin + static_cast<float>(col) * (card_w + kGap);
            const int hit = push_hit(app, HitKind::Board, board.board, 0, x, y, card_w, card_h);
            if (on_screen(y, card_h)) {
                draw_board_tile(app, board, board.board, x, y, card_w, card_h, hit == app.cursor);
            }
        }
        y += card_h + kGap;
    }
    return y + 6.f;
}

float draw_bookmarks(AppState &app, float origin)
{
    const float h = 71.f; // 62 * 1.15
    float y = origin;
    for (const auto &entry : app.bookmarks) {
        const float x = kMargin;
        const float w = SCREEN_W - kMargin * 2.f - kScrollbarGutter;
        const int hit = push_hit(app, HitKind::Bookmark, entry.first, entry.second, x, y, w, h);
        if (on_screen(y, h)) {
            const bool focused = hit == app.cursor;
            fill_rect(x, y, w, h, focused ? P.card_focus : P.card);
            fill_rect(x, y, 4.f, h, P.accent);
            draw_outline(x, y, w, h, focused ? P.accent : P.border, focused ? 2.f : 1.f);
            draw_text(x + 16.f, y + 9.f + line_h(kSubjectScale), P.link, kSubjectScale,
                      ellipsize("/" + entry.first + "/", kSubjectScale, 80.f));
            draw_text(x + 104.f, y + 9.f + line_h(kSubjectScale), P.text, kSubjectScale,
                      ellipsize("No." + std::to_string(entry.second), kSubjectScale, w - 120.f));
            draw_text(x + 16.f, y + h - 12.f, P.dim, kSmallScale, "Press X to open, L on a thread to remove");
        }
        y += h + kGap;
    }
    if (app.bookmarks.empty()) {
        draw_text(kMargin, origin + 28.f, P.dim, kBodyScale, "No saved threads yet - press L in a thread to keep it");
        y += 48.f;
    }
    return y;
}

// The random title banner is the first card of the board list: centred, and it
// scrolls with everything else instead of sitting under the header.
float draw_banner_block(AppState &app, float origin)
{
    (void)app;
    vita2d_texture *banner = banner_texture();
    if (!banner) {
        return origin;
    }
    const float tex_w = static_cast<float>(vita2d_texture_get_width(banner));
    const float tex_h = static_cast<float>(vita2d_texture_get_height(banner));
    if (tex_w <= 0.f || tex_h <= 0.f) {
        return origin;
    }
    const float max_w = SCREEN_W - kMargin * 2.f - kScrollbarGutter;
    const float max_h = 132.f; // never let a tall banner eat the whole list
    float scale = std::min(max_w / tex_w, max_h / tex_h);
    scale = std::min(scale, 2.f); // do not blow up a tiny title
    const float draw_w = tex_w * scale;
    const float draw_h = tex_h * scale;
    const float x = kMargin + (max_w - draw_w) * 0.5f;
    if (on_screen(origin, draw_h)) {
        vita2d_draw_texture_scale(banner, static_cast<float>(iround(x)),
                                  static_cast<float>(iround(origin)), scale, scale);
    }
    return origin + draw_h + kGap;
}

float draw_boards(AppState &app, float origin)
{
    const float banner_end = draw_banner_block(app, origin);
    if (app.tab == BoardTab::Favorites) {
        app.columns = 4;
        return draw_boards_favorites(app, banner_end);
    }
    if (app.tab == BoardTab::Bookmarks) {
        app.columns = 1;
        return draw_bookmarks(app, banner_end);
    }
    app.columns = 3;
    float y = draw_boards_section(app, banner_end, "Safe for work", true);
    y = draw_boards_section(app, y, "Not safe for work", false);
    return y;
}

// ---- catalog -----------------------------------------------------------------------------------
float draw_catalog(AppState &app, ImageCache &images, float origin)
{
    app.columns = 1;
    const float x = kMargin;
    const float w = SCREEN_W - kMargin * 2.f - kScrollbarGutter;
    const float thumb = 83.f; // 72 * 1.15

    std::vector<const CatalogThread *> order;
    order.reserve(app.catalog.size());
    for (const CatalogThread &thread : app.catalog) {
        order.push_back(&thread);
    }
    if (app.sort == SortMode::New) {
        std::stable_sort(order.begin(), order.end(),
                         [](const CatalogThread *a, const CatalogThread *b) { return a->no > b->no; });
    } else if (app.sort == SortMode::Replies) {
        std::stable_sort(order.begin(), order.end(),
                         [](const CatalogThread *a, const CatalogThread *b) { return a->replies > b->replies; });
    }

    const int small_lh = line_h(kSmallScale);
    const float pad = 12.f; // 10 * 1.15

    // One page holds kCatalogPageSize threads: the rest of the list waits for
    // the "Next" button of the page block at the bottom.
    const int pages =
        std::max(1, (static_cast<int>(order.size()) + kCatalogPageSize - 1) / kCatalogPageSize);
    app.page = std::max(0, std::min(app.page, pages - 1));
    const std::size_t first = static_cast<std::size_t>(app.page) * kCatalogPageSize;
    const std::size_t last = std::min(order.size(), first + kCatalogPageSize);

    float y = origin;
    for (std::size_t i = first; i < last; ++i) {
        const CatalogThread &thread = *order[i];

        const float text_x = x + pad + thumb + pad;
        const float text_w_max = x + w - pad - text_x;
        const WrappedBlock &block =
            wrap_text(wrap_key(thread.no, true, text_w_max), thread.comment, text_w_max, kSmallScale);

        // Row 1 plus three lines of the opening post, all in one small size.
        const float line = static_cast<float>(small_lh);
        float card_h = pad * 2.f + line + 2.f + line * 3.f;
        card_h = std::max(card_h, thumb + pad * 2.f);

        const int hit = push_hit(app, HitKind::CatalogThread, std::string(), thread.no, x, y, w, card_h);
        if (!on_screen(y, card_h)) {
            y += card_h + 6.f;
            continue;
        }

        const bool focused = hit == app.cursor;
        fill_rect(x, y, w, card_h, focused ? P.card_focus : P.card);
        draw_outline(x, y, w, card_h, focused ? P.accent : P.border, focused ? 2.f : 1.f);

        // Small square thumbnail with a thin frame.
        const float thumb_x = x + pad;
        const float thumb_y = static_cast<float>(iround(y + (card_h - thumb) * 0.5f));
        if (thread.has_image && !thread.tim.empty()) {
            draw_thumbnail(images, app.board, thread.tim, thumb_x, thumb_y, thumb, thumb);
        } else {
            fill_rect(thumb_x, thumb_y, thumb, thumb, P.thumb_bg);
            const std::string none = "no image";
            draw_text(thumb_x + (thumb - text_w(none, kTinyScale)) * 0.5f, thumb_y + thumb * 0.5f + 4.f,
                      P.dim, kTinyScale, none);
        }
        draw_outline(thumb_x, thumb_y, thumb, thumb, P.border, 1.f);

        // Row 1: subject, name, date and post number on the left, R: / I: counters
        // on the right. Both columns have hard bounds and cut the overflow with "...".
        const float baseline = y + pad + line - 3.f;
        const std::string counts =
            "R: " + std::to_string(thread.replies) + "  I: " + std::to_string(thread.images);
        const float counts_right = x + w - pad;
        const std::string counts_fitted =
            ellipsize(counts, kSmallScale, std::max(60.f, counts_right - text_x - 24.f));
        draw_text_right(counts_right, baseline, P.dim, kSmallScale, counts_fitted);
        const float row_end = counts_right - text_w(counts_fitted, kSmallScale) - 12.f;

        std::vector<TextSeg> row;
        if (!thread.subject.empty()) {
            row.push_back({thread.subject, P.subject, kHeadScale, 8.f});
        }
        row.push_back({std::string("Anonymous"), P.name, kSmallScale, 8.f});
        if (!thread.now.empty()) {
            row.push_back({thread.now, P.dim, kSmallScale, 8.f});
        }
        row.push_back({"No." + std::to_string(thread.no), P.dim, kSmallScale, 0.f});
        draw_segments(row, text_x, row_end, baseline);

        // Lines 2-4: the opening post. ">" lines keep their greentext colour.
        float line_y = y + pad + line + 2.f;
        int drawn = 0;
        for (const std::vector<Span> &spans : block.lines) {
            if (drawn >= 3) {
                break;
            }
            if (spans.empty()) {
                continue;
            }
            float line_x = text_x;
            const float body_baseline = line_y + line - 3.f;
            for (const Span &span : spans) {
                draw_text(line_x, body_baseline, style_color(span.style), kSmallScale, span.text);
                line_x = static_cast<float>(iround(line_x + text_w(span.text, kSmallScale)));
            }
            line_y += line;
            ++drawn;
        }
        y += card_h + 6.f;
    }
    return y;
}

// ---- page navigation ------------------------------------------------------------
// A block of page buttons appended to the end of the list: it only becomes
// visible once the user scrolls to the bottom, and it never changes the
// catalogue/thread loading logic (it is pure presentation).
const float kPageNavGap = 10.f;
const float kPageNavH = 40.f;
const float kPageNavPad = 6.f; // space under the buttons

float page_nav_height()
{
    return kPageNavGap + kPageNavH + kPageNavPad;
}

// Appends the page block under the last card and returns its height (0 when
// the list fits on a single page). "current" is the 0 based page index.
float draw_page_nav(AppState &app, float y, int pages, int current)
{
    if (pages <= 1) {
        return 0.f;
    }
    current = std::max(0, std::min(pages - 1, current));

    // Page numbers: all of them when they fit, otherwise the first, the last
    // and a window around the current page with "..." in between.
    std::vector<int> labels;
    if (pages <= 9) {
        for (int i = 0; i < pages; ++i) {
            labels.push_back(i);
        }
    } else {
        labels.push_back(0);
        if (current > 2) {
            labels.push_back(-1);
        }
        for (int i = std::max(1, current - 1); i <= std::min(pages - 2, current + 1); ++i) {
            labels.push_back(i);
        }
        if (current < pages - 3) {
            labels.push_back(-1);
        }
        labels.push_back(pages - 1);
    }

    const int ps_px = 24; // arrows of the PlayStation font, a bit larger than the labels
    const float arrow_w = g_ps_font.ready() ? ps_text_w("1", ps_px) : 17.f;
    const float gap = 7.f;
    const auto side_width = [&](const std::string &label) {
        return 16.f + arrow_w + 7.f + text_w(label, kSmallScale) + 9.f;
    };
    const float prev_w = side_width("Prev");
    const float next_w = side_width("Next");

    float numbers_w = 0.f;
    for (int label : labels) {
        numbers_w += (label < 0) ? 16.f
                                 : std::max(34.f, text_w(std::to_string(label + 1), kSmallScale) + 20.f);
    }
    const float total = prev_w + next_w + numbers_w + gap * static_cast<float>(labels.size() + 1);

    float x = static_cast<float>(iround((SCREEN_W - total) * 0.5f));
    const float top = static_cast<float>(iround(y + kPageNavGap));
    const float mid = top + kPageNavH * 0.5f;
    const float text_baseline = mid + 6.f;

    auto draw_side = [&](bool next, int target, float w) {
        const std::string label = next ? "Next" : "Prev";
        fill_rect(x, top, w, kPageNavH, P.card);
        draw_outline(x, top, w, kPageNavH, P.border, 1.f);
        // d-pad arrow from the button font (a plain triangle if it is missing).
        draw_button_char(next ? '1' : '2', x + 8.f + arrow_w * 0.5f, mid,
                         static_cast<float>(ps_px), P.text);
        draw_text(x + 8.f + arrow_w + 7.f, text_baseline, P.text, kSmallScale, label);
        push_hit(app, next ? HitKind::PageNext : HitKind::PagePrev, std::string(), target, x, top, w,
                 kPageNavH);
        x += w + gap;
    };

    draw_side(false, std::max(0, current - 1), prev_w);

    for (int label : labels) {
        if (label < 0) {
            draw_text(x + 4.f, text_baseline, P.dim, kSmallScale, "...");
            x += 16.f + gap;
            continue;
        }
        const std::string text = std::to_string(label + 1);
        const float w = std::max(34.f, text_w(text, kSmallScale) + 20.f);
        const bool active = label == current;
        fill_rect(x, top, w, kPageNavH, active ? P.accent : P.card);
        draw_outline(x, top, w, kPageNavH, active ? P.accent : P.border, 1.f);
        draw_text(x + (w - text_w(text, kSmallScale)) * 0.5f, text_baseline,
                  active ? RGBA8(255, 255, 255, 255) : P.text, kSmallScale, text);
        push_hit(app, HitKind::Page, std::string(), label, x, top, w, kPageNavH);
        x += w + gap;
    }

    draw_side(true, std::min(pages - 1, current + 1), next_w);

    return page_nav_height();
}

// ---- chrome ---------------------------------------------------------------------------------------
void draw_header(const AppState &app)
{
    // Flat bar: the random title banner lives at the top of the board list now,
    // so nothing ever sits behind the wordmark and the tabs.
    fill_rect(0, 0, SCREEN_W, TOP_BAR_H, P.bar);
    fill_rect(0, TOP_BAR_H - 1, SCREEN_W, 1, P.border);

    // One logo everywhere: the clover picture plus the "4chan" wordmark drawn
    // in Arial, with the baseline optically centred against the clover.
    {
        const float icon_x = 12.f;
        const float icon_y = 9.f;
        const float icon_size = 35.f;
        if (g_icon) {
            blit_fit(g_icon, icon_x, icon_y, icon_size, icon_size, false);
        }
        const int px = static_cast<int>(font_px(kTitleScale));
        const float baseline = icon_y + icon_size * 0.5f + static_cast<float>(px) * 0.35f;
        const float text_x = icon_x + icon_size + 7.f;
        FontFace *wordmark = g_font_bold.ready() ? &g_font_bold : &g_font;
        if (wordmark->ready()) {
            wordmark->draw(px, text_x, baseline, P.subject, "4chan");
        } else {
            draw_text(text_x, baseline, P.subject, kTitleScale, "4chan");
        }
    }

    float right = SCREEN_W - 14.f;
    if (app.screen == Screen::Boards) {
        right = SCREEN_W - 39.f;

        // Tabs: the active one is underlined, the others keep the body colour.
        float tx = 152.f;
        for (BoardTab tab : {BoardTab::Favorites, BoardTab::All, BoardTab::Bookmarks}) {
            const std::string label = tab_label(tab);
            const bool active = app.tab == tab;
            draw_text(tx, 30.f, active ? P.subject : P.text, active ? kHeadScale : kSmallScale, label);
            if (active) {
                fill_rect(tx, 36.f, text_w(label, kHeadScale), 2.f, P.subject);
            }
            tx += text_w(label, active ? kHeadScale : kSmallScale) + 22.f;
        }
    } else if (app.screen == Screen::Catalog) {
        // Actions live in the footer; keep the header for the board title only.
        right = SCREEN_W - 39.f;
        const std::string board_title = app.board_title.empty() ? ("/" + app.board + "/")
                                                               : ("/" + app.board + "/ - " + app.board_title);
        draw_text(152.f, 23.f, P.subject, kSubjectScale, ellipsize(board_title, kSubjectScale, right - 152.f));
        const char *sort = app.sort == SortMode::Bump ? "Sort: Bump" : (app.sort == SortMode::New ? "Sort: New" : "Sort: Replies");
        draw_text(152.f, 44.f, P.dim, kSmallScale, std::string(sort) + "   (L changes)");
    } else {
        std::string subject;
        if (!app.thread.posts.empty() && !app.thread.posts.front().subject.empty()) {
            subject = app.thread.posts.front().subject;
        }
        const std::string title = subject.empty() ? ("Thread #" + std::to_string(app.thread.no)) : subject;
        draw_text(152.f, 23.f, P.subject, kSubjectScale, ellipsize(title, kSubjectScale, right - 161.f));

        std::string sub = "/" + app.board + "/  -  #" + std::to_string(app.thread.no);
        if (!app.thread.posts.empty()) {
            sub += "  -  " + std::to_string(app.thread.posts.size()) + " posts";
        }
        if (app.thread_dead) {
            sub += "  -  archived or deleted";
        }
        draw_text(152.f, 44.f, P.dim, kSmallScale, ellipsize(sub, kSmallScale, right - 161.f));
    }

    if (app.loading) {
        draw_spinner(SCREEN_W - 21.f, TOP_BAR_H * 0.5f, 8.f, P.accent);
        const float t = std::fmod(anim_time() * 0.9f, 1.f);
        const float seg = 220.f;
        const float x = -seg + t * (SCREEN_W + seg);
        const float x0 = std::max(0.f, x);
        const float x1 = std::min(static_cast<float>(SCREEN_W), x + seg);
        if (x1 > x0) {
            fill_rect(x0, TOP_BAR_H - 2, x1 - x0, 2, P.accent);
        }
    }
}

void draw_footer(const AppState &app)
{
    const float top = SCREEN_H - FOOTER_H;
    fill_rect(0, top, SCREEN_W, FOOTER_H, P.bar);
    fill_rect(0, top, SCREEN_W, 1, P.border);

    const float baseline = top + 24.f;
    float x = 12.f;

    if (app.overlay == Overlay::Image) {
        x += hint_glyph(x, baseline, Glyph::Triangle, "Zoom +");
        x += hint_glyph(x, baseline, Glyph::Square, "Zoom -");
        x += hint_key(x, baseline, "L / R", "Zoom");
        x += hint_key(x, baseline, "Stick", "Move");
        x += hint_glyph(x, baseline, Glyph::Circle, "Close");
    } else if (app.overlay == Overlay::Quote) {
        x += hint_glyph(x, baseline, Glyph::Circle, "Close");
    } else if (app.screen == Screen::Boards) {
        x += hint_glyph(x, baseline, Glyph::Cross, "Open");
        x += hint_glyph(x, baseline, Glyph::Square, "Favorite");
        x += hint_glyph(x, baseline, Glyph::Triangle, "Jump to board");
        x += hint_key(x, baseline, "L / R", "Tabs");
        x += hint_key(x, baseline, "Stick", "Scroll");
    } else if (app.screen == Screen::Catalog) {
        x += hint_glyph(x, baseline, Glyph::Cross, "Open");
        x += hint_glyph(x, baseline, Glyph::Square, "Image");
        x += hint_glyph(x, baseline, Glyph::Circle, "Back");
        x += hint_key(x, baseline, "L", "Sort");
        x += hint_key(x, baseline, "R", "Refresh");
    } else {
        x += hint_glyph(x, baseline, Glyph::Cross, "Image / quote");
        x += hint_glyph(x, baseline, Glyph::Square, "Image");
        x += hint_key(x, baseline, "L / R", "Save / refresh");
        x += hint_key(x, baseline, "< >", "Quotes");
    }

    // Theme switcher hint, always on the right. The Select hint is plain text:
    // no symbol from the button font is used for it.
    const std::string theme = app.night ? "Tomorrow night" : "Yotsuba";
    const float tw = text_w(theme, kSmallScale);
    const float bw = tw + 14.f;
    const float bx = SCREEN_W - 12.f - bw;
    const std::string select_label = "Select";
    const float label_w = text_w(select_label, kSmallScale);
    const float label_x = bx - 8.f - label_w;
    draw_text(label_x, baseline, P.text, kSmallScale, select_label);
    draw_outline(bx, baseline - 14.f, bw, 18.f, P.border, 1.f);
    draw_text(bx + 7.f, baseline, P.text, kSmallScale, theme);
}

void draw_error_toast(const AppState &app)
{
    if (app.error.empty() || app.hits.empty()) {
        return; // with nothing on screen the error is shown in the middle instead
    }
    const float h = 35.f;
    const float y = SCREEN_H - FOOTER_H - h;
    fill_rect(0, y, SCREEN_W, h, P.error_bg);
    fill_rect(0, y, 5.f, h, P.error);
    draw_text(18.f, y + 23.f, P.error, kHeadScale, ellipsize(app.error, kHeadScale, SCREEN_W - 37.f));
}

void draw_scrollbar(const AppState &app)
{
    const float view_h = SCREEN_H - TOP_BAR_H - FOOTER_H;
    if (app.content_height <= view_h + 1.f) {
        return;
    }
    const float track_x = SCREEN_W - 8.f;
    fill_rect(track_x, TOP_BAR_H, 4.f, view_h, P.scroll_track);

    float thumb_h = view_h * (view_h / app.content_height);
    thumb_h = std::max(thumb_h, 28.f);
    const float max_scroll = std::max(1.f, app.content_height - view_h);
    const float t = std::max(0.f, std::min(1.f, app.scroll / max_scroll));
    fill_rect(track_x, TOP_BAR_H + t * (view_h - thumb_h), 4.f, thumb_h, P.scroll_thumb);
}

// Soft fade of the content into the page colour at the top and bottom edges of
// the board pages. Purely visual: it hides the cut-off cards under the header
// and above the footer, and does not touch hit testing or scrolling.
void draw_edge_fade()
{
    const int steps = 14;
    const float depth = 26.f;
    const unsigned int rgb = P.bg & 0x00FFFFFFu;
    const float top0 = TOP_BAR_H;
    const float bottom1 = static_cast<float>(SCREEN_H) - FOOTER_H;

    for (int i = 0; i < steps; ++i) {
        const float t0 = static_cast<float>(i) / steps; // 0 at the screen edge
        const float t1 = static_cast<float>(i + 1) / steps;
        const float a0 = (1.f - t0) * (1.f - t0); // squared falloff: soft shoulder
        const float a1 = (1.f - t1) * (1.f - t1);
        const unsigned int alpha =
            static_cast<unsigned int>(((a0 + a1) * 0.5f) * 150.f);
        const float band = depth * (t1 - t0) + 1.f;
        fill_rect(0, top0 + depth * t0, static_cast<float>(SCREEN_W), band, rgb | (alpha << 24));
        fill_rect(0, bottom1 - depth * t1, static_cast<float>(SCREEN_W), band, rgb | (alpha << 24));
    }
}

// Centered message for "nothing to show yet": loading, error or empty.
void draw_empty_state(const AppState &app)
{
    const float cx = SCREEN_W * 0.5f;
    const float cy = TOP_BAR_H + (SCREEN_H - TOP_BAR_H - FOOTER_H) * 0.5f;

    std::string what = "boards";
    if (app.screen == Screen::Catalog) {
        what = "threads";
    } else if (app.screen == Screen::Thread) {
        what = "posts";
    }

    if (app.loading) {
        // On the board list the category rows already occupy the top of the
        // page: drop the spinner below them instead of over a row.
        const float drop = app.screen == Screen::Boards ? 80.f : 0.f;
        draw_spinner(cx, cy - 18.f + drop, 16.f, P.accent);
        const std::string msg = "Loading " + what + "...";
        draw_text(cx - text_w(msg, kBodyScale) * 0.5f, cy + 26.f + drop, P.dim, kBodyScale, msg);
    } else if (!app.error.empty()) {
        const std::string title = "Could not load " + what;
        draw_text(cx - text_w(title, kSubjectScale) * 0.5f, cy - 8.f, P.error, kSubjectScale, title);
        const std::string detail = ellipsize(app.error, kHeadScale, SCREEN_W - 120.f);
        draw_text(cx - text_w(detail, kHeadScale) * 0.5f, cy + 20.f, P.dim, kHeadScale, detail);
        // "Press △ to try again" as one centred line, symbol plain like the hints.
        const std::string part_a = "Press";
        const std::string part_b = "to try again";
        const float icon_gap = 7.f;
        const char sym[2] = {'T', '\0'};
        const float icon_w = g_ps_font.ready() ? ps_text_w(sym, 17) : 15.f;
        const float w = text_w(part_a, kHeadScale) + icon_gap + icon_w + text_w(part_b, kHeadScale);
        const float start = cx - w * 0.5f;
        const float line_y = cy + 52.f;
        draw_text(start, line_y, P.dim, kHeadScale, part_a);
        draw_button_char('T', start + text_w(part_a, kHeadScale) + icon_gap + icon_w * 0.5f,
                         line_y - 8.f, 17.f, P.dim);
        draw_text(start + text_w(part_a, kHeadScale) + icon_gap + icon_w, line_y, P.dim, kHeadScale,
                  part_b);
    } else {
        const std::string msg = "Nothing here yet";
        draw_text(cx - text_w(msg, kBodyScale) * 0.5f, cy, P.dim, kBodyScale, msg);
    }
}

// ---- overlays --------------------------------------------------------------------------------------
const Post *find_post(const AppState &app, int no)
{
    for (const Post &post : app.thread.posts) {
        if (post.no == no) {
            return &post;
        }
    }
    return nullptr;
}

void draw_image_overlay(AppState &app, ImageCache &images)
{
    fill_rect(0, 0, SCREEN_W, SCREEN_H, P.shade);

    const float box_x = 46.f;
    const float box_y = 51.f;
    const float box_w = SCREEN_W - 92.f;
    const float box_h = SCREEN_H - 51.f - FOOTER_H - 51.f;

    fill_rect(box_x - 7.f, box_y - 7.f, box_w + 14.f, box_h + 14.f, P.card);
    draw_outline(box_x - 6.f, box_y - 6.f, box_w + 12.f, box_h + 12.f, P.border, 1.f);
    fill_rect(box_x, box_y, box_w, box_h, P.thumb_bg);

    const std::string board = app.overlay_board.empty() ? app.board : app.overlay_board;
    vita2d_texture *texture = images.get_full(board, app.overlay_tim);
    if (texture) {
        const float tex_w = static_cast<float>(vita2d_texture_get_width(texture));
        const float tex_h = static_cast<float>(vita2d_texture_get_height(texture));
        if (tex_w > 0.f && tex_h > 0.f) {
            const float zoom = std::max(1.f, std::min(4.f, app.overlay_zoom));
            const float scale = std::min(box_w / tex_w, box_h / tex_h) * zoom;
            const float draw_w = tex_w * scale;
            const float draw_h = tex_h * scale;

            // Pan is bounded so the picture can never be dragged off the box;
            // the clamped value is written back for the input code.
            const float max_pan_x = std::max(0.f, (draw_w - box_w) * 0.5f);
            const float max_pan_y = std::max(0.f, (draw_h - box_h) * 0.5f);
            app.overlay_pan_x = std::max(-max_pan_x, std::min(app.overlay_pan_x, max_pan_x));
            app.overlay_pan_y = std::max(-max_pan_y, std::min(app.overlay_pan_y, max_pan_y));
            app.overlay_zoom = zoom;

            const float draw_x = box_x + (box_w - draw_w) * 0.5f + app.overlay_pan_x;
            const float draw_y = box_y + (box_h - draw_h) * 0.5f + app.overlay_pan_y;
            vita2d_enable_clipping();
            vita2d_set_clip_rectangle(iround(box_x), iround(box_y),
                                      iround(box_x + box_w), iround(box_y + box_h));
            vita2d_draw_texture_scale(texture, static_cast<float>(iround(draw_x)),
                                      static_cast<float>(iround(draw_y)), scale, scale);
            vita2d_disable_clipping();
        }
    } else {
        images.request_full(board, app.overlay_tim, app.overlay_ext);
        draw_thumbnail(images, board, app.overlay_tim, box_x, box_y, box_w, box_h);
        if (app.overlay_ext == ".webm" || app.overlay_ext == ".mp4") {
            draw_text(box_x + 12.f, box_y + 24.f, P.dim, kHeadScale, "Video - showing the thumbnail");
        }
    }

    if (app.overlay_zoom > 1.01f) {
        char zoom_label[16];
        std::snprintf(zoom_label, sizeof(zoom_label), "%.1fx", app.overlay_zoom);
        const float zw = text_w(zoom_label, kSmallScale) + 16.f;
        fill_rect(box_x + box_w - zw - 8.f, box_y + 8.f, zw, 24.f,
                  (P.bar & 0x00FFFFFFu) | (204u << 24));
        draw_text(box_x + box_w - zw, box_y + 26.f, P.text, kSmallScale, zoom_label);
    }

    const std::string caption = app.overlay_file + "   No." + std::to_string(app.overlay_no);
    fill_rect(box_x - 7.f, box_y + box_h + 9.f, box_w + 14.f, 30.f, P.bar);
    draw_text(box_x + 5.f, box_y + box_h + 30.f, P.text, kSmallScale, ellipsize(caption, kSmallScale, box_w - 23.f));
}

void draw_quote_overlay(const AppState &app)
{
    fill_rect(0, 0, SCREEN_W, SCREEN_H, P.shade);

    const Post *post = find_post(app, app.overlay_no);
    const float w = 736.f; // 640 * 1.15
    const float h = 345.f; // 300 * 1.15
    const float x = (SCREEN_W - w) * 0.5f;
    const float y = (SCREEN_H - h) * 0.5f - 12.f;

    fill_rect(x, y, w, h, P.card);
    fill_rect(x, y, 4.f, h, P.accent);
    draw_outline(x, y, w, h, P.accent, 2.f);

    if (!post) {
        draw_text(x + 23.f, y + 46.f, P.dim, kBodyScale, "This post is not in the thread (deleted or not loaded)");
        return;
    }

    const std::string head =
        (post->name.empty() ? "Anonymous" : post->name) + "   No." + std::to_string(post->no);
    const float head_left = x + 21.f;
    const float date_right = x + w - 21.f;
    const float date_w = post->now.empty() ? 0.f : text_w(post->now, kSmallScale);
    draw_text(head_left, y + 35.f, P.name, kHeadScale,
              ellipsize(head, kHeadScale, date_right - head_left - date_w - 16.f));
    draw_text_right(date_right, y + 35.f, P.dim, kSmallScale,
                    ellipsize(post->now, kSmallScale, date_right - head_left));
    fill_rect(x + 18.f, y + 44.f, w - 37.f, 1.f, P.border);

    const float inner = w - 41.f;
    const WrappedBlock &block = wrap_text(wrap_key(post->no, false, inner), post->comment, inner, kHeadScale);
    float line_y = y + 55.f;
    const int lh = line_h(kHeadScale);
    int drawn = 0;
    for (const std::vector<Span> &line : block.lines) {
        if (drawn >= 9) {
            break;
        }
        if (line.empty()) {
            line_y += lh * 0.5f;
            continue;
        }
        float line_x = x + 18.f;
        const float baseline = line_y + static_cast<float>(lh) - 4.f;
        for (const Span &span : line) {
            draw_text(line_x, baseline, style_color(span.style), kHeadScale, span.text);
            line_x = static_cast<float>(iround(line_x + text_w(span.text, kHeadScale)));
        }
        line_y += static_cast<float>(lh);
        ++drawn;
    }
    draw_text(x + 21.f, y + h - 16.f, P.dim, kSmallScale, "Quoted post");
}

} // namespace

bool ui_init()
{
    // vita2d is already initialised by main().
    if (!g_font.ready()) {
        g_font.load("app0:/arial.ttf");
    }
    if (!g_font.ready() && !g_pgf) {
        g_pgf = vita2d_load_default_pgf();
    }
    if (!g_icon) {
        g_icon = vita2d_load_PNG_file("app0:/icon.png");
    }
    if (!g_bg) {
        g_bg = vita2d_load_PNG_file("app0:/BG.png");
    }
    // Bold is only the header wordmark, so a smaller atlas is plenty.
    if (!g_font_bold.ready()) {
        g_font_bold.load("app0:/arialbd.ttf", 512, 512);
    }
    // Optional: the PlayStation button font draws the hint symbols and the
    // d-pad arrows of the page navigation.
    if (!g_ps_font.ready()) {
        g_ps_font.load("app0:/psbuttons.ttf", 256, 256);
    }
    return g_font.ready() || g_pgf != nullptr;
}

void ui_shutdown()
{
    banner_stop(); // joins the banner thread and frees its texture
    if (g_icon) {
        vita2d_free_texture(g_icon);
        g_icon = nullptr;
    }
    if (g_bg) {
        vita2d_free_texture(g_bg);
        g_bg = nullptr;
    }
    g_font_bold.release();
    g_ps_font.release();
    g_font.release();
    if (g_pgf) {
        vita2d_free_pgf(g_pgf);
        g_pgf = nullptr;
    }
    vita2d_fini();
}

void ui_clear_text_cache()
{
    g_wrap_cache.clear();
}

void ui_draw(AppState &app, ImageCache &images)
{
    app.hits.clear();
    if (!g_font.ready() && !g_pgf) {
        return;
    }
    // Wipe any atlas that ran out of room last frame, then draw.
    g_font.begin_frame();
    g_font_bold.begin_frame();
    g_ps_font.begin_frame();
    g_new_wraps = 0;
    P = app.night ? kTomorrow : kYotsuba;
    vita2d_set_clear_color(P.bg);
    banner_pump(); // decode a freshly downloaded banner on the render thread

    vita2d_start_drawing();
    vita2d_clear_screen();

    const float view_h = SCREEN_H - TOP_BAR_H - FOOTER_H;
    // The scroll offset is snapped to a whole pixel: a fractional origin drags
    // every glyph of the frame across texels of the font atlas, which is what
    // makes characters smear and jump while the list moves.
    const float origin = CONTENT_TOP - static_cast<float>(iround(app.scroll));
    g_content_origin = origin;

    // Board selection: the artwork replaces the flat page colour, but only in
    // the light theme — the dark theme keeps the plain background.
    if (app.screen == Screen::Boards && g_bg && !app.night) {
        vita2d_draw_texture(g_bg, 0.f, 0.f); // BG.png is exactly 960x544
    }

    bool complete = true;
    float end_y = origin;
    if (app.screen == Screen::Boards) {
        end_y = draw_boards(app, origin);
    } else if (app.screen == Screen::Catalog) {
        end_y = draw_catalog(app, images, draw_banner_block(app, origin));
    } else {
        end_y = draw_thread(app, images, draw_banner_block(app, origin), complete);
    }

    float total = (end_y - origin) + (CONTENT_TOP - TOP_BAR_H) + 8.f;
    if (!complete) {
        total += 240.f; // more posts are still being laid out; do not let the user run past them
    }

    // Page block at the end of the list, visible once the user scrolls to it.
    // Both lists paginate by items (kCatalogPageSize threads, kThreadPageSize
    // comments per page); the boards screen has no pages at all.
    int pages = 1;
    int current_page = 0;
    if (app.screen == Screen::Catalog) {
        pages = std::max(
            1, (static_cast<int>(app.catalog.size()) + kCatalogPageSize - 1) / kCatalogPageSize);
        current_page = app.page;
    } else if (app.screen == Screen::Thread) {
        pages = std::max(
            1, (static_cast<int>(app.thread.posts.size()) + kThreadPageSize - 1) / kThreadPageSize);
        current_page = app.page;
    }
    const float nav_h = pages > 1 ? page_nav_height() : 0.f;
    app.content_height = std::max(total + nav_h, view_h);

    if (app.screen != Screen::Boards) {
        draw_edge_fade();
    }
    if (pages > 1) {
        draw_page_nav(app, end_y, pages, current_page);
    }

    if (app.hits.empty() && app.overlay == Overlay::None) {
        draw_empty_state(app);
    }

    draw_header(app);
    draw_scrollbar(app);

    if (app.overlay == Overlay::Image) {
        draw_image_overlay(app, images);
    } else if (app.overlay == Overlay::Quote) {
        draw_quote_overlay(app);
    }

    draw_error_toast(app);

    // The footer is drawn after the overlays so its hints stay visible.
    draw_footer(app);

    // The system IME dialog is drawn by the common dialog module on top of the
    // vita2d frame, so update it after end_drawing and before swap_buffers.
    vita2d_end_drawing();
    vita2d_common_dialog_update();
    vita2d_swap_buffers();
}

const HitTarget *ui_find_hit(const AppState &app, float screen_x, float screen_y)
{
    if (screen_y < TOP_BAR_H || screen_y > SCREEN_H - FOOTER_H) {
        return nullptr;
    }
    const float content_y = screen_y - CONTENT_TOP + app.scroll;
    for (const HitTarget &hit : app.hits) {
        if (screen_x >= hit.x && screen_x <= hit.x + hit.w &&
            content_y >= hit.y && content_y <= hit.y + hit.h) {
            return &hit;
        }
    }
    return nullptr;
}

int ui_hit_thumb_at(const AppState &app, float screen_x, float screen_y)
{
    if (app.screen != Screen::Thread) {
        return 0;
    }
    if (screen_y < TOP_BAR_H || screen_y > SCREEN_H - FOOTER_H) {
        return 0;
    }
    const float content_y = screen_y - CONTENT_TOP + app.scroll;
    for (const HitTarget &hit : app.hits) {
        if (hit.kind != HitKind::Post) {
            continue;
        }
        if (content_y < hit.y || content_y > hit.y + hit.h) {
            continue;
        }
        const Post *post = nullptr;
        for (const Post &candidate : app.thread.posts) {
            if (candidate.no == hit.no) {
                post = &candidate;
                break;
            }
        }
        if (!post || !post->has_image || post->tim.empty()) {
            continue;
        }
        const PostMetrics m = measure_post(*post);
        if (!m.has_thumb) {
            continue;
        }
        // draw_post_card puts the thumbnail here: left padding, below the
        // header row, as a kThumb square.
        const float thumb_x = kCardX + kPad;
        const float thumb_y = hit.y + kPad + m.head_h;
        if (screen_x >= thumb_x && screen_x <= thumb_x + kThumb &&
            content_y >= thumb_y && content_y <= thumb_y + kThumb) {
            return post->no;
        }
    }
    return 0;
}

int ui_hit_board_tab(const AppState &app, float screen_x, float screen_y)
{
    if (app.screen != Screen::Boards || screen_y < 0.f || screen_y > TOP_BAR_H) {
        return -1;
    }
    const BoardTab tabs[3] = {BoardTab::Favorites, BoardTab::All, BoardTab::Bookmarks};
    float tx = 152.f;
    for (int i = 0; i < 3; ++i) {
        const std::string label = tab_label(tabs[i]);
        const float scale = app.tab == tabs[i] ? kHeadScale : kSmallScale;
        const float w = text_w(label, scale);
        if (screen_x >= tx - 6.f && screen_x <= tx + w + 6.f) {
            return i;
        }
        tx += w + 22.f;
    }
    return -1;
}
