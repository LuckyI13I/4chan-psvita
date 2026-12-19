# chan4vita — a 4chan client for PlayStation Vita

Starter framework: VitaSDK, C++17, `vita2d` (basic 2D graphics and system PGF font),
networking via `libcurl` on top of `sceNet`/`sceSsl`. No Dear ImGui, no vitaGL,
no HTML/CSS rendering.

## Screenshots

| Boards | Catalog | Thread |
| :---: | :---: | :---: |
| <img src="screenshots/boards.jpg" width="300" alt="Board list"> | <img src="screenshots/catalog.jpg" width="300" alt="Catalog"> | <img src="screenshots/thread.jpg" width="300" alt="Thread"> |

## What already works

- Board list: `GET https://a.4cdn.org/boards.json`
- Board catalog: `GET https://a.4cdn.org/{board}/catalog.json`
- Thread: `GET https://a.4cdn.org/{board}/thread/{id}.json`
- Post cards: name, tripcode, subject, date, post number, quotes (`>>123`),
  greentext, broken links, image thumbnails (`i.4cdn.org`).
- Controls: D-pad (grid navigation: ←→↑↓, hold to repeat), analog sticks and swipe
  (with inertia), L/R — page/sort/bookmarks, `✕` open/quote, `○` back, `□` image,
  `△` refresh (catalog) / board jump (board list), `START` exit.
  Tapping a card opens/selects it.
- **Read-only** client: creating threads and posting replies from PS Vita has been
  removed completely (no compose form, captcha, 4chan Pass or file picker).
- UI: header with breadcrumbs and a loading indicator, 4×N catalog tile grid with
  large thumbnails, post cards with a thumbnail on the left and a "Replies: >>…"
  block, empty states (loading / error / empty), and a button-hint bar using
  PlayStation symbols.
- Background work: JSON and image downloads run on separate threads with 1 MB
  stacks (Vita's default pthread stack is small). The UI never blocks.

## Rate limits (mandatory)

- Every HTTP request goes through a single `RateLimiter` in `src/net.cpp`:
  **no more than 1 request per second**, from any thread.
- Thread auto-refresh: `Fetcher` never issues a new request more often than once
  every **10 seconds** and sends `If-Modified-Since` with the last `Last-Modified`.
  A `304` response does not rebuild the screen.

## Structure

```
CMakeLists.txt
include/
  app.h            application state, shared screen constants, hit targets
  banner.h         random title banner (background download + cache)
  chan_api.h       4chan API: boards, catalog, thread, image URLs
  fetch.h          background JSON fetcher + ready event queue
  font.h           FreeType text renderer (glyph atlas, wrapping)
  html_parser.h    HTML comment parser into styled text lines
  image_cache.h    background thumbnails + texture creation on the render thread
  ime.h            system IME dialog wrapper (sceImeDialog)
  json.h           minimal JSON parser
  net.h            HTTPS, rate limiter, cookie jar
  trace.h          log helper (ux0:/data/chan4vita.log)
  ui.h             drawing for the three screens, overlays and hit testing
  vita_threads.h   pthread helper with an explicit stack size
src/
  main.cpp         entry point, input, transitions, quotes, images
  net.cpp          libcurl + sceNet/sceSsl
  json.cpp
  chan_api.cpp
  html_parser.cpp
  fetch.cpp
  image_cache.cpp
  font.cpp
  banner.cpp
  ime.cpp          system Vita keyboard: UTF-8/UTF-16, EN+RU, multiline/password
  ui.cpp
scripts/
  bump_build.cmake increments build_number.txt and generates build_info.h
  package_vpk.cmake packs the VPK with the build number in param.sfo and its name
  gen_livearea.py  regenerates the LiveArea images
assets/            (optional) icons, fonts, cacert.pem, LiveArea images
```

## Building

```sh
export VITASDK=/path/to/vitasdk
export PATH=$VITASDK/bin:$PATH
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j4
```

Important: the VitaSDK path must not contain spaces or non-ASCII characters.
The SDK tools cannot handle such a path. Create a short link instead:

```sh
cmd //c mklink /J C:\vitasdk "C:\path to\vitasdk"
export VITASDK=C:\\vitasdk
```

If `make` from VitaSDK does not start (missing `msys-2.0.dll`), build with Ninja:

```sh
pip install ninja
cmake .. -G Ninja -DCMAKE_MAKE_PROGRAM=$(which ninja) -DCMAKE_BUILD_TYPE=Release
cmake --build .
```

Result: `chan4vita_v1.00_bN.vpk` (the icon `assets/icon0.png` goes into `sce_sys/`),
where `N` is the build number; it is also written to the `BUILD` field inside
`sce_sys/param.sfo`. A copy with the fixed name `chan4vita.vpk` is placed next to it.

The build number is stored in `build_number.txt` and incremented on every
`cmake --build` (`scripts/bump_build.cmake`), even when no sources changed.
Generating `param.sfo` and packing the VPK with the number in its name happen at
build time (`scripts/package_vpk.cmake`). Version — `1.00` (`APP_VER` `01.00`),
TITLEID — `CHAN00004`. The app itself does not display the build number (it is
only written to the log `ux0:/data/chan4vita.log`).

The project needs `vita2d` and `curl` from VitaSDK (`vdpm vita2d`, `vdpm curl`).

## TLS

Libcurl on Vita verifies certificates through a file. Put a CA bundle at
`assets/cacert.pem`; CMake packs it as `app0:/cacert.pem`.
If the file is missing, `src/net.cpp` disables TLS verification (debug only —
the client is vulnerable to MITM). The bundle is required for proper operation:

```sh
curl -L https://curl.se/ca/cacert.pem -o assets/cacert.pem
```

## Read-only

Posting (new threads, replies, captcha, 4chan Pass, file attachments, Cloudflare
cookies) has been removed from the client: `src/post.cpp`, `include/post.h` and
`scripts/fetch_cf_cookie.py` were deleted, and the compose form, captcha,
Pass login and file picker were cut out of `main.cpp`/`ui.cpp`/`app.h`.
The application only reads boards, catalogs and threads.

Text input through the system Vita keyboard (`sceImeDialog`,
`include/ime.h`/`src/ime.cpp`) remains only for the board jump: `main` calls
`sceAppUtilInit`, configures `SceCommonDialogConfigParam` (language and enter
button from system settings) and loads `SCE_SYSMODULE_IME`, while `ui_draw` calls
`vita2d_common_dialog_update()` between `vita2d_end_drawing()` and
`vita2d_swap_buffers()`. While the IME is open, application input is not processed.

## Deliberate simplifications

- Post text is word-wrapped and cached per thread; the cache is cleared when the
  thread/screen changes (`ui_clear_text_cache`).
- Thumbnails: only 4chan's built-in JPEG thumbnails (`{tim}s.jpg`), no WebM.
- Scrolling: smooth interpolation from `scroll` to `scroll_target`.
- Thumbnails (`i.4cdn.org`) use a separate limiter (350 ms between requests,
  `Net::image_rate`); the JSON API remains strictly 1 request/second. Only the
  cards visible on screen are loaded.

## Changelog

- Added a build counter (`scripts/bump_build.cmake`): the number increments on
  every `cmake --build` and goes into the VPK name (`chan4vita_v1.00_bN.vpk`) and
  the `BUILD` field of `param.sfo`; packaging moved to build time
  (`scripts/package_vpk.cmake`). The number is not shown in the app itself.
- TITLEID changed to `CHAN00004`; release version is `1.00` (`APP_VER` `01.00`).
- The client became read-only: the ability to create threads and post replies from
  PS Vita was removed completely (compose form, captcha, 4chan Pass, attachments,
  file picker, `src/post.cpp`, `include/post.h`, `scripts/fetch_cf_cookie.py`).
  Reply/posting hints and buttons were removed from the footer and input handling.
- Re-entering a board/thread showed an empty screen forever: a forced request sent
  `If-Modified-Since`, got `304`, and the screen had already been cleared. Forced
  requests are now always full, and `304` clears the "loading…" state.
- Thumbnails did not load: `tim` (~1.7·10¹⁵) does not fit in `int`, so the URL was
  wrong → 404. It is 64-bit now.
- After 64 images the rest never loaded; now there is an LRU cache (96 textures)
  and only visible cards are loaded, with new requests served first.
- Stick/swipe scrolling snapped back to the selected card; auto-scroll now happens
  only after D-pad input. Added left/right in the grid and snapping the cursor into
  view.
- System keyboard (`□`) did not show: `vita2d_common_dialog_update()` was missing.
- Blank lines between paragraphs disappeared; `</a>` inside greentext reset the color.
- `int` overflow in the catalog line-wrap cache key.
- Responses from an old thread/board could overwrite the current screen.
- Dead threads (404) are no longer polled every 10 seconds.
- Removed the 5-second "checkpoints" at startup and an extra
  `sceDisplayWaitVblankStart()` (which limited the app to 30 fps).
- Added `assets/cacert.pem` (TLS verification is now enabled automatically).
- Endless loop with no exit: `START` now quits the application.
- Drawing every post each frame → only visible ones; long-thread layout is done in
  slices.
- Blurry/flickering text while scrolling: text, rectangles and scroll coordinates
  are rounded to whole pixels, card column boundaries are strict (subject/metadata
  and R:/I: counters are truncated with "…"). Glyphs in the font atlas no longer
  "stick" together.
- HTML entities (`&amp;`, `&quot;`, `&#039;`, …) are decoded in subjects, names,
  capcodes, filenames and board titles.
- Button symbols are drawn from `assets/PLAYB___.TTF` (`app0:/psbuttons.ttf`)
  directly in the hints: uppercase `X/C/S/T` map to cross/circle/square/triangle,
  lowercase map to geometric variants, `1..8` map to arrows. Symbols are drawn
  without a frame and in the normal text color; `Select` has no glyph in the font.
  Without the font file, vector shapes are used instead.
- One logo across all screens: the `4chanicon1-1.png` clover plus an Arial Bold
  "4chan" wordmark with an aligned baseline. The image with baked-in text
  (`4chanlogo3-1.png` → `logo.png`) is no longer used and is not packed into the VPK.
- The random banner `s.4cdn.org/image/title/{0..260}.jpg|png` is now the first item
  in the list: centered, scrolls with the list, shown on both the board list and
  inside a board/thread; removed from the header. It is downloaded in the
  background, cached in `ux0:/data/banner.cache`, and falls back to the cache on
  network errors.
- Header tabs of the main screen (`Favorites` / `All boards` / `Bookmarks`) can be
  switched by tapping the screen, just like `L`/`R`.
- Text rendering moved from `vita2d_font` to a custom FreeType renderer
  (`src/font.cpp`): glyphs are rasterized at the exact size with point sampling,
  1 px padding and integer coordinates — no more "smearing" and neighboring-glyph
  artifacts from vita2d's single 512×512 atlas.
- Comment lines no longer overlap: line height comes from real font metrics
  instead of the pixel size, and literal `\n`/`\r` in text are treated as line
  breaks just like `<br>`.
- The date in a post/quote header is pinned to the right edge of the card and no
  longer overflows the screen.
- Fullscreen image viewer: zoom 1.0–4.0 in 0.5 steps (`△`/`□` or `L`/`R`), pan with
  stick/D-pad, touch drag and two-finger pinch; clipped to the frame and pan bounded
  by the image edges. Tapping a thumbnail in a post opens the image, same as `□`.
- The bottom hint bar is drawn above open overlays (photo, quote), so hints are not
  dimmed and do not go under the overlay.
- Removed the `+ New thread` and `R Refresh` buttons from the catalog header; the
  `Refresh` hint moved to the bottom bar.
- The board-list background is `assets/BG.png` (960×544) in the light theme and a
  solid dark page color in the `Tomorrow night` theme; board/thread pages get a
  soft vignette at the top/bottom (does not interfere with reading or taps).
- Catalog pagination of 20 threads per page (`kCatalogPageSize`) and thread
  pagination of 20 comments per page (`kThreadPageSize`): a page shows exactly its
  slice, and the "Prev / numbers / Next" block at the end of the list switches it
  (cursor and scroll reset; when returning from a thread the catalog page is
  preserved). Changing the sort order returns to page 1.
- "Prev/Next" arrows in pagination are drawn with PS font symbols and enlarged to
  24 px.
- The board list screen does not draw the pagination block at all.
- The board loading indicator ("Loading boards..." with a spinner) is placed below
  the category tabs so it does not cover board rows.
- The system keyboard was fully replaced: `sceImeDialog`/`src/ime.cpp` were removed
  and a custom `ScreenKeyboard` component (`include/keyboard.h`,
  `src/keyboard.cpp`) was written on `vita2d` in the spirit of VitaPlane — a 4-row
  key grid, highlighted key, letter/digit/symbol layers, Shift/Caps, Backspace,
  Space, Return for multiline input, Done/Cancel, text preview with cursor, D-pad +
  `×/□/△/Start/○/L` controls and direct key taps.
- Added a full posting modal for replies and new threads: Name, Subject, Comment,
  attachment from `ux0:/` (a mini directory picker over `sceIoDopen`/`sceIoDread`),
  and a captcha block with image/challenge/answer. Captcha requests and
  `multipart/form-data` submission run on background threads; errors are shown
  inside the posting window, typed text is preserved, the captcha is re-requested
  after an error, and the thread or catalog refreshes after success.
- 4chan session cookies and optional 4chan Pass are sent by `net()` in both request
  types (captcha and post); there are no blocking calls on the UI thread.
- The PS Vita system keyboard was brought back: the custom `ScreenKeyboard` was
  removed and all text fields (board jump, Name, Subject, Comment, captcha answer,
  Pass token/PIN) are edited through `sceImeDialog` (`src/ime.cpp`). To launch the
  IME, `sceAppUtilInit`, `SceCommonDialogConfigParam` and `SCE_SYSMODULE_IME` were
  added; the system dialog frame is output via `vita2d_common_dialog_update()`
  between `end_drawing()` and `swap_buffers()`.
- Captcha loading moved to the current 4chan flow (`ext=1`, `extTask`, PNG/JPEG from
  `s.4cdn.org`, answer normalized to `[a-z0-9]`). Because `sys.4chan.org/captcha` is
  behind Cloudflare Managed Challenge and native HTTP gets `HTTP 403` (the JS
  challenge cannot be solved), a clear message and a hint about 4chan Pass are shown
  on 403.
- Added 4chan Pass login from the posting window (`L`): token and PIN are entered
  via IME, `pass_id` is saved to `ux0:/data/4chan_pass.txt` and restored at startup;
  with an active Pass, no captcha is requested or required for posting.
- Fixed tap-to-select in the posting window: hit codes 1..4 are now converted to
  fields 0..3 (Name/Subject/Comment/Captcha).
- Captcha works through Cloudflare again without a browser on Vita: importing
  `cf_clearance` + `User-Agent` from `ux0:/data/4chan_cf.txt` (script
  `scripts/fetch_cf_cookie.py`), automatic POST `mcl=0` for the Spur MCL stub page,
  parsing and drawing of the legacy slider `tasks` (target icon + 300×80 candidates,
  `←/→` selection, `×` confirmation, answer joined from 0-based indices). Shows the
  `pcd` cooldown with seconds; default UA updated to Chrome 158.
