/* actions.c: filling a Nemo action's Exec line in. Whatever a file is called,
 * the command gets the name back as it is: also when the %-code is inside the
 * script of "sh -c '...'", inside quotes of that script's own, or with Quote=.
 * Each filled-in line is run (only printf, through sh where the line says so),
 * in a temp folder, and what it prints is checked; nothing else is started. */
#define _GNU_SOURCE
#include "../src/actions.c"
#include "../src/pathname.h"
#include "check.h"
#include <limits.h>
#include <sys/stat.h>

/* actions.c reports to Atlas's own report file: not here */
void log_error(const char *what, const char *fmt, ...) { (void)what; (void)fmt; }
void log_gap(const char *what, const char *fmt, ...) { (void)what; (void)fmt; }

static char dir[PATH_MAX];

static char *fill(const char *exec, const char *quote, char *const *paths, int n)
{
    Action a = {0};
    a.exec = (char *)exec; a.quote = (char *)quote;
    script_word = find_script_word(exec);
    char *r = expand(&a, exec, paths, n, dir, 0);
    script_word = -1;
    return r;
}

/* fill it in, run it, and see that it printed want; and that nothing a name says was run */
static void try(const char *exec, const char *quote, char *const *paths, int n, const char *want)
{
    char *cmd = fill(exec, quote, paths, n), **argv = NULL, *out = NULL, mark[PATH_MAX];
    CHECK(cmd != NULL);
    if (!cmd) return;
    int st = -1;
    if (!g_shell_parse_argv(cmd, NULL, &argv, NULL)) { CHECK(!"filled-in line parses"); fprintf(stderr, "  line: %s\n", cmd); g_free(cmd); return; }
    CHECK(g_spawn_sync(dir, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, &st, NULL));
    int same = out && !strcmp(out, want);
    CHECK(same);
    if (!same) fprintf(stderr, "  exec: %s\n  line: %s\n  want: %s\n  got:  %s\n", exec, cmd, want, out ? out : "(null)");
    snprintf(mark, sizeof mark, "%s/PWNED", dir);
    struct stat sb;
    CHECK(lstat(mark, &sb) != 0);
    unlink(mark);
    g_free(out); g_strfreev(argv); g_free(cmd);
}

static const char *names[] = {
    "plain.txt", "two words.txt", "it's.txt", "say \"hi\".txt", "$(touch PWNED).txt", "`touch PWNED`.txt",
    "$HOME.txt", "back\\slash.txt", "semi;colon&.txt", "new\nline.txt", "-dash.txt", "*.txt", "%F.txt",
    "end\\", "'\"'\"", "$'x'", "!x", "a'b\"c$d`e\\f",
};

int main(void)
{
    CHECK(check_tmpdir(dir, sizeof dir) != NULL);
    int nn = sizeof names / sizeof *names;
    char *paths[64], want[8192];

    /* a script's arguments: names from the folder, whole names only (SR-66) */
    CHECK_STR(path_in_folder("/a/src", "/a/src/x.c"), "x.c");
    CHECK_STR(path_in_folder("/a/src", "/a/src/sub/x.c"), "sub/x.c");
    CHECK(path_in_folder("/a/src", "/a/src2/x.c") == NULL);      /* a folder whose name starts the same */
    CHECK(path_in_folder("/a/src", "/a/srcx") == NULL);
    CHECK(path_in_folder("/a/src", "/a/src") == NULL);           /* the folder itself */
    CHECK(path_in_folder("/a/src", "/a/sr") == NULL);
    CHECK(path_in_folder("/a/src", "/a/src/") == NULL);
    CHECK_STR(path_in_folder("/", "/etc"), "etc");
    CHECK(path_in_folder("/", "/") == NULL);
    CHECK(path_in_folder("", "/etc") == NULL);

    /* where the script word is */
    CHECK_EQ(find_script_word("sh -c 'x'"), 2);
    CHECK_EQ(find_script_word("/bin/bash -lc \"x\" y"), 2);
    CHECK_EQ(find_script_word("env FOO=1 sh -c x"), 4);
    CHECK_EQ(find_script_word("xterm -e sh -c 'x %F'"), 4);
    CHECK_EQ(find_script_word("gedit %F"), -1);
    CHECK_EQ(find_script_word("gedit -c %F"), -1);             /* not a shell */
    CHECK_EQ(find_script_word("sh script.sh %F"), -1);         /* a script file: no second reading */
    CHECK_EQ(find_script_word("sh -c 'unclosed"), -2);

    for (int k = 0; k < nn; k++) {
        paths[0] = g_build_filename(dir, names[k], NULL);
        const char *b = names[k];
        snprintf(want, sizeof want, "[%s]\n", paths[0]);
        try("printf \"[%s]\\n\" %F", NULL, paths, 1, want);
        try("printf '[%s]\\n' %F", NULL, paths, 1, want);
        try("printf \"[%s]\\n\" \"%F\"", NULL, paths, 1, want);
        try("sh -c \"printf '[%s]\\n' %F\"", NULL, paths, 1, want);
        try("sh -c 'printf \"[%s]\\n\" %F'", NULL, paths, 1, want);
        try("sh -c \"printf '[%s]\\n' \\\"%F\\\"\"", NULL, paths, 1, want);   /* in the script's own "..." */
        try("sh -c \"printf '[%s]\\n' '%F'\"", NULL, paths, 1, want);         /* in the script's own '...' */
        try("sh -c 'printf \"[%s]\\n\" \"%F\"'", NULL, paths, 1, want);
        try("sh -c 'printf \"[%s]\\n\" '%F", NULL, paths, 1, want);           /* outside quotes, still the script */
        try("sh -c 'printf \"[%s]\\n\" '\"%F\"", NULL, paths, 1, want);
        try("/bin/bash -c \"printf '[%s]\\n' %F\"", NULL, paths, 1, want);
        try("env LC_ALL=C sh -c \"printf '[%s]\\n' %F\"", NULL, paths, 1, want);
        try("sh -c 'printf \"[%s]\\n\" \"$1\"' sh %F", NULL, paths, 1, want); /* the names as arguments: as they are */
        try("sh -c 'printf \"[%s]\\n\" %F'", "double", paths, 1, want);       /* Quote= inside quotes of the line's own */
        try("sh -c \"printf '[%s]\\n' %F\"", "single", paths, 1, want);
        try("printf '[%s]\\n' %F", "double", paths, 1, want);
        snprintf(want, sizeof want, "[%s]\n", b);
        try("sh -c \"printf '[%s]\\n' %f\"", NULL, paths, 1, want);
        try("sh -c \"printf '[%s]\\n' \\\"%N\\\"\"", NULL, paths, 1, want);
        try("sh -c 'printf \"[%s]\\n\" \"%f\"'", NULL, paths, 1, want);
        snprintf(want, sizeof want, "[%s]\n", dir);
        try("sh -c \"printf '[%s]\\n' '%P'\"", NULL, paths, 1, want);
        g_free(paths[0]);
    }

    /* all of them at once: separate words where %F stands alone, one where it's in quotes */
    GString *each = g_string_new(NULL), *joined = g_string_new("[");
    for (int k = 0; k < nn; k++) {
        paths[k] = g_build_filename(dir, names[k], NULL);
        g_string_append_printf(each, "[%s]\n", paths[k]);
        if (k) g_string_append_c(joined, ' ');
        g_string_append(joined, paths[k]);
    }
    g_string_append(joined, "]\n");
    try("printf '[%s]\\n' %F", NULL, paths, nn, each->str);
    try("sh -c \"printf '[%s]\\n' %F\"", NULL, paths, nn, each->str);
    try("sh -c 'printf \"[%s]\\n\" %F'", NULL, paths, nn, each->str);
    try("sh -c 'printf \"[%s]\\n\" %F'", "double", paths, nn, each->str);
    try("sh -c \"printf '[%s]\\n' \\\"%F\\\"\"", NULL, paths, nn, joined->str);
    try("sh -c \"printf '[%s]\\n' '%F'\"", NULL, paths, nn, joined->str);
    try("printf '[%s]\\n' \"%F\"", NULL, paths, nn, joined->str);
    for (int k = 0; k < nn; k++) g_free(paths[k]);
    g_string_free(each, TRUE); g_string_free(joined, TRUE);

    /* a backslash in the script just before the value would take its first character: not run */
    paths[0] = g_build_filename(dir, "$(touch PWNED)", NULL);
    char *c = fill("sh -c 'echo \\%F'", NULL, paths, 1);
    CHECK(c == NULL);
    g_free(c);
    /* "%%" stays a %, and a code not known stays as it is */
    c = fill("printf %% %s %F", NULL, paths, 1);
    CHECK(c && g_str_has_prefix(c, "printf % %s "));
    g_free(c);
    g_free(paths[0]);

    check_rmtree(dir);
    return check_done("actions");
}
