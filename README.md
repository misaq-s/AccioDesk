<p align="center">
  <img src="app/icons/acciodesk.svg" width="96" height="96" alt="AccioDesk logo" />
</p>

<h1 align="center">AccioDesk</h1>

<p align="center">
  <a href="https://github.com/misaq-s/AccioDesk/releases"><img src="https://img.shields.io/github/v/release/misaq-s/AccioDesk?include_prereleases&label=Release" alt="Release" /></a>
  <a href="https://github.com/misaq-s/AccioDesk/actions/workflows/ci.yml"><img src="https://github.com/misaq-s/AccioDesk/actions/workflows/ci.yml/badge.svg" alt="CI" /></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-Apache--2.0-blue.svg" alt="License" /></a>
  <a href="https://github.com/misaq-s/AccioDesk/releases"><img src="https://img.shields.io/badge/Platform-Windows%20x64-0078D4.svg" alt="Platform" /></a>
</p>

AccioDesk is a lightweight, offline desktop file manager built with Qt 6, C++20, and QML (Windows first, Linux planned). Instead of forcing you to dig through nested drive letters and folders, it gives you a phone-style virtual library that groups your files by type across all local and removable drives, backed by fast search and instant previews.

---

## Download & Install (Windows)

**[Download the latest release from GitHub Releases](https://github.com/misaq-s/AccioDesk/releases)**

1. Open the **[Releases](https://github.com/misaq-s/AccioDesk/releases)** page and download **`AccioDesk-<version>-win64-portable.zip`** under **Assets**.
2. Extract the ZIP archive into any folder (for example `D:\Apps\AccioDesk`).
3. Double-click **`AccioDesk.exe`** to launch.

- **Portable & non-admin:** No installer or administrator privileges are required. Settings and index data are stored locally in `%LOCALAPPDATA%\AccioDesk`.
- **SmartScreen note:** Early preview builds (`alpha`) are not code-signed yet. If Windows SmartScreen warns you on first launch, click **More info** -> **Run anyway** (or build from source below).
- **Verify download integrity:** Each release includes `SHA256SUMS.txt`. In **Command Prompt (`cmd`)**:
  ```bat
  certutil -hashfile AccioDesk-<version>-win64-portable.zip SHA256
  ```
  Compare the printed hash with the value inside `SHA256SUMS.txt`.

---

## Key Capabilities

- **By-type virtual library across drives:** Organizes Documents, Photos, Videos, Audio, Archives, Programs, Other files, and a **Folders** tile with recursive folder sizes across connected volumes, with dedicated Home, Category, Search, Space, Drives, and Settings views.
- **Fast read-only Windows scanning:** Enumerates volumes directly with `FileIdExtdDirectoryInfo` and falls back cleanly on exFAT and other filesystems without modifying user files. Explicit rescans use bulk-load mode and support instant cancellation.
- **Smart SQLite WAL + FTS5 trigram search:** Instant substring and trigram search with Unicode normalization, Persian/Arabic character folding, locale-aware sorting, bidirectional (bidi) control character spoofing protection, **Folders** results, **Best match** relevance sorting, filename separator splitting, Persian/English keyboard layout swap (`sghl` ↔ `سلام`), and relaxed multi-word fallback matching.
- **Fast duplicate finder per category (`cleaner`):** Two-mode XXH3-128 duplicate detection combining a fast 10-point fingerprint (384 KiB sampled for files > 512 KiB; full read for smaller files) with optional byte-by-byte **Exact verify**, incremental group streaming, a persistent SQLite WAL hash cache (`hashes.db`), per-volume parallel Win32 I/O, live cloud-placeholder protection, NTFS hardlink deduplication, and **Select duplicates**.
- **Multi-select, safe deletion & in-app Recycle Bin:** Multi-select across category, duplicate, and search views with **SelectionBar**, right-click **FileContextMenu**, and clipboard actions (**Copy file** / **Copy path**). Safe deletion offers an explicit choice between **Recycle Bin** (safe default with `PreDeleteItem` guard) and **Delete permanently** (opt-in danger mode), hard-case escalation, window close guard, and automatic XXH3-128 byte verification before deleting `Fast match` duplicates. An in-app **Recycle Bin** page (accessible from the Home header) lets you search, sort, **Restore** (single, selected, or all, with conflict checks), **Delete permanently**, or **Empty Recycle Bin**.
- **Live watching & non-admin offline catch-up:** Real-time filesystem monitoring via `ReadDirectoryChangesW` (IOCP), paired with unprivileged offline catch-up using NTFS USN Journal v3 and exFAT folder-mtime diffing.
- **Unplugged-drive safety:** Remembers volume identity so disconnecting a removable drive does not wipe its indexed metadata; explicit removal is handled safely in the UI.
- **Warm Card UI (Dark & Light, EN & FA):** Built with QML using Jade and Warm color schemes, full English (LTR) and Persian (RTL via `LayoutMirroring`) support, keyboard focus rings, accessibility labels, scaled photo thumbnails, an offline **About & open-source licenses** viewer in Settings, and bundled fonts (Inter / "Accio Inter", Vazirmatn, and Phosphor Icons).
- **Strict zero-network guarantee:** AccioDesk makes zero network requests. Automated `module_boundaries` tests reject any Qt Network or socket header in modules.

---

## Building from Source (Windows)

### Requirements

- **Compiler:** Visual Studio 2022 or newer with the **Desktop development with C++** workload (MSVC is the reference compiler).
- **Qt:** Qt 6.8 or newer, MSVC 64-bit kit (the reference kit uses Qt 6.12 at `C:\Qt\6.12.0\msvc2022_64`). Set the `ACCIO_QT_DIR` environment variable if your Qt kit is installed elsewhere.
- **Build tools:** CMake 3.25+ and Ninja. `tools\env.bat` automatically locates the CMake and Ninja shipped with Qt (`C:\Qt\Tools\CMake_64`) or Visual Studio, so nothing extra has to be on `PATH`.

### Build and Test

Open **Command Prompt (`cmd`)** (not Administrator) in the repository root:

```bat
cd /d <path>\AccioDesk
tools\build.bat msvc-debug
tools\test.bat msvc-debug
tools\build.bat msvc-release
tools\test.bat msvc-release
```

Build outputs are written to `build-agent\<preset>\` (the application binary is `bin\accio.exe`).

Tests can also be run from Qt Creator or any configured shell with:

```bat
ctest --preset msvc-debug
ctest --preset msvc-release
```

Each test automatically configures its own `PATH` to the Qt DLLs and runs off-screen (`QT_QPA_PLATFORM=offscreen`).

### Application CLI Options

Useful flags for testing, portable runs, and screenshots:

- `--lang en|fa` — interface language for this run
- `--theme system|dark|light` — theme mode for this run
- `--scheme jade|warm` — color scheme for this run
- `--page home|search|space|drives|recyclebin|settings` — initial page to open
- `--data-dir <path>` — folder for settings (`settings.ini`) and local index data
- `--scan-root <folder>` — scan only this folder instead of all local drives (may be repeated)
- `--scan-now` — start a scan on startup (with `--smoke`, quit once the scan finishes)
- `--screenshot <file>` — save a PNG of the window and quit
- `--smoke` — launch and exit after 300 ms
- `--help`, `--version` — print CLI help or application version

---

## Repository Layout

```text
cmake/AccioModules.cmake   accio_add_module(), accio_add_module_tests(), warning settings
modules/<module>/          one static/interface library per module
  include/accio/<ns>/      public headers (module contract)
  src/                     implementation (*.cpp and private *.h picked up automatically)
app/                       application composition root (main.cpp), QML pages (qml/), i18n/, fonts/, icons/
  theme/                   QML module AccioDesk.Theme (Theme singleton and design tokens)
  controls/                QML module AccioDesk.Controls (navigation panel, chips, text, icons)
tests/<module>/tst_*.cpp   one Qt Test executable per file; tests/support/ holds shared fakes
third_party/               vendored third-party headers and licenses (xxHash v0.8.3)
tools/                     build.bat, test.bat, env.bat, check-module-boundaries.cmake,
                           run-qmllint.cmake, check-qml-theme.cmake, rename-font-family.js
bench/                     benchmarks
```

### Modules

| Module | Namespace | Role |
|---|---|---|
| `core-api` | `accio::core` | Header-only interfaces and value types shared across modules (no Qt) |
| `core-text` | `accio::text` | Name normalization, match keys (Persian/Arabic folding), sort keys, bidi checks |
| `scope` | `accio::scope` | Default skip list and user scan-scope settings |
| `core-locale` | `accio::locale` | Locale-aware number, size, and date formatting for English and Persian UI |
| `core-classify` | `accio::classify` | File category and program detection from file extensions |
| `core-index` | `accio::index` | SQLite WAL library index, FTS5 trigram search, batch writes, counts, windowed views |
| `scan-win` | `accio::scan` | Fast read-only Windows volume scanner (`FileIdExtdDirectoryInfo` + exFAT fallback) |
| `watch-win` | `accio::watch` | Real-time IOCP `ReadDirectoryChangesW` watcher and unprivileged USN/mtime offline catch-up |
| `platform-win` | `accio::platform` | Windows known folders, drives/volumes, disk space, shell open, device monitor, single-instance |
| `thumbs` | `accio::thumbs` | Scaled photo thumbnail decoding, memory cache, and persistent SQLite cache |
| `cleaner` | `accio::cleaner` | Two-mode XXH3-128 duplicate detection (Fast 10-point fingerprint + Exact verify), SQLite hash cache, hardlink deduplication |
| `ui-models` | `accio::ui` | QML-facing C++ view models (`AccioDesk.Models` QML module) |

---

## Architecture & Coding Rules

### Module Boundaries
1. Every module is declared with `accio_add_module(<name> NAMESPACE <ns> DEPENDS ... QT ...)`. Public headers live under `include/accio/<ns>/` in namespace `accio::<ns>`.
2. A module may only include its own headers and headers from modules listed in its `DEPENDS` list. Enforced by the `module_boundaries` CTest.
3. Non-UI modules may use only `Core`, `Gui`, `Concurrent`, and `Sql`. **No module may use the network** (Qt Network and socket headers are forbidden and checked by `module_boundaries`).
4. Modules never instantiate each other; `app/main.cpp` wires concrete implementations via constructor injection using `core-api` interfaces.
5. `UI` modules (`accio_add_module(... UI ...)`) expose view models to QML and may additionally link `Qt6::Qml`; backend modules never depend on UI modules or QML.

### QML Conventions
- QML renders view-model properties and invokes view-model methods; keep business logic out of JavaScript.
- Every color, size, spacing, radius, and duration comes from `Theme` tokens (`app/theme/`); hard-coded colors outside `app/theme/` fail the `qml_theme_tokens` test.
- Wrap all user-visible strings in `qsTr()` and keep `app/i18n/accio_fa.ts` updated (`update_translations`). Use `anchors` and positioners so `LayoutMirroring` mirrors cleanly for Persian RTL.
- Files with delegates require `pragma ComponentBehavior: Bound` and explicit delegate `id`s.
- All QML code must pass `qml_lint` (`qmllint`) with zero warnings.
- Every focusable control must show `FocusRing` on keyboard focus and set `Accessible.name`.

### C++ & Testing Conventions
- **C++20** with compiler extensions disabled (`CMAKE_CXX_EXTENSIONS OFF`), UTF-8 sources (`/utf-8`), formatted with `.clang-format` (4-space indent, 100-column limit).
- Warnings are errors (`/W4 /WX` on MSVC; `-Wall -Wextra -Wpedantic -Wshadow -Werror` on GCC/Clang). Disabling `ACCIO_WARNINGS_AS_ERRORS` is strictly for local troubleshooting, never for commits.
- Public module APIs must not leak exceptions and must handle malformed or unusual filenames without crashing.
- Never log full user file paths at info level.
- Tests use Qt Test (`QTEST_APPLESS_MAIN` when no GUI is required), one test class per `tst_*.cpp` file ending with `#include "tst_<name>.moc"`.

### Commits
- Use [Conventional Commits](https://www.conventionalcommits.org/) (`feat:`, `fix:`, `docs:`, `refactor:`, `test:`, `chore:`) with a short imperative subject and a concise body explaining what changed and why.
- See [CONTRIBUTING.md](CONTRIBUTING.md) for full contributor guidelines.

---

## License & Third-Party Notices

AccioDesk is licensed under the **Apache License, Version 2.0**. See [LICENSE](LICENSE) for the full license text and [NOTICE](NOTICE) for copyright and third-party attributions (including Qt 6 under LGPL v3, Inter and Vazirmatn under SIL OFL 1.1, Phosphor Icons under MIT, SQLite in the Public Domain, and xxHash under BSD-2-Clause).
