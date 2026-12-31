#pragma once

// A windowed list of files for one view (F-010, F-018).

#include "accio/core/ILibraryStore.h"

#include <QAbstractListModel>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

#include <memory>

namespace accio::ui {

class LibraryController;

/// Rows of one view of the library, read page by page from an IEntryView (D31, D43).
/// The model keeps only a small cache of pages, so memory does not grow with the list.
class FileListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    /// "all", "image", "video", "audio", "document", "archive", "recent", "other"; "" shows nothing.
    Q_PROPERTY(QString viewKey READ viewKey WRITE setViewKey NOTIFY viewKeyChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QString countText READ countText NOTIFY countChanged)
    Q_PROPERTY(SortOrder sortOrder READ sortOrder WRITE setSortOrder NOTIFY sortOrderChanged)
    Q_PROPERTY(int recentDays READ recentDays CONSTANT)

public:
    /// Values equal core::SortOrder.
    enum class SortOrder { NameAscending = 0, NameDescending, NewestFirst, OldestFirst, LargestFirst, SmallestFirst };
    Q_ENUM(SortOrder)

    enum Role {
        EntryIdRole = Qt::UserRole + 1, ///< qint64
        NameRole,                       ///< file name as stored
        SizeTextRole,                   ///< formatted size
        DateTextRole,                   ///< formatted modified date and time
        CategoryKeyRole,                ///< "image", "video", ... (never "all")
        ProgramRole,                    ///< bool: a program or script (warn before opening)
        OnlineOnlyRole,                 ///< bool: cloud placeholder
        ThumbKeyRole,                   ///< "<entryId>/<mtimeMs>/<size>" for an image that is not online-only, else ""
        DriveConnectedRole,             ///< bool: false when the entry's volume is unplugged
        DriveLabelRole,                 ///< QString: volume label + root ("Backup 4TB (E:)" or "E:")
        DateSectionRole,                ///< QString: "today", "yesterday", "week", "month", or "older"
        SizeBytesRole                   ///< qint64: raw logical file size in bytes
    };

    /// Uses LibraryController::instance(), which must exist and outlive the model.
    explicit FileListModel(QObject *parent = nullptr);
    ~FileListModel() override;

    QString viewKey() const { return m_viewKey; }
    void setViewKey(const QString &key);
    SortOrder sortOrder() const;
    void setSortOrder(SortOrder order);
    int recentDays() const { return 30; }
    int count() const { return m_rowCount; }
    QString countText() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// Entry id of a row, 0 when the row does not exist.
    Q_INVOKABLE qint64 entryIdAt(int row) const;

signals:
    void viewKeyChanged();
    void countChanged();
    void sortOrderChanged();

private:
    struct Private;
    void reload();
    void onCountsChanged();

    LibraryController *m_controller = nullptr;
    QString m_viewKey;
    int m_rowCount = 0;
    std::unique_ptr<Private> d;
};

} // namespace accio::ui
