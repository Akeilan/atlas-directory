/* timetext.h: a file's time in words, whatever time the file claims. A time too
 * far ahead (or behind) for the calendar is "unknown", never a crash (SR-66). */
#define _GNU_SOURCE
#include "../src/timetext.h"
#include "check.h"
#include <stdint.h>
#include <stdlib.h>

int main(void)
{
    setenv("TZ", "UTC", 1);
    tzset();
    char w[64];
    const char *f = "%-d %b %Y, %H:%M";
    time_text(0, f, w, sizeof w);
    CHECK_STR(w, "1 Jan 1970, 00:00");
    time_text((time_t)1798761600, f, w, sizeof w);           /* 1 Jan 2027 */
    CHECK_STR(w, "1 Jan 2027, 00:00");
    time_text((time_t)253402300799LL, f, w, sizeof w);       /* the last second of 9999 */
    CHECK_STR(w, "31 Dec 9999, 23:59");
    time_text((time_t)9000000000000LL, f, w, sizeof w);      /* the year 287,000 or so: still a date */
    CHECK(strstr(w, " 28716") != NULL);
    CHECK(strcmp(w, "unknown"));
    time_text((time_t)INT64_MAX, f, w, sizeof w);            /* past any calendar */
    CHECK_STR(w, "unknown");
    time_text((time_t)(INT64_MAX / 2), f, w, sizeof w);
    CHECK_STR(w, "unknown");
    time_text((time_t)INT64_MIN, f, w, sizeof w);
    CHECK_STR(w, "unknown");
    time_text((time_t)-1, f, w, sizeof w);                   /* just before 1970 */
    CHECK_STR(w, "31 Dec 1969, 23:59");
    char tiny[4];
    time_text((time_t)1798761600, f, tiny, sizeof tiny);     /* too small for it: cut short, never past the end */
    CHECK(strlen(tiny) < sizeof tiny);
    time_text((time_t)1798761600, "%Y-%m-%d %H:%M", w, sizeof w);
    CHECK_STR(w, "2027-01-01 00:00");
    return check_done("when");
}
