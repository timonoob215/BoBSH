/* minishell - a shell written from scratch, to learn how shells work.
   (BoBSH itself now uses real bash, for all of bash's features: see bobsh.c.
   This one is kept because it shows every step a shell does.)

   Build:   gcc -O2 -Wall -Ibobos-commands -o minishell minishell.c
   Try it:  ./minishell

   What it does, step by step, for every line you type:
     1. READ    the line, with arrows, history and Tab (read_line)
     2. LEX     cut it into words and operators like | > && (lex).
                Quotes, \, $VAR, $(command), ~ and wildcards are handled here.
     3. PARSE   group the words into commands, pipelines and lists (parse)
     4. RUN     start the programs with fork + exec, connect pipes and
                redirections, and wait for them (run_pipeline)

   Not included (use bash for those): if / for / while scripting, functions.
   Comments are written for learning: read it top to bottom. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <pwd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <termios.h>
#include "face.h"                      /* BoB's face, shared with BoBOS */

#define MAX_LINE   8192
#define MAX_TOKENS 512
#define MAX_CMDS   32                  /* commands in one pipeline: a | b | c */
#define MAX_JOBS   32

#define GREEN  "\001\033[1;32m\002"    /* \001 \002 mark "invisible" parts */
#define BLUE   "\001\033[1;34m\002"    /* of the prompt (colors), so the */
#define RED    "\001\033[1;31m\002"    /* line editor can tell how wide it is */
#define RESET  "\001\033[0m\002"

static int last_status = 0;            /* $? : how the last command ended */
static int interactive = 0;            /* typing in a terminal (not a script) */
static pid_t shell_pgid;               /* our "process group" (see job control) */
static struct termios shell_tmodes;    /* the terminal settings we like */
static char **script_args;             /* $0 $1 ... when running a script */
static int nscript_args;
static char history_file[1024];

static int run_line(const char *line);  /* (run_line is at the end) */


/* =====================================================================
   1. READ: line editing, history and Tab completion
   Normally the terminal (the kernel's "tty") collects a whole line and
   only gives it to us after Enter. To react to Tab and the arrows we
   switch it to "raw" mode while you type, get every key one at a time,
   and draw the line ourselves. (Same idea as myshell in BoBOS.)
   ===================================================================== */

static const char *builtins[] = { "cd", "exit", "export", "unset", "alias", "unalias",
    "history", "source", "jobs", "fg", "bg", "help", "bob", NULL };

#define MAX_HISTORY 1000
static char *history[MAX_HISTORY];
static int nhistory = 0;

static void add_history(const char *line, int save) {
    if (line[0] == '\0' || line[0] == ' ') return;      /* " cmd" = keep it secret */
    if (nhistory > 0 && strcmp(history[nhistory - 1], line) == 0) return;
    if (nhistory == MAX_HISTORY) {
        free(history[0]);
        memmove(history, history + 1, sizeof(char *) * (MAX_HISTORY - 1));
        nhistory--;
    }
    history[nhistory++] = strdup(line);
    if (save && history_file[0]) {                     /* also add it to ~/.bobsh_history */
        FILE *f = fopen(history_file, "a");
        if (f) { fprintf(f, "%s\n", line); fclose(f); }
    }
}

static void load_history(void) {
    FILE *f = fopen(history_file, "r");
    if (!f) return;
    char line[MAX_LINE];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        add_history(line, 0);
    }
    fclose(f);
}

enum { K_UP = 1000, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_DEL };

static int read_key(void) {
    unsigned char c;
    if (read(STDIN_FILENO, &c, 1) != 1) return -1;
    if (c != 27) return c;
    /* ESC [ A = up arrow, ESC [ 3 ~ = Delete... wait at most 0.1 s for the rest */
    struct termios t;
    tcgetattr(STDIN_FILENO, &t);
    t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 1;
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
    unsigned char s[3];
    int key = 27;
    if (read(STDIN_FILENO, &s[0], 1) == 1 && read(STDIN_FILENO, &s[1], 1) == 1 &&
        (s[0] == '[' || s[0] == 'O')) {
        if (s[1] == 'A') key = K_UP;
        if (s[1] == 'B') key = K_DOWN;
        if (s[1] == 'C') key = K_RIGHT;
        if (s[1] == 'D') key = K_LEFT;
        if (s[1] == 'H') key = K_HOME;
        if (s[1] == 'F') key = K_END;
        if (s[1] >= '0' && s[1] <= '9' && read(STDIN_FILENO, &s[2], 1) == 1 && s[2] == '~') {
            if (s[1] == '1' || s[1] == '7') key = K_HOME;
            if (s[1] == '4' || s[1] == '8') key = K_END;
            if (s[1] == '3') key = K_DEL;
        }
    }
    t.c_cc[VMIN] = 1; t.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
    return key;
}

/* UTF-8: letters like ñ or á are 2 bytes. Bytes 0x80-0xBF are the
   "continuation" bytes; the cursor must jump over them, not land inside. */
static int is_cont(unsigned char c) { return (c & 0xC0) == 0x80; }

/* how many characters (not bytes) are in s[0..n) */
static int char_count(const char *s, int n) {
    int c = 0;
    for (int i = 0; i < n; i++) if (!is_cont((unsigned char)s[i])) c++;
    return c;
}

/* ---- Tab completion ---- */
#define MAX_MATCHES 4096
static char *matches[MAX_MATCHES];
static int nmatches = 0;

static void add_match(const char *name) {
    for (int i = 0; i < nmatches; i++)
        if (strcmp(matches[i], name) == 0) return;
    if (nmatches < MAX_MATCHES) matches[nmatches++] = strdup(name);
}

static int cmp_str(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static int is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* Commands: builtins + every program in the PATH folders */
static void find_commands(const char *prefix) {
    int pl = strlen(prefix);
    for (int i = 0; builtins[i]; i++)
        if (strncmp(builtins[i], prefix, pl) == 0) add_match(builtins[i]);
    const char *env = getenv("PATH");
    char path[4096];
    snprintf(path, sizeof path, "%s", env ? env : "/usr/local/bin:/usr/bin:/bin");
    char *save = NULL;
    for (char *dir = strtok_r(path, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        DIR *d = opendir(dir);
        if (!d) continue;
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.' || strncmp(e->d_name, prefix, pl) != 0) continue;
            char full[4352];
            snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
            if (access(full, X_OK) == 0 && !is_dir(full)) add_match(e->d_name);
        }
        closedir(d);
    }
}

/* Files: everything in a folder that starts with what you typed. Folders get '/'.
   "src/my" -> look in "src/" for names starting with "my"; "~/" works too. */
static void find_files(const char *word, int dirs_only) {
    char dir[2048];
    const char *prefix;
    const char *slash = strrchr(word, '/');
    if (slash) {
        if (word[0] == '~') {
            const char *home = getenv("HOME");
            snprintf(dir, sizeof dir, "%s%.*s", home ? home : "", (int)(slash - word), word + 1);
            strcat(dir, "/");
        } else {
            snprintf(dir, sizeof dir, "%.*s", (int)(slash - word + 1), word);
        }
        prefix = slash + 1;
    } else {
        snprintf(dir, sizeof dir, "./");
        prefix = word;
    }
    int pl = strlen(prefix);
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (e->d_name[0] == '.' && prefix[0] != '.') continue;   /* hidden only if asked */
        if (strncmp(e->d_name, prefix, pl) != 0) continue;
        char full[4352], name[600];
        snprintf(full, sizeof full, "%s%s", dir, e->d_name);
        int isdir = is_dir(full);
        if (dirs_only && !isdir) continue;
        snprintf(name, sizeof name, "%s%s", e->d_name, isdir ? "/" : "");
        add_match(name);
    }
    closedir(d);
}

/* Show the matches in columns, like bash does on the second Tab */
static void list_matches(void) {
    int width = 80, longest = 0;
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) width = ws.ws_col;
    for (int i = 0; i < nmatches; i++) {
        int l = strlen(matches[i]);
        if (l > longest) longest = l;
    }
    int colw = longest + 2, cols = width / colw;
    if (cols < 1) cols = 1;
    int rows = (nmatches + cols - 1) / cols;
    printf("\r\n");
    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            int i = c * rows + r;
            if (i < nmatches) printf("%-*s", colw, matches[i]);
        }
        printf("\r\n");
    }
}

/* Called when you press Tab. Returns 1 if it listed matches (prompt must be redrawn). */
static int complete(char *buf, int *len, int *pos, int size, int second_tab) {
    int start = *pos;                                  /* the word the cursor is in */
    while (start > 0 && buf[start - 1] != ' ' && !strchr("|;&<>", buf[start - 1])) start--;
    char word[1024];
    snprintf(word, sizeof word, "%.*s", *pos - start, buf + start);

    /* first word of a command -> a command name; after that -> a file */
    int first_word = 1;
    for (int i = start - 1; i >= 0; i--) {
        if (strchr("|;&", buf[i])) break;
        if (buf[i] != ' ') { first_word = 0; break; }
    }
    for (int i = 0; i < nmatches; i++) free(matches[i]);
    nmatches = 0;
    if (first_word && !strchr(word, '/')) find_commands(word);
    else find_files(word, strncmp(buf, "cd ", 3) == 0);

    if (nmatches == 0) { printf("\a"); return 0; }    /* beep: nothing fits */
    qsort(matches, nmatches, sizeof(char *), cmp_str);

    const char *slash = (first_word && !strchr(word, '/')) ? NULL : strrchr(word, '/');
    int typed = strlen(slash ? slash + 1 : word);
    int common = strlen(matches[0]);                    /* start ALL matches share */
    for (int i = 1; i < nmatches; i++) {
        int j = 0;
        while (j < common && matches[i][j] == matches[0][j]) j++;
        common = j;
    }
    char add[600];
    snprintf(add, sizeof add, "%.*s", common - typed, matches[0] + typed);
    if (nmatches == 1) {
        int l = strlen(add);
        if (l == 0 || add[l - 1] != '/') strcat(add, " ");
    }
    int al = strlen(add);
    if (al > 0 && *len + al < size - 1) {
        memmove(buf + *pos + al, buf + *pos, *len - *pos + 1);
        memcpy(buf + *pos, add, al);
        *len += al;
        *pos += al;
        return 0;
    }
    if (nmatches > 1) {
        if (second_tab) { list_matches(); return 1; }
        printf("\a");
    }
    return 0;
}

/* print the prompt without the \001 \002 markers */
static void put_prompt(const char *p) {
    for (; *p; p++) if (*p != '\001' && *p != '\002') putchar(*p);
}

/* Read one line with editing. Returns 0 at Ctrl+D on an empty line. */
static int read_line(const char *prompt, char *buf, int size) {
    struct termios old, raw;
    if (!interactive || tcgetattr(STDIN_FILENO, &old) != 0) {   /* not a terminal */
        if (!fgets(buf, size, stdin)) return 0;
        buf[strcspn(buf, "\n")] = 0;
        return 1;
    }
    raw = old;
    raw.c_iflag &= ~(ICRNL | IXON);
    raw.c_lflag &= ~(ICANON | ECHO | ISIG);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);

    int len = 0, pos = 0, hist = nhistory, last_tab = 0, result = 1;
    char saved[MAX_LINE] = "";
    buf[0] = '\0';
    while (1) {
        /* redraw: start of line, prompt + text, clear the rest, cursor back */
        putchar('\r');
        put_prompt(prompt);
        printf("%s\033[K", buf);
        int back = char_count(buf + pos, len - pos);
        if (back > 0) printf("\033[%dD", back);
        fflush(stdout);

        int k = read_key();
        int tab = (k == '\t');
        if (k == -1) { result = 0; break; }
        if (k == '\r' || k == '\n') break;
        if (k == 4 && len == 0) { result = 0; break; }          /* Ctrl+D: leave */
        if (k == 3) {                                          /* Ctrl+C: drop the line */
            printf("^C\r\n");
            len = pos = 0; buf[0] = '\0'; hist = nhistory;
        } else if (tab) {
            if (complete(buf, &len, &pos, size, last_tab)) { /* redrawn next round */ }
        } else if ((k == 127 || k == 8) && pos > 0) {          /* Backspace (whole letter) */
            int s = pos - 1;
            while (s > 0 && is_cont((unsigned char)buf[s])) s--;
            memmove(buf + s, buf + pos, len - pos + 1);
            len -= pos - s; pos = s;
        } else if ((k == K_DEL || k == 4) && pos < len) {      /* Delete */
            int e = pos + 1;
            while (e < len && is_cont((unsigned char)buf[e])) e++;
            memmove(buf + pos, buf + e, len - e + 1);
            len -= e - pos;
        } else if (k == K_LEFT && pos > 0) {
            do pos--; while (pos > 0 && is_cont((unsigned char)buf[pos]));
        } else if (k == K_RIGHT && pos < len) {
            do pos++; while (pos < len && is_cont((unsigned char)buf[pos]));
        } else if (k == K_HOME || k == 1) pos = 0;               /* Ctrl+A */
        else if (k == K_END || k == 5) pos = len;                /* Ctrl+E */
        else if (k == 21) {                                    /* Ctrl+U: delete to start */
            memmove(buf, buf + pos, len - pos + 1);
            len -= pos; pos = 0;
        } else if (k == 11) {                                  /* Ctrl+K: delete to end */
            buf[pos] = 0; len = pos;
        } else if (k == 23) {                                  /* Ctrl+W: delete a word */
            int s = pos;
            while (s > 0 && buf[s - 1] == ' ') s--;
            while (s > 0 && buf[s - 1] != ' ') s--;
            memmove(buf + s, buf + pos, len - pos + 1);
            len -= pos - s; pos = s;
        } else if (k == 12) {                                  /* Ctrl+L: clear screen */
            printf("\033[2J\033[H");
        } else if (k == K_UP && hist > 0) {                    /* older command */
            if (hist == nhistory) snprintf(saved, sizeof saved, "%s", buf);
            hist--;
            snprintf(buf, size, "%s", history[hist]);
            len = pos = strlen(buf);
        } else if (k == K_DOWN && hist < nhistory) {           /* newer command */
            hist++;
            snprintf(buf, size, "%s", hist == nhistory ? saved : history[hist]);
            len = pos = strlen(buf);
        } else if ((k >= 32 && k < 127) || (k >= 0xC0 && k < 0xF8)) {   /* a letter */
            /* UTF-8: the first byte says how many follow (110xxxxx: 1 more,
               1110xxxx: 2, 11110xxx: 3). Read the whole letter before drawing. */
            unsigned char ch[4] = { (unsigned char)k };
            int nb = k < 0x80 ? 1 : k < 0xE0 ? 2 : k < 0xF0 ? 3 : 4;
            for (int b = 1; b < nb; b++)
                if (read(STDIN_FILENO, &ch[b], 1) != 1 || !is_cont(ch[b])) { nb = 0; break; }
            if (nb > 0 && len + nb < size - 1) {
                memmove(buf + pos + nb, buf + pos, len - pos + 1);
                memcpy(buf + pos, ch, nb);
                pos += nb;
                len += nb;
            }
        }
        last_tab = tab;
    }
    printf("\r\n");
    fflush(stdout);
    tcsetattr(STDIN_FILENO, TCSANOW, &old);
    if (result) add_history(buf, 1);
    return result;
}


/* =====================================================================
   2. LEX: cut the line into tokens (words and operators)
   While cutting, we also do the "expansions":
     'single quotes'   everything inside is taken as it is
     "double quotes"   spaces stay, but $VAR and $(...) still work
     \x                the next character as it is
     $VAR ${VAR} $? $$ $1   variables;   $(command)   its output
     ~                 your home folder
     * ? [abc]         wildcards: marked here, expanded to file names later
   ===================================================================== */

enum { T_WORD, T_PIPE, T_AND, T_OR, T_SEMI, T_BG,
       T_IN, T_OUT, T_APPEND, T_ERR, T_ERR_APPEND, T_ERR_TO_OUT, T_BOTH };

struct token { int type; char *text; int glob; };

/* growing text buffer for the word being built */
struct str { char *s; int len, cap; };
static void str_add(struct str *b, const char *t, int n) {
    if (b->len + n + 1 > b->cap) {
        b->cap = (b->len + n + 1) * 2;
        b->s = realloc(b->s, b->cap);
    }
    memcpy(b->s + b->len, t, n);
    b->len += n;
    b->s[b->len] = 0;
}
static void str_addc(struct str *b, char c) { str_add(b, &c, 1); }

/* $(command): run it with a fresh copy of the shell and catch what it prints */
static char *command_output(const char *cmd) {
    int p[2];
    if (pipe(p) < 0) return strdup("");
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        close(p[0]);
        dup2(p[1], STDOUT_FILENO);
        close(p[1]);
        interactive = 0;
        signal(SIGINT, SIG_DFL);
        exit(run_line(cmd));
    }
    close(p[1]);
    struct str out = { 0 };
    str_add(&out, "", 0);
    char chunk[4096];
    ssize_t n;
    while ((n = read(p[0], chunk, sizeof chunk)) > 0) str_add(&out, chunk, n);
    close(p[0]);
    int st;
    waitpid(pid, &st, 0);
    while (out.len > 0 && out.s[out.len - 1] == '\n') out.s[--out.len] = 0;   /* like bash */
    return out.s;
}

/* $(( 2 + 3 * x )): a tiny calculator. Whole numbers, + - * / % and ( ).
   It's a "recursive descent" parser: sum = product (+|- product)...,
   product = factor (*|/|% factor)..., factor = number | name | -factor | (sum) */
static const char *calc_p;
static long calc_sum(void);
static void calc_space(void) { while (*calc_p == ' ') calc_p++; }
static long calc_factor(void) {
    calc_space();
    if (*calc_p == '(') { calc_p++; long v = calc_sum(); calc_space(); if (*calc_p == ')') calc_p++; return v; }
    if (*calc_p == '-') { calc_p++; return -calc_factor(); }
    if (*calc_p == '$') calc_p++;                       /* $x and x both work */
    if ((*calc_p >= 'a' && *calc_p <= 'z') || (*calc_p >= 'A' && *calc_p <= 'Z') || *calc_p == '_') {
        char name[128]; int n = 0;
        while (((*calc_p >= 'a' && *calc_p <= 'z') || (*calc_p >= 'A' && *calc_p <= 'Z') ||
                (*calc_p >= '0' && *calc_p <= '9') || *calc_p == '_') && n < 127) name[n++] = *calc_p++;
        name[n] = 0;
        const char *v = getenv(name);
        return v ? atol(v) : 0;
    }
    return strtol(calc_p, (char **)&calc_p, 10);
}
static long calc_product(void) {
    long v = calc_factor();
    for (;;) {
        calc_space();
        char op = *calc_p;
        if (op != '*' && op != '/' && op != '%') return v;
        calc_p++;
        long r = calc_factor();
        if (op == '*') v *= r;
        else if (r == 0) { fprintf(stderr, "bobsh: division by zero\n"); v = 0; }
        else v = op == '/' ? v / r : v % r;
    }
}
static long calc_sum(void) {
    long v = calc_product();
    for (;;) {
        calc_space();
        if (*calc_p == '+') { calc_p++; v += calc_product(); }
        else if (*calc_p == '-') { calc_p++; v -= calc_product(); }
        else return v;
    }
}

/* Expand a $ at s (s[0] == '$') into b. Returns how many characters it used. */
static int expand_dollar(const char *s, struct str *b) {
    char name[256], num[32];
    if (s[1] == '(' && s[2] == '(') {                    /* $(( math )) */
        const char *e = strstr(s + 3, "))");
        if (e) {
            char *expr = strndup(s + 3, e - (s + 3));
            calc_p = expr;
            snprintf(num, sizeof num, "%ld", calc_sum());
            str_add(b, num, strlen(num));
            free(expr);
            return e - s + 2;
        }
    }
    if (s[1] == '?') { snprintf(num, sizeof num, "%d", last_status); str_add(b, num, strlen(num)); return 2; }
    if (s[1] == '$') { snprintf(num, sizeof num, "%d", (int)getpid()); str_add(b, num, strlen(num)); return 2; }
    if (s[1] == '#') { snprintf(num, sizeof num, "%d", nscript_args > 0 ? nscript_args - 1 : 0); str_add(b, num, strlen(num)); return 2; }
    if (s[1] >= '0' && s[1] <= '9') {                   /* $0 $1 ... script arguments */
        int i = s[1] - '0';
        if (i < nscript_args) str_add(b, script_args[i], strlen(script_args[i]));
        return 2;
    }
    if (s[1] == '(') {                                   /* $(command) */
        int depth = 1, i = 2;
        char q = 0;
        for (; s[i] && depth > 0; i++) {
            if (q) { if (s[i] == q) q = 0; continue; }
            if (s[i] == '\'' || s[i] == '"') q = s[i];
            else if (s[i] == '(') depth++;
            else if (s[i] == ')') depth--;
        }
        if (depth > 0) { str_addc(b, '$'); return 1; }   /* no closing ) */
        char *cmd = strndup(s + 2, i - 3);
        char *out = command_output(cmd);
        str_add(b, out, strlen(out));
        free(cmd); free(out);
        return i;
    }
    int i = 1, n = 0;
    if (s[1] == '{') {                                   /* ${NAME} */
        for (i = 2; s[i] && s[i] != '}' && n < 255; i++) name[n++] = s[i];
        if (s[i] == '}') i++;
    } else {                                             /* $NAME */
        while ((s[i] == '_' || (s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= 'a' && s[i] <= 'z') ||
                (s[i] >= '0' && s[i] <= '9')) && n < 255) name[n++] = s[i++];
    }
    name[n] = 0;
    if (n == 0) { str_addc(b, '$'); return 1; }          /* a lonely $ */
    const char *v = getenv(name);
    if (v) str_add(b, v, strlen(v));
    return i;
}

/* Cut line into tokens. Returns how many, or -1 for an error (message printed). */
static int lex(const char *s, struct token *tok, int max) {
    int n = 0;
    struct str w = { 0 };
    int in_word = 0, glob = 0;
    #define END_WORD() do { if (in_word) { \
            if (n >= max) { fprintf(stderr, "bobsh: line too long\n"); return -1; } \
            tok[n].type = T_WORD; tok[n].text = w.s ? w.s : strdup(""); tok[n].glob = glob; n++; \
            w.s = NULL; w.len = w.cap = 0; in_word = 0; glob = 0; } } while (0)
    /* (no "do { } while (0)" here: its "continue" would only leave that
       little loop, not go on to the next character of the line) */
    #define OP(t, l) { END_WORD(); \
            if (n >= max) { fprintf(stderr, "bobsh: line too long\n"); return -1; } \
            tok[n].type = (t); tok[n].text = NULL; tok[n].glob = 0; n++; i += (l); continue; }

    for (int i = 0; s[i];) {
        char c = s[i];
        if (c == ' ' || c == '\t' || c == '\n') { END_WORD(); i++; continue; }
        if (c == '#' && !in_word) break;                         /* a comment: stop */

        /* operators (the longest first: && before &) */
        if (!strncmp(s + i, "&&", 2)) OP(T_AND, 2);
        if (!strncmp(s + i, "||", 2)) OP(T_OR, 2);
        if (!strncmp(s + i, "&>", 2)) OP(T_BOTH, 2);
        if (!strncmp(s + i, ">>", 2)) OP(T_APPEND, 2);
        if (!in_word && !strncmp(s + i, "2>&1", 4)) OP(T_ERR_TO_OUT, 4);
        if (!in_word && !strncmp(s + i, "2>>", 3)) OP(T_ERR_APPEND, 3);
        if (!in_word && !strncmp(s + i, "2>", 2)) OP(T_ERR, 2);
        if (c == '|') OP(T_PIPE, 1);
        if (c == ';') OP(T_SEMI, 1);
        if (c == '&') OP(T_BG, 1);
        if (c == '>') OP(T_OUT, 1);
        if (c == '<') OP(T_IN, 1);

        in_word = 1;
        if (!w.s) str_add(&w, "", 0);
        if (c == '\\') {                                        /* \x: x as it is */
            if (s[i + 1]) str_addc(&w, s[i + 1]);
            i += s[i + 1] ? 2 : 1;
        } else if (c == '\'') {                                 /* '...' */
            const char *e = strchr(s + i + 1, '\'');
            if (!e) { fprintf(stderr, "bobsh: missing closing '\n"); return -1; }
            str_add(&w, s + i + 1, e - (s + i + 1));
            i = e - s + 1;
        } else if (c == '"') {                                  /* "..." */
            i++;
            while (s[i] && s[i] != '"') {
                if (s[i] == '\\' && s[i + 1] && strchr("\"\\$`", s[i + 1])) {
                    str_addc(&w, s[i + 1]); i += 2;
                } else if (s[i] == '$') {
                    i += expand_dollar(s + i, &w);
                } else {
                    str_addc(&w, s[i++]);
                }
            }
            if (s[i] != '"') { fprintf(stderr, "bobsh: missing closing \"\n"); return -1; }
            i++;
        } else if (c == '$') {
            i += expand_dollar(s + i, &w);
        } else if (c == '~' && w.len == 0 && (s[i + 1] == '/' || s[i + 1] == 0 ||
                                              s[i + 1] == ' ' || s[i + 1] == ':')) {
            const char *home = getenv("HOME");
            str_add(&w, home ? home : "~", strlen(home ? home : "~"));
            i++;
        } else {
            if (c == '*' || c == '?' || c == '[') glob = 1;     /* a wildcard */
            str_addc(&w, c);
            i++;
        }
    }
    END_WORD();
    return n;
    #undef END_WORD
    #undef OP
}


/* =====================================================================
   3. PARSE: tokens -> commands
     a | b | c          a "pipeline": a's output goes into b, b's into c
     x ; y   x && y   x || y   a "list": && runs y only if x worked,
                                          || only if it failed
     ... &              run it in the background (don't wait)
   ===================================================================== */

struct command {
    char *argv[MAX_TOKENS];
    int argc;
    char *in, *out, *err;          /* < file   > file   2> file */
    int out_append, err_append;    /* >> and 2>> */
    int err_to_out;                /* 2>&1 (and &> file: both into one file) */
};

struct pipeline {
    struct command cmd[MAX_CMDS];
    int ncmd;
    int background;
    char text[256];                /* for "jobs" */
};

/* add a word to argv; wildcards become all the matching file names */
static void add_arg(struct command *c, const char *word, int glob_it) {
    if (glob_it) {
        glob_t g;
        if (glob(word, GLOB_NOCHECK, NULL, &g) == 0) {  /* no match: keep the word */
            for (size_t i = 0; i < g.gl_pathc && c->argc < MAX_TOKENS - 1; i++)
                c->argv[c->argc++] = strdup(g.gl_pathv[i]);
            globfree(&g);
            return;
        }
    }
    if (c->argc < MAX_TOKENS - 1) c->argv[c->argc++] = strdup(word);
}

static void free_pipeline(struct pipeline *p) {
    for (int i = 0; i < p->ncmd; i++) {
        struct command *c = &p->cmd[i];
        for (int a = 0; a < c->argc; a++) free(c->argv[a]);
        free(c->in); free(c->out); free(c->err);
    }
    memset(p, 0, sizeof *p);
}

/* Read one pipeline from tok[*i]. Stops at ; && || & or the end. 0 = error. */
static int parse_pipeline(struct token *tok, int n, int *i, struct pipeline *p) {
    memset(p, 0, sizeof *p);
    p->ncmd = 1;
    struct command *c = &p->cmd[0];
    for (; *i < n; (*i)++) {
        struct token *t = &tok[*i];
        if (t->type == T_WORD) { add_arg(c, t->text, t->glob); continue; }
        if (t->type == T_PIPE) {
            if (c->argc == 0 || p->ncmd == MAX_CMDS) { fprintf(stderr, "bobsh: '|' needs a command on both sides\n"); return 0; }
            c = &p->cmd[p->ncmd++];
            continue;
        }
        if (t->type == T_ERR_TO_OUT) { c->err_to_out = 1; continue; }
        if (t->type >= T_IN) {                          /* < > >> 2> 2>> &>: then a file name */
            if (*i + 1 >= n || tok[*i + 1].type != T_WORD) { fprintf(stderr, "bobsh: a file name is missing after < or >\n"); return 0; }
            char *f = strdup(tok[++(*i)].text);
            switch (t->type) {
            case T_IN:         free(c->in);  c->in = f; break;
            case T_OUT:        free(c->out); c->out = f; c->out_append = 0; break;
            case T_APPEND:     free(c->out); c->out = f; c->out_append = 1; break;
            case T_ERR:        free(c->err); c->err = f; c->err_append = 0; break;
            case T_ERR_APPEND: free(c->err); c->err = f; c->err_append = 1; break;
            case T_BOTH:       free(c->out); c->out = f; c->out_append = 0; c->err_to_out = 1; break;
            }
            continue;
        }
        break;                                          /* ; && || & : end of this pipeline */
    }
    if (*i < n && tok[*i].type == T_BG) p->background = 1;
    if (c->argc == 0 && (p->ncmd > 1 || c->in || c->out)) { fprintf(stderr, "bobsh: a command is missing\n"); return 0; }
    for (int k = 0; k < p->ncmd; k++) p->cmd[k].argv[p->cmd[k].argc] = NULL;
    /* the text, for "jobs" */
    for (int k = 0; k < p->ncmd; k++)
        for (int a = 0; a < p->cmd[k].argc; a++) {
            int l = strlen(p->text);
            snprintf(p->text + l, sizeof p->text - l, "%s%s", l ? " " : "", p->cmd[k].argv[a]);
        }
    return 1;
}


/* =====================================================================
   Job control: Ctrl+C, Ctrl+Z, fg, bg, jobs
   Each command line you start gets its own "process group" (a team of
   processes). The terminal sends Ctrl+C / Ctrl+Z only to the team in the
   "foreground", so they stop the program, not the shell. When a job is
   paused (Ctrl+Z) or in the background (&), we remember it here.
   ===================================================================== */

struct job { pid_t pgid; pid_t pids[MAX_CMDS]; int npids, alive, stopped; char text[256]; };
static struct job jobs[MAX_JOBS];

static struct job *add_job(pid_t pgid, pid_t *pids, int n, const char *text) {
    for (int j = 0; j < MAX_JOBS; j++)
        if (jobs[j].alive == 0) {
            jobs[j].pgid = pgid;
            memcpy(jobs[j].pids, pids, sizeof(pid_t) * n);
            jobs[j].npids = jobs[j].alive = n;
            jobs[j].stopped = 0;
            snprintf(jobs[j].text, sizeof jobs[j].text, "%s", text);
            return &jobs[j];
        }
    return NULL;
}

/* Wait for a job in the foreground. Returns its exit status. */
static int wait_job(struct job *jb) {
    int status = 0;
    if (!interactive) {                                /* scripts: no teams, wait for each */
        for (int k = 0; k < jb->npids; k++) {
            int st;
            if (waitpid(jb->pids[k], &st, 0) == jb->pids[k] && k == jb->npids - 1)
                status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        }
        jb->alive = 0;
        return status;
    }
    while (jb->alive > 0) {
        int st;
        pid_t pid = waitpid(-jb->pgid, &st, WUNTRACED);
        if (pid < 0) { if (errno == EINTR) continue; jb->alive = 0; break; }
        if (WIFSTOPPED(st)) {                          /* Ctrl+Z: paused */
            jb->stopped = 1;
            printf("\n[%d] paused   %s   (type fg to go on)\n", (int)(jb - jobs) + 1, jb->text);
            status = 148;
            break;
        }
        jb->alive--;
        if (pid == jb->pids[jb->npids - 1])            /* the last command decides $? */
            status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        if (WIFSIGNALED(st) && WTERMSIG(st) == SIGINT) printf("\n");
    }
    if (interactive) {                                 /* the terminal is ours again */
        tcsetpgrp(STDIN_FILENO, shell_pgid);
        tcsetattr(STDIN_FILENO, TCSADRAIN, &shell_tmodes);
    }
    return status;
}

/* Tell about background jobs that finished (called before each prompt) */
static void check_jobs(void) {
    int st;
    pid_t pid;
    while ((pid = waitpid(-1, &st, WNOHANG | WUNTRACED)) > 0)
        for (int j = 0; j < MAX_JOBS; j++)
            for (int k = 0; jobs[j].alive && k < jobs[j].npids; k++)
                if (jobs[j].pids[k] == pid) {
                    if (WIFSTOPPED(st)) { jobs[j].stopped = 1; continue; }
                    if (--jobs[j].alive == 0)
                        printf("[%d] done     %s\n", j + 1, jobs[j].text);
                }
}

static struct job *pick_job(char **argv) {
    if (argv[1]) {
        int n = atoi(argv[1][0] == '%' ? argv[1] + 1 : argv[1]);
        if (n >= 1 && n <= MAX_JOBS && jobs[n - 1].alive) return &jobs[n - 1];
        return NULL;
    }
    for (int j = MAX_JOBS - 1; j >= 0; j--) if (jobs[j].alive) return &jobs[j];
    return NULL;
}


/* =====================================================================
   Built-in commands: these must run INSIDE the shell (a separate program
   can't change the shell's folder or its variables).
   ===================================================================== */

struct alias { char *name, *value; };
static struct alias aliases[128];
static int naliases = 0;

static const char *find_alias(const char *name) {
    for (int i = 0; i < naliases; i++) if (!strcmp(aliases[i].name, name)) return aliases[i].value;
    return NULL;
}

static void bob_says(const char *line1, const char *line2) {
    const char *text[] = { "", "\033[1;32mBoB:\033[0m", line1, line2 };
    print_face_with_text(text, 4, 5);
}

static int is_builtin(const char *name) {
    for (int i = 0; builtins[i]; i++) if (!strcmp(builtins[i], name)) return 1;
    return !strcmp(name, ".");
}

static int run_file(const char *path);

/* Returns the exit status */
static int run_builtin(char **argv) {
    const char *cmd = argv[0];
    if (!strcmp(cmd, "cd")) {
        static char prev[4096] = "";
        char here[4096] = "";
        const char *to = argv[1] ? argv[1] : getenv("HOME");
        if (to && !strcmp(to, "-")) {                  /* cd - : back to the last folder */
            if (!prev[0]) { fprintf(stderr, "cd: no previous folder\n"); return 1; }
            to = prev;
            printf("%s\n", to);
        }
        if (!getcwd(here, sizeof here)) here[0] = 0;
        if (!to || chdir(to) != 0) { fprintf(stderr, "cd: %s: %s\n", to ? to : "", strerror(errno)); return 1; }
        snprintf(prev, sizeof prev, "%s", here);
        char now[4096];
        if (getcwd(now, sizeof now)) setenv("PWD", now, 1);
        setenv("OLDPWD", prev, 1);
        return 0;
    }
    if (!strcmp(cmd, "exit")) exit(argv[1] ? atoi(argv[1]) : last_status);
    if (!strcmp(cmd, "export")) {                      /* export NAME=value  (or just NAME) */
        if (!argv[1]) { extern char **environ; for (char **e = environ; *e; e++) printf("%s\n", *e); return 0; }
        for (int i = 1; argv[i]; i++) {
            char *eq = strchr(argv[i], '=');
            if (eq) { *eq = 0; setenv(argv[i], eq + 1, 1); *eq = '='; }
        }
        return 0;
    }
    if (!strcmp(cmd, "unset")) { for (int i = 1; argv[i]; i++) unsetenv(argv[i]); return 0; }
    if (!strcmp(cmd, "alias")) {                       /* alias ll='ls -l' */
        if (!argv[1]) { for (int i = 0; i < naliases; i++) printf("alias %s='%s'\n", aliases[i].name, aliases[i].value); return 0; }
        for (int i = 1; argv[i]; i++) {
            char *eq = strchr(argv[i], '=');
            if (!eq) { const char *v = find_alias(argv[i]); if (v) printf("alias %s='%s'\n", argv[i], v); continue; }
            *eq = 0;
            int k;
            for (k = 0; k < naliases && strcmp(aliases[k].name, argv[i]); k++) { }
            if (k == naliases && naliases < 128) { aliases[k].name = strdup(argv[i]); naliases++; }
            else if (k < naliases) free(aliases[k].value);
            if (k < 128) aliases[k].value = strdup(eq + 1);
            *eq = '=';
        }
        return 0;
    }
    if (!strcmp(cmd, "unalias")) {
        for (int i = 1; argv[i]; i++)
            for (int k = 0; k < naliases; k++)
                if (!strcmp(aliases[k].name, argv[i])) { aliases[k] = aliases[--naliases]; break; }
        return 0;
    }
    if (!strcmp(cmd, "history")) {
        for (int i = 0; i < nhistory; i++) printf("%5d  %s\n", i + 1, history[i]);
        return 0;
    }
    if (!strcmp(cmd, "source") || !strcmp(cmd, ".")) {
        if (!argv[1]) { fprintf(stderr, "source: which file?\n"); return 1; }
        return run_file(argv[1]);
    }
    if (!strcmp(cmd, "jobs")) {
        for (int j = 0; j < MAX_JOBS; j++)
            if (jobs[j].alive) printf("[%d] %s  %s\n", j + 1, jobs[j].stopped ? "paused " : "running", jobs[j].text);
        return 0;
    }
    if (!strcmp(cmd, "fg") || !strcmp(cmd, "bg")) {
        struct job *jb = pick_job(argv);
        if (!jb) { fprintf(stderr, "%s: no such job\n", cmd); return 1; }
        jb->stopped = 0;
        if (cmd[0] == 'b') {                           /* bg: go on, in the background */
            kill(-jb->pgid, SIGCONT);
            printf("[%d] %s &\n", (int)(jb - jobs) + 1, jb->text);
            return 0;
        }
        printf("%s\n", jb->text);
        if (interactive) tcsetpgrp(STDIN_FILENO, jb->pgid);
        kill(-jb->pgid, SIGCONT);
        return wait_job(jb);
    }
    if (!strcmp(cmd, "bob")) {
        static const char *tips[][2] = {
            { "Up arrow = your last command.", "Tab finishes names for you." },
            { "cmd > file saves the output,", "cmd >> file adds to it." },
            { "a | b sends a's output into b.", "Try: ls | sort -r" },
            { "Ctrl+Z pauses a program,", "fg brings it back." },
            { "alias ll='ls -l' makes a", "shortcut. Put it in ~/.bobshrc" },
            { "x && y runs y only if x worked,", "x || y only if x failed." },
        };
        int i = getpid() % (sizeof tips / sizeof tips[0]);
        bob_says(tips[i][0], tips[i][1]);
        return 0;
    }
    if (!strcmp(cmd, "help")) {
        printf("\033[1;32mBoBSH\033[0m - BoB's shell\n\n"
               "  cmd > file   cmd >> file   cmd < file   cmd 2> errors   cmd &> all\n"
               "  a | b        a ; b         a && b       a || b          cmd &\n"
               "  'quotes'  \"quotes with $VAR\"  \\x  ~  *.txt  $(command)  $?\n\n"
               "  cd [folder|-]   export NAME=value   unset NAME   alias x='...'\n"
               "  history   jobs   fg   bg   source file   exit   bob (a tip)\n\n"
               "  Keys: arrows, Tab, Ctrl+A/E start/end, Ctrl+U/K/W delete,\n"
               "        Ctrl+L clear, Ctrl+C stop, Ctrl+Z pause, Ctrl+D leave\n"
               "  Settings: ~/.bobshrc (runs at start)   History: ~/.bobsh_history\n");
        return 0;
    }
    return 127;
}


/* =====================================================================
   4. RUN: start the programs
   fork() makes a copy of the shell; in the copy (the "child") we set up
   pipes and files, then execvp() replaces it with the program. The shell
   (the "parent") waits for it, unless you added &.
   ===================================================================== */

/* set up < > 2> in the child. Returns 0 if a file couldn't be opened. */
static int redirect(struct command *c) {
    if (c->in) {
        int fd = open(c->in, O_RDONLY);
        if (fd < 0) { fprintf(stderr, "bobsh: %s: %s\n", c->in, strerror(errno)); return 0; }
        dup2(fd, STDIN_FILENO); close(fd);
    }
    if (c->out) {
        int fd = open(c->out, O_WRONLY | O_CREAT | (c->out_append ? O_APPEND : O_TRUNC), 0644);
        if (fd < 0) { fprintf(stderr, "bobsh: %s: %s\n", c->out, strerror(errno)); return 0; }
        dup2(fd, STDOUT_FILENO); close(fd);
    }
    if (c->err) {
        int fd = open(c->err, O_WRONLY | O_CREAT | (c->err_append ? O_APPEND : O_TRUNC), 0644);
        if (fd < 0) { fprintf(stderr, "bobsh: %s: %s\n", c->err, strerror(errno)); return 0; }
        dup2(fd, STDERR_FILENO); close(fd);
    }
    if (c->err_to_out) dup2(STDOUT_FILENO, STDERR_FILENO);
    return 1;
}

/* NAME=value with nothing else: set a variable */
static int is_assignment(const char *w) {
    const char *eq = strchr(w, '=');
    if (!eq || eq == w) return 0;
    for (const char *p = w; p < eq; p++)
        if (!(*p == '_' || (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (p > w && *p >= '0' && *p <= '9')))
            return 0;
    return 1;
}

static int run_pipeline(struct pipeline *p) {
    struct command *first = &p->cmd[0];
    if (first->argc == 0) return 0;

    /* NAME=value alone */
    if (p->ncmd == 1 && is_assignment(first->argv[0])) {
        int all = 1;
        for (int a = 0; a < first->argc; a++) all &= is_assignment(first->argv[a]);
        if (all) {
            for (int a = 0; a < first->argc; a++) {
                char *eq = strchr(first->argv[a], '=');
                *eq = 0; setenv(first->argv[a], eq + 1, 1); *eq = '=';
            }
            return 0;
        }
    }

    /* a builtin on its own runs in the shell itself (with its redirections) */
    if (p->ncmd == 1 && !p->background && is_builtin(first->argv[0])) {
        int save_in = dup(0), save_out = dup(1), save_err = dup(2);
        int status = redirect(first) ? run_builtin(first->argv) : 1;
        fflush(stdout); fflush(stderr);
        dup2(save_in, 0); dup2(save_out, 1); dup2(save_err, 2);
        close(save_in); close(save_out); close(save_err);
        return status;
    }

    pid_t pids[MAX_CMDS], pgid = 0;
    int prev_read = -1;
    fflush(stdout);
    for (int k = 0; k < p->ncmd; k++) {
        int fds[2] = { -1, -1 };
        if (k < p->ncmd - 1 && pipe(fds) < 0) { perror("pipe"); return 1; }
        pid_t pid = fork();
        if (pid == 0) {                                 /* ---- the child ---- */
            if (interactive) {
                setpgid(0, pgid);                       /* join the job's team */
                if (!p->background) tcsetpgrp(STDIN_FILENO, pgid ? pgid : getpid());
                signal(SIGINT, SIG_DFL); signal(SIGQUIT, SIG_DFL);
                signal(SIGTSTP, SIG_DFL); signal(SIGTTIN, SIG_DFL); signal(SIGTTOU, SIG_DFL);
            }
            if (prev_read >= 0) { dup2(prev_read, STDIN_FILENO); close(prev_read); }
            if (fds[1] >= 0) { dup2(fds[1], STDOUT_FILENO); close(fds[1]); close(fds[0]); }
            struct command *c = &p->cmd[k];
            if (!redirect(c)) _exit(1);
            if (is_builtin(c->argv[0])) { int r = run_builtin(c->argv); fflush(stdout); _exit(r); }
            execvp(c->argv[0], c->argv);
            if (errno == ENOENT) fprintf(stderr, "bobsh: %s: command not found\n", c->argv[0]);
            else fprintf(stderr, "bobsh: %s: %s\n", c->argv[0], strerror(errno));
            _exit(errno == ENOENT ? 127 : 126);
        }
        if (pid < 0) { perror("fork"); return 1; }
        if (!pgid) pgid = pid;                          /* the first one leads the team */
        if (interactive) setpgid(pid, pgid);            /* (both sides set it: no race) */
        pids[k] = pid;
        if (prev_read >= 0) close(prev_read);
        if (fds[1] >= 0) close(fds[1]);
        prev_read = fds[0];
    }

    struct job *jb = add_job(pgid, pids, p->ncmd, p->text);
    if (!jb) { while (wait(NULL) > 0) { } return 1; }
    if (p->background) {
        printf("[%d] %d\n", (int)(jb - jobs) + 1, (int)pgid);
        return 0;
    }
    if (interactive) tcsetpgrp(STDIN_FILENO, pgid);     /* the job gets the keyboard */
    int status = wait_job(jb);
    if (!jb->stopped) jb->alive = 0;
    return status;
}

/* Run one part of a line (one pipeline, no ; && || &): alias, lex, parse, run.
   We expand $VAR etc. only now, just before it runs, like real shells: so
   "X=5; echo $X" shows 5, and "false; echo $?" shows 1. */
static int run_part(const char *input, int background) {
    char line[MAX_LINE * 2 + 512];           /* room for an alias, too */
    /* alias: replace the first word if it is an alias */
    const char *start = input + strspn(input, " \t");
    int sp = strcspn(start, " \t");
    char first[256];
    snprintf(first, sizeof first, "%.*s", sp < 255 ? sp : 255, start);
    const char *al = find_alias(first);
    if (al) snprintf(line, sizeof line, "%s%s%s", al, start + sp, background ? " &" : "");
    else snprintf(line, sizeof line, "%s%s", input, background ? " &" : "");

    struct token tok[MAX_TOKENS];
    int n = lex(line, tok, MAX_TOKENS);
    if (n < 0) return last_status = 2;
    static struct pipeline p;
    int i = 0;
    if (n > 0) {
        if (parse_pipeline(tok, n, &i, &p)) last_status = run_pipeline(&p);
        else last_status = 2;
        free_pipeline(&p);
    }
    for (int k = 0; k < n; k++) free(tok[k].text);
    return last_status;
}

/* Run one whole line. First we cut it at ; && || & (but not inside quotes,
   $( ), or in 2>&1 and &>), then run the parts one after the other.
   && runs the next part only if the last one worked, || only if it failed. */
static int run_line(const char *line) {
    char part[MAX_LINE * 2];
    int len = 0, depth = 0, skip = 0;
    char quote = 0;
    for (int i = 0;; i++) {
        char c = line[i];
        int end = 0, next_skip_op = 0, bg = 0, oplen = 1;
        if (c == 0) end = 1;
        else if (quote) { if (c == '\\' && quote == '"' && line[i + 1]) { part[len++] = c; c = line[++i]; } else if (c == quote) quote = 0; }
        else if (c == '\\' && line[i + 1]) { part[len++] = c; c = line[++i]; }
        else if (c == '\'' || c == '"') quote = c;
        else if (c == '$' && line[i + 1] == '(') depth++;
        else if (c == ')' && depth > 0) depth--;
        else if (c == '#' && depth == 0 && (len == 0 || part[len - 1] == ' ')) {   /* comment */
            while (line[i + 1]) i++;
            continue;
        }
        else if (depth == 0) {
            if (c == ';') end = 1;
            else if (c == '&' && line[i + 1] == '&') { end = 1; next_skip_op = 'a'; oplen = 2; }
            else if (c == '|' && line[i + 1] == '|') { end = 1; next_skip_op = 'o'; oplen = 2; }
            else if (c == '&' && line[i + 1] != '>' && (i == 0 || line[i - 1] != '>')) { end = 1; bg = 1; }
        }
        if (!end) {
            if (len < (int)sizeof part - 1) part[len++] = c;
            continue;
        }
        part[len] = 0;
        int blank = part[strspn(part, " \t")] == 0;
        if (!blank && !skip) run_part(part, bg);
        else if (blank && next_skip_op) { fprintf(stderr, "bobsh: a command is missing before && or ||\n"); return last_status = 2; }
        len = 0;
        if (c == 0) break;
        i += oplen - 1;
        /* Does the NEXT part run? It depends on the last command that RAN
           (a skipped one doesn't change $?): "false && a || b" runs b. */
        if (next_skip_op == 'a') skip = last_status != 0;
        else if (next_skip_op == 'o') skip = last_status == 0;
        else skip = 0;
    }
    return last_status;
}

/* Run every line of a file (a script, or ~/.bobshrc) */
static int run_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "bobsh: %s: %s\n", path, strerror(errno)); return 1; }
    char line[MAX_LINE];
    int first = 1;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (first && line[0] == '#' && line[1] == '!') { first = 0; continue; }   /* #!/... */
        first = 0;
        run_line(line);
    }
    fclose(f);
    return last_status;
}

/* The prompt:  ■ user@computer:~/folder$   (with ✗ N after a failed command) */
static void make_prompt(char *out, int size) {
    char cwd[4096] = "?", host[256] = "?", shown[4200];
    if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "?");
    gethostname(host, sizeof host);
    const char *home = getenv("HOME");
    struct passwd *pw = getpwuid(getuid());
    const char *user = pw ? pw->pw_name : (getenv("USER") ? getenv("USER") : "?");
    int hl = home ? strlen(home) : 0;
    if (home && hl > 1 && !strncmp(cwd, home, hl) && (cwd[hl] == '/' || cwd[hl] == 0))
        snprintf(shown, sizeof shown, "~%s", cwd + hl);    /* /home/timo/x -> ~/x */
    else
        snprintf(shown, sizeof shown, "%s", cwd);
    char err[64] = "";
    if (last_status != 0) snprintf(err, sizeof err, RED "\xe2\x9c\x97 %d " RESET, last_status);
    snprintf(out, size, "%s" GREEN "\xe2\x96\xa0 %s@%s" RESET ":" BLUE "%s" RESET "%c ",
             err, user, host, shown, getuid() == 0 ? '#' : '$');
}

int main(int argc, char **argv) {
    script_args = argv;
    nscript_args = argc;

    /* bobsh -c "command": run it and leave (other programs use this, also
       as -lc or -ilc: l = login, i = interactive; we only care about c) */
    if (argc >= 3 && argv[1][0] == '-' && strchr(argv[1], 'c')) {
        script_args = argv + 2;
        nscript_args = argc - 2;
        return run_line(argv[2]);
    }
    /* bobsh script.sh args...: run the script */
    if (argc >= 2 && argv[1][0] != '-') {
        script_args = argv + 1;
        nscript_args = argc - 1;
        return run_file(argv[1]);
    }

    interactive = isatty(STDIN_FILENO);
    if (interactive) {
        /* take the terminal: our own process group, in the foreground */
        while (tcgetpgrp(STDIN_FILENO) != (shell_pgid = getpgrp()))
            kill(-shell_pgid, SIGTTIN);
        signal(SIGINT, SIG_IGN); signal(SIGQUIT, SIG_IGN);
        signal(SIGTSTP, SIG_IGN); signal(SIGTTIN, SIG_IGN); signal(SIGTTOU, SIG_IGN);
        shell_pgid = getpid();
        setpgid(shell_pgid, shell_pgid);
        tcsetpgrp(STDIN_FILENO, shell_pgid);
        tcgetattr(STDIN_FILENO, &shell_tmodes);
    }

    setenv("SHELL", "/usr/local/bin/bobsh", 0);
    const char *home = getenv("HOME");
    if (home) {
        snprintf(history_file, sizeof history_file, "%s/.bobsh_history", home);
        load_history();
        char rc[1024];
        snprintf(rc, sizeof rc, "%s/.bobshrc", home);
        if (access(rc, R_OK) == 0) run_file(rc);
    }
    if (interactive && !getenv("BOBSH_QUIET"))
        printf("\033[1;32m\xe2\x96\xa0 BoBSH\033[0m - BoB's shell. Type \033[1mhelp\033[0m, or \033[1mbob\033[0m for a tip.\n");

    char line[MAX_LINE], prompt[8400];
    while (1) {
        if (interactive) check_jobs();
        make_prompt(prompt, sizeof prompt);
        if (!read_line(interactive ? prompt : "", line, sizeof line)) break;
        run_line(line);
    }
    if (interactive) printf("exit\n");
    return last_status;
}
