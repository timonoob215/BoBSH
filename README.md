# BoBSH - BoB's shell

    bash ./install.sh               install (asks for your password)
    bobsh                           try it
    bobsh-default                   make it your terminal's shell (= chsh -s /bin/bobsh)
    chsh -s /bin/bash               go back to bash

On another computer (any Linux: Mint, Ubuntu, Arch, Fedora...), get the code from GitHub:

    git clone https://github.com/timonoob215/BoBSH ~/BoBSH
    cd ~/BoBSH && bash ./install.sh

(Arch: `sudo pacman -S --needed git` first if git is missing. Updates later:
`cd ~/BoBSH && git pull && bash ./install.sh`.)

Started from bash (typing bobsh, or a line in ~/.bashrc), BoBSH runs inside bash and
closing the terminal asks "a process is running". As the terminal's own shell
(bobsh-default) it only asks when something really runs (a game, edit, usage...).

Your own commands: put NAME.c / NAME.py / NAME.sh in `src/`, press Enter, and NAME works.
All of BoB's commands: `bobhelp`. Newest BoBSH: `bobsh-update`.
Newer BoBOS commands: `bash ./update-from-bobos.sh` then `bash ./install.sh`.

## The code on GitHub (for any Linux)

    bash ./publish-github.sh "what I changed"     upload the code to github.com/timonoob215/BoBSH

The first time it logs you in (browser) and makes the repository; after that it just
uploads what changed. Built things (bobsh, .deb files, build-deb/, apt-repo/, the
cursor files) stay on your PC: they're listed in .gitignore.

## The apt package (install BoBSH on any computer with apt)

    bash ./make-deb.sh          build bobsh_1.0_amd64.deb (VERSION=1.1 bash ./make-deb.sh for a new one)
    bash ./make-apt-repo.sh     put it in apt-repo/ (an apt repository is just files)
    bash ./publish-apt.sh       upload apt-repo/ to GitHub Pages (asks you to log in the first time)

Then on any computer with apt, one line:

    curl -fsSL https://timonoob215.github.io/bobsh-apt/install.sh | sudo sh

(install.sh is made by publish-apt.sh: it adds the repository and installs bobsh.
After that, updates come with the normal sudo apt update && sudo apt upgrade.)

BoBSH itself is /bin/bobsh either way (on Mint /bin is the same folder as /usr/bin, so the
package's /usr/bin/bobsh and install.sh's /bin/bobsh are the same file: the last one installed wins).
The commands: the package puts them in /usr/lib/bobsh/bin, install.sh in /usr/local/lib/bobsh/bin
(install.sh's come first). /usr/local/bin/bobsh, the old place, is now a link to /bin/bobsh.

## Sounds

BoB makes little beeps (games, errors, BoB talking). `bobsound all` plays them all,
`bobsound off` / `bobsound on` turns them off/on (in games: V). They are made in
bobos-commands/sound.h and played with aplay or paplay; no speaker = silent.

Music: the games play little synth songs (M = music off/on). Outside the games:

    bobmusic            music on / off (ambient "drift" the first time)
    bobmusic list       all the songs (ambient ones and chiptunes)
    bobmusic night      play one      bobmusic next / bobmusic stop

The songs are written as notes in bobos-commands/music.h. bobmusic plays in the
background until `bobmusic stop` or until you leave the shell (exit, or closing the
terminal). `m-exit` leaves BoBSH but keeps the music playing. The games make it
quiet while you play and let it go on afterwards.

Games: `games` has 11 games. The newest, BoB's Quest (`games quest`, or R in the
menu), is an adventure: you're a stickman, BoB is your buddy, and Grumble the
Dark Wizard stole the village's 3 Light Crystals. It saves your adventure in
~/.local/share/bobos/quest-save.

BoB remembers what you talk about, in `ask` and in the games chat (one memory,
saved in ~/.local/share/bobos/bob-memory.txt), until you tell him to forget it:
say "forget everything", or type /forget, or run `ask forget`.

How loud: `bobvolume` (or O in the games menu) has 4 sliders: all sound, game music,
background music (bobmusic) and sound effects (+ BoB's voice). Saved in
~/.local/share/bobos/volume; music that's playing changes right away.

BoB's browser: `bobweb wikipedia.org` (or `bobweb cute cats` to search) shows real
web pages in the terminal, like carbonyl. It needs Chromium (`sudo apt install chromium`, on Arch `sudo pacman -S chromium`):
it runs Chromium with no window and draws its pictures with coloured blocks, with the
page's words as real letters on top. Mouse = click and scroll, Ctrl+L = address,
Alt+← / Alt+→ = back / forward, Ctrl+R = reload, Ctrl+Q = quit.
F2 = a pointer you move with the arrow keys (Enter = click), F3 = change the look.
In terminals that can show pictures (kitty, WezTerm, Konsole, Ghostty; or foot/xterm with
`sudo apt install libsixel-bin`) pages are shown in real pixels, like a normal browser.
Elsewhere each character shows 6 pixels.
`bobweb --private ...` is like incognito: nothing is kept after you quit. `browse` opens it too (`browse --carb` uses carbonyl instead).

BoB mouse cursors: `python3 ~/BoBSH/cursor/make-cursor.py --install` draws them (green,
rounded like Bibata Modern, with BoB's real face from face.h on the waiting and
"not allowed" cursors) and puts them in ~/.icons/BoB. Then pick BoB in
Menu > Themes > Mouse Pointer. `cursor/preview.png` shows what they look like.
