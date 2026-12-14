icondir = join_paths('icons', 'hicolor', 'scalable', 'apps')
install_data(
  join_paths(icondir, f'@application_id@.svg'),
  install_dir: join_paths(datadir, icondir),
)

icondir = join_paths('icons', 'hicolor', 'symbolic', 'apps')

install_data(
  join_paths(icondir, f'@base_application_id@-symbolic.svg'),
  install_dir: join_paths(datadir, icondir),
  rename: f'@application_id@-symbolic.svg',
)

po_dir = join_paths(meson.project_source_root(), 'po')

desktop_conf = configuration_data()

desktop_conf.set('icon', application_id)
desktop_conf.set('bin_name', bin_name)

desktop = i18n.merge_file(
  input: configure_file(
    input: files('org.gnome.Nautilus.desktop.in.in'),
    output: 'org.gnome.Nautilus.desktop.in',
    configuration: desktop_conf,
  ),
  output: f'@application_id@.desktop',
  install: true,
  install_dir: desktopdir,
  po_dir: po_dir,
  type: 'desktop',
)

# peregrine: the helper and its entry under Peregrine's name
autorun_conf = configuration_data()
autorun_conf.set('autorun_bin', bin_name + '-autorun-software')

desktop_autorun_software = i18n.merge_file(
  input: configure_file(
    input: 'nautilus-autorun-software.desktop.in',
    output: 'nautilus-autorun-software.desktop.in',
    configuration: autorun_conf,
  ),
  output: bin_name + '-autorun-software.desktop',
  install: true,
  install_dir: desktopdir,
  po_dir: po_dir,
  type: 'desktop',
)

appdata_conf = configuration_data()

appdata_conf.set('appid', application_id)
appdata_conf.set('bin_name', bin_name)
appdata_conf.set('gettext_package', gettext_package)

release_version = meson.project_version()
python = find_program('python3', required: false)
if python.found()
  args = '''exec("import re\nprint(re.sub(r'^(.+)(\\.)([a-z]+.*)$', r'\\1~\\3', '@0@'))")'''
  args = args.format(meson.project_version())
  release_version = run_command(python, '-c', args, check: true).stdout().strip()
endif
appdata_conf.set('release-version', release_version)

appdata = i18n.merge_file(
  input: configure_file(
    input: files('org.gnome.Nautilus.metainfo.xml.in.in'),
    output: 'org.gnome.Nautilus.metainfo.xml.in',
    configuration: appdata_conf,
  ),
  output: f'@application_id@.metainfo.xml',
  install: true,
  install_dir: join_paths(datadir, 'metainfo'),
  po_dir: po_dir,
)

systemd_unit_name = (profile == 'Devel' ? bin_name + '-devel' : bin_name) + '.service'

service_conf = configuration_data()
service_conf.set('appid', application_id)
service_conf.set('bindir', join_paths(prefix, bindir))
service_conf.set('bin_name', bin_name)
service_conf.set(
  'systemd_service',
  systemd_dep.found() ? 'SystemdService=' + systemd_unit_name : '',
)

configure_file(
  input: 'org.gnome.Nautilus.service.in',
  output: f'@application_id@.service',
  configuration: service_conf,
  install_dir: servicedir,
)

# peregrine: only on request; a running Peregrine still takes the name when
# no other file manager holds it
if get_option('file_manager_service')
  configure_file(
    input: 'org.freedesktop.FileManager1.service.in',
    output: 'org.freedesktop.FileManager1.service',
    configuration: service_conf,
    install_dir: servicedir,
  )
endif

if systemd_dep.found()
  configure_file(
    input: 'nautilus.service.in',
    output: systemd_unit_name,
    configuration: service_conf,
    install_dir: join_paths(
      prefix,
      systemd_dep.get_variable(pkgconfig: 'systemduserunitdir')
    )
  )
endif

search_provider_conf = configuration_data()

search_provider_conf.set('appid', application_id)
search_provider_conf.set('profile', profile)
search_provider_conf.set('dbus_object_path', dbus_object_path)

configure_file(
  configuration: search_provider_conf,
  input: files('org.gnome.Nautilus.search-provider.ini.in'),
  install_dir: join_paths(datadir, 'gnome-shell', 'search-providers'),
  output: f'@application_id@.search-provider.ini',
)

# Upstream's schema source keeps its ids, so that it merges cleanly; the
# installed copy carries the application's.
fs = import('fs')
schemas_dir = join_paths(datadir, 'glib-2.0', 'schemas')

gschemas = [
  custom_target(
    f'@settings_schema_id@.gschema.xml',
    input: 'org.gnome.nautilus.gschema.xml',
    output: f'@settings_schema_id@.gschema.xml',
    command: [
      find_program('python3'),
      files('rename-gschema.py'),
      '@INPUT@',
      '@OUTPUT@',
      settings_schema_id,
      gettext_package,
    ],
    install: true,
    install_dir: schemas_dir,
  ),
]

# Peregrine's own keys, and its defaults for upstream's keys.
foreach source, output : {
  '../peregrine/data/peregrine.gschema.xml': f'@settings_schema_id@.extra.gschema.xml',
  '../peregrine/data/peregrine.gschema.override': f'50_@settings_schema_id@.gschema.override',
}
  gschemas += fs.copyfile(
    source,
    output,
    install: true,
    install_dir: schemas_dir,
  )
endforeach

custom_target(
  'gschemas.compiled',
  output: 'gschemas.compiled',
  command: [
    find_program('glib-compile-schemas'),
    '--strict',
    '--targetdir',
    meson.current_build_dir(),
    meson.current_build_dir(),
  ],
  depends: gschemas,
  build_by_default: true,
)

desktop_file_validate = find_program('desktop-file-validate', required: false)
if desktop_file_validate.found()
  test(
    'validate-desktop',
    desktop_file_validate,
    args: [desktop.full_path()],
    depends: [
      desktop,
    ],
  )
  test(
    'validate-desktop-autorun-software',
    desktop_file_validate,
    args: [desktop_autorun_software.full_path()],
    depends: [
      desktop_autorun_software,
    ],
  )
endif

appstreamcli = find_program('appstreamcli', required: false)
if appstreamcli.found()
  test(
    'validate-appdata',
    appstreamcli,
    args: ['validate', '--no-net', appdata.full_path()],
    depends: [
      appdata,
    ],
  )
endif

subdir('ontology')
