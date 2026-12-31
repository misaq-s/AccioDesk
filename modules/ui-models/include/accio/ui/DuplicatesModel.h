#pragma once

// Duplicate file groups for the cleaner view.

#include <QAbstractListModel>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

#include <memory>

namespace accio::ui {

class LibraryController;

/// Scans the active library view for byte-identical duplicate files on a private worker thread.
/// Rows are grouped consecutively and replaced in one model reset when the newest scan completes.
class DuplicatesModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    /// "all", "image", "video", "audio", "document", "archive", "other";
    /// "folder", "recent", "", or unknown keys produce an empty result without scanning.
    Q_PROPERTY(QString viewKey READ viewKey WRITE setViewKey NOTIFY viewKeyChanged)
    /// Scanning runs only while active is true. Setting false cancels and clears all rows.
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    /// When false (default), uses Fast 10-point XXH3-128 fingerprinting; when true, verifies every byte.
    Q_PROPERTY(bool exactMode READ exactMode WRITE setExactMode NOTIFY exactModeChanged)
    /// True when every returned group is 100% byte-verified (always true for files <= 512 KiB or exactMode).
    Q_PROPERTY(bool verifiedExact READ verifiedExact NOTIFY resultChanged)
    /// True while verifying selected Fast-match duplicate groups before deletion.
    Q_PROPERTY(bool verifyingForDelete READ verifyingForDelete NOTIFY verifyingForDeleteChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int count READ count NOTIFY resultChanged)
    Q_PROPERTY(QString countText READ countText NOTIFY resultChanged)
    Q_PROPERTY(int groupCount READ groupCount NOTIFY resultChanged)
    Q_PROPERTY(QString groupCountText READ groupCountText NOTIFY resultChanged)
    Q_PROPERTY(QString wastedBytesText READ wastedBytesText NOTIFY resultChanged)
    /// True when active, not busy, and no duplicate files were found.
    Q_PROPERTY(bool empty READ empty NOTIFY resultChanged)
    /// Current scan stage while busy: 0 = idle, 1 = index, 2 = partial hash, 3 = full hash.
    Q_PROPERTY(int progressStage READ progressStage NOTIFY progressChanged)
    Q_PROPERTY(qint64 progressProcessed READ progressProcessed NOTIFY progressChanged)
    Q_PROPERTY(qint64 progressTotal READ progressTotal NOTIFY progressChanged)
    Q_PROPERTY(qint64 progressBytesTotal READ progressBytesTotal NOTIFY progressChanged)
    Q_PROPERTY(QString progressProcessedText READ progressProcessedText NOTIFY progressChanged)
    Q_PROPERTY(QString progressTotalText READ progressTotalText NOTIFY progressChanged)
    Q_PROPERTY(QString progressBytesText READ progressBytesText NOTIFY progressChanged)
    Q_PROPERTY(QString progressTotalBytesText READ progressTotalBytesText NOTIFY progressChanged)

public:
    enum Role {
        EntryIdRole = Qt::UserRole + 1, ///< qint64
        NameRole,                       ///< file name as stored
        SizeTextRole,                   ///< formatted file size
        DateTextRole,                   ///< formatted modified date and time
        CategoryKeyRole,                ///< "image", "video", ...
        ProgramRole,                    ///< bool: a program or script (warn before opening)
        OnlineOnlyRole,                 ///< bool: cloud placeholder
        ThumbKeyRole,                   ///< "<entryId>/<mtimeMs>/<size>" for local images, else ""
        DriveConnectedRole,             ///< bool: false when the entry's volume is unplugged
        DriveLabelRole,                 ///< QString: volume label + root ("Backup 4TB (E:)" or "E:")
        GroupIndexRole,                 ///< int: 1-based duplicate group number
        GroupCountRole,                 ///< int: number of copies in this group
        GroupKeyRole,                   ///< QString: "<groupIndexText>\t<groupCountText>\t<sizeText>"
        SizeBytesRole                   ///< qint64: raw logical file size in bytes
    };

    /// Uses LibraryController::instance(), which must exist and outlive the model.
    explicit DuplicatesModel(QObject *parent = nullptr);
    /// Cancels any running scan and waits for the worker thread.
    ~DuplicatesModel() override;

    QString viewKey() const { return m_viewKey; }
    void setViewKey(const QString &key);
    bool active() const { return m_active; }
    void setActive(bool active);
    bool exactMode() const { return m_exactMode; }
    void setExactMode(bool exact);
    bool verifiedExact() const;
    bool verifyingForDelete() const;
    bool busy() const;
    int count() const;
    QString countText() const;
    int groupCount() const;
    QString groupCountText() const;
    QString wastedBytesText() const;
    bool empty() const;
    int progressStage() const;
    qint64 progressProcessed() const;
    qint64 progressTotal() const;
    qint64 progressBytesTotal() const;
    QString progressProcessedText() const;
    QString progressTotalText() const;
    QString progressBytesText() const;
    QString progressTotalBytesText() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// Entry id of a row, 0 when the row does not exist.
    Q_INVOKABLE qint64 entryIdAt(int row) const;
    /// Restarts the duplicate scan immediately when active.
    Q_INVOKABLE void refresh();
    /// Cancels the running scan; busy becomes false and existing rows remain.
    Q_INVOKABLE void stop();
    /// Returns entry ids to select for deletion, keeping the oldest modified copy in each group.
    Q_INVOKABLE QVariantList extraDuplicateIds() const;
    /// Verifies exact XXH3-128 identity for any unverified Fast-match groups containing \p entryIds.
    Q_INVOKABLE void verifySelectedForDelete(const QVariantList &entryIds);
    /// Cancels an active pre-delete verification check.
    Q_INVOKABLE void cancelDeleteVerification();

signals:
    void viewKeyChanged();
    void activeChanged();
    void exactModeChanged();
    void verifyingForDeleteChanged();
    void busyChanged();
    void resultChanged();
    void progressChanged();
    void deleteVerificationFinished(bool ok, const QVariantList &verifiedIds, const QString &reason);

private:
    struct Private;

    LibraryController *m_controller = nullptr;
    QString m_viewKey;
    bool m_active = false;
    bool m_exactMode = false;
    std::unique_ptr<Private> d;
};

} // namespace accio::ui
