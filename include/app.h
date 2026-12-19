// Shared application state. The UI fills "hits" every frame so main.cpp can
// turn a tap or a button press into an action without knowing the layout.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "chan_api.h"

constexpr int SCREEN_W = 960;
constexpr int SCREEN_H = 544;
constexpr float TOP_BAR_H = 53.f;   // 46 * 1.15
constexpr float FOOTER_H = 37.f;    // 32 * 1.15
constexpr float CONTENT_TOP = TOP_BAR_H + 9.f; // 8 * 1.15

// Threads shown on one page of the catalogue.
constexpr int kCatalogPageSize = 20;

// Comments shown on one page of an opened thread.
constexpr int kThreadPageSize = 20;

enum class Screen { Boards, Catalog, Thread };

// Page navigation block at the end of a list (the "no" field holds the target
// page, 0 based, for Page/PagePrev/PageNext).
enum class HitKind { Board, CatalogThread, Post, Bookmark, Page, PagePrev, PageNext };

// Tabs of the boards screen.
enum class BoardTab { Favorites, All, Bookmarks };

// Catalog order.
enum class SortMode { Bump, New, Replies };

// Full screen overlays.
enum class Overlay { None, Image, Quote };

struct HitTarget {
    HitKind kind = HitKind::Board;
    std::string board; // filled for HitKind::Board and HitKind::Bookmark
    int no = 0;
    float x = 0.f;
    float y = 0.f; // content coordinate, before scroll
    float w = 0.f;
    float h = 0.f;
};

struct AppState {
    Screen screen = Screen::Boards;

    std::vector<Board> boards;
    std::string board;
    std::string board_title;
    std::vector<CatalogThread> catalog;
    Thread thread;
    bool thread_dead = false; // 404: stop auto-refreshing

    int cursor = 0;
    int page = 0;               // catalogue page (0 based), kCatalogPageSize threads each
    int selected_post = 0; // post under the cursor in a thread
    int quote_focus = 0;   // which >>link inside the selected post is highlighted
    int columns = 1;       // grid columns of the current screen, set by the UI each frame

    float scroll = 0.f;
    float scroll_target = 0.f;
    float scroll_velocity = 0.f; // px/s, kinetic scrolling after a swipe
    float content_height = 0.f;
    bool reveal_cursor = false;  // scroll the focused card into view (set by D-pad moves only)

    std::vector<HitTarget> hits;

    bool loading = false;
    std::string status;
    std::string error;

    // Look and layout.
    bool night = false;          // Tomorrow night theme instead of Yotsuba
    BoardTab tab = BoardTab::All;
    SortMode sort = SortMode::Bump;
    std::vector<std::string> favorites;
    std::vector<std::pair<std::string, int>> bookmarks; // board, thread number

    // Overlays.
    Overlay overlay = Overlay::None;
    int overlay_no = 0;           // post shown in the quote overlay
    std::string overlay_board;    // board of the overlay picture
    std::string overlay_tim;      // picture shown in the image overlay
    std::string overlay_ext;
    std::string overlay_file;     // file name for the caption
    float overlay_zoom = 1.f;     // 1.0 .. 4.0 in half steps
    float overlay_pan_x = 0.f;    // screen pixels from the centre of the box
    float overlay_pan_y = 0.f;
};
