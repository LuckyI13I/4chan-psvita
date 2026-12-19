// Random title banner from https://s.4cdn.org/image/title/ with a local cache.
//
// The download runs on its own thread (it must not block the render loop) and
// the bytes are turned into a vita2d texture by banner_pump() on the render
// thread. When the network is down the cached file from the previous run is
// shown instead, so the header never ends up empty for lack of a connection.
#pragma once

#include <vita2d.h>

// Start the worker. Call after net().init().
bool banner_start();
// Stop the worker and free the texture. Call before vita2d_fini().
void banner_stop();
// Render thread: decode downloaded bytes into a texture (cheap when idle).
void banner_pump();
// Current banner, or nullptr when nothing has loaded yet.
vita2d_texture *banner_texture();
