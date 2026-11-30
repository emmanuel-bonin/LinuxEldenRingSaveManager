# Elden Ring Save Manager

A small GTK4 desktop app for keeping named snapshots of your Elden Ring save on
Linux. Point it at the folder where the game keeps its `.sl2` files, give a
snapshot a name, and restore it later with two clicks.

It only ever copies files. Save contents are never parsed, edited or
re-encoded, so nothing in here can corrupt a save that the game itself would
accept.

## Requirements

- GTK 4.12 or newer, with development headers (`gtk4` / `gtk4-devel`)
- `gcc`, `make`, `pkg-config`
- Elden Ring installed through Steam/Proton — or any folder containing `.sl2`
  files, if you run the game some other way

## Install

```sh
curl -fsSL https://raw.githubusercontent.com/emmanuel-bonin/LinuxEldenRingSaveManager/main/install.sh | sh
```

The script checks for `gcc`, `make`, `pkg-config` and GTK 4, lists anything
missing and asks before installing it through your package manager
(`pacman`, `apt`, `dnf`, `zypper`, `apk` or `xbps`). It then downloads the
sources, builds them, and installs the binary to `/usr/local/bin/ersm`. Root is
needed for the package install and the final copy, so expect a `sudo` prompt.

Options, if you pipe into `sh -s --`:

| Option | Effect |
| --- | --- |
| `-y`, `--yes` | install packages without asking (required when there is no terminal) |
| `--prefix=DIR` | install into `DIR/bin` instead of `/usr/local/bin` |
| `--ref=NAME` | build a specific branch or tag |

Uninstall with `sudo rm /usr/local/bin/ersm`. Your saves and settings are left
alone — delete `~/.elden-ring-save-manager` as well to remove those.

## Build by hand

```sh
make          # builds ./ersm
./ersm
make clean    # removes objects and the binary
```

The `Makefile` has no install target: copy `ersm` wherever you like, or let
`install.sh` do it. Run from a checkout, the script skips the download and
builds the sources in the current directory.

## First run

On first launch a **Welcome** dialog asks for your Elden Ring save folder.

The app tries to fill it in for you by scanning the usual Steam locations:

- `~/.local/share/Steam`
- `~/.steam/steam`
- `~/.var/app/com.valvesoftware.Steam/.local/share/Steam` (Flatpak)

inside each it looks for
`steamapps/compatdata/1245620/pfx/drive_c/users/steamuser/AppData/Roaming/EldenRing`
and picks the first subdirectory holding a `.sl2` file. That subdirectory is
named after your SteamID64, which is why it has to be discovered rather than
hardcoded.

The hint under the field tells you where you stand:

| Hint | Meaning |
| --- | --- |
| *Required: the folder that contains ER0000.sl2.* | nothing entered yet |
| *This folder does not exist.* | typo or wrong path — **Continue** stays disabled |
| *Folder found, but it contains no .sl2 file.* | accepted, but probably the wrong folder |
| *Save files found.* | all good |

**Quit** (or closing the dialog) on first run exits the app — without a save
folder there is nothing it can do.

If a previously configured folder has disappeared, you get a warning at startup
pointing you back at **Settings → Configure…**.

## Using it

- **New Save** — asks for a name, then snapshots the current game save.
- **Save to Main** — snapshots the current game save straight into the main
  save, replacing what was in it. The first click creates it.
- **Load** — select a row and click Load, or double-click the row.
- **Delete** — select a row and click Delete. Removes the files permanently.
  Disabled for the main save.
- **Ctrl+Q** — quit. Also under File → Quit.

Each row carries two small buttons: a pencil to rename the save, and an outline
star to make it the main save.

Single click selects a row; double click loads it. Delete and Save to Main ask
for confirmation first. Load does not.

### The main save

One save can be marked as **main** — the run you keep coming back to, as
opposed to the checkpoints you keep around. It shows a filled star and is pinned
to the top of the list whatever the sort order, and **Save to Main** overwrites
it in one click instead of asking for a name.

**It cannot be deleted.** Delete stays greyed out while it is selected, and the
refusal is in the file-handling code too, so nothing can remove it by accident.
To get rid of it, star another save first — the pin moves, and the former main
save becomes deletable like any other.

Apart from that it is an ordinary save: listed, loaded and renamed like the
rest. With nothing marked yet, **Save to Main** creates a save called *Main
save* and marks it; the pencil renames it.

It is not the same thing as the one-off **backup** taken at first launch, which
the manager never writes to again.

### Sorting

**Sort by: Name / Date** above the list. Clicking the active key flips the
direction (▲ ascending, ▼ descending); clicking the other one switches key. The
choice is remembered between runs. Date order is the order the saves were taken
in. The main save stays on top in every order.

> ⚠️ **Load applies immediately, with no confirmation. It overwrites your live
> Elden Ring save and cannot be undone.** A double-click on a row is enough.
> The app does not back up what it is about to replace. Close the game before
> loading — Elden Ring writes its save on exit and will clobber whatever you
> just restored. If the current state matters, take a New Save of it first.

## Where your files live

| Path | What |
| --- | --- |
| `~/.elden-ring-save-manager/config.ini` | settings and the list of snapshot names |
| `<data dir>/saves/save_YYYYmmdd_HHMMSS/` | one directory per snapshot, holding the copied `.sl2` files |

The config file location is fixed and cannot be changed. The **data directory**
can — Settings → Configure… has a second field for it. It defaults to
`~/.elden-ring-save-manager`, and snapshots always go in a `saves/`
subdirectory of whatever you set.

If you move the data directory while snapshots exist, you are asked whether to
**Move Them** or **Leave Them**. Leaving them behind keeps the files where they
are but drops them from the list. Moving copies file by file, so it works
across filesystems (handy for parking snapshots on another drive).

`config.ini` is plain INI and safe to read or edit by hand while the app is
closed:

```ini
[general]
game_save_dir=/home/you/.local/share/Steam/steamapps/compatdata/1245620/pfx/drive_c/users/steamuser/AppData/Roaming/EldenRing/76561198000000000
data_dir=/home/you/.elden-ring-save-manager
main_slot=save_20261114_181500
sort_by=date
sort_desc=false

[saves]
save_20261114_140233=Before Radahn
save_20261114_181500=NG+ start
```

Each key under `[saves]` is a snapshot directory name; the value is the name
shown in the list.

`main_slot` is the snapshot marked as main, and is absent when there is none.
`sort_by` is `date` or `name` — anything else falls back to `date` — and
`sort_desc` reverses the order.

## How it works

- A snapshot copies every `*.sl2` and `*.sl2.bak` file out of the game folder
  into a new timestamped directory. Loading copies them back, overwriting.
- Slot directories are named `save_YYYYmmdd_HHMMSS`, with a `_1`, `_2`… suffix
  if that second already has a snapshot. The display name you type lives in
  `config.ini`, not in the directory name, so a rename only edits the config and
  never touches the save files.
- **Save to Main** reuses the main save's existing directory, so the timestamp
  it shows stays the one it was first taken at, and its name is left alone.
- A snapshot that fails mid-copy is cleaned up rather than left half-written.
- Snapshotting a folder with no `.sl2` files is reported as an error instead of
  creating an empty slot.
- Snapshots whose directory has been moved or deleted outside the app are
  hidden from the list, since they cannot be loaded. Their `config.ini` entry
  stays behind.

## Source layout

Sources live in `src/`, their headers in `headers/`.

| File | Contents |
| --- | --- |
| `src/main.c` | GTK UI: window, list, dialogs, menu actions |
| `src/config.c` / `headers/config.h` | `config.ini` handling, path resolution, Steam detection, snapshot registry |
| `src/saves.c` / `headers/saves.h` | the filesystem work: copy, move, delete |
| `install.sh` | dependency check, build and install, for `curl … \| sh` |

The UI uses a plain menu bar rather than a header bar, so your window manager
draws its own titlebar and the app matches the rest of your desktop. Styling is
opacity-based, so it stays readable in both light and dark themes.

## Limitations

- No backup of the live save before a Load.
- The list does not watch the filesystem; changes made outside the app show up
  the next time the list refreshes.
- Snapshot names are not checked for uniqueness.
- Single profile only: one game save folder at a time.
- No license file yet, so no usage terms are granted.
