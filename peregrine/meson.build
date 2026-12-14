# Peregrine's layer: code that exists only in Peregrine. It builds into
# libnautilus through `peregrine_sources`.

peregrine_resources = gnome.compile_resources(
  'peregrine-resources',
  'resources/peregrine.gresource.xml',
  source_dir: 'resources',
  c_name: 'peregrine',
  extra_args: '--manual-register',
)

peregrine_sources = files(
  'peregrine-preferences.c',
  'peregrine-preferences.h',
  'peregrine.c',
  'peregrine.h',
) + peregrine_resources

subdir('po')
