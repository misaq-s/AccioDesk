# QML module AccioDesk.Controls: custom controls built on top of Qt Quick (Basic style).
qt_add_library(accio_qml_controls STATIC)
qt_add_qml_module(accio_qml_controls
    URI AccioDesk.Controls
    VERSION 1.0
    QML_FILES AText.qml Icon.qml FocusRing.qml NavItem.qml NavPanel.qml ChoiceChip.qml
        ActionButton.qml CategoryInfo.qml FileNameText.qml NoticeLine.qml Tile.qml FileRow.qml
        ProgramDialog.qml DriveCheckBox.qml SearchPill.qml StatusPill.qml RecentCard.qml
        FileGridCell.qml PeekInspector.qml FileBrowserPane.qml SelectionBar.qml
        FileContextMenu.qml
    DEPENDENCIES AccioDesk.Theme
    OUTPUT_DIRECTORY "${ACCIO_QML_OUTPUT_DIR}/AccioDesk/Controls"
    IMPORT_PATH "${ACCIO_QML_OUTPUT_DIR}")
target_link_libraries(accio_qml_controls PRIVATE Qt6::Quick Qt6::QuickControls2 accio_qml_theme)
