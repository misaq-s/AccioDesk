#include "accio/locale/LocaleFormat.h"

#include <QCalendar>
#include <QDate>
#include <QDateTime>
#include <QTime>

#include <array>

namespace accio::locale {

namespace {

constexpr char16_t kPersianZero = 0x06F0;
constexpr char16_t kPersianThousands = 0x066C;
constexpr char16_t kPersianDecimal = 0x066B;
constexpr char16_t kNbsp = 0x00A0;

bool isPersian(Language language)
{
    return language == Language::Persian;
}

QChar thousandsSeparator(Language language)
{
    return isPersian(language) ? QChar(kPersianThousands) : QChar(u',');
}

QChar decimalSeparator(Language language)
{
    return isPersian(language) ? QChar(kPersianDecimal) : QChar(u'.');
}

// Digits are built as ASCII first and localized once at the end of each public function.
QString groupedDigits(quint64 value, Language language)
{
    const QString plain = QString::number(value);
    QString out;
    out.reserve(plain.size() + plain.size() / 3);
    const qsizetype size = plain.size();
    for (qsizetype i = 0; i < size; ++i) {
        if (i > 0 && (size - i) % 3 == 0) {
            out.append(thousandsSeparator(language));
        }
        out.append(plain.at(i));
    }
    return out;
}

QString twoDigits(int value)
{
    return QStringLiteral("%1").arg(value, 2, 10, QLatin1Char('0'));
}

QString unitName(int index, Language language)
{
    static constexpr std::array<const char16_t *, 5> kEnglish = {u"B", u"KiB", u"MiB", u"GiB", u"TiB"};
    // The build passes /utf-8, so these literals are read as UTF-8 on every machine.
    static constexpr std::array<const char16_t *, 5> kPersian = {
        u"بایت",
        u"کیلوبایت",
        u"مگابایت",
        u"گیگابایت",
        u"ترابایت",
    };
    const char16_t *name = isPersian(language) ? kPersian.at(static_cast<size_t>(index))
                                               : kEnglish.at(static_cast<size_t>(index));
    return QString::fromUtf16(name);
}

QString withUnit(const QString &number, int unitIndex, Language language)
{
    return number + QChar(kNbsp) + unitName(unitIndex, language);
}

QDateTime localTime(qint64 ms, const QTimeZone &zone)
{
    return QDateTime::fromMSecsSinceEpoch(ms, zone.isValid() ? zone : QTimeZone(QTimeZone::UTC));
}

QString datePart(const QDate &date, Language language)
{
    if (!isPersian(language)) {
        return QStringLiteral("%1-%2-%3")
            .arg(date.year(), 4, 10, QLatin1Char('0'))
            .arg(twoDigits(date.month()))
            .arg(twoDigits(date.day()));
    }
    const QCalendar jalali(QCalendar::System::Jalali);
    const QCalendar::YearMonthDay parts = jalali.partsFromDate(date);
    const QString text = QStringLiteral("%1/%2/%3")
                             .arg(parts.year, 4, 10, QLatin1Char('0'))
                             .arg(twoDigits(parts.month))
                             .arg(twoDigits(parts.day));
    return localizeDigits(text, language);
}

} // namespace

QString localizeDigits(QStringView text, Language language)
{
    QString out = text.toString();
    if (!isPersian(language)) {
        return out;
    }
    for (QChar &ch : out) {
        const char16_t u = ch.unicode();
        if (u >= u'0' && u <= u'9') {
            ch = QChar(static_cast<char16_t>(kPersianZero + (u - u'0')));
        }
    }
    return out;
}

QString formatCount(qint64 value, Language language)
{
    // Negate in unsigned arithmetic so that INT64_MIN does not overflow.
    const quint64 magnitude = value < 0 ? ~static_cast<quint64>(value) + 1 : static_cast<quint64>(value);
    QString text = localizeDigits(groupedDigits(magnitude, language), language);
    if (value < 0) {
        text.prepend(QLatin1Char('-'));
    }
    return text;
}

QString formatSize(qint64 bytes, Language language)
{
    const quint64 value = bytes < 0 ? 0 : static_cast<quint64>(bytes);
    if (value < 1024) {
        return withUnit(formatCount(static_cast<qint64>(value), language), 0, language);
    }

    int k = 1;
    while (k < 4 && value >= (quint64(1) << (10 * (k + 1)))) {
        ++k;
    }
    const quint64 unit = quint64(1) << (10 * k);

    // Divide first and keep the remainder so that value * 10 never overflows 64 bits.
    const quint64 whole = value / unit;
    const quint64 rest = value % unit;

    const quint64 tenths = whole * 10 + (rest * 20 + unit) / (2 * unit);
    if (tenths < 100) {
        const QString number = QString::number(tenths / 10) + decimalSeparator(language)
            + QString::number(tenths % 10);
        return withUnit(localizeDigits(number, language), k, language);
    }

    const quint64 rounded = whole + (rest * 2 >= unit ? 1 : 0);
    if (rounded == 1024 && k < 4) {
        const QString number = localizeDigits(QStringLiteral("1") + decimalSeparator(language) + u'0', language);
        return withUnit(number, k + 1, language);
    }
    return withUnit(formatCount(static_cast<qint64>(rounded), language), k, language);
}

QString formatDate(qint64 msSinceEpochUtc, Language language, const QTimeZone &zone)
{
    return datePart(localTime(msSinceEpochUtc, zone).date(), language);
}

QString formatDateTime(qint64 msSinceEpochUtc, Language language, const QTimeZone &zone)
{
    const QDateTime local = localTime(msSinceEpochUtc, zone);
    const QString time = twoDigits(local.time().hour()) + u':' + twoDigits(local.time().minute());
    return datePart(local.date(), language) + u' ' + localizeDigits(time, language);
}

} // namespace accio::locale
