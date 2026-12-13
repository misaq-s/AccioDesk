# Changelog

All notable changes to AccioDesk will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- **Smart keyword search & relevance sorting:** Added **Best match** relevance ranking as the default sort mode on the Search page, plus automatic fallback search when exact matching returns no results: filename separator splitting (`_`, `-`, `.`), Persian/English keyboard layout swap (for example `sghl` ↔ `سلام`), and relaxed multi-word partial keyword matching ranked by matched keyword count.
- **In-app About & open-source licenses screen:** Added bundled offline license documents (`LICENSE`, `NOTICE`, and bundled font licenses) with a scrollable modal viewer in Settings and complete Persian translations.

## [0.1.1-alpha] - 2026-12-08

### Added

- **Application icon & brand emblem:** Added the vector logo (`app/icons/acciodesk.svg`), multi-resolution Windows icon (`app/icons/acciodesk.ico`), and bundled PNG icon sizes (`16`, `32`, `64`, `256` px).
- **Windows executable & runtime window icon:** Embedded `app/acciodesk.rc` into `AccioDesk.exe` and registered bundled PNG icons via `QGuiApplication::setWindowIcon()` for title bar and taskbar rendering.
- **Repository logo:** Added the AccioDesk logo banner to `README.md`.

## [0.1.0-alpha] - 2026-12-07

### Added

- **Phone-style virtual library:** Cross-drive categorization by file type (Documents, Photos, Videos, Audio, Archives, Programs, and Other) with dedicated Home, Category, Search, Space, Drives, and Settings pages.
- **Fast read-only Windows scanner (`scan-win`):** Direct volume enumeration using `FileIdExtdDirectoryInfo` with an exFAT-compatible fallback, configurable skip rules (`scope`), and progress reporting.
- **SQLite WAL + FTS5 trigram index (`core-index`):** Persistent local index with batched writes, category counts, windowed views, and fast substring/trigram search.
- **Multilingual text engine (`core-text` & `core-locale`):** Unicode normalization, Persian/Arabic character folding and match keys, locale-aware sorting/formatting, and bidirectional control character spoofing protection.
- **Live directory watching & offline catch-up (`watch-win`):** Real-time monitoring via `ReadDirectoryChangesW` with IOCP, paired with unprivileged offline catch-up using NTFS USN Journal v3 and exFAT folder-mtime diffing.
- **Unplugged-drive safety & drive management (`platform-win` & UI):** Volume identity tracking that preserves indexed entries when removable drives are disconnected, plus explicit drive removal confirmation.
- **Photo thumbnails (`thumbs`):** Scaled asynchronous image decoding with an in-memory and persistent disk cache.
- **Warm Card UI (`app` & `ui-models`):** Qt 6 / QML desktop interface with Dark and Light modes, Jade and Warm color schemes, English and Persian (RTL `LayoutMirroring`) support, keyboard focus rings, accessibility labels, and bundled Inter ("Accio Inter"), Vazirmatn, and Phosphor fonts.
- **Automated quality & boundary checks:** CTest suites for all modules, off-screen QML smoke/scan tests, `qmllint` enforcement, `Theme` token verification, and zero-network module boundary enforcement.
