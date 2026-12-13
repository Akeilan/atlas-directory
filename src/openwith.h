/* "Open with…": the programs that can open some files, and starting one */
#pragma once
#include <stddef.h>

int  ow_load(char **paths, int n);        /* the programs for these files; returns how many */
int  ow_find(const char *words);          /* every program whose name has these words in it */
int  ow_count(void);
const char *ow_name(int k);
int  ow_usual(int k);                     /* the one these files open with now */
const char *ow_kind(void);                /* "PDF document", or NULL when the files differ */
/* start program k on the files; usual: from now on files of this kind open with it.
 * Writes what happened into msg. Returns 0 when it started. */
int  ow_launch(int k, char **paths, int n, int usual, char *msg, size_t len);
void ow_spawn(char *const argv[]);        /* start a program and forget it (no zombies left) */
