#pragma once

#include <QObject>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

namespace accio::ui {

/// Provides bundled offline license and third-party notice texts for the About / Licenses view.
class LicenseDocuments : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)

public:
    explicit LicenseDocuments(QObject *parent = nullptr);

    /// Runtime Qt version string.
    QString qtVersion() const;

    /// Returns the bundled license or notice text for \p key, or an empty string if unknown.
    Q_INVOKABLE QString textFor(const QString &key) const;
};

} // namespace accio::ui
