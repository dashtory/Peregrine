<div align="center">

<img src="data/icons/hicolor/scalable/apps/io.github.dashtory.Peregrine.svg" width="128" height="128" alt="Peregrine's icon">

# Peregrine

**Manage files with ease.**

An enhanced file manager for the Linux desktop that brings together the best
practices of file management and puts ease of use first.

[![CI](https://github.com/dashtory/Peregrine/actions/workflows/ci.yml/badge.svg)](https://github.com/dashtory/Peregrine/actions/workflows/ci.yml)
[![Flatpak](https://github.com/dashtory/Peregrine/actions/workflows/flatpak.yml/badge.svg)](https://github.com/dashtory/Peregrine/actions/workflows/flatpak.yml)
[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue)](LICENSE)
[![GTK 4](https://img.shields.io/badge/GTK-4.24-4a86cf?logo=gtk&logoColor=white)](https://gtk.org)
[![libadwaita](https://img.shields.io/badge/libadwaita-1.10-3584e4)](https://gnome.pages.gitlab.gnome.org/libadwaita/)
[![Platform: Linux](https://img.shields.io/badge/platform-Linux-555?logo=linux&logoColor=white)](#installation)

[Installation](#installation) ·
[Features](#features) ·
[Keyboard shortcuts](#keyboard-shortcuts) ·
[Building](#building-from-source) ·
[Contributing](#contributing)

</div>

<br>

![Peregrine showing a home folder as a list, with Documents opened in place](data/screenshots/readme/list.png)

## About

Peregrine is a file manager for people who spend their day among files. It
keeps the window quiet and compact, opens folders where you already are, and
puts the everyday work (renaming, previewing, copying, packing) one key or
one click away, with a clear answer whenever a choice has to be made.

It is based on [GNOME Files](https://apps.gnome.org/Nautilus/) (Nautilus)
and keeps its foundations: search, network locations, removable media,
scripts and extensions. Peregrine installs under its own name, so it lives
beside Files without touching it.

### Highlights

- **Folders open in place.** The list is a tree you can select, drag and
  drop across.
- **A sidebar you arrange yourself.** Sections you can collapse, reorder and
  trim.
- **Preview with the space bar.** Images, PDF, text, audio and video.
- **Renaming made fast.** In place, from name to name with Tab, or many
  files at once with templates.
- **Undo that remembers.** Up to fifty steps back and forth.
- **Fewer dialogs.** New Folder, Duplicate and Compress happen at once.

## Installation

### Flatpak bundle

Each [release](https://github.com/dashtory/Peregrine/releases) comes with a
Flatpak bundle that runs on any distribution. The first release, 0.1.0, is
being prepared; until it is out, [build from source](#building-from-source).

```sh
# The runtime comes from Flathub; add it once if it is not set up yet.
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo

flatpak install --user io.github.dashtory.Peregrine.flatpak
flatpak run io.github.dashtory.Peregrine
```

### Coming next

Flathub, the AUR, Fedora (COPR) and Ubuntu (PPA) are planned after the first
release. Native packages need GTK 4.24 and libadwaita 1.10, which the newest
distribution releases ship; on older ones, use the Flatpak.

## Features

### Folders open in place

| What | How |
|---|---|
| Open a folder under its own row, as deep as you need | Click the arrow beside it, or press <kbd>→</kbd>; <kbd>←</kbd> closes it. With several folders selected, both keys act on all of them. |
| Select across levels and act on everything at once | Select rows in different open folders and copy, move, compress or delete them together. An item inside a selected folder is never handled twice, and undo puts every moved item back in its own folder. |
| Drop anywhere in the tree | Drop on a row inside an open folder: the files land in that folder, which lights up as the target. |
| Open a folder while dragging | Rest a drag on a folder in the list, the grid or the sidebar; it blinks and opens. |
| See a selection before you make it | Drag a rectangle: the rows it will select light up as you go. |
| Jump to a file by name | Type the first letters of its name. |

![Pictures in a grid with even columns](data/screenshots/readme/grid.png)

The grid keeps even columns at every icon size. Only an item's icon and name
take a click, so a drag from the space between items starts a selection. In
the list, rows alternate in shade, so a line is easy to follow across its
columns.

### A sidebar you arrange yourself

| What | How |
|---|---|
| Three sections: Favorites, Locations, Other Drives | Click the chevron in a section's header to collapse or expand it. |
| Your own order of Favorites | Drag an item up or down; the others make room as you go. |
| Only what you use | Right-click an item and choose **Unpin from Sidebar**; pin a folder back with **Pin to Sidebar** in its menu. |
| Choose what it shows | **Preferences → Sidebar** lists every place and every kind of drive with a checkbox. |
| Drives that are not mounted | They wait in Other Drives, dimmed; a click mounts and opens one. |
| Cloud accounts | Signed-in accounts appear in Locations with their sync state. |
| The computer view | The entry named after your computer shows the system disk, every volume and the network. |

![The Sidebar page of Preferences](data/screenshots/readme/preferences.png)

### Renaming

| What | How |
|---|---|
| Rename in place | Press <kbd>F2</kbd>, choose **Rename**, or click the name of the selected file once more. <kbd>Enter</kbd> keeps the new name, <kbd>Esc</kbd> the old one. |
| Rename a whole folder from the keyboard | While renaming, <kbd>Tab</kbd> keeps the name and moves on to the next file; <kbd>Shift</kbd>+<kbd>Tab</kbd> goes back. |
| No accidental change of type | Peregrine asks before a new name changes a file's extension. |
| Rename many files at once | Select them and press <kbd>F2</kbd>. Choose a mode: **Find and Replace**, **Insert Text**, **Format** or **Template**. |
| Templates | Build names from fields: `[N]` the name, `[E]` the extension, `[P]` the folder's name, `[C]` a counter, dates such as the day a photo was taken, and more from the **Insert** menu. |
| Know before you rename | The dialog lists every new name beside the old one and points out names that clash. |

![Twelve photos renamed by a template, with every new name shown first](data/screenshots/readme/batch-rename.png)

### Preview

| What | How |
|---|---|
| Look into a file without opening it | Select it and press <kbd>Space</kbd>; <kbd>Space</kbd> or <kbd>Esc</kbd> closes the window. |
| Move through files | With the preview open, the arrow keys move the selection and the preview follows. |
| Several files | Select them before pressing <kbd>Space</kbd>: page through them with the arrows, or see them side by side in the overview. |
| Open or extract | The button in the header opens the file in its application, or extracts an archive. |

Images, PDF, text, audio and video are shown in the window itself.

![The preview window](data/screenshots/readme/preview.png)

### Everyday file work

| What | How |
|---|---|
| Undo and redo many steps | <kbd>Ctrl</kbd>+<kbd>Z</kbd> and <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>Z</kbd>, up to fifty steps; the menu names each one. |
| A new folder, named as you create it | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>N</kbd>: the folder appears at once with its name ready to type. |
| Gather files into a new folder | Select them and press <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>N</kbd> (**New Folder with Selection**). |
| Duplicate | <kbd>Ctrl</kbd>+<kbd>D</kbd> puts a copy beside each selected item, named "name copy". |
| Copy Path | <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>C</kbd> copies the paths of the selected items as text. |
| Compress in one step | Right-click and choose **Compress**: a .zip appears beside the items. The full dialog, with other formats and passwords, stays one item below. |
| Extract | Open an archive, and its contents are extracted beside it. |
| Name conflicts made clear | When a name already exists, choose **Keep Both**, **Replace**, **Skip**, or **Merge** for folders. |
| A terminal in any folder | Right-click the background and choose **Open in Terminal**; your default terminal starts there. |
| Badges | Icons show links, items you cannot open, and the sync state of cloud folders. |

### Motion and scrolling

Wheel scrolling glides smoothly and turns at once when you change direction.
Sidebar sections and branches of the tree slide open and closed. Both can be
turned off in Preferences, and the desktop's reduced-motion setting is always
respected.

### Light and dark

Peregrine follows the desktop's style.

![The dark style](data/screenshots/readme/dark.png)

## Keyboard shortcuts

| Keys | Action |
|---|---|
| <kbd>Space</kbd> | Preview the selected files |
| <kbd>F2</kbd> | Rename; with several files selected, rename them at once |
| <kbd>Tab</kbd> / <kbd>Shift</kbd>+<kbd>Tab</kbd> | While renaming: next / previous file |
| <kbd>→</kbd> / <kbd>←</kbd> | Open / close the selected folders in the list |
| <kbd>Ctrl</kbd>+<kbd>Z</kbd> / <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>Z</kbd> | Undo / redo |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>N</kbd> | New folder |
| <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>N</kbd> | New folder with the selection |
| <kbd>Ctrl</kbd>+<kbd>D</kbd> | Duplicate |
| <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>C</kbd> | Copy the paths of the selection |
| <kbd>Ctrl</kbd>+<kbd>F</kbd> | Search |
| <kbd>Ctrl</kbd>+<kbd>H</kbd> | Show or hide hidden files |
| <kbd>Ctrl</kbd>+<kbd>,</kbd> | Preferences |

## Preferences

Open them from the main menu or with <kbd>Ctrl</kbd>+<kbd>,</kbd>.

| Setting | What it does |
|---|---|
| **Sidebar** page | Which places and kinds of drives the sidebar shows |
| Ask Before Emptying the Trash | A confirmation before the Trash is emptied |
| Ask Before Changing a File Extension | A question when a new name changes the type of a file |
| Typing Starts a Search | Otherwise typing a name selects the file |
| Animations | Folders and sidebar sections slide open and closed |
| Smooth Scrolling | The mouse wheel glides instead of jumping in steps |

## Building from source

### With Flatpak

Builds the dependencies, runs the tests and installs the app for your user:

```sh
git clone https://github.com/dashtory/Peregrine.git
cd Peregrine
flatpak-builder --user --install --force-clean _flatpak \
    build-aux/flatpak/io.github.dashtory.Peregrine.json
flatpak run io.github.dashtory.Peregrine
```

### With Meson

Requires GTK 4.24, libadwaita 1.10, GLib 2.89 and Meson 1.1 or later, with
the other dependencies of GNOME Files.

```sh
meson setup _build --prefix=/usr -Dtests=all
ninja -C _build
meson test -C _build
sudo ninja -C _build install
```

Peregrine installs under its own name (`peregrine`,
`io.github.dashtory.Peregrine`) and shares no installed file with Files, so
both can be installed and run at once. It loads the extensions installed for
Files as well as its own. Its copy of the extension library is private;
`-Dextension_sdk=true` installs the library, headers and pkg-config file for
building extensions instead.

## Contributing

Bug reports and ideas are welcome in the
[issue tracker](https://github.com/dashtory/Peregrine/issues). Before a pull
request:

- run both test suites, `meson test -C _build` (the `display` suite needs a
  graphical session or a headless compositor);
- format C code with `peregrine/format.sh` for Peregrine's files and
  `build-aux/run-uncrustify.sh` for the rest; CI checks both;
- keep one change per commit, with a subject such as `sidebar: Summary`.

### Source layout

- `peregrine/` holds Peregrine's own code, settings, styles and tests.
- `src/`, `data/`, `test/` and `libnautilus-extension/` come from Nautilus.
  Places where they call into Peregrine's code are marked `peregrine:`.

## Relation to Nautilus

Peregrine is a fork of Nautilus, started from its `main` branch at commit
[`5c15a88a2`](https://gitlab.gnome.org/GNOME/nautilus/-/commit/5c15a88a2cfde01bc556e05369e9a54c189e7350)
(10 December 2026) and changed since; the history of this repository after
that commit lists every change. The extension library
(`libnautilus-extension`) and its API are unchanged.

Peregrine is not affiliated with or endorsed by the GNOME Project. Thanks to
everyone who has built GNOME Files over the years: Peregrine stands on their
work.

## License

Peregrine is free software, distributed under the GNU General Public
License, version 3 or later; see [LICENSE](LICENSE). The extension library
is under the GNU Lesser General Public License, version 2.1 or later. Each
source file names its license and copyright holders. The application icon is
under the Creative Commons Attribution-ShareAlike 4.0 license (CC BY-SA 4.0).

The screenshots in this README show Peregrine on a desktop with the
[Yaru](https://github.com/ubuntu/yaru) icon theme (CC BY-SA 4.0) and the
Ubuntu Sans font. The photographs in them are from Unsplash, under the
Unsplash License; [data/screenshots](data/screenshots/README.md) names
their authors.
