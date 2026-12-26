#include "accio/ui/LicenseDocuments.h"

#include <QFile>
#include <QIODevice>
#include <QLatin1String>
#include <QtGlobal>

// Must be initialized at global scope when embedded in a static library.
static void ensureLicenseResources()
{
    static const bool initialized = [] {
        Q_INIT_RESOURCE(licenses);
        return true;
    }();
    Q_UNUSED(initialized);
}

namespace accio::ui {
namespace {

QString resourcePathForKey(const QString &key)
{
    if (key == QLatin1String("apache"))
        return QStringLiteral(":/licenses/LICENSE");
    if (key == QLatin1String("notice"))
        return QStringLiteral(":/licenses/NOTICE");
    if (key == QLatin1String("inter"))
        return QStringLiteral(":/licenses/Inter-LICENSE.txt");
    if (key == QLatin1String("vazirmatn"))
        return QStringLiteral(":/licenses/Vazirmatn-OFL.txt");
    if (key == QLatin1String("phosphor"))
        return QStringLiteral(":/licenses/Phosphor-LICENSE.txt");
    if (key == QLatin1String("xxhash"))
        return QStringLiteral(":/licenses/xxHash-LICENSE.txt");
    return {};
}

} // namespace

LicenseDocuments::LicenseDocuments(QObject *parent)
    : QObject(parent)
{
    ensureLicenseResources();
}

QString LicenseDocuments::qtVersion() const
{
    return QString::fromLatin1(qVersion());
}

QString LicenseDocuments::textFor(const QString &key) const
{
    ensureLicenseResources();

    const QString path = resourcePathForKey(key);
    if (path.isEmpty())
        return {};

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};

    return QString::fromUtf8(file.readAll());
}

} // namespace accio::ui
