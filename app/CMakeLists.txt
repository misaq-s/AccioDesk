# The application: composition root (main.cpp) and the QML user interface.
add_subdirectory(theme)
add_subdirectory(controls)

set(ACCIO_APP_SOURCES
    main.cpp
    AppScanPlan.cpp
    AppScanPlan.h
    ThumbnailProvider.cpp
    ThumbnailProvider.h)
if(WIN32)
    list(APPEND ACCIO_APP_SOURCES acciodesk.rc)
endif()
qt_add_executable(accio WIN32 ${ACCIO_APP_SOURCES})

qt_add_qml_module(accio
    URI AccioDesk
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/HomePage.qml
        qml/LibraryPulsePanel.qml
        qml/CategoryPage.qml
        qml/SearchPage.qml
        qml/DrivesPage.qml
        qml/RemoveDriveDialog.qml
        qml/DeleteConfirmDialog.qml
        qml/DeleteResultDialog.qml
        qml/SpacePage.qml
        qml/RecycleBinPage.qml
        qml/PlaceholderPage.qml
        qml/SettingsPage.qml
        qml/LicenseDialog.qml
    DEPENDENCIES AccioDesk.Models AccioDesk.Theme AccioDesk.Controls
    OUTPUT_DIRECTORY "${ACCIO_QML_OUTPUT_DIR}/AccioDesk"
    IMPORT_PATH "${ACCIO_QML_OUTPUT_DIR}")

qt_add_translations(TARGETS accio
    TS_FILES i18n/accio_fa.ts
    RESOURCE_PREFIX "/i18n"
    LUPDATE_OPTIONS -no-obsolete)

# Bundled fonts (style brief "Typography", D66): Inter and Vazirmatn (OFL 1.1), Phosphor icons (MIT).
# Their license files are in fonts/ and must be listed on the About/licenses screen.
qt_add_resources(accio "fonts"
    PREFIX "/fonts"
    BASE fonts
    FILES
        fonts/AccioInter-Regular.ttf
        fonts/AccioInter-SemiBold.ttf
        fonts/Vazirmatn-Regular.ttf
        fonts/Vazirmatn-SemiBold.ttf
        fonts/Phosphor.ttf
        fonts/Phosphor-Fill.ttf)

qt_add_resources(accio "icons"
    PREFIX "/icons"
    BASE icons
    FILES
        icons/acciodesk-16.png
        icons/acciodesk-32.png
        icons/acciodesk-64.png
        icons/acciodesk-256.png)

target_compile_definitions(accio PRIVATE ACCIO_VERSION="${PROJECT_VERSION}")
target_link_libraries(accio PRIVATE
    Qt6::Gui Qt6::Quick Qt6::QuickControls2
    accio_core_api accio_ui_models accio_core_classify accio_core_index
    accio_scan_win accio_watch_win accio_platform_win accio_scope accio_thumbs
    accio_ui_modelsplugin accio_qml_themeplugin accio_qml_controlsplugin)
accio_set_warnings(accio QML_GENERATED)

# Start the real window off-screen and quit after a short time, in both languages and themes.
set(test_data "${CMAKE_BINARY_DIR}/test-data")
add_test(NAME app_smoke COMMAND accio --smoke --data-dir "${test_data}/smoke-en" --lang en --theme dark)
add_test(NAME app_smoke_fa COMMAND accio --smoke --data-dir "${test_data}/smoke-fa" --lang fa --theme light)
add_test(NAME app_smoke_settings COMMAND accio --smoke --page settings --data-dir "${test_data}/smoke-settings-en" --lang en --theme dark)
add_test(NAME app_smoke_settings_fa COMMAND accio --smoke --page settings --data-dir "${test_data}/smoke-settings-fa" --lang fa --theme light)
add_test(NAME app_smoke_recyclebin COMMAND accio --smoke --page recyclebin --data-dir "${test_data}/smoke-recyclebin-en" --lang en --theme dark)
add_test(NAME app_smoke_recyclebin_fa COMMAND accio --smoke --page recyclebin --data-dir "${test_data}/smoke-recyclebin-fa" --lang fa --theme light)
# A real scan of this source folder into a fresh index, then quit (scanner, index and view models together).
add_test(NAME app_scan COMMAND accio --smoke --scan-now --scan-root "${CMAKE_CURRENT_SOURCE_DIR}"
    --data-dir "${test_data}/scan" --lang en --theme dark)
accio_set_test_environment(app_smoke app_smoke_fa app_smoke_settings app_smoke_settings_fa app_smoke_recyclebin app_smoke_recyclebin_fa app_scan)

# qmllint of every QML module; any warning fails the test.
add_test(NAME qml_lint COMMAND "${CMAKE_COMMAND}" "-DBUILD_DIR=${CMAKE_BINARY_DIR}"
    -P "${CMAKE_SOURCE_DIR}/tools/run-qmllint.cmake")

# No hard-coded colors outside the theme (pages and controls use Theme.color tokens only).
add_test(NAME qml_theme_tokens COMMAND "${CMAKE_COMMAND}" "-DAPP_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
    -P "${CMAKE_SOURCE_DIR}/tools/check-qml-theme.cmake")
