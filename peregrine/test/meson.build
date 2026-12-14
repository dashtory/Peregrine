# Peregrine's tests, with the same environment as upstream's tests.
# Displayless ones run in the displayless and peregrine suites; display ones
# only in the display suite (built with -Dtests=all), so `--suite peregrine`
# never needs a display.

peregrine_tests = {
  'test-peregrine-add-to-sidebar': 'display',
  'test-application-identity': 'displayless',
  'test-peregrine-batch-rename': 'display',
  'test-peregrine-batch-rename-job': 'displayless',
  'test-peregrine-batch-rename-names': 'displayless',
  'test-peregrine-compress': 'displayless',
  'test-peregrine-compress-view': 'display',
  'test-peregrine-computer-directory': 'displayless',
  'test-peregrine-conflict': 'displayless',
  'test-peregrine-conflict-dialog': 'display',
  'test-peregrine-copy-names': 'displayless',
  'test-peregrine-defaults': 'displayless',
  'test-peregrine-desktop-keys': 'displayless',
  'test-peregrine-drop-hover': 'display',
  'test-peregrine-duplicate': 'display',
  'test-peregrine-empty-trash': 'displayless',
  'test-peregrine-exif': 'displayless',
  'test-peregrine-extensions': 'displayless',
  'test-peregrine-grid-hit': 'display',
  'test-peregrine-grid-layout': 'display',
  'test-peregrine-icon-badges': 'display',
  'test-peregrine-icon-shadow': 'display',
  'test-peregrine-inline-rename': 'display',
  'test-peregrine-keep-view': 'display',
  'test-peregrine-list-fit': 'display',
  'test-peregrine-list-stripes': 'display',
  'test-peregrine-new-folder': 'display',
  'test-peregrine-preferences-dialog': 'display',
  'test-peregrine-preview-kind': 'displayless',
  'test-peregrine-previewer': 'display',
  'test-peregrine-rubberband': 'display',
  'test-peregrine-settings': 'displayless',
  'test-peregrine-sidebar': 'display',
  'test-peregrine-sidebar-cloud': 'display',
  'test-peregrine-sidebar-other-drives': 'display',
  'test-peregrine-smooth-scroll': 'display',
  'test-peregrine-spring': 'display',
  'test-peregrine-system-settings': 'display',
  'test-peregrine-terminal': 'displayless',
  'test-peregrine-terminal-view': 'display',
  'test-peregrine-text-sizes': 'display',
  'test-peregrine-sidebar-model': 'displayless',
  'test-peregrine-tree-drop': 'display',
  'test-peregrine-tree-keys': 'display',
  'test-peregrine-tree-move': 'display',
  'test-peregrine-type-select': 'display',
  'test-peregrine-type-select-match': 'displayless',
  'test-peregrine-undo-manager': 'displayless',
  'test-peregrine-zoom-standard': 'display',
}

foreach test_name, suite : peregrine_tests
  if suite == 'display' and get_option('tests') != 'all'
    continue
  endif
  # Cloud accounts need libcloudproviders and its exporter for the fake
  # provider.
  if test_name == 'test-peregrine-sidebar-cloud' and not cloudproviders.found()
    continue
  endif

  test(
    test_name,
    executable(
      test_name,
      test_name + '.c',
      dependencies: [libnautilus_dep, libtestutils_dep],
    ),
    env: [
      test_env,
      'G_TEST_BUILDDIR=@0@'.format(meson.current_build_dir()),
      'G_TEST_SRCDIR=@0@'.format(meson.current_source_dir()),
    ],
    timeout: 60,
    suite: suite == 'display' ? ['display'] : ['displayless', 'peregrine'],
  )
endforeach
