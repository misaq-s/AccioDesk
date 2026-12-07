#pragma once

// Space used per category, for the storage page (F-024).

#include "accio/core/ILibraryStore.h"

#include <QAbstractListModel>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

namespace accio::ui {

class LibraryController;

/// Six fixed rows in this order: image, video, audio, document, archive, other.
class SpaceModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString totalBytesText READ totalBytesText NOTIFY totalsChanged)
    Q_PROPERTY(QString totalCountText READ totalCountText NOTIFY totalsChanged)

public:
    enum Role {
        KeyRole = Qt::UserRole + 1, ///< "image", "video", "audio", "document", "archive", "other"
        BytesRole,                  ///< qint64
        BytesTextRole,              ///< formatted size
        CountTextRole,              ///< formatted number of files
        FractionRole                ///< double: share of the total bytes (0 when the total is 0)
    };

    static constexpr int kRowCount = 6;

    /// Uses LibraryController::instance(), which must exist and outlive the model.
    explicit SpaceModel(QObject *parent = nullptr);

    QString totalBytesText() const;
    QString totalCountText() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void totalsChanged();

private:
    void onCountsChanged();
    void onLanguageChanged();

    LibraryController *m_controller = nullptr;
    core::LibraryCounts m_counts;
};

} // namespace accio::ui
