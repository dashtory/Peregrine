libnautilus_extension_headers = [
  'nautilus-column-provider.h',
  'nautilus-column.h',
  'nautilus-file-info.h',
  'nautilus-info-provider.h',
  'nautilus-menu-provider.h',
  'nautilus-properties-model-provider.h',
  'nautilus-properties-model.h',
  'nautilus-properties-item.h',
  'nautilus-menu.h',
]

# peregrine: headers, GIR and pkg-config file only for building extensions;
# otherwise the library is Peregrine's private copy, beside its extensions
extension_sdk = get_option('extension_sdk')
if extension_sdk
  install_headers('nautilus-extension.h', subdir: 'nautilus')
  install_headers(
    libnautilus_extension_headers,
    subdir: join_paths('nautilus', 'libnautilus-extension'),
  )
endif

libnautilus_extension_enums = gnome.mkenums_simple(
  'nautilus-extension-enum-types',
  install_header: extension_sdk,  # peregrine
  install_dir: join_paths(includedir, 'nautilus', 'libnautilus-extension'),
  sources: ['nautilus-info-provider.h'],
)

libnautilus_extension_sources = [
  libnautilus_extension_enums,
  libnautilus_extension_headers,
  'nautilus-column-provider.c',
  'nautilus-column.c',
  'nautilus-extension.h',
  'nautilus-file-info.c',
  'nautilus-info-provider.c',
  'nautilus-menu-item.c',
  'nautilus-menu-provider.c',
  'nautilus-properties-model-provider.c',
  'nautilus-properties-model.c',
  'nautilus-properties-item.c',
  'nautilus-menu.c',
]

libnautilus_extension_deps = [config_h, glib, gio]

libnautilus_extension = shared_library(
  'nautilus-extension',
  [
    libnautilus_extension_sources,
    'nautilus-column-private.h',
    'nautilus-extension-private.h',
  ],
  c_args: ['-DNAUTILUS_COMPILATION'],
  dependencies: libnautilus_extension_deps,
  include_directories: nautilus_include_dirs,
  version: nautilus_extension_version,
  install: true,
  install_dir: extension_sdk ? libdir : peregrine_libdir,  # peregrine
)

if get_option('introspection') and extension_sdk  # peregrine
  nautilus_extension_gir = gnome.generate_gir(
    libnautilus_extension,
    export_packages: ['libnautilus-extension'],
    extra_args: ['-DNAUTILUS_COMPILATION'],
    sources: libnautilus_extension_sources,
    nsversion: nautilus_extension_version,
    namespace: 'Nautilus',
    includes: ['Gio-2.0', 'GLib-2.0'],
    header: 'nautilus-extension.h',
    install: true,
  )
endif

nautilus_extension = declare_dependency(
  sources: libnautilus_extension_enums[1],
  link_with: libnautilus_extension,
  dependencies: libnautilus_extension_deps,
  include_directories: nautilus_include_dirs,
)

if extension_sdk  # peregrine
  pkgconfig.generate(
    description: 'A library to create Nautilus view extensions',
    filebase: 'libnautilus-extension-' + nautilus_extension_major_version,
    libraries: [libnautilus_extension],
    name: 'libnautilus-extension',
    subdirs: ['nautilus'],
    requires: [
      'gio-2.0',
      'glib-2.0',
    ],
    variables: [
      'exec_prefix=${prefix}',
      'extensiondir=${libdir}/nautilus/extensions-' + nautilus_extension_major_version,
      'extensions_api_version=' + nautilus_extension_major_version,
    ],
    version: nautilus_version,  # peregrine: extensions check Nautilus's version
  )
endif
