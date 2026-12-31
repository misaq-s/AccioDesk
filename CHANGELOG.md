# Changelog

All notable changes to AccioDesk will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.3.0-alpha] - 2026-12-31

### Added

- **Multi-select & file actions (`SelectionModel`, `SelectionBar`, `FileContextMenu`):** Added multi-selection across category, duplicate, and search views (checkboxes, Shift-range select, `Ctrl+A`), a compact **SelectionBar** showing selection count, total size, and online-only note, a right-click context menu (**Open**, **Show in folder**, **Copy file**, **Copy path**, **Delete**), and **Select duplicates** shortcut in the Duplicates toolbar.
- **Safe deletion with explicit mode choice (`platform-win/FileOps`, `DeleteConfirmDialog`, `DeleteResultDialog`):** Added non-admin file deletion via `IFileOperation` with a `PreDeleteItem` guard that refuses silent permanent fallback when moving to the Recycle Bin. The confirmation dialog now offers an explicit choice between **Recycle Bin** (safe default, always pre-selected) and **Delete permanently** (opt-in danger mode with red styling and warning banner), keeps keyboard focus on **Cancel**, handles hard cases (unplugged, cloud, in-use, too big, no Recycle Bin) with structured escalation, adds a window close guard during active operations, and runs automatic XXH3-128 exact byte verification before deleting `Fast match` duplicates in both modes.
- **In-app Recycle Bin (`platform-win/RecycleBin`, `RecycleBinModel`, `RecycleBinPage`):** Added a dedicated **Recycle Bin** page accessible from the Home top header (with live item count badge), supporting search filtering, sorting (**Deleted date**, **Size**, **Name**), per-item and bulk **Restore** (with destination-exists conflict detection), **Delete permanently** (cleanly removing both `$R` and `$I` via `IFileOperation::DeleteItem`), **Empty Recycle Bin**, progress and cancellation, close-guard protection, and full Persian translations (`393 finished and 0 unfinished`).

## [0.2.0-alpha] - 2026-12-26

### Added

- **Fast duplicate finder per category (`cleaner`):** Added the standalone `modules/cleaner` module and a **Duplicates** toggle on category pages powered by XXH3-128 (`xxHash` v0.8.3). Uses a fast 10-point fingerprint (64 KiB head + 8 evenly-spaced 32 KiB interior windows + 64 KiB tail = 384 KiB) by default for files over 512 KiB (always full-hashed for files ≤ 512 KiB), plus an optional **Exact verify** chip for full byte-by-byte verification with live GB progress and **Stop**. Includes incremental group streaming, a persistent SQLite WAL hash cache (`hashes.db`), per-volume parallel Win32 I/O (`FILE_FLAG_RANDOM_ACCESS` / `FILE_FLAG_SEQUENTIAL_SCAN`), live cloud-placeholder protection, NTFS hardlink deduplication, and full Persian translations.
- **Home Folders tile & recursive folder sizes:** Replaced the Home **Recent** tile with a **Folders** tile, computed cycle-safe bottom-up recursive folder sizes in `core-index` with live incremental ancestor delta propagation (without double-counting total library size), and enabled folder size display and largest-first sorting across lists and **PeekInspector**.
- **Folders in search results (`C9`):** Added `SearchSpec::includeFolders` so non-root folders appear alongside files in search results, added a **Folders** filter chip with match counts on the Search page, folder icons and folder-aware **PeekInspector** metadata and actions (**Open folder** / **Show in parent folder**), and updated Persian translations.
- **Smart keyword search & relevance sorting:** Added **Best match** relevance ranking as the default sort mode on the Search page, plus automatic fallback search when exact matching returns no results: filename separator splitting (`_`, `-`, `.`), Persian/English keyboard layout swap (for example `sghl` ↔ `سلام`), and relaxed multi-word partial keyword matching ranked by matched keyword count.
- **In-app About & open-source licenses screen:** Added bundled offline license documents (`LICENSE`, `NOTICE`, bundled font licenses, and `xxHash` BSD-2-Clause license) with a scrollable modal viewer in Settings and complete Persian translations.

### Fixed

- **Fast full rescans & cancellation safety:** Enabled bulk-load mode during explicit `beginScan()`/`endScan()` full scan sessions so **Scan again** runs as fast as the initial scan instead of deleting FTS5 rows one by one, cancelled active or queued catch-up/delta jobs when starting a manual scan, prevented cancelled queued scans from leaving the controller stuck in `Scanning`, and added live progress and a **Stop** button on the Drives page.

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
