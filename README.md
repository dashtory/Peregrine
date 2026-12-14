# Peregrine

A file manager for the Linux desktop, based on
[GNOME Files](https://apps.gnome.org/Nautilus/) (Nautilus).

Peregrine keeps the foundations of Files (search, network locations,
removable media, scripts, extensions) and changes how the window looks and
behaves:

- a sidebar in sections that can be collapsed, reordered and trimmed;
- a compact list in which folders open in place, and a grid with even columns;
- rename in place, batch rename with a preview of every new name, undo and
  redo of many steps;
- a preview window for images, PDF, text, audio and video;
- compress and extract in one step, and a terminal in any folder.

Peregrine is in early development. There are no releases yet.

## Building

With Flatpak, which also builds the dependencies and runs the tests:

```sh
flatpak-builder --user --install --force-clean _flatpak \
    build-aux/flatpak/io.github.dashtory.Peregrine.json
flatpak run io.github.dashtory.Peregrine
```

With Meson, on a system that has the dependencies of the current
development version of Files:

```sh
meson setup _build -Dtests=all
ninja -C _build
meson test -C _build
```

Peregrine installs under its own name (`peregrine`,
`io.github.dashtory.Peregrine`) and shares no installed file with Files,
so both can be installed and run at once. It loads the extensions
installed for Files as well as its own. Its copy of the extension library
is private; `-Dextension_sdk=true` installs the library, headers and
pkg-config file for building extensions instead.

## Source layout

- `peregrine/` holds Peregrine's own code, settings, styles and tests.
- `src/`, `data/`, `test/` and `libnautilus-extension/` come from Nautilus.
  Places where they call into Peregrine's code are marked `peregrine:`.

## Relation to Nautilus

Peregrine is a fork of Nautilus, started from its `main` branch at commit
[`5c15a88a2`](https://gitlab.gnome.org/GNOME/nautilus/-/commit/5c15a88a2cfde01bc556e05369e9a54c189e7350)
(10 December 2026) and changed since; the history of this repository after
that commit lists every change. The extension library
(`libnautilus-extension`) and its API are unchanged.

Peregrine is not affiliated with or endorsed by the GNOME Project.

## License

Peregrine is free software, distributed under the GNU General Public
License, version 3 or later; see [LICENSE](LICENSE). The extension library
is under the GNU Lesser General Public License, version 2.1 or later. Each
source file names its license and copyright holders.
