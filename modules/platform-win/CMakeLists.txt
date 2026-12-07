# platform-win: Windows known folders, local drives and shell "open" (F-006, F-007 minimal, F-021).
accio_add_module(platform_win NAMESPACE platform DEPENDS core_api QT Core)
if(WIN32)
    target_link_libraries(accio_platform_win PRIVATE shell32 ole32 user32)
endif()
