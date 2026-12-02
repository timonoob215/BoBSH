#!/bin/bash
# make-deb.sh: turn BoBSH into a .deb package, so any computer with apt can
# install it:  sudo apt install bobsh   (after adding the repository, see
# make-apt-repo.sh and publish-apt.sh).
#
# A .deb is an archive with two parts:
#   DEBIAN/control   a small text file: name, version, what it needs (Depends)
#   everything else  files copied to the same place on the PC that installs it
#   (DEBIAN/postinst and postrm: small scripts apt runs after installing/removing)
#
# Ours puts:
#   /usr/bin/bobsh                 the shell (bobsh.c)
#   /usr/share/bobsh/bobshrc       its start file
#   /usr/lib/bobsh/bin/            BoB's commands (edit, games, draw, ask ...)
#   /usr/lib/bobos, /usr/share/bobos   the helpers they use (AI, faces)
#
# The programs are built "static" (everything inside them), so the package
# works on other Ubuntu/Debian/Mint versions too, not only on this one.
#
# Run:      bash ./make-deb.sh
# Try it:   sudo apt install ./bobsh_1.0_amd64.deb
set -e
cd "$(dirname "$(readlink -f "$0")")"

VERSION=${VERSION:-1.0}
SRC=bobos-commands
PKG=build-deb/bobsh                  # the folder we fill, then pack
command -v gcc >/dev/null || { echo "need gcc: sudo apt install gcc"; exit 1; }

# 1. Lay out the files exactly where they go on the installing PC
rm -rf build-deb
mkdir -p $PKG/DEBIAN $PKG/usr/bin $PKG/usr/share/bobsh $PKG/usr/lib/bobsh/bin \
         $PKG/usr/lib/bobos $PKG/usr/share/bobos $PKG/usr/share/doc/bobsh

# 2. Build: BoBSH and BoB's C commands (static, with BoBSH's texts: -DBOBSH)
gcc -O2 -Wall -static -o $PKG/usr/bin/bobsh bobsh.c
gcc -O2 -Wall -static -DBOBSH -I$SRC -o $PKG/usr/lib/bobsh/bin/bobsh-bootscreen $SRC/bootscreen.c
for f in $SRC/*.c; do
  name=$(basename "$f" .c)
  case "$name" in
    myshell|bootscreen|setfont) continue ;;   # BoBOS-only (its shell, its screen)
  esac
  gcc -O2 -Wall -static -DBOBSH -I$SRC -o "$PKG/usr/lib/bobsh/bin/$name" "$f"
done
for name in ask askc web browse browse-lite bobweb; do  # the Python commands
  install -m 755 "$SRC/$name.py" "$PKG/usr/lib/bobsh/bin/$name"
done
install -m 755 bobsh-build $PKG/usr/lib/bobsh/bin/bobsh-build
install -m 644 bobshrc bobshrc.example $PKG/usr/share/bobsh/
install -m 644 $SRC/lib/*.py $PKG/usr/lib/bobos/
install -m 644 $SRC/face.h $PKG/usr/share/bobos/face.h
install -m 644 README.md $PKG/usr/share/doc/bobsh/README.md
strip $PKG/usr/bin/bobsh $(file $PKG/usr/lib/bobsh/bin/* | grep ELF | cut -d: -f1)   # smaller

# 3. The control file: what this package is and what it needs
SIZE=$(du -sk $PKG | cut -f1)
cat > $PKG/DEBIAN/control <<EOF
Package: bobsh
Version: $VERSION
Architecture: amd64
Maintainer: BoB <bob@bobos.invalid>
Installed-Size: $SIZE
Depends: bash, python3
Recommends: gcc
Suggests: elinks, tcc
Section: shells
Priority: optional
Homepage: https://github.com/
Description: BoBSH - BoB's shell (bash with BoB)
 BoBSH is bash dressed up like BoBOS: BoB's start screen, a coloured prompt,
 and BoB's commands: edit (an editor like nano), games (11 games, play
 against BoB), draw and view (pixel art), roll, usage, sysinfo, and ask/askc
 (talk to BoB through an AI service of your choice).
 Start it with: bobsh    Make it your shell: chsh -s /bin/bobsh
EOF

# 4. After installing: add BoBSH to /etc/shells (so chsh accepts it).
#    After removing: take it out again.
cat > $PKG/DEBIAN/postinst <<'EOF'
#!/bin/sh
set -e
if [ "$1" = configure ]; then
  # /bin/bobsh and /usr/bin/bobsh are the same file (on Ubuntu/Mint /bin -> /usr/bin)
  for s in /bin/bobsh /usr/bin/bobsh; do
    add-shell $s 2>/dev/null || grep -qx $s /etc/shells || echo $s >> /etc/shells
  done
fi
EOF
cat > $PKG/DEBIAN/postrm <<'EOF'
#!/bin/sh
set -e
if [ "$1" = remove ] || [ "$1" = purge ]; then
  remove-shell /bin/bobsh 2>/dev/null || true
  remove-shell /usr/bin/bobsh 2>/dev/null || true
fi
EOF
chmod 755 $PKG/DEBIAN/postinst $PKG/DEBIAN/postrm

# 5. Pack it (--root-owner-group: files belong to root on the installing PC)
dpkg-deb --root-owner-group --build $PKG "bobsh_${VERSION}_amd64.deb" >/dev/null
echo "* Made bobsh_${VERSION}_amd64.deb ($(du -h bobsh_${VERSION}_amd64.deb | cut -f1))"
echo "  Try it:  sudo apt install ./bobsh_${VERSION}_amd64.deb"
echo "  Put it online: bash ./make-apt-repo.sh  then  bash ./publish-apt.sh"
