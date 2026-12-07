#pragma once

// The drives of the library: connected drives and unplugged indexed volumes (F-032, F-035).

#include <QAbstractListModel>
#include <QString>
#include <QtQmlIntegration/qqmlintegration.h>

#include <memory>

namespace accio::ui {

class LibraryController;

/// One row per drive: first the connected drives (plan order), then the indexed volumes that match
/// no connected drive, ordered by root path.
class DrivesModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool hasUnplugged READ hasUnplugged NOTIFY countChanged)
    Q_PROPERTY(QString unpluggedLabel READ unpluggedLabel NOTIFY countChanged)

public:
    enum Role {
        RootPathRole = Qt::UserRole + 1, ///< QString, "D:\"
        LabelRole,                       ///< volume label, may be empty
        ConnectedRole,                   ///< bool
        RemovableRole,                   ///< bool
        IncludedRole,                    ///< bool: part of the next scan (false for unplugged)
        IndexedRole,                     ///< bool: the index holds this volume
        VolumeIdRole,                    ///< int, 0 when not indexed
        ScanCompleteRole,                ///< bool
        FilesTextRole,                   ///< formatted number of indexed files, "" when not indexed
        IndexedBytesTextRole,            ///< formatted size of the indexed files, "" when not indexed
        TotalTextRole,                   ///< formatted size of the volume, "" when unknown
        FreeTextRole,                    ///< formatted free space, "" when unknown
        UsedFractionRole                 ///< double 0..1, 0 when unknown
    };

    /// Uses LibraryController::instance(), which must exist and outlive the model.
    explicit DrivesModel(QObject *parent = nullptr);
    ~DrivesModel() override;

    int count() const;
    bool hasUnplugged() const;
    QString unpluggedLabel() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// Saves the choice of a connected drive in the scan plan, then reads everything again.
    /// False for other rows or when the plan could not save.
    Q_INVOKABLE bool setIncluded(int row, bool included);
    /// Removes the indexed volume of a row from the library. False when the row is not indexed
    /// or the controller refuses (a scan runs).
    Q_INVOKABLE bool removeFromLibrary(int row);
    /// Reads the plan, the volumes and the disk space again.
    Q_INVOKABLE void reload();

signals:
    void countChanged();

private:
    struct Private;

    LibraryController *m_controller = nullptr;
    std::unique_ptr<Private> d;
};

} // namespace accio::ui
