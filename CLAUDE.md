# BoBSH

BoBSH = BoB's shell for my Linux Mint. It is real bash dressed up like BoBOS
(BoB's start screen, BoBOS's prompt and commands). It lives in ~/BoBSH and
works on its own; BoBOS (~/BoBOS) is my separate hobby OS.

## Rules
- Explain what you change and why, in plain language.
- Keep code simple and commented. No heavy frameworks.
- Never run sudo or touch anything outside ~/BoBSH. Tell me the command and I'll run it.
- Check C code with gcc -Wall. Don't run ./install.sh yourself; tell me to run `bash ./install.sh`.
- Never delete src/ without asking (my own commands are there).

## Files
- `bobsh.c`: the launcher. Interactive: sets BOBSH=1 and runs `bash --rcfile /usr/local/share/bobsh/bobshrc -i`; -c and scripts go straight to bash.
- `bobshrc`: BoBSH's start file. Loads profile/bashrc, PATH (~/.local/share/bobsh/bin, then /usr/local/lib/bobsh/bin first), coloured prompt with ✗ code, bobsh-bootscreen, ~/.bobshrc. PROMPT_COMMAND reruns bobsh-build when src/ file names or times change.
- `bobsh-build`: builds src/NAME.c/.py/.sh into command NAME (gcc -Wall; keeps the old command on errors; removes commands whose file is gone).
- `src/`: MY commands (examples: hello.c, hi.py, greet.sh).
- `bobos-commands/`: BoBSH's copy of BoBOS's commands (C built with -DBOBSH for BoBSH texts, + ask askc web browse browse-lite, lib/*.py → /usr/lib/bobos, face.h → /usr/share/bobos). Refresh with `update-from-bobos.sh`.
- `publish-github.sh`: git init + commit + push this folder to github.com/timonoob215/BoBSH with gh (public; .gitignore keeps bobsh, *.deb, build*/, apt-repo/, cursor/BoB/ out). apt-repo/ is the separate bobsh-apt repo.
- `install.sh`: works on apt/pacman/dnf systems (installs gcc/python3 if missing); builds and installs everything (uses sudo), writes BOBSH_SRC to /usr/local/share/bobsh/paths, installs the shell as /bin/bobsh (= /usr/bin/bobsh on Mint, /usr/local/bin/bobsh is a link to it), adds /bin/bobsh to /etc/shells, makes ~/.bobshrc from bobshrc.example.
- `minishell.c`: the from-scratch C shell (for learning).
- In BoBSH, draw/view keep drawings in ~/drawings (pixart.h with -DBOBSH). bobui.h is shared by draw, view, roll, sysinfo.
- Package: make-deb.sh builds bobsh_VERSION_amd64.deb (static binaries, -DBOBSH; /usr/bin/bobsh, /usr/share/bobsh/bobshrc, /usr/lib/bobsh/bin, libs in /usr/lib/bobos; postinst add-shell /bin/bobsh + /usr/bin/bobsh). make-apt-repo.sh + publish-apt.sh = apt repo on GitHub Pages (repo bobsh-apt), same as BoBOS's. bobsh.c and bobshrc look in /usr/local/... first, then /usr/... . Tested: apt install from a local repo, run, apt remove.
- bobshrc extras: DEBUG trap + PROMPT_COMMAND (__bobsh_took first, __bobsh_timer_end last) shows "took Ns" for commands >= 5 s; command_not_found_handle suggests BoB commands by Levenshtein distance (else Ubuntu's /usr/lib/command-not-found); Tab completion for draw/view/deldraw (~/drawings), games, roll, ask; functions bobhelp and bobsh-update; a random tip after the start screen.
