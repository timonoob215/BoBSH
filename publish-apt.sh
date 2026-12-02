#!/bin/bash
# publish-apt.sh: upload apt-repo/ to GitHub Pages, so anyone can
# "apt install bobsh" from https://YOURNAME.github.io/bobsh-apt
#
# It uses "gh", GitHub's own command, to log in, make the repository and
# turn on Pages. First time only:  sudo apt install -y gh git
# Run:  bash ./publish-apt.sh   (run it again after every make-apt-repo.sh)
set -e
cd "$(dirname "$(readlink -f "$0")")"
REPO=bobsh-apt

[ -f apt-repo/dists/stable/Release ] || bash ./make-apt-repo.sh

# 1. Log in to GitHub (opens your web browser the first time)
gh auth status >/dev/null 2>&1 || gh auth login --web --git-protocol https
gh auth setup-git                         # lets git push with that login
ME=$(gh api user --jq .login)
echo "GitHub user: $ME"

# 2. apt-repo/ is its own small git repository (separate from BoBSH's)
URL="https://$ME.github.io/$REPO"

# The one-line installer: people run
#   curl -fsSL $URL/install.sh | sudo sh
# and it adds this repository to their apt and installs bobsh.
cat > apt-repo/install.sh <<EOF
#!/bin/sh
# Installs BoBSH (BoB's shell): adds its apt repository, then installs it.
# Later updates come with the normal:  sudo apt update && sudo apt upgrade
set -e
if [ "\$(id -u)" != 0 ]; then
  echo "Please run it with sudo:  curl -fsSL $URL/install.sh | sudo sh"
  exit 1
fi
echo "deb [trusted=yes] $URL stable main" > /etc/apt/sources.list.d/bobsh.list
# refresh ONLY BoBSH's list (so another broken repository can't stop us)
apt-get update -o Dir::Etc::sourcelist=sources.list.d/bobsh.list \\
  -o Dir::Etc::sourceparts=- -o APT::Get::List-Cleanup=0
apt-get install -y bobsh
echo
echo "BoBSH is installed! Start it with: bobsh"
echo "Make it your shell:  chsh -s /bin/bobsh   (then log out and in)"
EOF

cd apt-repo
[ -d .git ] || git init -q -b main
git config user.name "$ME"
git config user.email "$ME@users.noreply.github.com"
git add -A
git commit -q -m "BoBSH apt repository update" || echo "(nothing changed)"

# 3. Make the GitHub repository the first time, then upload
if ! gh repo view "$ME/$REPO" >/dev/null 2>&1; then
  gh repo create "$REPO" --public --description "apt repository for BoBSH"
fi
git remote get-url origin >/dev/null 2>&1 || \
  git remote add origin "https://github.com/$ME/$REPO.git"
git push -u origin main

# 4. Turn on GitHub Pages (serves the main branch as a website)
gh api -X POST "repos/$ME/$REPO/pages" -f "source[branch]=main" -f "source[path]=/" \
  >/dev/null 2>&1 && echo "GitHub Pages turned on" || true

echo
echo "Done! In 1-2 minutes it's online at: $URL"
echo "Anyone can install BoBSH with ONE line:"
echo "  curl -fsSL $URL/install.sh | sudo sh"
echo "(no curl? use:  wget -qO- $URL/install.sh | sudo sh)"
