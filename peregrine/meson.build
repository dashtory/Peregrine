# Peregrine's layer: code that exists only in Peregrine. It builds into
# libnautilus through `peregrine_sources`.

subdir('resources/ui')

peregrine_resources = gnome.compile_resources(
  'peregrine-resources',
  'resources/peregrine.gresource.xml',
  dependencies: [peregrine_blueprints],
  source_dir: 'resources',
  c_name: 'peregrine',
  extra_args: '--manual-register',
)

peregrine_sources = files(
  'peregrine-add-to-sidebar.c',
  'peregrine-volume-file.c',
  'peregrine-add-to-sidebar.h',
  'peregrine-batch-rename.c',
  'peregrine-batch-rename.h',
  'peregrine-batch-rename-job.c',
  'peregrine-batch-rename-job.h',
  'peregrine-batch-rename-names.c',
  'peregrine-batch-rename-names.h',
  'peregrine-computer-directory.c',
  'peregrine-computer-directory.h',
  'peregrine-desktop-keys.c',
  'peregrine-desktop-keys.h',
  'peregrine-compress.c',
  'peregrine-compress.h',
  'peregrine-conflict.c',
  'peregrine-conflict.h',
  'peregrine-duplicate.c',
  'peregrine-duplicate.h',
  'peregrine-exif.c',
  'peregrine-exif.h',
  'peregrine-extensions.c',
  'peregrine-extensions.h',
  'peregrine-file-operations.c',
  'peregrine-file-operations.h',
  'peregrine-grid-hit.c',
  'peregrine-grid-hit.h',
  'peregrine-grid-layout.c',
  'peregrine-grid-layout.h',
  'peregrine-icon-badges.c',
  'peregrine-icon-badges.h',
  'peregrine-inline-rename.c',
  'peregrine-inline-rename.h',
  'peregrine-list-stripes.c',
  'peregrine-list-stripes.h',
  'peregrine-new-folder.c',
  'peregrine-new-folder.h',
  'peregrine-preferences.c',
  'peregrine-preferences.h',
  'peregrine-preview-content.c',
  'peregrine-preview-content.h',
  'peregrine-previewer.c',
  'peregrine-previewer.h',
  'peregrine-rubberband.c',
  'peregrine-rubberband.h',
  'peregrine-smooth-scroll.c',
  'peregrine-smooth-scroll.h',
  'peregrine-sidebar-model.c',
  'peregrine-sidebar-model.h',
  'peregrine-sidebar-resize.c',
  'peregrine-sidebar-resize.h',
  'peregrine-sidebar-settings.c',
  'peregrine-sidebar-settings.h',
  'peregrine-sidebar.c',
  'peregrine-sidebar.h',
  'peregrine-spring.c',
  'peregrine-spring.h',
  'peregrine-system-settings.c',
  'peregrine-system-settings.h',
  'peregrine-terminal.c',
  'peregrine-terminal.h',
  'peregrine-tree-motion.c',
  'peregrine-tree-motion.h',
  'peregrine-tree-drop.c',
  'peregrine-tree-drop.h',
  'peregrine-tree-keys.c',
  'peregrine-tree-keys.h',
  'peregrine-type-select.c',
  'peregrine-type-select.h',
  'peregrine-undo-manager.c',
  'peregrine-undo-manager.h',
  'peregrine.c',
  'peregrine.h',
) + peregrine_resources

# The preview window draws PDF pages with poppler when it is there; without
# it, a PDF shows its thumbnail.
peregrine_poppler = dependency('poppler-glib', required: false)
peregrine_deps = [
  declare_dependency(
    dependencies: peregrine_poppler,
    compile_args: peregrine_poppler.found() ? ['-DPEREGRINE_HAVE_POPPLER'] : [],
  ),
]

subdir('po')

# Installed with every build, beside Nautilus's pages.
install_man(
  'data/peregrine.1',
  'data/peregrine-autorun-software.1',
)
