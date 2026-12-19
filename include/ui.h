// Drawing and hit testing for the three screens.
#pragma once

#include <vita2d.h>

#include "app.h"

class ImageCache;

bool ui_init();
void ui_shutdown();
void ui_draw(AppState &app, ImageCache &images);

// Screen coordinates -> hit target, or nullptr.
const HitTarget *ui_find_hit(const AppState &app, float screen_x, float screen_y);

// Screen coordinates -> number of the thread post whose picture thumbnail sits
// under them, or 0 when the point is not on a picture. Used to open the image
// overlay with a tap, the same way the Square button does.
int ui_hit_thumb_at(const AppState &app, float screen_x, float screen_y);

// Header tabs of the boards screen: 0 = Favorites, 1 = All boards,
// 2 = Bookmarks, -1 when the point is not on a tab.
int ui_hit_board_tab(const AppState &app, float screen_x, float screen_y);

// Forget wrapped post text (call when the open thread changes).
void ui_clear_text_cache();
