/* Atlas: a file's time in words ("4 Jul 2026, 14:05"). Any time a file can claim:
 * one too far ahead (or behind) for the calendar says "unknown", not a crash. */
#ifndef ATLAS_TIMETEXT_H
#define ATLAS_TIMETEXT_H
#include <stdio.h>
#include <time.h>
static inline void time_text(time_t t, const char *fmt, char *out, size_t len)
{
    struct tm tm;
    if (!len) return;
    if (!localtime_r(&t, &tm) || !strftime(out, len, fmt, &tm)) snprintf(out, len, "unknown");
}
#endif
