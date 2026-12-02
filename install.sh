#!/bin/bash
# install.sh - build BoBSH and install it (Linux Mint, Ubuntu, Arch, Fedora...).
#
#   bash ./install.sh        build + install (asks for your password)
#   bobsh                    try it (type exit to go back)
#   chsh -s /bin/bobsh               make it your shell in new terminals
#   chsh -s /bin/bash                go back to bash
#
# What goes where:
#   /bin/bobsh                         the program you start (bobsh.c)
#                                      (on Mint /bin is the same folder as /usr/bin)
#   /usr/local/share/bobsh/bobshrc     BoBSH's start file (bash settings)
#   /usr/local/lib/bobsh/bin/          BoBOS's commands, built for Mint
#                                      (only in BoBSH's PATH, nowhere else)
#   /usr/lib/bobos, /usr/share/bobos   their helpers (same places as in BoBOS)
#   ~/BoBSH/src                        YOUR code: NAME.c/.py/.sh -> command NAME
#                                      (built into ~/.local/share/bobsh/bin)
#
# BoBSH has its own copy of BoBOS's commands in bobos-commands/, so it
# doesn't need the BoBOS folder. To get newer ones from BoBOS:
#   bash ./update-from-bobos.sh   then   bash ./install.sh
set -e
cd "$(dirname "$(readlink -f "$0")")"
SRC=bobos-commands                    # BoBSH's copy of BoBOS's commands
SUDO=sudo
[ "$(id -u)" = 0 ] && SUDO=""          # already root: no sudo needed

# gcc builds the C programs; python3 runs the Python ones (ask, bobweb...).
# Each Linux has its own installer: apt (Mint, Ubuntu), pacman (Arch), dnf (Fedora)
need=""
command -v gcc >/dev/null || need="gcc"
command -v python3 >/dev/null || need="$need python3"
if [ -n "$need" ]; then
  if command -v apt >/dev/null; then $SUDO apt install -y $need
  elif command -v pacman >/dev/null; then $SUDO pacman -S --needed --noconfirm ${need/python3/python}
  elif command -v dnf >/dev/null; then $SUDO dnf install -y $need
  else echo "Please install:$need"; exit 1
  fi
fi

# 1. Build: BoBSH itself, and BoBOS's C commands for this computer
#    (BoBOS builds them "static" for its own small system; here normal)
rm -rf build
mkdir -p build/bin
gcc -O2 -Wall -o build/bobsh bobsh.c
gcc -O2 -Wall -DBOBSH -I$SRC -o build/bin/bobsh-bootscreen $SRC/bootscreen.c
for f in $SRC/*.c; do
  name=$(basename "$f" .c)
  case "$name" in
    myshell|bootscreen|setfont) continue ;;   # BoBOS-only (its shell, its screen)
  esac
  gcc -O2 -Wall -DBOBSH -I$SRC -o "build/bin/$name" "$f"   # -DBOBSH: BoBSH's texts
done
# BoBOS's Python commands that make sense on Mint
for name in ask askc web browse browse-lite bobweb; do
  install -m 755 "$SRC/$name.py" "build/bin/$name"
done
echo "* Built BoBSH and $(ls build/bin | wc -l) BoBOS commands"

# 2. Install
$SUDO install -d /usr/local/lib/bobsh/bin /usr/local/share/bobsh /usr/lib/bobos /usr/share/bobos
$SUDO install -m 755 build/bin/* /usr/local/lib/bobsh/bin/
$SUDO install -m 644 bobshrc /usr/local/share/bobsh/bobshrc
$SUDO install -m 755 bobsh-build /usr/local/lib/bobsh/bin/bobsh-build
# where your src folder is (bobshrc reads this)
echo "BOBSH_SRC=\"$PWD/src\"" | $SUDO tee /usr/local/share/bobsh/paths >/dev/null
$SUDO install -m 644 $SRC/lib/*.py /usr/lib/bobos/
$SUDO install -m 644 $SRC/face.h /usr/share/bobos/face.h
$SUDO install -m 755 build/bobsh /bin/bobsh
# The old place, /usr/local/bin/bobsh: make it a link to the new one,
# so a login shell that still says /usr/local/bin/bobsh keeps working.
$SUDO ln -sf /bin/bobsh /usr/local/bin/bobsh
rm -rf build
echo "* Installed /bin/bobsh"

# 3. /etc/shells is the list of shells you may choose with chsh
if ! grep -qx /bin/bobsh /etc/shells; then
  echo /bin/bobsh | $SUDO tee -a /etc/shells >/dev/null
  echo "* Added /bin/bobsh to /etc/shells"
fi

# 4. A starting ~/.bobshrc (only if you don't have one)
if [ ! -f "$HOME/.bobshrc" ]; then
  cp bobshrc.example "$HOME/.bobshrc"
  echo "* Made ~/.bobshrc (your BoBSH settings: aliases, variables)"
fi

echo "* Your own commands: put NAME.c / NAME.py / NAME.sh in $PWD/src"
echo
echo "Try it now:            bobsh       (then: hello, hi, greet)"
echo "Make it your shell:    chsh -s /bin/bobsh   (then open a new terminal)"
echo "Go back to bash:       chsh -s /bin/bash"
