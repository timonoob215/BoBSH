#!/bin/bash
# publish-github.sh: put BoBSH's code on GitHub, in your repository "BoBSH",
# so any Linux (Arch, Fedora, Mint...) can get it with git and install it:
#     git clone https://github.com/YOURNAME/BoBSH ~/BoBSH
#     cd ~/BoBSH && bash ./install.sh
#
# (The apt page, bobsh-apt, is something else: ready-made packages for
#  Mint/Ubuntu/Debian. This one is the code itself, for every Linux.)
#
# It uses "gh", GitHub's own command, to log in and make the repository.
# Run:  bash ./publish-github.sh                   (first time and every update)
#       bash ./publish-github.sh "what I changed"  (with your own note)
# What doesn't go up (built programs, .deb files...) is listed in .gitignore.
set -e
cd "$(dirname "$(readlink -f "$0")")"
REPO=BoBSH
NOTE=${1:-"BoBSH update"}

# 0. git and gh (first time only)
if ! command -v gh >/dev/null || ! command -v git >/dev/null; then
  if command -v apt >/dev/null; then sudo apt install -y gh git
  elif command -v pacman >/dev/null; then sudo pacman -S --needed github-cli git
  else echo "Please install git and gh (GitHub CLI) first."; exit 1
  fi
fi

# 1. Log in to GitHub (opens your web browser the first time)
gh auth status >/dev/null 2>&1 || gh auth login --web --git-protocol https
gh auth setup-git                         # lets git push with that login
ME=$(gh api user --jq .login)
echo "GitHub user: $ME"

# 2. This folder becomes a git repository (once), and we save a "commit":
#    a snapshot of all the files, with a note about what changed
[ -d .git ] || git init -q -b main
git config user.name "$ME"
git config user.email "$ME@users.noreply.github.com"
git add -A
if git commit -q -m "$NOTE"; then
  echo "Saved: $NOTE"
else
  echo "(nothing changed since last time)"
fi

# 3. Make the GitHub repository the first time, then upload
if ! gh repo view "$ME/$REPO" >/dev/null 2>&1; then
  gh repo create "$REPO" --public --description "BoBSH - BoB's shell: bash dressed up like BoBOS"
fi
git remote get-url origin >/dev/null 2>&1 || \
  git remote add origin "https://github.com/$ME/$REPO.git"
git push -u origin main

echo
echo "Done! The code: https://github.com/$ME/$REPO"
echo "On any Linux:   git clone https://github.com/$ME/$REPO ~/BoBSH && cd ~/BoBSH && bash ./install.sh"
