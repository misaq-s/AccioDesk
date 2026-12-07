#pragma once

// The tiles of the Home page (F-017).

#include <QAbstractListModel>
#include <QtQmlIntegration/qqmlintegration.h>

#include <array>

namespace accio::ui {

class LibraryController;

/// Eight fixed rows in this order: all, image, video, audio, document, archive, recent, other.
/// The rows never change; only their counts do. Titles and icons are chosen in QML from `key`.
class LibraryHomeModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

public:
    enum Role {
        KeyRole = Qt::UserRole + 1, ///< "all", "image", "video", "audio", "document", "archive", "recent", "other"
        CountRole,                  ///< qint64
        CountTextRole,              ///< count formatted for the interface language
        LookingRole,                ///< true while a scan runs and the count is still 0
        BytesTextRole               ///< formatted total bytes ("" for recent)
    };

    static constexpr int kTileCount = 8;

    /// Uses LibraryController::instance(), which must exist and outlive the model.
    explicit LibraryHomeModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

private:
    void onCountsChanged();
    void onStateChanged();
    void onLanguageChanged();

    LibraryController *m_controller = nullptr;
    std::array<qint64, kTileCount> m_counts{};
    std::array<qint64, kTileCount> m_bytes{};
    bool m_scanning = false;
};

} // namespace accio::ui
