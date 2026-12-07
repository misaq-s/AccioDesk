## Summary

Describe what changed and why.

## Type of Change

- [ ] `feat`: New feature
- [ ] `fix`: Bug fix
- [ ] `docs`: Documentation update
- [ ] `refactor`: Refactoring without behavior change
- [ ] `test`: Test additions or updates
- [ ] `chore`: Build, CI, or maintenance change

## Checklist

- [ ] Branch name uses a semantic prefix (`feat/`, `fix/`, `docs/`, `refactor/`, `test/`, `chore/`) and contains no tool/model/AI names.
- [ ] Commit messages follow Conventional Commits with no tool/model/AI attribution.
- [ ] Built cleanly with `tools\build.bat msvc-release` (zero warnings under `/W4 /WX`).
- [ ] All tests pass with `tools\test.bat msvc-release` (including `module_boundaries`, `qml_lint`, and `qml_theme_tokens`), with no skipped or weakened tests.
- [ ] C++ changes are formatted with `.clang-format` and include unit tests where applicable.
- [ ] QML changes use `Theme` tokens, `qsTr()`, `FocusRing`, and `Accessible.name`, and support Persian RTL (`LayoutMirroring`).
