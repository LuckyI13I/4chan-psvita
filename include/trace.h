// Minimal log to a file. The console has no console window, so a crash leaves
// no message. Each call appends one line to ux0:/data/chan4vita.log.
#pragma once

void trace(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
