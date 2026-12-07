# watch-win: read-only live directory watcher (IOCP + ReadDirectoryChangesW) and
# unprivileged NTFS USN journal / exFAT folder-mtime catch-up (F-029, F-030).
accio_add_module(watch_win NAMESPACE watch DEPENDS core_api)
