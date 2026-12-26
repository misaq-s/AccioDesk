# cleaner: offline space analysis and duplicate file detection (G10).
accio_add_module(cleaner NAMESPACE cleaner DEPENDS core_api QT Core Sql)
target_include_directories(accio_cleaner SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/third_party/xxhash")
