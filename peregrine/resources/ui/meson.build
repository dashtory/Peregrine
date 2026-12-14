# Peregrine's blueprints, compiled like upstream's in
# src/resources/ui/meson.build.

peregrine_blueprint_names = [
  'peregrine-batch-rename-dialog',
  'peregrine-preferences',
]

peregrine_blueprint_files = []
peregrine_ui_files = []

foreach name : peregrine_blueprint_names
  peregrine_blueprint_files += [name + '.blp']
  peregrine_ui_files += [name + '.ui']
endforeach

peregrine_blueprints = custom_target(
  'peregrine-blueprints',
  input: files(peregrine_blueprint_files),
  output: peregrine_ui_files,
  command: [
    blueprint_cmd,
    'batch-compile',
    '--minify',
    meson.current_build_dir(),
    '@CURRENT_SOURCE_DIR@',
    '@INPUT@',
  ],
)
