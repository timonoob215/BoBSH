#!/bin/bash
# update-from-bobos.sh - copy BoBOS's newest commands into BoBSH.
#
# BoBSH keeps its own copy of BoBOS's commands in bobos-commands/,
# so it works even without the BoBOS folder. When you improve a
# command in BoBOS (edit, run, bob, games...), run this, then
# bash ./install.sh   to use the new version in BoBSH.
#
#   bash ./update-from-bobos.sh            (BoBOS in ~/BoBOS)
#   bash ./update-from-bobos.sh /some/BoBOS
set -e
cd "$(dirname "$(readlink -f "$0")")"
BOBOS="${1:-$HOME/BoBOS}"
[ -d "$BOBOS/src" ] || { echo "No BoBOS found in $BOBOS"; exit 1; }
mkdir -p bobos-commands/lib
for f in "$BOBOS"/src/*.c; do
  case "$(basename "$f" .c)" in myshell|setfont|scrollkeys|fbdraw) continue ;; esac   # BoBOS-only
  cp "$f" bobos-commands/
done
cp "$BOBOS"/src/*.h bobos-commands/
for n in ask askc web browse browse-lite; do cp "$BOBOS/src/$n.py" bobos-commands/; done
cp "$BOBOS"/src/lib/bobface.py "$BOBOS"/src/lib/bobai.py "$BOBOS"/src/lib/bobhtml.py bobos-commands/lib/
echo "* Copied BoBOS's commands from $BOBOS. Now run:  bash ./install.sh"
