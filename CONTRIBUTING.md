# Contributing to Peregrine

Bugs and ideas are welcome in the
[issue tracker](https://github.com/dashtory/Peregrine/issues).

## Where code goes

Peregrine follows Nautilus closely and merges its releases, so changes are
kept easy to carry:

- New code lives in `peregrine/`, in files named `peregrine-*.c`.
- A file from Nautilus changes as little as possible: usually one line that
  calls into `peregrine/`, marked with a `/* peregrine: … */` comment.
- Defaults of existing settings change in
  `peregrine/data/peregrine.gschema.override`; new settings go in
  `peregrine/data/peregrine.gschema.xml`.
- A fix that would help Nautilus too is best sent there as well.

## Tests

A change in behaviour comes with a test that fails without it. Tests of
Peregrine's code are in `peregrine/test/`:

```sh
meson test -C _build --suite displayless
meson test -C _build --suite display
```

## Style

Code is formatted with uncrustify: `build-aux/run-uncrustify.sh` for the
files from Nautilus, `peregrine/format.sh` for `peregrine/`.

## Commit messages

```
component: Short summary of the change

Why the change is needed, when the summary does not say it.
```

The component is the part of the application the change is about
(`sidebar`, `list-view`, `build`), or the name of the Nautilus source file
for a fix there (`files-view`).
