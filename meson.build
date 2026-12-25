project('singularity-montage', 'c',
  version: '0.2.0',
  meson_version: '>= 0.59.0'
)

i18n = import('i18n')
add_project_arguments('-DGETTEXT_PACKAGE="singularity-montage"', language: 'c')
add_project_arguments('-w', language: 'c')
subdir('po')

foundation_binary = get_option('foundation_binary')

if get_option('legacy_vala')
  add_languages('vala', native: false)

  cc = meson.get_compiler('c')
  gtk_dep = dependency('sit-1')
  gee_dep = dependency('gee-0.8')
  gio_dep = dependency('gio-2.0')
  gio_unix_dep = dependency('gio-unix-2.0')
  json_dep = dependency('json-glib-1.0')
  zlib_dep = dependency('zlib')
  cairo_dep = dependency('cairo')
  pango_dep = dependency('pangocairo')
  pixbuf_dep = dependency('gdk-pixbuf-2.0')
  xml_dep = dependency('libxml-2.0')
  gst_dep = dependency('gstreamer-1.0')
  gst_app_dep = dependency('gstreamer-app-1.0')
  gst_video_dep = dependency('gstreamer-video-1.0')
  gst_audio_dep = dependency('gstreamer-audio-1.0')
  gst_pbutils_dep = dependency('gstreamer-pbutils-1.0')
  gst_tag_dep = dependency('gstreamer-tag-1.0')
  math_dep = cc.find_library('m')

  libsingularity_dep = dependency('singularity-1.0',
    fallback: ['libsingularity', 'libsingularity_dep']
  )

  if not meson.is_subproject() and libsingularity_dep.type_name() == 'internal'
    libsingularity_vapi_dir = join_paths(meson.project_build_root(), 'subprojects', 'libsingularity')
    add_project_arguments(['--vapidir=' + libsingularity_vapi_dir], language: 'vala')
  endif

  core_deps = [gtk_dep, gee_dep, gio_dep, json_dep, zlib_dep, cairo_dep, pango_dep, pixbuf_dep, xml_dep,
    gst_dep, gst_app_dep, gst_video_dep, gst_audio_dep, gst_pbutils_dep, gst_tag_dep, math_dep, libsingularity_dep]
  core_args = ['--pkg', 'zlib', '--pkg', 'posix', '--vapidir', meson.current_source_dir() / 'legacy' / 'vapi']
  core_args += ['--pkg', 'montage-pack']
  core_c = files('montage/native/master_pack.c')

  core = files(
    'legacy/src/model/json_util.vala',
    'legacy/src/model/model.vala',
    'legacy/src/model/project.vala',
    'legacy/src/model/edits.vala',
    'legacy/src/engine/probe.vala',
    'legacy/src/engine/decoder.vala',
    'legacy/src/engine/color.vala',
    'legacy/src/engine/catalog.vala',
    'legacy/src/engine/video_fx.vala',
    'legacy/src/engine/compose.vala',
    'legacy/src/engine/titles.vala',
    'legacy/src/engine/composition.vala',
    'legacy/src/engine/subtitles.vala',
    'legacy/src/engine/frame_cache.vala',
    'legacy/src/engine/renderer.vala',
    'legacy/src/engine/mixer.vala',
    'legacy/src/engine/master.vala',
    'legacy/src/engine/export.vala',
    'legacy/src/io/zip.vala',
    'legacy/src/io/image_writers.vala',
    'legacy/src/io/mp4_chapters.vala',
    'legacy/src/io/native.vala',
    'legacy/src/io/otio.vala',
    'legacy/src/io/interchange.vala',
    'legacy/src/io/premiere.vala',
    'legacy/src/io/aaf.vala',
    'legacy/src/io/legacy.vala',
    'legacy/src/io/review.vala',
    'legacy/src/engine/media_cache.vala',
    'legacy/src/engine/background.vala',
    'legacy/src/engine/analysis.vala',
    'legacy/src/engine/transcribe.vala',
  )

  ui = files(
    'legacy/src/ui/app.vala',
    'legacy/src/ui/agent_intents.vala',
    'legacy/src/ui/style.vala',
    'legacy/src/ui/keymap.vala',
    'legacy/src/ui/playback.vala',
    'legacy/src/ui/viewer.vala',
    'legacy/src/ui/controller.vala',
    'legacy/src/ui/timeline_view.vala',
    'legacy/src/ui/media_panel.vala',
    'legacy/src/ui/inspector.vala',
    'legacy/src/ui/ops.vala',
    'legacy/src/ui/window.vala',
    'legacy/src/ui/edit_ribbon.vala',
    'legacy/src/ui/actions.vala',
    'legacy/src/ui/window_actions.vala',
    'legacy/src/ui/features.vala',
    'legacy/src/ui/export_dialog.vala',
    'legacy/src/ui/scopes.vala',
    'legacy/src/ui/color_panel.vala',
    'legacy/src/ui/mixer_panel.vala',
    'legacy/src/ui/captions_panel.vala',
    'legacy/src/ui/review_panel.vala',
    'legacy/src/ui/misc.vala',
    'legacy/src/ui/media_ops.vala',
    'legacy/src/ui/test_script.vala',
    'legacy/src/ui/wave_roundtrip.vala',
  )

  core_lib = static_library('montage-core',
    core + core_c,
    dependencies: core_deps,
    vala_args: core_args,
    include_directories: include_directories('montage/native'),
  )
  core_dep = declare_dependency(link_with: core_lib, dependencies: core_deps, include_directories: include_directories('montage/native'))

  test_env = ['TMPDIR=' + meson.current_build_dir(), 'LC_ALL=C.UTF-8', 'MONTAGE_TEST_OUT=' + meson.current_build_dir() / 'test-out', 'GSETTINGS_BACKEND=memory', 'MONTAGE_FIXTURES=' + meson.current_source_dir() / 'montage' / 'tests' / 'fixtures']

  foreach t : ['model', 'engine', 'export', 'aaf']
    exe = executable('montage-' + t + '-test',
      files('legacy/tests/harness.vala', 'legacy/tests/' + t + '_test.vala'),
      dependencies: [core_dep],
      vala_args: core_args,
    )
    test('montage-' + t, exe, env: test_env, timeout: 600, is_parallel: false)
  endforeach

  interchange_test = executable('montage-interchange-test',
    files('legacy/tests/harness.vala', 'legacy/tests/interchange_test.vala'),
    dependencies: [core_dep],
    vala_args: core_args,
  )
  test('montage-interchange', interchange_test, env: test_env + ['MONTAGE_FIXTURES=' + meson.current_source_dir() / 'montage' / 'tests' / 'fixtures'], timeout: 300)

  features_test = executable('montage-features-test',
    files('legacy/tests/harness.vala', 'legacy/tests/features_test.vala'),
    dependencies: [core_dep],
    vala_args: core_args,
  )
  keyframe_sample = meson.current_source_dir() / 'montage' / 'tests' / 'fixtures' / 'intro.keyframe'
  keyframe_gst = meson.global_build_root() / 'subprojects' / 'singularity-keyframe' / 'src' / 'cli' / 'gst'
  test('montage-features', features_test, env: test_env + ['MONTAGE_KEYFRAME_SAMPLE=' + keyframe_sample, 'GST_PLUGIN_PATH=' + keyframe_gst], timeout: 900, is_parallel: false)

  executable('singularity-montage',
    ui,
    dependencies: [core_dep, gio_unix_dep],
    vala_args: core_args,
    install: true,
  )
elif foundation_binary == ''
  foundationc = find_program('foundationc')
  run_command('foundation', 'package', 'prepare', meson.current_source_dir() / 'singularity-montage', check: true)
  custom_target('singularity-montage',
    output: 'singularity-montage',
    command: [foundationc, 'build', meson.current_source_dir() / 'singularity-montage',
              '--backend', 'llvm', '-o', '@OUTPUT@'],
    build_always_stale: true,
    build_by_default: true,
    install: true,
    install_dir: get_option('bindir')
  )
else
  install_data(foundation_binary,
    rename: 'singularity-montage',
    install_mode: 'rwxr-xr-x',
    install_dir: get_option('bindir')
  )
endif

install_data('data/dev.sinty.montage.desktop',
  install_dir: get_option('datadir') / 'applications'
)
install_data('data/icons/dev.sinty.montage.svg',
  install_dir: get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps'
)

iride = find_program('iride', required: get_option('iride'))
if iride.found()
  custom_target('iride-icon',
    input: 'data/icons/iride/iride.json',
    output: 'dev.sinty.montage.iride',
    depend_files: files(
      'data/icons/iride/layers/000.svg',
      'data/icons/iride/layers/001.svg',
      'data/icons/iride/layers/002.svg',
      'data/icons/iride/layers/003.svg',
      'data/icons/iride/layers/004.svg',
      'data/icons/iride/layers/005.svg',
      'data/icons/iride/layers/006.svg',
      'data/icons/iride/layers/007.svg',
      'data/icons/iride/layers/008.svg',
      'data/icons/iride/layers/009.svg',
      'data/icons/iride/layers/010.svg',
      'data/icons/iride/layers/011.svg',
      'data/icons/iride/layers/012.svg',
      'data/icons/iride/layers/013.svg',
      'data/icons/iride/layers/014.svg',
      'data/icons/iride/layers/015.svg',
      'data/icons/iride/layers/016.svg',
      'data/icons/iride/layers/017.svg',
      'data/icons/iride/layers/018.svg',
      'data/icons/iride/layers/019.svg',
      'data/icons/iride/layers/020.svg',
      'data/icons/iride/layers/021.svg',
      'data/icons/iride/layers/022.svg',
      'data/icons/iride/layers/023.svg',
    ),
    command: [iride, 'build', meson.current_source_dir() / 'data' / 'icons' / 'iride', '@OUTPUT@'],
    install: true,
    install_dir: get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps'
  )
endif
install_data('data/dev.sinty.montage.gschema.xml',
  install_dir: get_option('datadir') / 'glib-2.0' / 'schemas'
)
install_data('data/dev.sinty.montage.json',
  install_dir: get_option('datadir') / 'singularity' / 'app-settings'
)
install_data('data/dev.sinty.montage.metainfo.xml',
  install_dir: get_option('datadir') / 'metainfo'
)
install_data('data/dev.sinty.montage.xml',
  install_dir: get_option('datadir') / 'mime' / 'packages'
)
install_data('data/dev.sinty.montage.open.ini',
  install_dir: get_option('datadir') / 'singularity' / 'files-actions'
)
install_data('data/dev.sinty.montage.quick.ini',
  install_dir: get_option('datadir') / 'singularity' / 'files-actions'
)

install_data('data/capabilities/dev.sinty.Collab.VideoProject1.ini',
  install_dir: get_option('datadir') / 'singularity' / 'capabilities')
montage_service_conf = configuration_data()
montage_service_conf.set('bindir', get_option('prefix') / get_option('bindir'))
configure_file(
  input: 'data/dev.sinty.montage.service.in',
  output: 'dev.sinty.montage.service',
  configuration: montage_service_conf,
  install: true,
  install_dir: get_option('datadir') / 'dbus-1' / 'services'
)

install_subdir('guide/C',
  install_dir: get_option('datadir') / 'singularity' / 'help'
)
