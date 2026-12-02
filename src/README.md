# Your BoBSH commands

Every file here becomes a command in BoBSH, named like the file without its ending:

| file        | command | how it runs        |
|-------------|---------|--------------------|
| `hello.c`   | `hello` | compiled with gcc  |
| `hi.py`     | `hi`    | python3            |
| `greet.sh`  | `greet` | bash               |

Make a new one: `edit mycommand.py`, write it, save (Ctrl+S), quit (Ctrl+X), press Enter:
BoBSH builds it and `mycommand` works. Change it: same thing, it rebuilds by itself.
Delete the file and the command goes away.

The commands live in `~/.local/share/bobsh/bin` (only BoBSH uses them).
Type `bobsh-build --all` to rebuild everything.
This folder is `~/BoBSH/src`.
