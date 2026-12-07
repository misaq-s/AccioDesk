#pragma once

// Numbers, sizes and dates as user-visible text (F-004, D36).

#include <QString>
#include <QStringView>
#include <QTimeZone>

#include <cstdint>

namespace accio::locale {

/// Interface language. It selects digits, separators, unit names and the calendar.
enum class Language : std::uint8_t { English = 0, Persian = 1 };

/// Whole number with grouping: "12,480", or Persian digits with U+066C as the separator.
QString formatCount(qint64 value, Language language);

/// File size in binary units: "1.5 MiB". Negative values are shown as 0.
QString formatSize(qint64 bytes, Language language);

/// Date in the given time zone: English "2026-11-09" (Gregorian), Persian Jalali with Persian digits.
QString formatDate(qint64 msSinceEpochUtc, Language language, const QTimeZone &zone);

/// formatDate(), one space, then the 24-hour time "HH:mm" in the digits of the language.
QString formatDateTime(qint64 msSinceEpochUtc, Language language, const QTimeZone &zone);

/// Replaces ASCII digits by Persian digits (U+06F0..U+06F9) for Persian; returns the text
/// unchanged for English. Other characters are never changed.
QString localizeDigits(QStringView text, Language language);

} // namespace accio::locale
