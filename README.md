# 🐕 DiskHound

[![CI](https://github.com/noa16-06/diskhound/actions/workflows/ci.yml/badge.svg)](https://github.com/noa16-06/diskhound/actions/workflows/ci.yml)

**DiskHound sniffs out what's eating your disk space.**

A fast, minimal disk usage analyzer for Linux, written in C with GTK4.
It shows every folder and file in the current directory with its real,
recursively computed disk usage — largest first, with a bar chart — so you
can spot the space hogs at a glance and delete them on the spot.

## Features

- 📊 **Sorted by size** — biggest folders first, with a relative-size bar
- 📁 **Click to explore** — click a folder to descend into it
- ⬅️ **Browser-style navigation** — Back button (history) and Up button
- 🗑️ **Delete right there** — trash button on every row, with a confirmation
  dialog offering *Move to trash* or *Delete permanently* (which frees the
  space immediately)
- 🧵 **Non-blocking** — scanning and deleting run in worker threads, so the
  UI never freezes, even on huge directories
- 💾 **Real disk usage** — sizes are based on allocated blocks
  (like `du`), not just file lengths; symlinks are not followed
- 📉 **Status bar** — item count, total size, and free space on the drive

## Requirements

- Linux
- GTK 4
- GCC and Make

Install the build dependencies:

```sh
# Fedora
sudo dnf install gcc make gtk4-devel

# Debian / Ubuntu
sudo apt install gcc make libgtk-4-dev

# Arch
sudo pacman -S gcc make gtk4
```

## Build & Run

```sh
make
./diskhound
```

DiskHound starts in your home directory.

## Usage

| Action | Shortcut | Effect |
| --- | --- | --- |
| Click a folder row | | Descend into that folder |
| ← (Back) | Alt+← | Return to the previously visited folder |
| ↑ (Up) | Alt+↑ | Go to the parent folder |
| ⟳ (Refresh) | F5 / Ctrl+R | Rescan the current folder |
| 🗑 on a row | | Delete that entry (with confirmation) |
| Quit | Ctrl+Q | Close DiskHound |

Each row also shows what percentage of the current folder's total an entry
takes up; the size bar turns orange above 15 % and red above 35 %.

> ⚠️ **“Delete permanently” is irreversible.** It removes the entry and all
> of its contents and immediately frees the space. When in doubt, use
> *Move to trash* — but note that trashed files still occupy disk space
> until you empty the trash.

## How it works

DiskHound walks the directory tree with `opendir`/`readdir` and sums
`st_blocks` from `lstat`, giving actual allocated disk usage. Each scan runs
on a background `GThread`; results are handed to the GTK main loop via
`g_idle_add`. A generation counter cancels stale scans when you navigate
away before a scan finishes.

## Project structure

```
src/
├── main.c     Entry point: GtkApplication setup and initial state
├── app.h      Shared App struct passed to every module
├── ui.c/.h    Window, header bar, list rows, CSS, navigation, shortcuts
├── scanner.c/.h  Recursive size computation on a worker thread
└── delete.c/.h   Trash / permanent delete with confirmation dialog
```

## License

[MIT](LICENSE) © 2026 noa16-06
