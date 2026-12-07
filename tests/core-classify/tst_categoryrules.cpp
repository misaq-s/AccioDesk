#include "accio/classify/CategoryRules.h"
#include "accio/core/Category.h"

#include <QSet>
#include <QString>
#include <QStringList>
#include <QTest>

#include <cstddef>
#include <string_view>

using accio::classify::categoryForExtension;
using accio::classify::categoryForFileName;
using accio::classify::isProgramExtension;
using accio::classify::isProgramFileName;
using accio::core::Category;

namespace {

// Independent test lists maintained by hand (not copied from the implementation).
const char *const kImage[] = {
    "jpg", "jpeg", "jpe", "jfif", "png", "gif", "bmp", "webp", "tif", "tiff", "heic", "heif",
    "avif", "ico", "svg", "cr2", "cr3", "nef", "arw", "dng", "orf", "rw2", "raf"};

const char *const kVideo[] = {"mp4",  "m4v",  "mkv", "avi",  "mov",  "wmv",  "flv",  "webm", "mpg",
                              "mpeg", "3gp",  "3g2", "m2ts", "mts",  "vob",  "ogv",  "divx"};

const char *const kAudio[] = {"mp3",  "m4a",  "aac", "flac", "wav",  "ogg", "oga", "opus", "wma",
                              "aiff", "aif", "amr", "mid",  "midi", "ape"};

const char *const kDocument[] = {"pdf",  "doc",  "docx", "docm", "dot",  "dotx", "rtf",  "odt",  "xls",
                                 "xlsx", "xlsm", "xlsb", "csv",  "ods",  "ppt",  "pptx", "pps",  "ppsx",
                                 "odp",  "txt",  "md",   "epub", "mobi", "azw3", "djvu", "xps"};

const char *const kArchive[] = {"zip", "rar", "7z", "tar", "gz", "tgz", "bz2", "xz", "zst", "cab", "iso"};

const char *const kProgram[] = {"exe", "msi", "bat", "cmd", "com", "scr", "ps1", "vbs", "vbe", "js",
                                "jse", "wsf", "wsh", "lnk", "pif", "reg", "hta", "cpl", "msc", "jar"};

// U+202E (bidi control) inside the name; the real extension is still exe.
const char16_t kBidiName[] = {u'p', u'h', u'o', u't', u'o', 0x202E, u'g', u'p', u'j', u'.', u'e', u'x', u'e', 0};

// Persian letters U+0639 U+06A9 U+0633 followed by ".png".
const char16_t kPersianName[] = {0x0639, 0x06A9, 0x0633, u'.', u'p', u'n', u'g', 0};

struct ExtensionList {
    const char *label;
    Category category;
    const char *const *items;
    std::size_t count;
};

template <std::size_t N>
constexpr ExtensionList makeList(const char *label, Category category, const char *const (&items)[N])
{
    return {label, category, items, N};
}

const ExtensionList kCategoryLists[] = {
    makeList("image", Category::Image, kImage),
    makeList("video", Category::Video, kVideo),
    makeList("audio", Category::Audio, kAudio),
    makeList("document", Category::Document, kDocument),
    makeList("archive", Category::Archive, kArchive),
};

const ExtensionList kProgramList = makeList("program", Category::Other, kProgram);

// Total entries of the hand-written lists: a guard against a list being emptied by mistake.
constexpr std::size_t kExpectedTotal = 112;

QString fromAscii(const char *text)
{
    return QString::fromLatin1(text);
}

std::u16string_view view(const QString &text)
{
    return std::u16string_view(reinterpret_cast<const char16_t *>(text.utf16()),
                               static_cast<std::size_t>(text.size()));
}

} // namespace

class TstCategoryRules : public QObject
{
    Q_OBJECT

private slots:
    void everyCategoryListEntry_data();
    void everyCategoryListEntry();
    void everyProgramListEntry_data();
    void everyProgramListEntry();
    void unknownExtensionsAreOther();
    void programExtensionCheck();
    void fileNameVectors_data();
    void fileNameVectors();
    void noExtensionInTwoLists();
};

void TstCategoryRules::everyCategoryListEntry_data()
{
    QTest::addColumn<QString>("extension");
    QTest::addColumn<int>("category");
    for (const auto &list : kCategoryLists) {
        for (std::size_t i = 0; i < list.count; ++i) {
            const QByteArray tag = QByteArray(list.label) + ":" + QByteArray(list.items[i]);
            QTest::newRow(tag.constData()) << fromAscii(list.items[i]) << static_cast<int>(list.category);
        }
    }
}

void TstCategoryRules::everyCategoryListEntry()
{
    QFETCH(QString, extension);
    QFETCH(int, category);

    QCOMPARE(static_cast<int>(categoryForExtension(view(extension))), category);
    QVERIFY(!isProgramExtension(view(extension)));

    const QString fileName = QStringLiteral("name.") + extension;
    QCOMPARE(static_cast<int>(categoryForFileName(view(fileName))), category);
    QVERIFY(!isProgramFileName(view(fileName)));
}

void TstCategoryRules::everyProgramListEntry_data()
{
    QTest::addColumn<QString>("extension");
    for (std::size_t i = 0; i < kProgramList.count; ++i) {
        const QByteArray tag = QByteArray(kProgramList.label) + ":" + QByteArray(kProgramList.items[i]);
        QTest::newRow(tag.constData()) << fromAscii(kProgramList.items[i]);
    }
}

void TstCategoryRules::everyProgramListEntry()
{
    QFETCH(QString, extension);

    QVERIFY(isProgramExtension(view(extension)));
    QCOMPARE(static_cast<int>(categoryForExtension(view(extension))), static_cast<int>(Category::Other));

    const QString fileName = QStringLiteral("setup.") + extension;
    QVERIFY(isProgramFileName(view(fileName)));
    QCOMPARE(static_cast<int>(categoryForFileName(view(fileName))), static_cast<int>(Category::Other));
}

void TstCategoryRules::unknownExtensionsAreOther()
{
    const QStringList unknown = {
        QString(), QStringLiteral("JPG"), QStringLiteral("jpgx"), QStringLiteral("jp"),
        QStringLiteral("exe"), QStringLiteral("ts"), QStringLiteral("psd"),
    };
    for (const QString &ext : unknown) {
        QCOMPARE(static_cast<int>(categoryForExtension(view(ext))), static_cast<int>(Category::Other));
    }
}

void TstCategoryRules::programExtensionCheck()
{
    QVERIFY(isProgramExtension(u"exe"));
    QVERIFY(!isProgramExtension(u"jpg"));
    QVERIFY(!isProgramExtension(u""));
    QVERIFY(!isProgramExtension(u"EXE"));
    QVERIFY(!isProgramExtension(u"ex"));
    QVERIFY(!isProgramExtension(u"exee"));
}

void TstCategoryRules::fileNameVectors_data()
{
    QTest::addColumn<QString>("name");
    QTest::addColumn<int>("category");
    QTest::addColumn<bool>("program");

    QTest::newRow("photo.JPG") << QString(u"photo.JPG") << static_cast<int>(Category::Image) << false;
    QTest::newRow("archive.tar.gz") << QString(u"archive.tar.gz") << static_cast<int>(Category::Archive) << false;
    QTest::newRow("README") << QString(u"README") << static_cast<int>(Category::Other) << false;
    QTest::newRow(".gitignore") << QString(u".gitignore") << static_cast<int>(Category::Other) << false;
    QTest::newRow("movie.") << QString(u"movie.") << static_cast<int>(Category::Other) << false;
    QTest::newRow("setup.EXE") << QString(u"setup.EXE") << static_cast<int>(Category::Other) << true;
    // U+202E is a bidi control; the real extension is still exe.
    QTest::newRow("bidi-exe") << QString(kBidiName) << static_cast<int>(Category::Other) << true;
    // A Persian file name (escaped text, U+0639 U+06A9 U+0633 then ".png").
    QTest::newRow("persian-png") << QString(kPersianName) << static_cast<int>(Category::Image)
                                 << false;
    QTest::newRow("empty") << QString() << static_cast<int>(Category::Other) << false;
}

void TstCategoryRules::fileNameVectors()
{
    QFETCH(QString, name);
    QFETCH(int, category);
    QFETCH(bool, program);

    QCOMPARE(static_cast<int>(categoryForFileName(view(name))), category);
    QCOMPARE(isProgramFileName(view(name)), program);
}

void TstCategoryRules::noExtensionInTwoLists()
{
    QSet<QString> seen;
    std::size_t total = 0;

    auto addAll = [&seen, &total](const ExtensionList &list) {
        for (std::size_t i = 0; i < list.count; ++i) {
            const QString ext = fromAscii(list.items[i]);
            QVERIFY2(!seen.contains(ext), qPrintable(QStringLiteral("duplicate: ") + ext));
            seen.insert(ext);
            ++total;
        }
    };
    for (const auto &list : kCategoryLists) {
        addAll(list);
    }
    addAll(kProgramList);

    QCOMPARE(total, kExpectedTotal);
    QCOMPARE(static_cast<std::size_t>(seen.size()), kExpectedTotal);
}

QTEST_APPLESS_MAIN(TstCategoryRules)
#include "tst_categoryrules.moc"
