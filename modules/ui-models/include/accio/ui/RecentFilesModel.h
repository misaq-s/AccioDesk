#pragma once

// Up to 6 newest files from the last 30 days for the Home page.

#include <QAbstractListModel>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

#include <memory>

namespace accio::ui {

class LibraryController;

/// Exposes up to kMaxItems (6) newest files modified within the last 30 days.
class RecentFilesModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        EntryIdRole = Qt::UserRole + 1, ///< qint64
        NameRole,                       ///< file name as stored
        FolderNameRole,                 ///< leaf folder name or drive root ("Photos" or "D:\")
        CategoryKeyRole,                ///< "image", "video", ...
        ThumbKeyRole,                   ///< "<entryId>/<mtimeMs>/<size>" for an online image, else ""
        DriveConnectedRole,             ///< bool: false when the entry's volume is unplugged
        DriveLabelRole                  ///< QString: volume label + root ("Backup 4TB (E:)" or "E:")
    };

    static constexpr int kMaxItems = 6;

    /// Uses LibraryController::instance(), which must exist and outlive the model.
    explicit RecentFilesModel(QObject *parent = nullptr);
    ~RecentFilesModel() override;

    int count() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// Entry id of a row, 0 when the row does not exist.
    Q_INVOKABLE qint64 entryIdAt(int row) const;

signals:
    void countChanged();

private:
    struct Private;
    void reload();

    LibraryController *m_controller = nullptr;
    std::unique_ptr<Private> d;
};

} // namespace accio::ui
