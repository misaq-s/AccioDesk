# Security Policy

## Supported Versions

AccioDesk is currently in **Early Preview (`v0.1.0-alpha`)**. Security fixes are applied to the active `0.1.x` series on `main`.

| Version | Supported |
|---|---|
| `0.1.x` | Yes |
| `< 0.1.0` | No |

## Security and Privacy Design

AccioDesk is built around strict offline and read-only guarantees:

- **Zero network access:** No module is permitted to use Qt Network or system sockets. Automated boundary checks (`module_boundaries` in CTest) fail the build/test suite if any module includes a Qt network header or violates declared module dependencies.
- **Read-only indexing and watching:** Volume scanning (`scan-win`) and real-time watching / offline catch-up (`watch-win`) inspect drives and file metadata read-only without modifying user files.
- **Bidi spoofing protection:** Filename normalization and display handling (`core-text`) detect and mitigate bidirectional control character spoofing (such as right-to-left override attacks).
- **Local data privacy:** Index data and INI settings stay in the local user data folder (or `--data-dir` for portable/test runs), and full paths of user files are never logged at info level.

## Reporting a Vulnerability

Please **do not** report security vulnerabilities through public GitHub issues.

Instead, report vulnerabilities privately via GitHub Security Advisories:

- <https://github.com/misaq-s/AccioDesk/security/advisories/new>

When reporting, please include:

1. A clear description of the vulnerability and its potential impact.
2. Steps or a minimal proof-of-concept to reproduce the issue (including OS and Qt version).
3. Any suggested mitigation or patch, if available.

We will acknowledge receipt as soon as possible and work with you to validate and address confirmed issues before public disclosure.
