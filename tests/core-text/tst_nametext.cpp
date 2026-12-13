#include "accio/text/NameText.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QList>
#include <QString>
#include <QTest>

#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

using accio::text::containsBidiControl;
using accio::text::KeyMap;
using accio::text::matchKey;
using accio::text::matchKeyWithMap;
using accio::text::NameRange;
using accio::text::nameRangeForKeyRange;
using accio::text::realExtension;
using accio::text::scoreSearchMatch;
using accio::text::sortKey;
using accio::text::sortKeyBytes;
using accio::text::splitKeywordSeparators;
using accio::text::swapKeyboardLayout;

namespace {

QString toHex(const std::u16string &s)
{
    QString out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (i > 0) {
            out.append(u' ');
        }
        out.append(QStringLiteral("U+%1").arg(static_cast<unsigned>(s[i]), 4, 16, QLatin1Char('0')).toUpper());
    }
    return out;
}

std::vector<std::u16string> allVectorInputs()
{
    return {
        u"Report.PDF",
        u"\u064A\u0643\u0649",
        u"\u06F2\u06F0\u06F2\u06F6",
        u"\u0662\u0660\u0662\u0666",
        u"\u0645\u06CC\u200C\u062E\u0648\u0627\u0647\u0645",
        u"photo\u202Egpj.exe",
        u"\u0643\u0650\u062A\u0627\u0628",
        u"\u0633\u0644\u0640\u0627\u0645",
        u"\uFB01le",
        u"\uFF21\uFF22",
        u"",
        u"a\U0001F600b",
        u"e\u0301",
        u"\u00C4",
        u"\u202A\u2066\u200Ex\u2069\u202C",
        u"\u2460",
        u"file2",
        u"file10",
        u"a7",
        u"Episode 2",
        u"Episode 10",
        u"Episode 100",
        u"123456789012",
        u"1234567890123",
        u".gitignore",
        u"archive.tar.gz",
        u"name.",
        u"noext",
        u"a.JPG\u200E",
        u"file.ex\u200Ce",
        u"a.\u064A",
        u"a\u061Cb",
        u"\u200C",
        u"\u200D",
        u"a\u200Cb",
        u"\uFB01x",
        u"\u200Ca",
        u"\u0643\u0650",
        u"\u06C0",
        u"\u0623\u0625",
        u"\u0629",
        u"\u062E\u0627\u0646\u06C0",
        u"\u0647\u0654",
        u"\u06D5\u0654",
        u"\u0627\u0654",
        u"\u0622",
        u"\u0624\u0626",
        u"\u0647\u0654x",
    };
}

} // namespace

class TstNameText : public QObject
{
    Q_OBJECT

private slots:
    void matchKeyVectors_data();
    void matchKeyVectors();

    void sortKeyOrderVectors_data();
    void sortKeyOrderVectors();
    void sortKeyExactVectors_data();
    void sortKeyExactVectors();
    void sortKeyPersianAlphabetOrder();

    void sortKeyBytesVectors_data();
    void sortKeyBytesVectors();

    void realExtensionVectors_data();
    void realExtensionVectors();

    void containsBidiControlVectors_data();
    void containsBidiControlVectors();

    void matchKeyWithMapVectors_data();
    void matchKeyWithMapVectors();

    void swapKeyboardLayoutVectors();
    void splitKeywordSeparatorsVectors();
    void scoreSearchMatchRanking();

    void nameRangeForKeyRangeVectors_data();
    void nameRangeForKeyRangeVectors();

    void longInput10k();
    void loneSurrogate();
    void keyVersionIsTwo();
    void consistencyAndIdempotence();
    void sortKeyBenchmark300k();
};

void TstNameText::matchKeyVectors_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QString>("expected");

    QTest::newRow("01 ascii lower") << QString::fromUtf16(u"Report.PDF")
                                    << QString::fromUtf16(u"report.pdf");
    QTest::newRow("02 arabic yeh kaf") << QString::fromUtf16(u"\u064A\u0643\u0649")
                                       << QString::fromUtf16(u"\u06CC\u06A9\u06CC");
    QTest::newRow("03 persian digits") << QString::fromUtf16(u"\u06F2\u06F0\u06F2\u06F6")
                                       << QString::fromUtf16(u"2026");
    QTest::newRow("04 arabic digits") << QString::fromUtf16(u"\u0662\u0660\u0662\u0666")
                                      << QString::fromUtf16(u"2026");
    QTest::newRow("05 zwnj removed")
        << QString::fromUtf16(u"\u0645\u06CC\u200C\u062E\u0648\u0627\u0647\u0645")
        << QString::fromUtf16(u"\u0645\u06CC\u062E\u0648\u0627\u0647\u0645");
    QTest::newRow("06 rlo removed") << QString::fromUtf16(u"photo\u202Egpj.exe")
                                    << QString::fromUtf16(u"photogpj.exe");
    QTest::newRow("07 harakat removed") << QString::fromUtf16(u"\u0643\u0650\u062A\u0627\u0628")
                                        << QString::fromUtf16(u"\u06A9\u062A\u0627\u0628");
    QTest::newRow("08 tatweel removed") << QString::fromUtf16(u"\u0633\u0644\u0640\u0627\u0645")
                                        << QString::fromUtf16(u"\u0633\u0644\u0627\u0645");
    QTest::newRow("09 nfkc ligature") << QString::fromUtf16(u"\uFB01le")
                                      << QString::fromUtf16(u"file");
    QTest::newRow("10 nfkc fullwidth") << QString::fromUtf16(u"\uFF21\uFF22")
                                       << QString::fromUtf16(u"ab");
    QTest::newRow("11 empty") << QString() << QString();
    QTest::newRow("12 surrogate pair") << QString::fromUtf16(u"a\U0001F600b")
                                       << QString::fromUtf16(u"a\U0001F600b");
    QTest::newRow("13 nfkc combining") << QString::fromUtf16(u"e\u0301")
                                       << QString::fromUtf16(u"\u00E9");
    QTest::newRow("14 non-ascii upper kept") << QString::fromUtf16(u"\u00C4")
                                             << QString::fromUtf16(u"\u00C4");
    QTest::newRow("15 bidi controls")
        << QString::fromUtf16(u"\u202A\u2066\u200Ex\u2069\u202C") << QString::fromUtf16(u"x");
    QTest::newRow("16 circled digit") << QString::fromUtf16(u"\u2460")
                                      << QString::fromUtf16(u"1");
    QTest::newRow("17 heh with yeh above")
        << QString::fromUtf16(u"\u06C0") << QString::fromUtf16(u"\u0647");
    QTest::newRow("18 alef with hamza above and below")
        << QString::fromUtf16(u"\u0623\u0625") << QString::fromUtf16(u"\u0627\u0627");
    QTest::newRow("19 teh marbuta")
        << QString::fromUtf16(u"\u0629") << QString::fromUtf16(u"\u0647");
    QTest::newRow("20 khaneh with yeh above")
        << QString::fromUtf16(u"\u062E\u0627\u0646\u06C0")
        << QString::fromUtf16(u"\u062E\u0627\u0646\u0647");
    QTest::newRow("21 heh plus combining hamza above")
        << QString::fromUtf16(u"\u0647\u0654") << QString::fromUtf16(u"\u0647");
    QTest::newRow("22 ae plus combining hamza above nfkc")
        << QString::fromUtf16(u"\u06D5\u0654") << QString::fromUtf16(u"\u0647");
    QTest::newRow("23 alef plus combining hamza above nfkc")
        << QString::fromUtf16(u"\u0627\u0654") << QString::fromUtf16(u"\u0627");
    QTest::newRow("24 alef madda kept")
        << QString::fromUtf16(u"\u0622") << QString::fromUtf16(u"\u0622");
    QTest::newRow("25 waw and yeh with hamza kept")
        << QString::fromUtf16(u"\u0624\u0626") << QString::fromUtf16(u"\u0624\u0626");
}

void TstNameText::matchKeyVectors()
{
    QFETCH(QString, input);
    QFETCH(QString, expected);

    const std::u16string actual = matchKey(input);
    const std::u16string expectedU16 = expected.toStdU16String();
    QCOMPARE(toHex(actual), toHex(expectedU16));
    QCOMPARE(QString::fromStdU16String(actual), expected);
}

void TstNameText::sortKeyOrderVectors_data()
{
    QTest::addColumn<QString>("left");
    QTest::addColumn<QString>("right");
    QTest::addColumn<bool>("expectLess"); // false means expect equal

    QTest::newRow("01 file2 < file10") << QString::fromUtf16(u"file2")
                                       << QString::fromUtf16(u"file10") << true;
    QTest::newRow("03 digit < latin") << QString::fromUtf16(u"1") << QString::fromUtf16(u"a")
                                      << true;
    QTest::newRow("03 latin < persian") << QString::fromUtf16(u"z")
                                        << QString::fromUtf16(u"\u0622") << true;
    QTest::newRow("05 alef hamza above == alef") << QString::fromUtf16(u"\u0623")
                                                 << QString::fromUtf16(u"\u0627") << false;
    QTest::newRow("05 alef hamza below == alef") << QString::fromUtf16(u"\u0625")
                                                 << QString::fromUtf16(u"\u0627") << false;
    QTest::newRow("05 waw hamza == waw") << QString::fromUtf16(u"\u0624")
                                         << QString::fromUtf16(u"\u0648") << false;
    QTest::newRow("05 yeh hamza == yeh") << QString::fromUtf16(u"\u0626")
                                         << QString::fromUtf16(u"\u06CC") << false;
    QTest::newRow("05 teh marbuta == heh") << QString::fromUtf16(u"\u0629")
                                          << QString::fromUtf16(u"\u0647") << false;
    QTest::newRow("06 persian digit == ascii digit")
        << QString::fromUtf16(u"\u0641\u0627\u06CC\u0644\u06F2")
        << QString::fromUtf16(u"\u0641\u0627\u06CC\u0644" "2") << false;
    QTest::newRow("07 Episode 2 < Episode 10") << QString::fromUtf16(u"Episode 2")
                                               << QString::fromUtf16(u"Episode 10") << true;
    QTest::newRow("07 Episode 10 < Episode 100") << QString::fromUtf16(u"Episode 10")
                                                 << QString::fromUtf16(u"Episode 100") << true;
    QTest::newRow("09 heh with yeh == heh")
        << QString::fromUtf16(u"\u06C0") << QString::fromUtf16(u"\u0647") << false;
    QTest::newRow("09 teh marbuta == heh v2")
        << QString::fromUtf16(u"\u0629") << QString::fromUtf16(u"\u0647") << false;
}

void TstNameText::sortKeyOrderVectors()
{
    QFETCH(QString, left);
    QFETCH(QString, right);
    QFETCH(bool, expectLess);

    const std::u16string skLeft = sortKey(left);
    const std::u16string skRight = sortKey(right);
    if (expectLess) {
        QVERIFY2(skLeft < skRight,
                 qPrintable(QStringLiteral("%1 vs %2").arg(toHex(skLeft), toHex(skRight))));
    } else {
        QCOMPARE(toHex(skLeft), toHex(skRight));
    }
}

void TstNameText::sortKeyExactVectors_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QString>("expected");

    QTest::newRow("02 a7 padded to 12") << QString::fromUtf16(u"a7")
                                        << QString::fromUtf16(u"a000000000007");
    QTest::newRow("08 12 digits unchanged") << QString::fromUtf16(u"123456789012")
                                            << QString::fromUtf16(u"123456789012");
    QTest::newRow("08 13 digits unchanged") << QString::fromUtf16(u"1234567890123")
                                            << QString::fromUtf16(u"1234567890123");
}

void TstNameText::sortKeyExactVectors()
{
    QFETCH(QString, input);
    QFETCH(QString, expected);

    const std::u16string actual = sortKey(input);
    QCOMPARE(toHex(actual), toHex(expected.toStdU16String()));
}

void TstNameText::sortKeyPersianAlphabetOrder()
{
    constexpr std::array<char16_t, 33> kAlphabet = {
        0x0622, 0x0627, 0x0628, 0x067E, 0x062A, 0x062B, 0x062C, 0x0686, 0x062D, 0x062E, 0x062F,
        0x0630, 0x0631, 0x0632, 0x0698, 0x0633, 0x0634, 0x0635, 0x0636, 0x0637, 0x0638, 0x0639,
        0x063A, 0x0641, 0x0642, 0x06A9, 0x06AF, 0x0644, 0x0645, 0x0646, 0x0648, 0x0647, 0x06CC,
    };

    for (std::size_t i = 0; i + 1 < kAlphabet.size(); ++i) {
        const std::u16string a{kAlphabet[i]};
        const std::u16string b{kAlphabet[i + 1]};
        const std::u16string ska = sortKey(a);
        const std::u16string skb = sortKey(b);
        QVERIFY2(ska < skb, qPrintable(QStringLiteral("index %1: %2 vs %3")
                                           .arg(i)
                                           .arg(toHex(ska), toHex(skb))));
    }
}

void TstNameText::sortKeyBytesVectors_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QByteArray>("expected");

    QTest::newRow("01 latin a") << QString::fromUtf16(u"a") << QByteArray("\x00\x61", 2);
    QTest::newRow("02 beh") << QString::fromUtf16(u"\u0628") << QByteArray("\x07\x02", 2);
    QTest::newRow("03 empty") << QString() << QByteArray();
}

void TstNameText::sortKeyBytesVectors()
{
    QFETCH(QString, input);
    QFETCH(QByteArray, expected);

    const std::string actual = sortKeyBytes(input);
    const QByteArray actualBytes(actual.data(), static_cast<qsizetype>(actual.size()));
    QCOMPARE(actualBytes.toHex(' '), expected.toHex(' '));
}

void TstNameText::realExtensionVectors_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QString>("expected");

    QTest::newRow("01 rlo disguise") << QString::fromUtf16(u"photo\u202Egpj.exe")
                                     << QString::fromUtf16(u"exe");
    QTest::newRow("02 upper pdf") << QString::fromUtf16(u"Report.PDF")
                                  << QString::fromUtf16(u"pdf");
    QTest::newRow("03 leading dot") << QString::fromUtf16(u".gitignore") << QString();
    QTest::newRow("04 double ext") << QString::fromUtf16(u"archive.tar.gz")
                                   << QString::fromUtf16(u"gz");
    QTest::newRow("05 trailing dot") << QString::fromUtf16(u"name.") << QString();
    QTest::newRow("06 no dot") << QString::fromUtf16(u"noext") << QString();
    QTest::newRow("07 trailing lrm") << QString::fromUtf16(u"a.JPG\u200E")
                                     << QString::fromUtf16(u"jpg");
    QTest::newRow("08 zwnj in ext") << QString::fromUtf16(u"file.ex\u200Ce")
                                    << QString::fromUtf16(u"exe");
    QTest::newRow("09 arabic yeh ext") << QString::fromUtf16(u"a.\u064A")
                                       << QString::fromUtf16(u"\u06CC");
}

void TstNameText::realExtensionVectors()
{
    QFETCH(QString, input);
    QFETCH(QString, expected);

    const std::u16string actual = realExtension(input);
    QCOMPARE(toHex(actual), toHex(expected.toStdU16String()));
}

void TstNameText::containsBidiControlVectors_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<bool>("expected");

    QTest::newRow("true rlo") << QString::fromUtf16(u"\u202E") << true;
    QTest::newRow("true lrm") << QString::fromUtf16(u"\u200E") << true;
    QTest::newRow("true lri") << QString::fromUtf16(u"\u2066") << true;
    QTest::newRow("true alm") << QString::fromUtf16(u"a\u061Cb") << true;
    QTest::newRow("false abc") << QString::fromUtf16(u"abc") << false;
    QTest::newRow("false zwnj") << QString::fromUtf16(u"\u200C") << false;
    QTest::newRow("false zwj") << QString::fromUtf16(u"\u200D") << false;
    QTest::newRow("false empty") << QString() << false;
}

void TstNameText::containsBidiControlVectors()
{
    QFETCH(QString, input);
    QFETCH(bool, expected);

    QCOMPARE(containsBidiControl(input), expected);
}

void TstNameText::matchKeyWithMapVectors_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QString>("expectedKey");
    QTest::addColumn<QList<quint32>>("expectedBegin");
    QTest::addColumn<QList<quint32>>("expectedEnd");

    QTest::newRow("01 zwnj inside")
        << QString::fromUtf16(u"a\u200Cb") << QString::fromUtf16(u"ab")
        << QList<quint32>{0, 2} << QList<quint32>{2, 3};
    QTest::newRow("02 ligature fi")
        << QString::fromUtf16(u"\uFB01x") << QString::fromUtf16(u"fix")
        << QList<quint32>{0, 0, 1} << QList<quint32>{1, 1, 2};
    QTest::newRow("03 combining acute")
        << QString::fromUtf16(u"e\u0301") << QString::fromUtf16(u"\u00E9")
        << QList<quint32>{0} << QList<quint32>{2};
    QTest::newRow("04 surrogate pair")
        << QString::fromUtf16(u"a\U0001F600b") << QString::fromUtf16(u"a\U0001F600b")
        << QList<quint32>{0, 1, 1, 3} << QList<quint32>{1, 3, 3, 4};
    QTest::newRow("05 leading zwnj")
        << QString::fromUtf16(u"\u200Ca") << QString::fromUtf16(u"a")
        << QList<quint32>{0} << QList<quint32>{2};
    QTest::newRow("06 kaf with kasra")
        << QString::fromUtf16(u"\u0643\u0650") << QString::fromUtf16(u"\u06A9")
        << QList<quint32>{0} << QList<quint32>{2};
    QTest::newRow("07 heh with yeh above")
        << QString::fromUtf16(u"\u06C0") << QString::fromUtf16(u"\u0647")
        << QList<quint32>{0} << QList<quint32>{1};
    QTest::newRow("08 heh combining hamza above and x")
        << QString::fromUtf16(u"\u0647\u0654x") << QString::fromUtf16(u"\u0647x")
        << QList<quint32>{0, 2} << QList<quint32>{2, 3};
}

void TstNameText::matchKeyWithMapVectors()
{
    QFETCH(QString, input);
    QFETCH(QString, expectedKey);
    QFETCH(QList<quint32>, expectedBegin);
    QFETCH(QList<quint32>, expectedEnd);

    const KeyMap map = matchKeyWithMap(input);
    QCOMPARE(toHex(map.key), toHex(expectedKey.toStdU16String()));
    QCOMPARE(QList<quint32>(map.begin.begin(), map.begin.end()), expectedBegin);
    QCOMPARE(QList<quint32>(map.end.begin(), map.end.end()), expectedEnd);
}

void TstNameText::nameRangeForKeyRangeVectors_data()
{
    QTest::addColumn<quint32>("keyBegin");
    QTest::addColumn<quint32>("keyEnd");
    QTest::addColumn<quint32>("expectedBegin");
    QTest::addColumn<quint32>("expectedEnd");

    QTest::newRow("01 first unit") << 0u << 1u << 0u << 2u;
    QTest::newRow("02 second unit") << 1u << 2u << 2u << 3u;
    QTest::newRow("03 whole key") << 0u << 2u << 0u << 3u;
    QTest::newRow("04 empty range") << 1u << 1u << 0u << 0u;
    QTest::newRow("05 inverted range") << 2u << 1u << 0u << 0u;
    QTest::newRow("06 out of bounds") << 0u << 3u << 0u << 0u;
}

void TstNameText::nameRangeForKeyRangeVectors()
{
    QFETCH(quint32, keyBegin);
    QFETCH(quint32, keyEnd);
    QFETCH(quint32, expectedBegin);
    QFETCH(quint32, expectedEnd);

    const KeyMap map = matchKeyWithMap(u"a\u200Cb");
    const NameRange range = nameRangeForKeyRange(map, keyBegin, keyEnd);
    QCOMPARE(range.begin, static_cast<std::size_t>(expectedBegin));
    QCOMPARE(range.end, static_cast<std::size_t>(expectedEnd));
    QCOMPARE(range.empty(), expectedBegin >= expectedEnd);
}

void TstNameText::longInput10k()
{
    std::u16string input;
    input.reserve(10000);
    for (int i = 0; i < 2000; ++i) {
        input.append(u"A\u064A\u200C1\u06F2"); // 5 units -> 10,000 units total
    }
    QCOMPARE(input.size(), std::size_t{10000});

    const std::u16string mk = matchKey(input);
    const std::u16string sk = sortKey(input);
    const std::string skb = sortKeyBytes(input);
    const KeyMap km = matchKeyWithMap(input);

    QCOMPARE(mk.size(), std::size_t{8000});
    QCOMPARE(km.key, mk);
    QCOMPARE(skb.size(), sk.size() * 2);
    QCOMPARE(realExtension(input), std::u16string{});
    QVERIFY(!containsBidiControl(input));

    const NameRange full = nameRangeForKeyRange(km, 0, km.key.size());
    QCOMPARE(full.begin, std::size_t{0});
    QCOMPARE(full.end, std::size_t{10000});
}

void TstNameText::loneSurrogate()
{
    const std::u16string input{u'a', char16_t{0xD800}, u'b'};
    const std::u16string mk = matchKey(input);
    const std::u16string sk = sortKey(input);
    const std::string skb = sortKeyBytes(input);
    const KeyMap km = matchKeyWithMap(input);

    QCOMPARE(km.key, mk);
    QCOMPARE(skb.size(), sk.size() * 2);
    QCOMPARE(matchKey(mk), mk);
    QVERIFY(!containsBidiControl(input));
}

void TstNameText::keyVersionIsTwo()
{
    QCOMPARE(accio::text::kKeyVersion, 2);
}

void TstNameText::consistencyAndIdempotence()
{
    const auto inputs = allVectorInputs();
    for (const std::u16string &x : inputs) {
        const std::u16string mk = matchKey(x);
        const std::u16string sk = sortKey(x);
        const std::string skb = sortKeyBytes(x);
        const KeyMap km = matchKeyWithMap(x);

        QCOMPARE(toHex(km.key), toHex(mk));
        QCOMPARE(km.begin.size(), km.key.size());
        QCOMPARE(km.end.size(), km.key.size());
        QCOMPARE(skb.size(), sk.size() * 2);
        QCOMPARE(toHex(matchKey(mk)), toHex(mk));
    }
}

void TstNameText::sortKeyBenchmark300k()
{
    constexpr std::size_t kCount = 300000;
    constexpr std::array<char16_t, 34> kPersianChars = {
        0x0622, 0x0627, 0x0628, 0x067E, 0x062A, 0x062B, 0x062C, 0x0686, 0x062D, 0x062E, 0x062F, 0x0630,
        0x0631, 0x0632, 0x0698, 0x0633, 0x0634, 0x0635, 0x0636, 0x0637, 0x0638, 0x0639, 0x063A, 0x0641,
        0x0642, 0x06A9, 0x06AF, 0x0644, 0x0645, 0x0646, 0x0648, 0x0647, 0x06CC, 0x0020,
    };
    constexpr std::array<char16_t, 64> kAsciiChars = {
        u'a', u'b', u'c', u'd', u'e', u'f', u'g', u'h', u'i', u'j', u'k', u'l', u'm',
        u'n', u'o', u'p', u'q', u'r', u's', u't', u'u', u'v', u'w', u'x', u'y', u'z',
        u'A', u'B', u'C', u'D', u'E', u'F', u'G', u'H', u'I', u'J', u'K', u'L', u'M',
        u'N', u'O', u'P', u'Q', u'R', u'S', u'T', u'U', u'V', u'W', u'X', u'Y', u'Z',
        u'0', u'1', u'2', u'3', u'4', u'5', u'6', u'7', u'8', u'9', u'_', u'-',
    };

    std::mt19937 rng(0x5A17C0DEu);
    std::uniform_int_distribution<std::size_t> lenDist(20, 40); // mean = 30 units
    std::uniform_int_distribution<int> pctDist(0, 99);
    std::uniform_int_distribution<std::size_t> persianDist(0, kPersianChars.size() - 1);
    std::uniform_int_distribution<std::size_t> asciiDist(0, kAsciiChars.size() - 1);

    std::vector<std::u16string> names;
    names.reserve(kCount);
    for (std::size_t i = 0; i < kCount; ++i) {
        const std::size_t len = lenDist(rng);
        const bool isPersian = pctDist(rng) < 20;
        std::u16string s;
        s.reserve(len);
        for (std::size_t j = 0; j < len; ++j) {
            if (j + 4 == len) {
                s.push_back(u'.');
            } else if (j + 4 > len) {
                s.push_back(kAsciiChars[asciiDist(rng) % 26]);
            } else if (isPersian) {
                s.push_back(kPersianChars[persianDist(rng)]);
            } else {
                s.push_back(kAsciiChars[asciiDist(rng)]);
            }
        }
        names.push_back(std::move(s));
    }

    QElapsedTimer timer;
    timer.start();
    std::size_t checksum = 0;
    for (const std::u16string &name : names) {
        checksum += sortKey(name).size();
    }
    const qint64 elapsedMs = timer.elapsed();

    QVERIFY(checksum > 0);
    qInfo("sortKey 300k: %lld ms (checksum=%zu)", elapsedMs, checksum);
#ifdef NDEBUG
    QVERIFY2(elapsedMs < 500, "sortKey 300k exceeded 0.5 s Release budget");
#endif
}

void TstNameText::swapKeyboardLayoutVectors()
{
    // English QWERTY -> Persian
    QCOMPARE(swapKeyboardLayout(QStringLiteral("sghl")),
             std::u16string(u"\u0633\u0644\u0627\u0645")); // سلام
    QCOMPARE(swapKeyboardLayout(QStringLiteral("u;s")),
             std::u16string(u"\u0639\u06A9\u0633")); // عکس
    QCOMPARE(swapKeyboardLayout(QStringLiteral("tdgl")),
             std::u16string(u"\u0641\u06CC\u0644\u0645")); // فیلم
    QCOMPARE(swapKeyboardLayout(QStringLiteral("Hf")),
             std::u16string(u"\u0622\u0628")); // آب
    QCOMPARE(swapKeyboardLayout(QStringLiteral("Chgn")),
             std::u16string(u"\u0698\u0627\u0644\u062F")); // ژالد

    // Persian -> English QWERTY
    QCOMPARE(swapKeyboardLayout(QStringLiteral("\u062D\u0642\u062E\u062A\u062B\u0632\u0641")),
             std::u16string(u"project"));
    QCOMPARE(swapKeyboardLayout(QStringLiteral("\u0633\u063A\u0644\u0644")),
             std::u16string(u"sygg"));
    QVERIFY(swapKeyboardLayout(QString()).empty());
}

void TstNameText::splitKeywordSeparatorsVectors()
{
    QCOMPARE(splitKeywordSeparators(QStringLiteral("holiday_2024-final.pdf")),
             std::u16string(u"holiday 2024 final pdf"));
    QCOMPARE(splitKeywordSeparators(QStringLiteral("  a__b--c,,d  ")),
             std::u16string(u"a b c d"));
    QCOMPARE(splitKeywordSeparators(QStringLiteral("alpha beta")),
             std::u16string(u"alpha beta"));
}

void TstNameText::scoreSearchMatchRanking()
{
    const std::vector<std::u16string> reportWords = {u"report", u"2026"};
    const int exactStem = scoreSearchMatch(matchKey(QStringLiteral("Report 2026.pdf")), reportWords);
    const int prefixMatch = scoreSearchMatch(matchKey(QStringLiteral("Report 2026 Final.pdf")), reportWords);
    const int boundaryMatch = scoreSearchMatch(matchKey(QStringLiteral("annual_report_2026.pdf")), reportWords);
    const int midWordMatch = scoreSearchMatch(matchKey(QStringLiteral("000_subreport_202699.tmp")), reportWords);
    const int oneWordOnly = scoreSearchMatch(matchKey(QStringLiteral("Report.pdf")), reportWords);

    QVERIFY(exactStem > prefixMatch);
    QVERIFY(prefixMatch > boundaryMatch);
    QVERIFY(boundaryMatch > midWordMatch);
    QVERIFY(midWordMatch > oneWordOnly);
    QVERIFY(oneWordOnly > 0);
    QCOMPARE(scoreSearchMatch(matchKey(QStringLiteral("unrelated.txt")), reportWords), 0);

    // Words in typed order rank above reversed order.
    const std::vector<std::u16string> orderWords = {u"summer", u"photo"};
    const int inOrder = scoreSearchMatch(matchKey(QStringLiteral("summer holiday photo.jpg")), orderWords);
    const int reversed = scoreSearchMatch(matchKey(QStringLiteral("photo holiday summer.jpg")), orderWords);
    QVERIFY(inOrder > reversed);
}

QTEST_APPLESS_MAIN(TstNameText)
#include "tst_nametext.moc"
