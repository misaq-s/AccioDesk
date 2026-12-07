# QML module AccioDesk.Theme: the Theme singleton with all design tokens (docs/style-brief.md).
qt_add_library(accio_qml_theme STATIC)
set_source_files_properties(Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(accio_qml_theme
    URI AccioDesk.Theme
    VERSION 1.0
    QML_FILES Theme.qml ThemePalette.qml TypeRole.qml ThemeSpace.qml ThemeRadius.qml ThemeSize.qml
        ThemeMotion.qml ThemeIcons.qml palettes/DarkPalette.qml palettes/LightPalette.qml
        palettes/JadeLightPalette.qml palettes/JadeDarkPalette.qml
        palettes/WarmLightPalette.qml palettes/WarmDarkPalette.qml
    DEPENDENCIES AccioDesk.Models
    OUTPUT_DIRECTORY "${ACCIO_QML_OUTPUT_DIR}/AccioDesk/Theme"
    IMPORT_PATH "${ACCIO_QML_OUTPUT_DIR}")
target_link_libraries(accio_qml_theme PRIVATE Qt6::Quick accio_ui_models)
