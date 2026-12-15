#pragma once

// Write-speed settings of the index writer.
//
// A first scan inserts rows in scan order, so every row lands on a random page of the two list indexes
// (and of the file-id index). That is what made the first scan slow. The writer therefore drops these
// indexes while a scan runs on an EMPTY library and builds them again (sorted, much cheaper) in
// finishVolume(). While they are missing the lists show no rows (meta row "list_indexes" = 0).

namespace accio::index::detail {

/// true: the first scan of an empty library runs without the list indexes (fast, lists stay empty
/// until finishVolume). false: lists are visible all the time, but the first scan is much slower.
inline constexpr bool kBulkLoadFirstScan = true;

/// true: non-session rescans also drop the indexes (their lists are empty during the scan and the
/// library may be big). false: background catch-up rescans keep the indexes so existing views stay
/// visible (F-030), while full scan sessions (beginScan..endScan) still use bulk-load mode.
inline constexpr bool kBulkLoadEveryScan = false;

/// Page size of a NEW database file (existing files keep theirs). Bigger pages hold more of the long
/// sort keys per page and made the first scan faster.
inline constexpr int kNewDatabasePageSize = 32768;

/// Page cache of the writer while a scan runs (normal: 16 MB, see Connection.cpp). Keeps the writer
/// at about 275 MB working set at 1,000,000 records.
inline constexpr int kScanCacheKib = 131072;
inline constexpr int kNormalCacheKib = 16384;

/// Page cache of a reader connection. The date and size orders read the table rows of a window by
/// random id; with 16 MB the p95 of rows(first, 100) was 4 to 9 ms at 300,000 rows in one category, with
/// 64 MB it is under 1 ms. The memory is used only when the pages are really read.
inline constexpr int kReaderCacheKib = 65536;

/// Largest write-ahead log (bytes) allowed to grow before an automatic check-point while a scan
/// keeps the list indexes. With dropped indexes the log is not check-pointed during the scan at all.
inline constexpr long long kScanWalTargetBytes = 64ll * 1024 * 1024;

} // namespace accio::index::detail
