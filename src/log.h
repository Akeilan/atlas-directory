/* Atlas: a record of what went wrong and of what was asked for that Atlas doesn't do.
 *
 * One file, ~/.local/state/atlas/report, one line per thing noticed:
 *   seconds-since-1970 TAB who TAB kind TAB what TAB detail
 * who: window, desktop, save, show, portal...; kind: CRASH, ERROR or GAP.
 * Each different thing is written once per run. `atlas --report` reads it back,
 * grouped, newest first. The Python helpers (atlas-show, atlas-portal) write the
 * same lines to the same file. Safe to call from any thread. */
#ifndef ATLAS_LOG_H
#define ATLAS_LOG_H

void log_init(const char *who);      /* opens the file and catches crashes; call first */
void log_gap(const char *what, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void log_error(const char *what, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdio.h>
int  log_unseen(int *crashes);       /* new things since the report was read or Atlas last told of them; crashes among them */
void log_mark_told(void);            /* told of them at start: don't tell again */
int  log_report(FILE *out, int all); /* atlas --report: write it out; all = also what was read before */

#endif
