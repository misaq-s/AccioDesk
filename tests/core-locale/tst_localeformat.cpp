#include "accio/locale/LocaleFormat.h"

#include <QDateTime>
#include <QString>
#include <QTest>
#include <QTimeZone>

#include <atomic>
#include <limits>
#include <thread>

using accio::locale::formatCount;
using accio::locale::formatDate;
using accio::locale::formatDateTime;
using accio::locale::formatSize;
using accio::locale::Language;
using accio::locale::localizeDigits;

namespace {

constexpr Language kEn = Language::English;
constexpr Language kFa = Language::Persian;

// Independent helper for expected values: ASCII digits, ',' and '.' become the Persian forms.
QString fa(const QString &ascii)
{
    QString out;
    for (const QChar ch : ascii) {
        if (ch >= u'0' && ch <= u'9') {
            out.append(QChar(char16_t(0x06F0 + (ch.unicode() - u'0'))));
        } else if (ch == u',') {
            out.append(QChar(char16_t(0x066C)));
        } else if (ch == u'.') {
            out.append(QChar(char16_t(0x066B)));
        } else {
            out.append(ch);
        }
    }
    return out;
}

const QString kUnitFa[5] = {
    QStringLiteral("بایت"),
    QStringLiteral("کیلوبایت"),
    QStringLiteral("مگابایت"),
    QStringLiteral("گیگابایت"),
    QStringLiteral("ترابایت"),
};

const QString kNbsp = QStringLiteral(" ");

qint64 utcMs(int y, int m, int d, int h, int min)
{
    return QDateTime(QDate(y, m, d), QTime(h, min), QTimeZone::UTC).toMSecsSinceEpoch();
}

QTimeZone zoneFor(int offsetSeconds)
{
    return offsetSeconds == 0 ? QTimeZone(QTimeZone::UTC) : QTimeZone::fromSecondsAheadOfUtc(offsetSeconds);
}

bool onlyAllowed(const QString &text)
{
    for (const QChar ch : text) {
        const char16_t u = ch.unicode();
        const bool ok = (u >= u'0' && u <= u'9') || u == u',' || u == u'.' || u == u'-' || u == 0x00A0
            || (u >= 0x06F0 && u <= 0x06F9) || u == 0x066B || u == 0x066C || (u >= u'A' && u <= u'Z')
            || (u >= u'a' && u <= u'z') || (u >= 0x0600 && u <= 0x06FF);
        if (!ok) {
            return false;
        }
    }
    return true;
}

} // namespace

class TstLocaleFormat : public QObject
{
    Q_OBJECT

private slots:
    void formatCountVectors_data();
    void formatCountVectors();
    void formatCountPersianLiterals();
    void formatSizeVectors_data();
    void formatSizeVectors();
    void formatSizePersianLiterals();
    void formatDateVectors_data();
    void formatDateVectors();
    void formatDateTimeVectors_data();
    void formatDateTimeVectors();
    void localizeDigitsVectors_data();
    void localizeDigitsVectors();
    void powersOfTenAreWellFormed();
    void threadsGiveSameResults();
};

void TstLocaleFormat::formatCountVectors_data()
{
    QTest::addColumn<qint64>("value");
    QTest::addColumn<QString>("english");

    QTest::newRow("0") << qint64(0) << "0";
    QTest::newRow("7") << qint64(7) << "7";
    QTest::newRow("999") << qint64(999) << "999";
    QTest::newRow("1000") << qint64(1000) << "1,000";
    QTest::newRow("12480") << qint64(12480) << "12,480";
    QTest::newRow("1234567") << qint64(1234567) << "1,234,567";
    QTest::newRow("-1234") << qint64(-1234) << "-1,234";
    QTest::newRow("max") << std::numeric_limits<qint64>::max() << "9,223,372,036,854,775,807";
    QTest::newRow("min") << std::numeric_limits<qint64>::min() << "-9,223,372,036,854,775,808";
}

void TstLocaleFormat::formatCountVectors()
{
    QFETCH(qint64, value);
    QFETCH(QString, english);
    QCOMPARE(formatCount(value, kEn), english);
    QCOMPARE(formatCount(value, kFa), fa(english));
}

void TstLocaleFormat::formatCountPersianLiterals()
{
    QCOMPARE(formatCount(0, kFa), QStringLiteral("۰"));
    QCOMPARE(formatCount(1000, kFa), QStringLiteral("۱٬۰۰۰"));
    QCOMPARE(formatCount(-1234, kFa), QStringLiteral("-۱٬۲۳۴"));
}

void TstLocaleFormat::formatSizeVectors_data()
{
    QTest::addColumn<qint64>("bytes");
    QTest::addColumn<QString>("number");
    QTest::addColumn<int>("unit");

    QTest::newRow("-5") << qint64(-5) << "0" << 0;
    QTest::newRow("0") << qint64(0) << "0" << 0;
    QTest::newRow("1") << qint64(1) << "1" << 0;
    QTest::newRow("1023") << qint64(1023) << "1,023" << 0;
    QTest::newRow("1024") << qint64(1024) << "1.0" << 1;
    QTest::newRow("1126") << qint64(1126) << "1.1" << 1;
    QTest::newRow("1536") << qint64(1536) << "1.5" << 1;
    QTest::newRow("10188") << qint64(10188) << "9.9" << 1;
    QTest::newRow("10189") << qint64(10189) << "10" << 1;
    QTest::newRow("10240") << qint64(10240) << "10" << 1;
    QTest::newRow("1048063") << qint64(1048063) << "1,023" << 1;
    QTest::newRow("1048064") << qint64(1048064) << "1.0" << 2;
    QTest::newRow("1048576") << qint64(1048576) << "1.0" << 2;
    QTest::newRow("5242880") << qint64(5242880) << "5.0" << 2;
    QTest::newRow("1610612736") << qint64(1610612736) << "1.5" << 3;
    QTest::newRow("1099511627776") << qint64(1099511627776) << "1.0" << 4;
    QTest::newRow("2^50") << qint64(1125899906842624) << "1,024" << 4;
    QTest::newRow("max") << std::numeric_limits<qint64>::max() << "8,388,608" << 4;
}

void TstLocaleFormat::formatSizeVectors()
{
    static const char *const kUnitEn[5] = {"B", "KiB", "MiB", "GiB", "TiB"};
    QFETCH(qint64, bytes);
    QFETCH(QString, number);
    QFETCH(int, unit);
    QCOMPARE(formatSize(bytes, kEn), number + kNbsp + QLatin1String(kUnitEn[unit]));
    QCOMPARE(formatSize(bytes, kFa), fa(number) + kNbsp + kUnitFa[unit]);
}

void TstLocaleFormat::formatSizePersianLiterals()
{
    QCOMPARE(formatSize(1536, kFa),
             QStringLiteral("۱٫۵ کیلوبایت"));
    QCOMPARE(formatSize(-5, kFa), QStringLiteral("۰ بایت"));
}

void TstLocaleFormat::formatDateVectors_data()
{
    QTest::addColumn<qint64>("ms");
    QTest::addColumn<int>("offsetSeconds");
    QTest::addColumn<QString>("english");
    QTest::addColumn<QString>("persian");

    QTest::newRow("2026-11-09") << utcMs(2026, 11, 9, 12, 0) << 0 << "2026-11-09" << "1405/08/18";
    QTest::newRow("nowruz 2025") << utcMs(2025, 3, 21, 0, 0) << 0 << "2025-03-21" << "1404/01/01";
    QTest::newRow("nowruz 2024") << utcMs(2024, 3, 20, 0, 0) << 0 << "2024-03-20" << "1403/01/01";
    QTest::newRow("leap esfand") << utcMs(2025, 3, 20, 23, 59) << 0 << "2025-03-20" << "1403/12/30";
    QTest::newRow("epoch") << utcMs(1970, 1, 1, 0, 0) << 0 << "1970-01-01" << "1348/10/11";
    QTest::newRow("offset +03:30") << utcMs(2026, 11, 9, 22, 0) << 12600 << "2026-11-10" << "1405/08/19";
}

void TstLocaleFormat::formatDateVectors()
{
    QFETCH(qint64, ms);
    QFETCH(int, offsetSeconds);
    QFETCH(QString, english);
    QFETCH(QString, persian);
    const QTimeZone zone = zoneFor(offsetSeconds);
    QCOMPARE(formatDate(ms, kEn, zone), english);
    QCOMPARE(formatDate(ms, kFa, zone), fa(persian));
}

void TstLocaleFormat::formatDateTimeVectors_data()
{
    QTest::addColumn<qint64>("ms");
    QTest::addColumn<int>("offsetSeconds");
    QTest::addColumn<QString>("english");
    QTest::addColumn<QString>("persian");

    QTest::newRow("afternoon") << utcMs(2026, 11, 9, 14, 5) << 0 << "2026-11-09 14:05" << "1405/08/18 14:05";
    QTest::newRow("offset +03:30") << utcMs(2026, 11, 9, 22, 0) << 12600 << "2026-11-10 01:30"
                                   << "1405/08/19 01:30";
    QTest::newRow("midnight") << utcMs(2026, 1, 5, 0, 7) << 0 << "2026-01-05 00:07" << "1404/10/15 00:07";
}

void TstLocaleFormat::formatDateTimeVectors()
{
    QFETCH(qint64, ms);
    QFETCH(int, offsetSeconds);
    QFETCH(QString, english);
    QFETCH(QString, persian);
    const QTimeZone zone = zoneFor(offsetSeconds);
    QCOMPARE(formatDateTime(ms, kEn, zone), english);
    QCOMPARE(formatDateTime(ms, kFa, zone), fa(persian));
}

void TstLocaleFormat::localizeDigitsVectors_data()
{
    QTest::addColumn<QString>("input");
    QTest::addColumn<QString>("persian");

    QTest::newRow("empty") << QString() << QString();
    QTest::newRow("letters") << "abc" << "abc";
    QTest::newRow("mixed") << "IMG_2041.jpg" << "IMG_۲۰۴۱.jpg";
    QTest::newRow("all digits") << "0123456789" << "۰۱۲۳۴۵۶۷۸۹";
    QTest::newRow("arabic-indic") << "٣" << "٣";
}

void TstLocaleFormat::localizeDigitsVectors()
{
    QFETCH(QString, input);
    QFETCH(QString, persian);
    QCOMPARE(localizeDigits(input, kEn), input);
    QCOMPARE(localizeDigits(input, kFa), persian);
}

void TstLocaleFormat::powersOfTenAreWellFormed()
{
    qint64 value = 1;
    for (int i = 0; i <= 18; ++i, value *= 10) {
        for (const Language language : {kEn, kFa}) {
            QVERIFY2(onlyAllowed(formatCount(value, language)), qPrintable(QString::number(value)));
            QVERIFY2(onlyAllowed(formatSize(value, language)), qPrintable(QString::number(value)));
        }
    }
}

void TstLocaleFormat::threadsGiveSameResults()
{
    const QTimeZone zone(QTimeZone::UTC);
    const qint64 ms = utcMs(2026, 11, 9, 14, 5);
    const QString count = formatCount(1234567, kFa);
    const QString size = formatSize(10189, kFa);
    const QString dt = formatDateTime(ms, kFa, zone);
    const QString sizeEn = QStringLiteral("10") + kNbsp + QStringLiteral("KiB");

    std::atomic<int> failures{0};
    auto work = [&] {
        for (int i = 0; i < 2000; ++i) {
            if (formatCount(1234567, kFa) != count || formatSize(10189, kFa) != size
                || formatDateTime(ms, kFa, zone) != dt || formatSize(10189, kEn) != sizeEn) {
                ++failures;
            }
        }
    };
    std::thread a(work);
    std::thread b(work);
    a.join();
    b.join();
    QCOMPARE(failures.load(), 0);
}

QTEST_APPLESS_MAIN(TstLocaleFormat)
#include "tst_localeformat.moc"
