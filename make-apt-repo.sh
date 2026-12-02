#!/bin/bash
# make-apt-repo.sh: build an apt "repository" folder (apt-repo/) for BoBSH.
#
# An apt repository is just files on a web server, laid out like this:
#   pool/main/bobsh_1.0_amd64.deb             the package itself
#   dists/stable/main/binary-amd64/Packages   list of packages: name, version,
#                                             where the .deb is, its checksum
#   dists/stable/Release                      the index: checksums of the lists
# "apt update" downloads Release + Packages; "apt install bobsh" then finds
# bobsh in Packages and downloads the .deb from pool/.
#
# Run:  bash ./make-apt-repo.sh     (then bash ./publish-apt.sh to upload it)
set -e
cd "$(dirname "$(readlink -f "$0")")"

# Use the newest .deb; build one first if there is none
DEB=$(ls -t bobsh_*_amd64.deb 2>/dev/null | head -1)
if [ -z "$DEB" ]; then
  bash ./make-deb.sh
  DEB=$(ls -t bobsh_*_amd64.deb | head -1)
fi
echo "Using $DEB"

R=apt-repo
LIST=dists/stable/main/binary-amd64
mkdir -p $R/pool/main $R/$LIST
rm -f $R/pool/main/*.deb               # keep only the newest version (smaller upload)
cp "$DEB" $R/pool/main/

# Packages: the package's own control file plus where to find it and checksums
: > $R/$LIST/Packages
for d in $R/pool/main/*.deb; do
  rel=${d#$R/}                          # path as seen from the repo's top
  dpkg-deb -f "$d" >> $R/$LIST/Packages
  {
    echo "Filename: $rel"
    echo "Size: $(stat -c %s "$d")"
    echo "MD5sum: $(md5sum < "$d" | cut -d' ' -f1)"
    echo "SHA256: $(sha256sum < "$d" | cut -d' ' -f1)"
    echo
  } >> $R/$LIST/Packages
done
gzip -9 -n -k -f $R/$LIST/Packages

# Release: lists every index file with its size and checksum, so apt can
# tell if a download got damaged
cd $R/dists/stable
{
  echo "Origin: BoBSH"
  echo "Label: BoBSH"
  echo "Suite: stable"
  echo "Codename: stable"
  echo "Architectures: amd64"
  echo "Components: main"
  echo "Description: BoBSH packages"
  echo "Date: $(LC_ALL=C date -Ru)"
  echo "MD5Sum:"
  for f in main/binary-amd64/Packages main/binary-amd64/Packages.gz; do
    echo " $(md5sum < $f | cut -d' ' -f1) $(stat -c %s $f) $f"
  done
  echo "SHA256:"
  for f in main/binary-amd64/Packages main/binary-amd64/Packages.gz; do
    echo " $(sha256sum < $f | cut -d' ' -f1) $(stat -c %s $f) $f"
  done
} > Release
cd ../..

# A front page for people who open the address in a web browser
cat > index.html <<'EOF'
<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>BoBSH apt repository</title></head>
<body style="font-family:sans-serif;max-width:46em;margin:2em auto">
<h1>BoBSH</h1>
<p>BoB's shell: bash with BoB, his games, an editor, pixel art and an AI helper.</p>
<p>Install it on Ubuntu, Linux Mint, Debian (any computer with apt) (copy this line into a terminal):</p>
<pre id="cmd"></pre>
<p>Then start it with: <code>bobsh</code>  (make it your shell: <code>chsh -s /bin/bobsh</code>)</p>
<script>
var u = location.href.replace(/index\.html$/, "").replace(/\/?$/, "");
document.getElementById("cmd").textContent =
 'curl -fsSL ' + u + '/install.sh | sudo sh';
</script>
</body></html>
EOF
touch .nojekyll                         # tell GitHub Pages to serve files as they are
echo "Made $R/ (upload it with: bash ./publish-apt.sh)"
