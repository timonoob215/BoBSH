/* BoBSH - BoB's shell for your Linux Mint.

   BoBSH is real bash (so everything bash can do works: if, for, while,
   functions, your scripts...) dressed up like BoBOS: BoB's start screen,
   BoBOS's prompt, and BoBOS's own commands (edit, run, bob, games, ask...).

   This small program is what you start ("bobsh", or your login shell after
   chsh). It doesn't do the shell work itself: it hands over to bash with
   execv, telling bash to read BoBSH's start file instead of ~/.bashrc:

     bobsh                 ->  bash --rcfile /usr/local/share/bobsh/bobshrc -i
     bobsh -c "cmd"        ->  bash -c "cmd"        (programs use this)
     bobsh script.sh ...   ->  bash script.sh ...

   execv REPLACES this program with bash (same process number): nothing of
   bobsh stays running in between. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BASH   "/bin/bash"
/* BoBSH's start file: /usr/local/... when installed with install.sh,
   /usr/... when installed as a package (apt install bobsh) */
static const char *rcfile(void) {
    if (access("/usr/local/share/bobsh/bobshrc", R_OK) == 0) return "/usr/local/share/bobsh/bobshrc";
    return "/usr/share/bobsh/bobshrc";
}

int main(int argc, char **argv) {
    /* Programs and scripts (-c, a script file): plain bash, no screen, no
       prompt. They expect exactly bash, and want it fast. */
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] != '-' || (argv[i][1] != '-' && strchr(argv[i], 'c'))) {
            argv[0] = "bobsh";
            execv(BASH, argv);
            perror(BASH);
            return 127;
        }
    }

    /* A person in a terminal. A "login shell" (argv[0] starts with '-', or
       -l) normally reads /etc/profile and ~/.profile first: bashrc does it
       for us when it sees BOBSH_LOGIN. */
    int login = argv[0][0] == '-';
    for (int i = 1; i < argc; i++)
        if (argv[i][1] != '-' && strchr(argv[i], 'l')) login = 1;
    setenv("BOBSH", "1", 1);
    if (login) setenv("BOBSH_LOGIN", "1", 1);

    /* tell bobshrc where this program is (for $SHELL) */
    char self[512];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) { self[n] = '\0'; setenv("BOBSH_EXE", self, 1); }
    char *args[] = { "bobsh", "--rcfile", (char *)rcfile(), "-i", NULL };
    execv(BASH, args);
    perror(BASH);
    return 127;
}
