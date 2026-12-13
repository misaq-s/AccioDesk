#pragma once

// Name text engine for search key normalization and natural sorting (F-003).

#include <QStringView>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace accio::text {

/// Version of the matchKey/sortKey rules. Stored keys must be rebuilt when it changes.
inline constexpr int kKeyVersion = 2;

/// Search match key: NFKC, ASCII lower-case, Arabic/Persian yeh, kaf and digit unification;
/// removes ZWNJ, ZWJ, tatweel, harakat and bidi control characters.
std::u16string matchKey(QStringView name);

/// Binary-comparable sort key: Persian dictionary weights 0x0700 + i; digit runs padded to 12.
std::u16string sortKey(QStringView name);

/// sortKey() as UTF-16 big-endian bytes, for the database column `skey` (D47).
std::string sortKeyBytes(QStringView name);

/// The real extension after removing control characters: lower-case, without the dot; "" if none.
std::u16string realExtension(QStringView name);

/// True if the name contains LRM, RLM, ALM, U+202A..U+202E or U+2066..U+2069 (not ZWNJ/ZWJ).
bool containsBidiControl(QStringView name);

/// A match key with a map back to the name: key unit i comes from name[begin[i], end[i]).
struct KeyMap {
    std::u16string key;
    std::vector<std::uint32_t> begin;
    std::vector<std::uint32_t> end;
};

KeyMap matchKeyWithMap(QStringView name);

/// A half-open range of UTF-16 units in the original name.
struct NameRange {
    std::size_t begin = 0;
    std::size_t end = 0;
    bool empty() const { return begin >= end; }
};

/// Maps the key range [keyBegin, keyEnd) back to the name (for highlighting search matches).
NameRange nameRangeForKeyRange(const KeyMap &map, std::size_t keyBegin, std::size_t keyEnd);

/// Swaps between US QWERTY and Persian (ISIRI 9147 / Windows Persian) keyboard layouts.
/// Direction is inferred from the dominant script in \p text (Persian -> English, else English -> Persian).
std::u16string swapKeyboardLayout(QStringView text);

/// Replaces common filename separators (_, -, ., /, \, ,) with spaces so glued tokens can match
/// across different separators.
std::u16string splitKeywordSeparators(QStringView text);

/// Scores how well a normalized matchKey matches normalized query words (higher = more relevant).
/// Entries matching more words always score higher than entries matching fewer words.
int scoreSearchMatch(std::u16string_view key, const std::vector<std::u16string> &words);

} // namespace accio::text
