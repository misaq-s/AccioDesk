# ui-models: C++ objects that QML binds to (view models). UI module: may use Qt Qml.
accio_add_module(ui_models NAMESPACE ui UI DEPENDS core_api core_locale core_classify core_text cleaner QT Core Gui Qml)

# Registers the QML_ELEMENT types of this library as the QML module "AccioDesk.Models".
qt_add_qml_module(accio_ui_models
    URI AccioDesk.Models
    VERSION 1.0
    OUTPUT_DIRECTORY "${ACCIO_QML_OUTPUT_DIR}/AccioDesk/Models"
    IMPORT_PATH "${ACCIO_QML_OUTPUT_DIR}")

# Bundled offline license and third-party notice texts for the About/Licenses screen.
set_source_files_properties("${CMAKE_SOURCE_DIR}/LICENSE"
    PROPERTIES QT_RESOURCE_ALIAS "LICENSE")
set_source_files_properties("${CMAKE_SOURCE_DIR}/NOTICE"
    PROPERTIES QT_RESOURCE_ALIAS "NOTICE")
set_source_files_properties("${CMAKE_SOURCE_DIR}/app/fonts/Inter-LICENSE.txt"
    PROPERTIES QT_RESOURCE_ALIAS "Inter-LICENSE.txt")
set_source_files_properties("${CMAKE_SOURCE_DIR}/app/fonts/Vazirmatn-OFL.txt"
    PROPERTIES QT_RESOURCE_ALIAS "Vazirmatn-OFL.txt")
set_source_files_properties("${CMAKE_SOURCE_DIR}/app/fonts/Phosphor-LICENSE.txt"
    PROPERTIES QT_RESOURCE_ALIAS "Phosphor-LICENSE.txt")
set_source_files_properties("${CMAKE_SOURCE_DIR}/third_party/xxhash/LICENSE"
    PROPERTIES QT_RESOURCE_ALIAS "xxHash-LICENSE.txt")
qt_add_resources(accio_ui_models "licenses"
    PREFIX "/licenses"
    BASE "${CMAKE_SOURCE_DIR}"
    FILES
        "${CMAKE_SOURCE_DIR}/LICENSE"
        "${CMAKE_SOURCE_DIR}/NOTICE"
        "${CMAKE_SOURCE_DIR}/app/fonts/Inter-LICENSE.txt"
        "${CMAKE_SOURCE_DIR}/app/fonts/Vazirmatn-OFL.txt"
        "${CMAKE_SOURCE_DIR}/app/fonts/Phosphor-LICENSE.txt"
        "${CMAKE_SOURCE_DIR}/third_party/xxhash/LICENSE")

accio_set_warnings(accio_ui_models QML_GENERATED)
