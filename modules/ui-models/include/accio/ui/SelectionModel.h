#pragma once

// Tracks user selection across list models (FileListModel, SearchModel, DuplicatesModel).

#include <QAbstractItemModel>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QtQmlIntegration/qqmlintegration.h>

#include <memory>

namespace accio::ui {

class LibraryController;

/// Selection state and derived action eligibility for the active list view.
/// Looks up roles by name so it works with FileListModel, SearchModel, DuplicatesModel,
/// and lightweight test models without coupling to a concrete subclass.
class SelectionModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QAbstractItemModel *sourceModel READ sourceModel WRITE setSourceModel NOTIFY sourceModelChanged)
    Q_PROPERTY(int count READ count NOTIFY selectionChanged)
    Q_PROPERTY(QString countText READ countText NOTIFY selectionChanged)
    Q_PROPERTY(QString totalSizeText READ totalSizeText NOTIFY selectionChanged)
    Q_PROPERTY(bool allSelected READ allSelected NOTIFY selectionChanged)
    Q_PROPERTY(bool hasOffline READ hasOffline NOTIFY selectionChanged)
    Q_PROPERTY(bool hasOnlineOnly READ hasOnlineOnly NOTIFY selectionChanged)
    Q_PROPERTY(QString onlineOnlySizeText READ onlineOnlySizeText NOTIFY selectionChanged)
    Q_PROPERTY(bool hasFolders READ hasFolders NOTIFY selectionChanged)
    Q_PROPERTY(bool canOpen READ canOpen NOTIFY selectionChanged)
    Q_PROPERTY(QString openDisabledReason READ openDisabledReason NOTIFY selectionChanged)
    Q_PROPERTY(bool canShowInFolder READ canShowInFolder NOTIFY selectionChanged)
    Q_PROPERTY(QString showInFolderDisabledReason READ showInFolderDisabledReason NOTIFY selectionChanged)
    Q_PROPERTY(bool canCopyFiles READ canCopyFiles NOTIFY selectionChanged)
    Q_PROPERTY(QString copyFilesDisabledReason READ copyFilesDisabledReason NOTIFY selectionChanged)
    Q_PROPERTY(bool canDelete READ canDelete NOTIFY selectionChanged)
    Q_PROPERTY(QString deleteDisabledReason READ deleteDisabledReason NOTIFY selectionChanged)
    Q_PROPERTY(int revision READ revision NOTIFY selectionChanged)

public:
    /// Uses LibraryController::instance() when available.
    explicit SelectionModel(QObject *parent = nullptr);
    ~SelectionModel() override;

    QAbstractItemModel *sourceModel() const { return m_sourceModel; }
    void setSourceModel(QAbstractItemModel *model);

    int count() const;
    QString countText() const;
    QString totalSizeText() const;
    bool allSelected() const;
    bool hasOffline() const;
    bool hasOnlineOnly() const;
    QString onlineOnlySizeText() const;
    bool hasFolders() const;
    bool canOpen() const;
    QString openDisabledReason() const;
    bool canShowInFolder() const;
    QString showInFolderDisabledReason() const;
    bool canCopyFiles() const;
    QString copyFilesDisabledReason() const;
    bool canDelete() const;
    QString deleteDisabledReason() const;
    int revision() const;

    Q_INVOKABLE bool isSelected(qint64 entryId) const;
    Q_INVOKABLE void selectOnly(int row);
    Q_INVOKABLE void toggleRow(int row);
    Q_INVOKABLE void selectRangeTo(int row);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void selectIds(const QVariantList &ids);
    Q_INVOKABLE QVariantList selectedIds(int maxCount = 50000) const;

signals:
    void sourceModelChanged();
    void selectionChanged();

private:
    struct Private;

    LibraryController *m_controller = nullptr;
    QAbstractItemModel *m_sourceModel = nullptr;
    std::unique_ptr<Private> d;
};

} // namespace accio::ui
