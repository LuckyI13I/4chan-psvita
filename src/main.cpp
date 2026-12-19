#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
#include <psp2/touch.h>

#include "app.h"
#include "banner.h"
#include "build_info.h"
#include "fetch.h"
#include "image_cache.h"
#include "ime.h"
#include "net.h"
#include "trace.h"
#include "ui.h"

void trace(const char *fmt, ...)
{
    std::FILE *file = std::fopen("ux0:/data/chan4vita.log", "a");
    if (!file) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    std::vfprintf(file, fmt, args);
    va_end(args);
    std::fputc('\n', file);
    std::fclose(file);
}

namespace {

AppState app;
Fetcher fetcher;
ImageCache images;
bool g_quit = false;

// Controller state sampled once per frame (shared by every modal handler, so a
// button held while switching modes never reads as a fresh press).
SceCtrlData g_pad;
unsigned int g_prev_buttons = 0;
unsigned int g_held_buttons = 0;
unsigned int g_pressed_buttons = 0;

void poll_pad()
{
    std::memset(&g_pad, 0, sizeof(g_pad));
    sceCtrlPeekBufferPositive(0, &g_pad, 1);
    g_held_buttons = g_pad.buttons;
    g_pressed_buttons = g_pad.buttons & ~g_prev_buttons;
    g_prev_buttons = g_pad.buttons;
}

// Where the user was on the previous screen, so "back" returns to the same spot.
struct SavedView {
    int cursor = 0;
    int page = 0; // catalogue page
    float scroll = 0.f;
};
SavedView g_boards_view;
SavedView g_catalog_view;

// What the system IME dialog (sceImeDialog) is editing.
enum class ImeTarget { None, JumpBoard };
ImeDialog g_ime;
ImeTarget g_ime_target = ImeTarget::None;

void open_ime(ImeTarget target, const std::string &title, const std::string &initial,
              int max_length, bool multiline, bool password = false)
{
    if (!g_ime.open(title, initial, max_length, multiline, password)) {
        g_ime_target = ImeTarget::None;
        app.error = "Could not open the system keyboard";
        return;
    }
    g_ime_target = target;
}

// ---- saved settings in ux0:/data ---------------------------------------------
const char *kThemePath = "ux0:/data/theme.txt";
const char *kFavoritesPath = "ux0:/data/favorites.txt";
const char *kBookmarksPath = "ux0:/data/bookmarks.txt";

std::string trimmed(const std::string &text)
{
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    return text.substr(begin, end - begin);
}

std::vector<std::string> read_lines(const char *path)
{
    std::vector<std::string> lines;
    std::FILE *file = std::fopen(path, "r");
    if (!file) {
        return lines;
    }
    char buffer[256];
    while (std::fgets(buffer, sizeof(buffer), file)) {
        const std::string line = trimmed(buffer);
        if (!line.empty()) {
            lines.push_back(line);
        }
    }
    std::fclose(file);
    return lines;
}

void write_lines(const char *path, const std::vector<std::string> &lines)
{
    std::FILE *file = std::fopen(path, "w");
    if (!file) {
        return;
    }
    for (const std::string &line : lines) {
        std::fputs(line.c_str(), file);
        std::fputc('\n', file);
    }
    std::fclose(file);
}

void load_settings(AppState &state)
{
    const std::vector<std::string> theme = read_lines(kThemePath);
    if (!theme.empty()) {
        state.night = theme.front() == "night";
    }
    state.favorites = read_lines(kFavoritesPath);
    if (state.favorites.empty()) {
        state.favorites = {"v", "a", "g", "b", "pol", "vg"};
    }
    for (const std::string &line : read_lines(kBookmarksPath)) {
        const std::size_t space = line.find(' ');
        if (space == std::string::npos) {
            continue;
        }
        state.bookmarks.emplace_back(line.substr(0, space), std::atoi(line.c_str() + space + 1));
    }
}

void save_theme(const AppState &state)
{
    write_lines(kThemePath, {state.night ? "night" : "day"});
}

void save_favorites(const AppState &state)
{
    write_lines(kFavoritesPath, state.favorites);
}

void save_bookmarks(const AppState &state)
{
    std::vector<std::string> lines;
    for (const auto &entry : state.bookmarks) {
        lines.push_back(entry.first + " " + std::to_string(entry.second));
    }
    write_lines(kBookmarksPath, lines);
}

std::string lowercase(std::string text)
{
    for (char &c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

void reset_view()
{
    app.cursor = 0;
    app.page = 0;
    app.selected_post = 0;
    app.scroll = 0.f;
    app.scroll_target = 0.f;
    app.scroll_velocity = 0.f;
    app.reveal_cursor = false;
    app.error.clear();
    app.status.clear();
}

void open_board(const std::string &board)
{
    g_boards_view.cursor = app.cursor;
    g_boards_view.scroll = app.scroll_target;

    app.board = board;
    app.board_title.clear();
    for (const Board &entry : app.boards) {
        if (entry.board == board) {
            app.board_title = entry.title;
            break;
        }
    }
    app.catalog.clear();
    app.screen = Screen::Catalog;
    reset_view();
    app.loading = true;
    ui_clear_text_cache();
    fetcher.request_catalog(board, true);
}

void open_thread(int thread_no)
{
    g_catalog_view.cursor = app.cursor;
    g_catalog_view.page = app.page;
    g_catalog_view.scroll = app.scroll_target;

    app.thread = Thread();
    app.thread.board = app.board;
    app.thread.no = thread_no;
    app.thread_dead = false;
    app.screen = Screen::Thread;
    reset_view();
    app.loading = true;
    ui_clear_text_cache();
    fetcher.request_thread(app.board, thread_no, true);
}

void go_back()
{
    app.error.clear();
    app.status.clear();
    app.scroll_velocity = 0.f;
    if (app.screen == Screen::Thread) {
        app.screen = Screen::Catalog;
        app.thread_dead = false;
        app.loading = false;
        app.cursor = g_catalog_view.cursor;
        app.page = g_catalog_view.page;
        app.scroll = app.scroll_target = g_catalog_view.scroll;
        ui_clear_text_cache();
    } else if (app.screen == Screen::Catalog) {
        app.screen = Screen::Boards;
        app.board.clear();
        app.board_title.clear();
        app.loading = false;
        app.cursor = g_boards_view.cursor;
        app.scroll = app.scroll_target = g_boards_view.scroll;
        ui_clear_text_cache();
    }
    if (app.screen == Screen::Catalog && app.catalog.empty() && !app.board.empty()) {
        app.loading = true;
        fetcher.request_catalog(app.board, true);
    }
    app.reveal_cursor = false;
}

// ---- favorites, tabs, sort ---------------------------------------------------
void toggle_hovered_favorite()
{
    if (app.hits.empty() || app.cursor < 0 || app.cursor >= static_cast<int>(app.hits.size())) {
        return;
    }
    const HitTarget &hit = app.hits[static_cast<std::size_t>(app.cursor)];
    if (hit.kind != HitKind::Board) {
        return;
    }
    const std::string board = hit.board;
    const auto it = std::find(app.favorites.begin(), app.favorites.end(), board);
    if (it == app.favorites.end()) {
        app.favorites.push_back(board);
        app.status = "/" + board + "/ added to favorites";
    } else {
        app.favorites.erase(it);
        app.status = "/" + board + "/ removed from favorites";
        if (app.tab == BoardTab::Favorites) {
            app.cursor = std::min(app.cursor, std::max(0, static_cast<int>(app.favorites.size()) - 1));
        }
    }
    save_favorites(app);
}

void cycle_tab(int delta)
{
    const int count = 3;
    int value = static_cast<int>(app.tab) + delta;
    value = (value % count + count) % count;
    app.tab = static_cast<BoardTab>(value);
    app.cursor = 0;
    app.scroll = app.scroll_target = 0.f;
    app.scroll_velocity = 0.f;
}

void cycle_sort()
{
    switch (app.sort) {
    case SortMode::Bump: app.sort = SortMode::New; break;
    case SortMode::New: app.sort = SortMode::Replies; break;
    case SortMode::Replies: app.sort = SortMode::Bump; break;
    }
    app.cursor = 0;
    app.page = 0; // the order changes, so restart from the first page
    app.scroll = app.scroll_target = 0.f;
    app.status = app.sort == SortMode::Bump ? "Sort: Bump order"
               : (app.sort == SortMode::New ? "Sort: Newest first" : "Sort: Most replies");
}

void open_bookmark(const std::string &board, int no)
{
    if (board.empty() || no == 0) {
        return;
    }
    g_boards_view.cursor = app.cursor;
    g_boards_view.scroll = app.scroll_target;

    app.board = board;
    app.board_title.clear();
    for (const Board &entry : app.boards) {
        if (entry.board == board) {
            app.board_title = entry.title;
            break;
        }
    }
    app.thread = Thread();
    app.thread.board = board;
    app.thread.no = no;
    app.thread_dead = false;
    app.screen = Screen::Thread;
    reset_view();
    app.loading = true;
    ui_clear_text_cache();
    if (app.catalog.empty()) {
        fetcher.request_catalog(board, true);
    }
    fetcher.request_thread(board, no, true);
}

void toggle_thread_bookmark()
{
    if (app.thread.no == 0) {
        return;
    }
    const std::string board = app.board.empty() ? app.thread.board : app.board;
    for (auto it = app.bookmarks.begin(); it != app.bookmarks.end(); ++it) {
        if (it->first == board && it->second == app.thread.no) {
            app.bookmarks.erase(it);
            save_bookmarks(app);
            app.status = "Thread removed from bookmarks";
            return;
        }
    }
    app.bookmarks.emplace_back(board, app.thread.no);
    save_bookmarks(app);
    app.status = "Thread saved in bookmarks";
}

// ---- overlays ---------------------------------------------------------------
void show_image(const std::string &board, const std::string &tim, const std::string &ext,
                const std::string &file, int no)
{
    app.overlay_board = board;
    app.overlay_tim = tim;
    app.overlay_ext = ext;
    app.overlay_file = file;
    app.overlay_no = no;
    app.overlay_zoom = 1.f;
    app.overlay_pan_x = 0.f;
    app.overlay_pan_y = 0.f;
    app.overlay = Overlay::Image;
}

bool open_post_image(int no)
{
    for (const Post &post : app.thread.posts) {
        if (post.no != no) {
            continue;
        }
        if (!post.has_image || post.tim.empty()) {
            return false;
        }
        show_image(app.board, post.tim, post.ext, post.filename + post.ext, post.no);
        return true;
    }
    return false;
}

void preview_hovered()
{
    if (app.hits.empty() || app.cursor < 0 || app.cursor >= static_cast<int>(app.hits.size())) {
        return;
    }
    const HitTarget &hit = app.hits[static_cast<std::size_t>(app.cursor)];
    const std::string board = app.board;

    if (hit.kind == HitKind::Post) {
        for (const Post &post : app.thread.posts) {
            if (post.no != hit.no) {
                continue;
            }
            if (!post.has_image || post.tim.empty()) {
                app.status = "No picture in this post";
                return;
            }
            show_image(board, post.tim, post.ext, post.filename + post.ext, post.no);
            return;
        }
    } else if (hit.kind == HitKind::CatalogThread) {
        for (const CatalogThread &thread : app.catalog) {
            if (thread.no != hit.no) {
                continue;
            }
            if (!thread.has_image || thread.tim.empty()) {
                app.status = "No picture in this thread";
                return;
            }
            show_image(board, thread.tim, thread.ext, thread.filename + thread.ext, thread.no);
            return;
        }
    }
}

const Post *post_at_cursor()
{
    if (app.screen != Screen::Thread || app.hits.empty() || app.cursor < 0 ||
        app.cursor >= static_cast<int>(app.hits.size())) {
        return nullptr;
    }
    const HitTarget &hit = app.hits[static_cast<std::size_t>(app.cursor)];
    if (hit.kind != HitKind::Post) {
        return nullptr;
    }
    for (const Post &post : app.thread.posts) {
        if (post.no == hit.no) {
            return &post;
        }
    }
    return nullptr;
}

std::vector<int> quotes_of(const Post &post)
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

void move_quote(int delta)
{
    const Post *post = post_at_cursor();
    if (!post) {
        return;
    }
    const std::vector<int> quotes = quotes_of(*post);
    if (quotes.empty()) {
        app.status = "No quotes in this post";
        return;
    }
    const int count = static_cast<int>(quotes.size());
    app.quote_focus = std::max(0, std::min(app.quote_focus + delta, count - 1));
    app.status = "Quote " + std::to_string(app.quote_focus + 1) + "/" + std::to_string(count) +
                 "  -  press X to show it";
}

void open_quote_from_focus()
{
    const Post *post = post_at_cursor();
    if (!post) {
        return;
    }
    const std::vector<int> quotes = quotes_of(*post);
    if (quotes.empty()) {
        preview_hovered(); // nothing quoted here: X opens the picture instead
        return;
    }
    const int index = std::max(0, std::min(app.quote_focus, static_cast<int>(quotes.size()) - 1));
    app.overlay_no = quotes[static_cast<std::size_t>(index)];
    app.overlay = Overlay::Quote;
}

void start_board_jump()
{
    open_ime(ImeTarget::JumpBoard, "Board tag (v, a, g...)", "", 20, false);
}

void jump_to_board(const std::string &text)
{
    std::string tag = lowercase(trimmed(text));
    while (!tag.empty() && tag.front() == '/') {
        tag.erase(tag.begin());
    }
    while (!tag.empty() && tag.back() == '/') {
        tag.pop_back();
    }
    if (tag.empty()) {
        return;
    }
    open_board(tag);
}

void refresh()
{
    app.error.clear();
    app.loading = true;
    if (app.screen == Screen::Boards) {
        fetcher.request_boards(true);
    } else if (app.screen == Screen::Catalog) {
        fetcher.request_catalog(app.board, true);
    } else {
        app.thread_dead = false;
        fetcher.request_thread(app.board, app.thread.no, true);
    }
}

void activate_hit(const HitTarget &hit)
{
    if (hit.kind == HitKind::Board) {
        open_board(hit.board);
    } else if (hit.kind == HitKind::CatalogThread) {
        open_thread(hit.no);
    } else if (hit.kind == HitKind::Bookmark) {
        open_bookmark(hit.board, hit.no);
    } else if (hit.kind == HitKind::Page || hit.kind == HitKind::PagePrev ||
               hit.kind == HitKind::PageNext) {
        // Page block at the end of the list: "no" already holds the target page.
        app.scroll_velocity = 0.f;
        app.reveal_cursor = false;
        if (app.screen == Screen::Catalog || app.screen == Screen::Thread) {
            // Both lists show a fixed number of items per page, so a page button
            // switches the slice instead of scrolling.
            app.page = std::max(0, hit.no);
            app.cursor = 0;
            app.selected_post = 0;
            app.scroll = app.scroll_target = 0.f;
            app.status = "Page " + std::to_string(hit.no + 1);
        }
    }
    // Posts have no action on cross: the post stays highlighted for its quotes.
}

float view_height()
{
    return SCREEN_H - TOP_BAR_H - FOOTER_H;
}

float max_scroll()
{
    return std::max(0.f, app.content_height - view_height());
}

bool hit_visible(const HitTarget &hit)
{
    const float top = hit.y + CONTENT_TOP - app.scroll_target;
    const float bottom = top + hit.h;
    return bottom > TOP_BAR_H + 12.f && top < SCREEN_H - FOOTER_H - 12.f;
}

// After scrolling with the stick / swipe the highlighted card may be off screen.
// D-pad and cross then first pick the first visible card instead of jumping back.
bool snap_cursor_to_view()
{
    if (app.hits.empty()) {
        return false;
    }
    if (app.cursor >= 0 && app.cursor < static_cast<int>(app.hits.size()) &&
        hit_visible(app.hits[static_cast<std::size_t>(app.cursor)])) {
        return false;
    }
    for (std::size_t i = 0; i < app.hits.size(); ++i) {
        if (hit_visible(app.hits[i])) {
            app.cursor = static_cast<int>(i);
            return true;
        }
    }
    app.cursor = std::max(0, std::min(app.cursor, static_cast<int>(app.hits.size()) - 1));
    return true;
}

void move_cursor(int dx, int dy)
{
    if (app.hits.empty()) {
        return;
    }
    if (snap_cursor_to_view()) {
        app.reveal_cursor = false;
        return;
    }
    const int cols = std::max(1, app.columns);
    const int count = static_cast<int>(app.hits.size());
    int target = app.cursor;

    if (dx != 0) {
        target = app.cursor + dx;
        if (target < 0 || target >= count || target / cols != app.cursor / cols) {
            return; // do not wrap to the neighbouring row
        }
    } else if (dy != 0) {
        target = app.cursor + dy * cols;
        if (target < 0) {
            return;
        }
        if (target >= count) {
            if (app.cursor / cols >= (count - 1) / cols) {
                return;
            }
            target = count - 1; // last row is shorter: land on its last card
        }
    }
    if (target != app.cursor) {
        app.cursor = target;
        app.reveal_cursor = true;
    }
}

void reveal_cursor()
{
    if (!app.reveal_cursor) {
        return;
    }
    app.reveal_cursor = false;
    if (app.cursor < 0 || app.cursor >= static_cast<int>(app.hits.size())) {
        return;
    }
    const HitTarget &hit = app.hits[static_cast<std::size_t>(app.cursor)];
    const float margin = 8.f;
    const float top_limit = TOP_BAR_H + margin;
    const float bottom_limit = SCREEN_H - FOOTER_H - margin;
    const float top = hit.y + CONTENT_TOP - app.scroll_target;
    const float bottom = top + hit.h;
    if (top < top_limit || hit.h > bottom_limit - top_limit) {
        app.scroll_target = hit.y + CONTENT_TOP - top_limit;
    } else if (bottom > bottom_limit) {
        app.scroll_target = hit.y + hit.h + CONTENT_TOP - bottom_limit;
    }
}

void drain_fetch_events()
{
    FetchEvent event;
    while (fetcher.poll(event)) {
        if (event.kind == FetchKind::Boards) {
            app.loading = false;
            if (!event.ok) {
                app.error = "Boards: " + event.error;
            } else if (!event.not_modified) {
                app.boards = std::move(event.boards);
                app.error.clear();
                if (app.screen == Screen::Boards) {
                    app.status = std::to_string(app.boards.size()) + " boards";
                }
            } else if (app.boards.empty()) {
                fetcher.request_boards(true);
                app.loading = true;
            }
        } else if (event.kind == FetchKind::Catalog) {
            if (app.screen != Screen::Catalog || event.board != app.board) {
                continue;
            }
            app.loading = false;
            if (!event.ok) {
                app.error = event.error;
            } else if (!event.not_modified) {
                app.catalog = std::move(event.catalog);
                app.error.clear();
                app.status = std::to_string(app.catalog.size()) + " threads";
                app.cursor = std::min(app.cursor, std::max(0, static_cast<int>(app.catalog.size()) - 1));
            } else if (app.catalog.empty()) {
                fetcher.request_catalog(app.board, true);
                app.loading = true;
            }
        } else {
            if (app.screen != Screen::Thread || event.board != app.board || event.thread_no != app.thread.no) {
                continue;
            }
            app.loading = false;
            if (!event.ok) {
                if (event.status == 404) {
                    app.thread_dead = true; // pruned or archived: stop polling it
                    app.error = "This thread is gone (404) - it was deleted or archived";
                } else {
                    app.error = event.error;
                }
            } else if (!event.not_modified) {
                const std::size_t before = app.thread.posts.size();
                app.thread = std::move(event.thread);
                app.thread_dead = false;
                app.error.clear();
                app.status = std::to_string(app.thread.posts.size()) + " posts";
                if (before > 0 && app.thread.posts.size() > before) {
                    app.status += "  (+" + std::to_string(app.thread.posts.size() - before) + ")";
                }
            } else if (app.thread.posts.empty()) {
                fetcher.request_thread(app.board, app.thread.no, true);
                app.loading = true;
            }
        }
    }
}

void clamp_scroll()
{
    app.scroll_target = std::max(0.f, std::min(app.scroll_target, max_scroll()));
}

void handle_touch(float dt)
{
    static bool touching = false;
    static bool dragged = false;
    static float start_x = 0.f, start_y = 0.f;
    static float last_y = 0.f;
    static float velocity = 0.f;

    SceTouchData touch;
    std::memset(&touch, 0, sizeof(touch));
    sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);

    if (touch.reportNum > 0) {
        const float x = touch.report[0].x / 2.f;
        const float y = touch.report[0].y / 2.f;
        if (!touching) {
            touching = true;
            dragged = false;
            start_x = x;
            start_y = y;
            last_y = y;
            velocity = 0.f;
            app.scroll_velocity = 0.f; // a touch stops a coasting list
        } else {
            const float delta = y - last_y;
            if (!dragged && (std::fabs(y - start_y) > 10.f || std::fabs(x - start_x) > 10.f)) {
                dragged = true;
            }
            if (dragged) {
                app.scroll_target -= delta;
                clamp_scroll();
                app.scroll = app.scroll_target; // the content follows the finger directly
                velocity = velocity * 0.6f + (-delta / std::max(dt, 0.001f)) * 0.4f;
            }
            last_y = y;
        }
        return;
    }

    if (touching) {
        touching = false;
        if (dragged) {
            app.scroll_velocity = std::max(-4000.f, std::min(4000.f, velocity));
        } else {
            // Header tabs on the board selection screen are tappable too.
            const int tab = ui_hit_board_tab(app, start_x, start_y);
            if (tab >= 0) {
                app.tab = static_cast<BoardTab>(tab);
                app.cursor = 0;
                app.scroll = app.scroll_target = 0.f;
                app.scroll_velocity = 0.f;
                return;
            }
            // A tap on a post's picture opens it full screen, just like Square.
            const int thumb_no = ui_hit_thumb_at(app, start_x, start_y);
            if (thumb_no > 0 && open_post_image(thumb_no)) {
                if (const HitTarget *hit = ui_find_hit(app, start_x, start_y)) {
                    app.cursor = static_cast<int>(hit - app.hits.data());
                    app.reveal_cursor = false;
                }
                return;
            }
            if (const HitTarget *hit = ui_find_hit(app, start_x, start_y)) {
                app.cursor = static_cast<int>(hit - app.hits.data());
                app.reveal_cursor = false;
                activate_hit(*hit);
            }
        }
    }
}

// Repeats a held D-pad direction: first after 0.35 s, then every 0.09 s.
bool repeat_step(bool down, float dt, float &timer)
{
    if (!down) {
        timer = -1.f;
        return false;
    }
    if (timer < 0.f) {
        timer = 0.f;
        return true;
    }
    timer += dt;
    if (timer > 0.35f) {
        timer -= 0.09f;
        return true;
    }
    return false;
}

void finish_ime(bool accepted)
{
    const ImeTarget target = g_ime_target;
    g_ime_target = ImeTarget::None;
    if (!accepted) {
        if (target == ImeTarget::JumpBoard) {
            app.status = "Canceled";
        }
        return;
    }
    const std::string text = g_ime.text();
    switch (target) {
    case ImeTarget::JumpBoard:
        jump_to_board(text);
        break;
    default:
        break;
    }
}

void handle_image_overlay(const SceCtrlData &pad, unsigned int pressed, float dt)
{
    if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_CROSS)) {
        app.overlay = Overlay::None;
        return;
    }
    if (pressed & SCE_CTRL_START) {
        g_quit = true;
        return;
    }
    if (pressed & (SCE_CTRL_TRIANGLE | SCE_CTRL_RTRIGGER)) {
        app.overlay_zoom = std::min(4.f, app.overlay_zoom + 0.5f);
    }
    if (pressed & (SCE_CTRL_SQUARE | SCE_CTRL_LTRIGGER)) {
        app.overlay_zoom = std::max(1.f, app.overlay_zoom - 0.5f);
    }

    // D-pad and either stick move the picture inside the box.
    float dx = 0.f;
    float dy = 0.f;
    if (pad.buttons & SCE_CTRL_LEFT) {
        dx -= 1.f;
    }
    if (pad.buttons & SCE_CTRL_RIGHT) {
        dx += 1.f;
    }
    if (pad.buttons & SCE_CTRL_UP) {
        dy -= 1.f;
    }
    if (pad.buttons & SCE_CTRL_DOWN) {
        dy += 1.f;
    }
    const float lx = (static_cast<float>(pad.lx) - 128.f) / 128.f;
    const float ly = (static_cast<float>(pad.ly) - 128.f) / 128.f;
    if (std::fabs(lx) > 0.18f) {
        dx += lx;
    }
    if (std::fabs(ly) > 0.18f) {
        dy += ly;
    }
    if (dx != 0.f || dy != 0.f) {
        const float speed = 420.f * std::max(1.f, app.overlay_zoom);
        app.overlay_pan_x += dx * speed * dt;
        app.overlay_pan_y += dy * speed * dt;
    }

    // Touch: one finger drags the picture, two fingers pinch to zoom, and a tap
    // without any drag closes the overlay.
    static bool touching = false;
    static bool dragged = false;
    static int fingers = 0;
    static float last_x = 0.f, last_y = 0.f, last_dist = 0.f;

    SceTouchData touch;
    std::memset(&touch, 0, sizeof(touch));
    sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);

    if (touch.reportNum > 0) {
        const int n = touch.reportNum >= 2 ? 2 : 1;
        float avg_x = 0.f;
        float avg_y = 0.f;
        for (int i = 0; i < n; ++i) {
            avg_x += static_cast<float>(touch.report[i].x) / 2.f;
            avg_y += static_cast<float>(touch.report[i].y) / 2.f;
        }
        avg_x /= static_cast<float>(n);
        avg_y /= static_cast<float>(n);
        const float dist =
            n == 2 ? std::hypot(static_cast<float>(touch.report[0].x - touch.report[1].x) / 2.f,
                                static_cast<float>(touch.report[0].y - touch.report[1].y) / 2.f)
                   : 0.f;

        if (!touching) {
            touching = true;
            dragged = false;
            fingers = n;
            last_x = avg_x;
            last_y = avg_y;
            last_dist = dist;
        } else {
            if (std::fabs(avg_x - last_x) > 3.f || std::fabs(avg_y - last_y) > 3.f) {
                dragged = true;
            }
            if (n == 2 && fingers == 2 && last_dist > 1.f && dist > 1.f) {
                app.overlay_zoom =
                    std::max(1.f, std::min(4.f, app.overlay_zoom * (dist / last_dist)));
                dragged = true;
            }
            app.overlay_pan_x += avg_x - last_x;
            app.overlay_pan_y += avg_y - last_y;
            last_x = avg_x;
            last_y = avg_y;
            last_dist = dist;
            fingers = n;
        }
    } else if (touching) {
        touching = false;
        if (!dragged) {
            app.overlay = Overlay::None; // a plain tap closes the picture
        }
    }
}

void handle_input(float dt, const SceCtrlData &pad, unsigned int pressed)
{
    // An open overlay takes every input.
    if (app.overlay != Overlay::None) {
        if (app.overlay == Overlay::Image) {
            handle_image_overlay(pad, pressed, dt);
        } else {
            static bool overlay_touch = false;
            SceTouchData touch;
            std::memset(&touch, 0, sizeof(touch));
            sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);
            bool close = (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_CROSS | SCE_CTRL_SQUARE)) != 0;
            if (touch.reportNum > 0) {
                overlay_touch = true;
            } else if (overlay_touch) {
                overlay_touch = false;
                close = true;
            }
            if (pressed & SCE_CTRL_START) {
                g_quit = true;
                return;
            }
            if (close) {
                app.overlay = Overlay::None;
            }
        }
        return;
    }

    handle_touch(dt);

    if (pressed & SCE_CTRL_START) {
        g_quit = true;
        return;
    }
    if (pressed & SCE_CTRL_SELECT) {
        app.night = !app.night;
        save_theme(app);
        app.status = app.night ? "Theme: Tomorrow night" : "Theme: Yotsuba";
    }
    if (pressed & SCE_CTRL_CIRCLE) {
        if (app.screen != Screen::Boards) {
            go_back();
            return; // the screen changed: the old hits are stale
        }
    }

    if (app.screen == Screen::Boards) {
        if (pressed & SCE_CTRL_LTRIGGER) { cycle_tab(-1); return; }
        if (pressed & SCE_CTRL_RTRIGGER) { cycle_tab(1); return; }
        if (pressed & SCE_CTRL_TRIANGLE) { start_board_jump(); return; }
        if (pressed & SCE_CTRL_SQUARE) { toggle_hovered_favorite(); return; }
    } else if (app.screen == Screen::Catalog) {
        if (pressed & SCE_CTRL_LTRIGGER) { cycle_sort(); return; }
        if (pressed & SCE_CTRL_RTRIGGER) { refresh(); return; }
        if (pressed & SCE_CTRL_SQUARE) { preview_hovered(); return; }
    } else {
        if (pressed & SCE_CTRL_LTRIGGER) { toggle_thread_bookmark(); return; }
        if (pressed & SCE_CTRL_RTRIGGER) { refresh(); return; }
        if (pressed & SCE_CTRL_SQUARE) { preview_hovered(); return; }
        if (pressed & SCE_CTRL_CROSS) { open_quote_from_focus(); return; }
    }

    if (pressed & SCE_CTRL_CROSS) {
        if (!snap_cursor_to_view() && app.cursor >= 0 && app.cursor < static_cast<int>(app.hits.size())) {
            activate_hit(app.hits[static_cast<std::size_t>(app.cursor)]);
            return;
        }
    }

    static float t_up = -1.f, t_down = -1.f, t_left = -1.f, t_right = -1.f;
    if (repeat_step((pad.buttons & SCE_CTRL_UP) != 0, dt, t_up)) {
        move_cursor(0, -1);
    }
    if (repeat_step((pad.buttons & SCE_CTRL_DOWN) != 0, dt, t_down)) {
        move_cursor(0, 1);
    }
    if (app.screen == Screen::Thread) {
        // Left / right walk the >>links inside the focused post.
        if (repeat_step((pad.buttons & SCE_CTRL_LEFT) != 0, dt, t_left)) {
            move_quote(-1);
        }
        if (repeat_step((pad.buttons & SCE_CTRL_RIGHT) != 0, dt, t_right)) {
            move_quote(1);
        }
    } else {
        if (repeat_step((pad.buttons & SCE_CTRL_LEFT) != 0, dt, t_left)) {
            move_cursor(-1, 0);
        }
        if (repeat_step((pad.buttons & SCE_CTRL_RIGHT) != 0, dt, t_right)) {
            move_cursor(1, 0);
        }
    }

    // Either stick scrolls; the stronger deflection wins.
    const float left = (static_cast<float>(pad.ly) - 128.f) / 128.f;
    const float right = (static_cast<float>(pad.ry) - 128.f) / 128.f;
    const float stick = std::fabs(left) > std::fabs(right) ? left : right;
    if (std::fabs(stick) > 0.18f) {
        app.scroll_target += stick * std::fabs(stick) * 1100.f * dt;
        app.scroll_velocity = 0.f;
    }

    // Coasting after a swipe.
    if (std::fabs(app.scroll_velocity) > 8.f) {
        app.scroll_target += app.scroll_velocity * dt;
        app.scroll_velocity *= std::exp(-3.5f * dt);
        if (app.scroll_target <= 0.f || app.scroll_target >= max_scroll()) {
            app.scroll_velocity = 0.f;
        }
    } else {
        app.scroll_velocity = 0.f;
    }

    reveal_cursor();
    clamp_scroll();

    const float diff = app.scroll_target - app.scroll;
    if (std::fabs(diff) < 0.4f) {
        app.scroll = app.scroll_target;
    } else {
        app.scroll += diff * std::min(1.f, dt * 16.f);
    }
}

} // namespace

int main(int argc, char *argv[])
{
    sceIoMkdir("ux0:/data", 0777);
    load_settings(app);
    trace("boot");
    trace("build %d (%s)", CHAN4VITA_BUILD, CHAN4VITA_BUILD_TIME);

    // The system IME dialog (sceImeDialog) needs AppUtil plus a common dialog
    // config; without it sceImeDialogInit fails with NOT_CONFIGURED.
    SceAppUtilInitParam apputil_init;
    SceAppUtilBootParam apputil_boot;
    std::memset(&apputil_init, 0, sizeof(apputil_init));
    std::memset(&apputil_boot, 0, sizeof(apputil_boot));
    sceSysmoduleLoadModule(SCE_SYSMODULE_APPUTIL);
    sceAppUtilInit(&apputil_init, &apputil_boot);
    SceCommonDialogConfigParam dialog_config;
    sceCommonDialogConfigParamInit(&dialog_config);
    int system_lang = SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &system_lang) < 0) {
        system_lang = SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
    }
    dialog_config.language = static_cast<SceSystemParamLang>(system_lang);
    int enter_button = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter_button) < 0) {
        enter_button = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
    }
    dialog_config.enterButtonAssign = static_cast<SceSystemParamEnterButtonAssign>(enter_button);
    sceCommonDialogSetConfigParam(&dialog_config);
    sceSysmoduleLoadModule(SCE_SYSMODULE_IME);

    if (vita2d_init() < 0) {
        trace("vita2d_init failed");
        sceKernelExitProcess(0);
        return 0;
    }
    vita2d_set_clear_color(RGBA8(255, 255, 238, 255)); // Yotsuba page colour
    trace("t1 gxm ok");

    trace("t2 font pending");
    if (!ui_init()) {
        trace("ui_init failed");
        sceKernelExitProcess(0);
        return 0;
    }
    trace("t3 ui ok");

    scePowerSetArmClockFrequency(444);
    trace("t4a arm clock");
    scePowerSetBusClockFrequency(222);
    trace("t4b bus clock");
    scePowerSetGpuClockFrequency(222);
    trace("t4c gpu clock");
    scePowerSetGpuXbarClockFrequency(166);
    trace("t4d gpu xbar clock");

    if (!net_system_init()) {
        trace("net init failed");
        app.error = "Network init failed";
    }
    trace("t5 net system ok");
    net().init();
    trace("t6 net object ok");

    // Random header banner: downloads in the background, falls back to the
    // cached file when the network is unreachable.
    if (!banner_start()) {
        trace("banner thread failed");
    }

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    trace("t7 input ok");

    images.start();
    trace("t8 image thread ok");
    if (!fetcher.start()) {
        app.error = "Could not start the loader thread";
    } else {
        app.loading = true;
        fetcher.request_boards(true);
    }
    trace("t9 fetch thread ok");
    trace("loop start");

    unsigned long long last_time = sceKernelGetProcessTimeWide();

    while (!g_quit) {
        const unsigned long long now = sceKernelGetProcessTimeWide();
        const float dt = std::min(0.1f, std::max(0.001f, static_cast<float>(now - last_time) / 1000000.f));
        last_time = now;

        poll_pad();
        drain_fetch_events();
        images.pump();

        // While the system IME is open it owns every button and touch. Also
        // skip this frame's input on the frame it closes, so the button that
        // confirmed/canceled the dialog does not also hit the app UI.
        bool ime_frame = false;
        if (g_ime.active()) {
            const ImeResult ime_result = g_ime.poll();
            if (ime_result == ImeResult::Done) {
                finish_ime(true);
            } else if (ime_result == ImeResult::Canceled) {
                finish_ime(false);
            }
            ime_frame = true;
        }
        if (!ime_frame && !g_ime.active()) {
            handle_input(dt, g_pad, g_pressed_buttons);
        }

        // Keep the cursor inside the list and remember which post it is on.
        if (!app.hits.empty()) {
            app.cursor = std::max(0, std::min(app.cursor, static_cast<int>(app.hits.size()) - 1));
            if (app.screen == Screen::Thread) {
                const HitTarget &hit = app.hits[static_cast<std::size_t>(app.cursor)];
                const int no = hit.kind == HitKind::Post ? hit.no : app.selected_post;
                if (no != app.selected_post) {
                    app.selected_post = no;
                    app.quote_focus = 0; // a new post starts at its first >>link
                }
            }
        }

        // The thread screen asks every frame; Fetcher keeps it to one request per
        // 10 seconds and sends If-Modified-Since. A dead (404) thread is left alone.
        if (app.screen == Screen::Thread && app.thread.no != 0 && !app.thread_dead) {
            fetcher.request_thread(app.board, app.thread.no, false);
        }

        ui_draw(app, images); // vita2d_swap_buffers() inside waits for vblank
    }

    trace("exit");
    g_ime.close();
    images.stop();
    fetcher.stop();
    images.shutdown_textures();
    ui_shutdown();
    net_system_shutdown();
    sceAppUtilShutdown();
    sceKernelExitProcess(0);
    return 0;
}
