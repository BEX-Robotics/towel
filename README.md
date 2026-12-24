# Towel

*Always know where your HEAD is.*

A fast, native git client for Linux, macOS and Windows. Qt 6 Widgets with everything
custom-painted, libgit2 for reading, your own `git` for every write. No Electron, no web
engine: under 100 MB resident with a 12,700-commit repository open, and history costs
~48 bytes per commit. Free and open source (GPL-3.0).

![The commit graph of cli/cli in Towel](docs/img/hero.png)

## What it does

- **Commit graph**: colored lanes, avatars (GitHub / Gravatar), branch and tag pills,
  and a size icon per commit, from a pencil for a one-liner to the big bang for a sweeping change
- **Diffs**: unified or split, hunks or full file, word-level marks, syntax highlighting,
  image diffs; select commits (Ctrl+click, Shift+click) and right-click to see **their changes
  together** or to **compare** two
- **Blame and file history**: right-click a file; click a blamed line to jump to its commit
- **Search** by message, author, SHA or branch, or `code:text` and `file:path` across history
- **Commit**: stage files or hunks, amend, stash, edit messages; **undo** for anything that
  moved a branch
- **Undo any part of a change**: right-click a file, a block or one change inside a line in
  a diff. An unpushed commit loses it, moved to your uncommitted changes or deleted (Undo
  puts it back); a pushed one has it reverted in your files; uncommitted work has it
  discarded. "Cancel commit" takes a whole unpushed commit out of the branch
- **Reorder commits by dragging them** in the graph (the current branch's unpushed ones), or
  squash, fixup, drop and reword in the interactive rebase editor
- **Sync**: fetch, pull (`--rebase --autostash`), push (`--force-with-lease` when needed)
- **Branches**: check out, hide or solo branches in the graph, worktrees, open pull requests
  (through GitHub's `gh`)
- **Merge conflicts**: resolve each one with Ours / Theirs / Both, side by side
- **Command palette** (Ctrl+Shift+P): every command, branch and repository by a few letters
- **Light or dark**, as the desktop is set and switching with it; "Look" in the command palette picks one
- **Tabs** for several repositories; clone or start a new one from the app
- History loads off the UI thread with libgit2 (66k commits in ~0.6 s); writes run `git`, so
  your SSH keys, hooks and config just work

| | |
|---|---|
| ![Blame](docs/img/blame.png) | ![Command palette](docs/img/palette.png) |
| ![Comparing two commits](docs/img/compare.png) | ![Resolving a merge conflict](docs/img/conflict.png) |

## Download

Grab the latest build from [Releases](https://github.com/BEX-Robotics/towel/releases/latest):

- **Ubuntu 26.04:** `sudo apt install ./Towel-…-ubuntu-26.04-amd64.deb` (small: it uses
  the system's Qt). It adds Towel's apt repository, so later releases arrive with the
  system's updates. Or add the repository first and install from it:

  ```sh
  sudo wget -qO /usr/share/keyrings/towel.asc https://bex-robotics.github.io/towel/apt/towel.asc
  printf 'Types: deb\nURIs: https://bex-robotics.github.io/towel/apt\nSuites: resolute\nComponents: main\nSigned-By: /usr/share/keyrings/towel.asc\n' \
    | sudo tee /etc/apt/sources.list.d/towel.sources
  sudo apt update && sudo apt install towel
  ```
- **Linux:** `Towel-…-linux-x86_64.AppImage`. Make it executable (`chmod +x`) and run it. Or
  the Flatpak, sandboxed: `flatpak install --user Towel-…-linux-x86_64.flatpak` (it takes KDE's
  runtime from Flathub, so add the Flathub remote first if your system lacks it). On Arch,
  [`packaging/aur`](packaging/aur) builds it from source.
- **macOS (Apple Silicon):** `brew install --cask bex-robotics/tap/towel`, or
  `Towel-…-macos-arm64.dmg`. The app is not signed yet, so from the dmg, the first time,
  right-click it → Open.
- **Windows:** `scoop bucket add bex-robotics https://github.com/BEX-Robotics/scoop-bucket`, then
  `scoop install bex-robotics/towel`; or `Towel-…-windows-x64.zip`: unzip anywhere and run
  `towel.exe`. SmartScreen may warn because the app is not signed yet: More info → Run anyway.

Towel needs `git` on your PATH for pushing, pulling and committing.

## Build

```sh
sudo apt install cmake ninja-build qt6-base-dev \
    libkf6syntaxhighlighting-dev libgit2-dev libkrb5-dev
cmake -B build -G Ninja && cmake --build build
./build/towel /path/to/repo
cmake --install build --prefix ~/.local   # optional: Towel in the app menu, for your user
```

Install a `git-towel` symlink on your `PATH` to get `git towel`.

## Keys

| Key | Action |
|---|---|
| ↑ ↓ / j k, PgUp PgDn, Home End | move through history |
| Ctrl+F, Enter / Shift+Enter | search, next / previous match |
| Esc | close diff |
| Alt+↑ / Alt+↓ | previous / next file in the diff |
| F5 / Ctrl+R | refresh (also automatic when the window regains focus) |
| Ctrl+click, Shift+click | select commits, or a range; right-click: their changes together, compare two, squash |
| drag, Ctrl+Shift+↑ / ↓ | reorder unpushed commits (Ctrl+Z undoes) |
| Ctrl+Shift+P / F1 | command palette |
| Ctrl+Tab / Ctrl+Shift+Tab, Ctrl+W | next / previous repository tab, close tab |
| Ctrl+O | open repository |
| Ctrl+scroll, Ctrl+= / Ctrl+-, Ctrl+0 | zoom in / out, reset |

## License

GPL-3.0-or-later
