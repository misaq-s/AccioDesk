# Contributing to AccioDesk

Thank you for your interest in contributing to AccioDesk! Please review these guidelines before opening a pull request.

## Getting Started

### Prerequisites (Windows)
- Visual Studio 2022 or newer with **Desktop development with C++** (MSVC).
- Qt 6.8 or newer (MSVC 64-bit kit; set `ACCIO_QT_DIR` if not at `C:\Qt\6.12.0\msvc2022_64`).
- CMake 3.25+ and Ninja (automatically located by `tools\env.bat` when installed with Qt or Visual Studio).

### Local Build and Test
Run from **Command Prompt (`cmd`)**, without administrator privileges, inside the `AccioDesk` directory:

```bat
tools\build.bat msvc-debug
tools\test.bat msvc-debug
tools\build.bat msvc-release
tools\test.bat msvc-release
```

Every test (`tst_*`, `app_smoke`, `app_smoke_fa`, `app_scan`, `module_boundaries`, `qml_lint`, and `qml_theme_tokens`) must pass cleanly before submitting a PR. Never use `QSKIP`, `QEXPECT_FAIL`, or relaxed assertions to make a failing test pass.

---

## Branch Naming & Commit Messages

### Branch Naming
Use semantic prefixes only:
- `feat/<topic>` — new feature or capability
- `fix/<topic>` — bug fix
- `docs/<topic>` — documentation updates
- `refactor/<topic>` — code restructuring without behavior change
- `test/<topic>` — adding or improving tests
- `chore/<topic>` — build, CI, or maintenance tasks

**Important:** **NEVER** include tool names, model names, or AI assistant names in branch names, commit messages, or code comments.

### Commit Messages
Follow [Conventional Commits](https://www.conventionalcommits.org/):

```text
<type>: <short imperative summary>

Explain what changed and why in plain English.
```

Allowed types: `feat`, `fix`, `docs`, `refactor`, `test`, `chore`.

---

## Code Standards

### C++20 & Formatting
- Language standard: **C++20** with no compiler extensions.
- Warnings are treated as errors (`/W4 /WX` with MSVC; `-Wall -Wextra -Wpedantic -Wshadow -Werror` on other compilers). Do not commit changes that suppress or disable `ACCIO_WARNINGS_AS_ERRORS`.
- Source files must be **UTF-8** (`/utf-8`) and formatted with `.clang-format` (LLVM-based, 4-space indentation, 100-column limit).
- Do not let exceptions escape module boundaries; report errors with return values (`std::optional` or result structs) and never crash on unusual file names or paths.
- Treat file names as user data: **never** log full paths of user files at info level.

### Module & Zero-Network Boundaries
- Modules are declared in `CMakeLists.txt` via `accio_add_module()` (`cmake/AccioModules.cmake`).
- A module may only include headers from itself and modules listed in its `DEPENDS`.
- Modules may only link `Core`, `Gui`, `Concurrent`, and `Sql` (plus `Qml` for `UI` modules).
- **Zero network access:** Qt Network headers and socket APIs are strictly forbidden across all modules and enforced by the `module_boundaries` test.
- Backend modules must never depend on UI modules or QML; `app/main.cpp` wires dependencies together via `core-api` interfaces.

### QML & UI Guidelines
- Keep business logic in C++ modules/view models; QML only binds to view-model properties and calls their methods.
- Use `Theme` design tokens (`app/theme/`) for all colors, sizes, spacing, radii, and durations. Hard-coded colors outside `app/theme/` fail the `qml_theme_tokens` test.
- Wrap all user-facing strings in `qsTr()`, refresh `app/i18n/accio_fa.ts` when strings change (`cmake --build <build-dir> --target update_translations`), and use `anchors`/positioners so `LayoutMirroring` works cleanly in Persian RTL.
- Use `pragma ComponentBehavior: Bound` and explicit `id`s on delegates.
- Ensure every focusable control displays `FocusRing` on keyboard focus and provides `Accessible.name`.
- Verify zero warnings from `qml_lint` (`tools/run-qmllint.cmake`).

---

## Pull Request Process

1. Create a feature/fix branch from `main` using one of the semantic prefixes above.
2. Keep changes focused and include unit tests (`tests/<module>/tst_*.cpp`) for new behavior or bug fixes.
3. Run both `tools\build.bat msvc-release` and `tools\test.bat msvc-release` locally and verify all tests pass.
4. Open a pull request against `main` using the PR template and ensure GitHub Actions CI passes.

---

## Releasing a New Version

AccioDesk uses tag-triggered GitHub Releases via `.github/workflows/release.yml`:

1. Bump `VERSION` in `CMakeLists.txt` and update `CHANGELOG.md` on `main`.
2. Create and push a semantic version tag starting with `v` (for example `v0.1.0-alpha`, `v0.2.0`, or `v1.0.0`).
3. GitHub Actions automatically builds `msvc-release`, runs all CTest checks, packages `AccioDesk-<version>-win64-portable.zip` + `SHA256SUMS.txt` using `tools/package-win.ps1`, and publishes the GitHub Release. Tags containing `-` (such as `-alpha`, `-beta`, or `-rc`) are marked automatically as **Pre-release**.
