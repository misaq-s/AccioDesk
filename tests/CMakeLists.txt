# Unit tests. Every tests/<folder>/tst_*.cpp is one Qt Test executable and one CTest test.
# Shared fakes and helpers live in tests/support (on the include path of every test).
accio_add_module_tests(core-api LIBS accio_core_api)
accio_add_module_tests(core-text LIBS accio_core_text)
accio_add_module_tests(scope LIBS accio_scope)
accio_add_module_tests(core-locale LIBS accio_core_locale)
accio_add_module_tests(core-classify LIBS accio_core_classify)
accio_add_module_tests(core-index LIBS accio_core_index)
# The scanner tests use the real scope policy to check that skipped folders are not entered.
accio_add_module_tests(scan-win LIBS accio_scan_win accio_scope)
accio_add_module_tests(watch-win LIBS accio_watch_win accio_scope accio_core_index accio_core_classify)
accio_add_module_tests(platform-win LIBS accio_platform_win)
accio_add_module_tests(thumbs LIBS accio_thumbs)
accio_add_module_tests(cleaner LIBS accio_cleaner)
accio_add_module_tests(ui-models LIBS accio_ui_models)

