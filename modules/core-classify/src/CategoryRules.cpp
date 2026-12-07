#include "accio/classify/CategoryRules.h"

#include "accio/text/NameText.h"

#include <QStringView>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string_view>

namespace accio::classify {

namespace {

using namespace std::string_view_literals;

struct Entry {
    std::u16string_view extension;
    core::Category category;
};

// Sorted by extension (code unit order) so that binary search works. The static_asserts
// below fail the build if an entry is out of order or duplicated.
constexpr Entry kCategoryEntries[] = {
    {u"3g2"sv, core::Category::Video},      {u"3gp"sv, core::Category::Video},
    {u"7z"sv, core::Category::Archive},     {u"aac"sv, core::Category::Audio},
    {u"aif"sv, core::Category::Audio},      {u"aiff"sv, core::Category::Audio},
    {u"amr"sv, core::Category::Audio},      {u"ape"sv, core::Category::Audio},
    {u"arw"sv, core::Category::Image},      {u"avi"sv, core::Category::Video},
    {u"avif"sv, core::Category::Image},     {u"azw3"sv, core::Category::Document},
    {u"bmp"sv, core::Category::Image},      {u"bz2"sv, core::Category::Archive},
    {u"cab"sv, core::Category::Archive},    {u"cr2"sv, core::Category::Image},
    {u"cr3"sv, core::Category::Image},      {u"csv"sv, core::Category::Document},
    {u"divx"sv, core::Category::Video},     {u"djvu"sv, core::Category::Document},
    {u"dng"sv, core::Category::Image},      {u"doc"sv, core::Category::Document},
    {u"docm"sv, core::Category::Document},  {u"docx"sv, core::Category::Document},
    {u"dot"sv, core::Category::Document},   {u"dotx"sv, core::Category::Document},
    {u"epub"sv, core::Category::Document},  {u"flac"sv, core::Category::Audio},
    {u"flv"sv, core::Category::Video},      {u"gif"sv, core::Category::Image},
    {u"gz"sv, core::Category::Archive},     {u"heic"sv, core::Category::Image},
    {u"heif"sv, core::Category::Image},     {u"ico"sv, core::Category::Image},
    {u"iso"sv, core::Category::Archive},    {u"jfif"sv, core::Category::Image},
    {u"jpe"sv, core::Category::Image},      {u"jpeg"sv, core::Category::Image},
    {u"jpg"sv, core::Category::Image},      {u"m2ts"sv, core::Category::Video},
    {u"m4a"sv, core::Category::Audio},      {u"m4v"sv, core::Category::Video},
    {u"md"sv, core::Category::Document},    {u"mid"sv, core::Category::Audio},
    {u"midi"sv, core::Category::Audio},     {u"mkv"sv, core::Category::Video},
    {u"mobi"sv, core::Category::Document},  {u"mov"sv, core::Category::Video},
    {u"mp3"sv, core::Category::Audio},      {u"mp4"sv, core::Category::Video},
    {u"mpeg"sv, core::Category::Video},     {u"mpg"sv, core::Category::Video},
    {u"mts"sv, core::Category::Video},      {u"nef"sv, core::Category::Image},
    {u"odp"sv, core::Category::Document},   {u"ods"sv, core::Category::Document},
    {u"odt"sv, core::Category::Document},   {u"oga"sv, core::Category::Audio},
    {u"ogg"sv, core::Category::Audio},      {u"ogv"sv, core::Category::Video},
    {u"opus"sv, core::Category::Audio},     {u"orf"sv, core::Category::Image},
    {u"pdf"sv, core::Category::Document},   {u"png"sv, core::Category::Image},
    {u"pps"sv, core::Category::Document},   {u"ppsx"sv, core::Category::Document},
    {u"ppt"sv, core::Category::Document},   {u"pptx"sv, core::Category::Document},
    {u"raf"sv, core::Category::Image},      {u"rar"sv, core::Category::Archive},
    {u"rtf"sv, core::Category::Document},   {u"rw2"sv, core::Category::Image},
    {u"svg"sv, core::Category::Image},      {u"tar"sv, core::Category::Archive},
    {u"tgz"sv, core::Category::Archive},    {u"tif"sv, core::Category::Image},
    {u"tiff"sv, core::Category::Image},     {u"txt"sv, core::Category::Document},
    {u"vob"sv, core::Category::Video},      {u"wav"sv, core::Category::Audio},
    {u"webm"sv, core::Category::Video},     {u"webp"sv, core::Category::Image},
    {u"wma"sv, core::Category::Audio},      {u"wmv"sv, core::Category::Video},
    {u"xls"sv, core::Category::Document},   {u"xlsb"sv, core::Category::Document},
    {u"xlsm"sv, core::Category::Document},  {u"xlsx"sv, core::Category::Document},
    {u"xps"sv, core::Category::Document},   {u"xz"sv, core::Category::Archive},
    {u"zip"sv, core::Category::Archive},    {u"zst"sv, core::Category::Archive},
};

// Programs and scripts (F-021). They are category Other, so the category is never used here.
constexpr Entry kProgramEntries[] = {
    {u"bat"sv, core::Category::Other}, {u"cmd"sv, core::Category::Other}, {u"com"sv, core::Category::Other},
    {u"cpl"sv, core::Category::Other}, {u"exe"sv, core::Category::Other}, {u"hta"sv, core::Category::Other},
    {u"jar"sv, core::Category::Other}, {u"js"sv, core::Category::Other},  {u"jse"sv, core::Category::Other},
    {u"lnk"sv, core::Category::Other}, {u"msc"sv, core::Category::Other}, {u"msi"sv, core::Category::Other},
    {u"pif"sv, core::Category::Other}, {u"ps1"sv, core::Category::Other}, {u"reg"sv, core::Category::Other},
    {u"scr"sv, core::Category::Other}, {u"vbe"sv, core::Category::Other}, {u"vbs"sv, core::Category::Other},
    {u"wsf"sv, core::Category::Other}, {u"wsh"sv, core::Category::Other},
};

template <std::size_t N>
constexpr bool isStrictlySorted(const Entry (&table)[N])
{
    for (std::size_t i = 1; i < N; ++i) {
        if (!(table[i - 1].extension < table[i].extension)) {
            return false;
        }
    }
    return true;
}

static_assert(isStrictlySorted(kCategoryEntries), "kCategoryEntries must be sorted and unique");
static_assert(isStrictlySorted(kProgramEntries), "kProgramEntries must be sorted and unique");

template <std::size_t N>
const Entry *findEntry(const Entry (&table)[N], std::u16string_view extension) noexcept
{
    const Entry *end = std::end(table);
    const Entry *it = std::lower_bound(std::begin(table), end, extension,
                                       [](const Entry &entry, std::u16string_view key) {
                                           return entry.extension < key;
                                       });
    return (it != end && it->extension == extension) ? it : nullptr;
}

} // namespace

core::Category categoryForExtension(std::u16string_view extension) noexcept
{
    const Entry *entry = findEntry(kCategoryEntries, extension);
    return entry ? entry->category : core::Category::Other;
}

bool isProgramExtension(std::u16string_view extension) noexcept
{
    return findEntry(kProgramEntries, extension) != nullptr;
}

core::Category categoryForFileName(std::u16string_view fileName)
{
    const std::u16string extension = text::realExtension(
        QStringView(fileName.data(), static_cast<qsizetype>(fileName.size())));
    return categoryForExtension(extension);
}

bool isProgramFileName(std::u16string_view fileName)
{
    const std::u16string extension = text::realExtension(
        QStringView(fileName.data(), static_cast<qsizetype>(fileName.size())));
    return isProgramExtension(extension);
}

} // namespace accio::classify
