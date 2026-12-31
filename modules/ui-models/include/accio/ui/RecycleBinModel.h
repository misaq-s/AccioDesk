#pragma once

// View model for browsing, filtering, sorting, restoring, permanently deleting,
// and emptying items inside the Windows Recycle Bin.

#include <QAbstractListModel>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

#include <memory>

namespace accio::ui {

class LibraryController;

class RecycleBinModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString activeOperation READ activeOperation NOTIFY busyChanged)
    Q_PROPERTY(int opProcessed READ opProcessed NOTIFY progressChanged)
    Q_PROPERTY(int opTotal READ opTotal NOTIFY progressChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY summaryChanged)
    Q_PROPERTY(QString totalCountText READ totalCountText NOTIFY summaryChanged)
    Q_PROPERTY(QString totalBytesText READ totalBytesText NOTIFY summaryChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedCountText READ selectedCountText NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedBytesText READ selectedBytesText NOTIFY selectionChanged)
    Q_PROPERTY(bool allSelected READ allSelected NOTIFY selectionChanged)
    Q_PROPERTY(QString filterQuery READ filterQuery WRITE setFilterQuery NOTIFY filterQueryChanged)
    Q_PROPERTY(QString sortKey READ sortKey WRITE setSortKey NOTIFY sortKeyChanged)
    Q_PROPERTY(QString notice READ notice WRITE setNotice NOTIFY noticeChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

public:
    enum Roles {
        BinPathRole = Qt::UserRole + 1,
        NameRole,
        OriginalFolderRole,
        OriginalPathRole,
        SizeBytesRole,
        SizeTextRole,
        DeletedUtcMsRole,
        DeletedDateTextRole,
        IsFolderRole,
        CategoryKeyRole,
        SelectedRole,
    };
    Q_ENUM(Roles)

    explicit RecycleBinModel(QObject *parent = nullptr);
    ~RecycleBinModel() override;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool loading() const;
    bool busy() const;
    QString activeOperation() const;
    int opProcessed() const;
    int opTotal() const;
    int count() const;
    int totalCount() const;
    QString totalCountText() const;
    QString totalBytesText() const;
    int selectedCount() const;
    QString selectedCountText() const;
    QString selectedBytesText() const;
    bool allSelected() const;

    QString filterQuery() const;
    void setFilterQuery(const QString &query);

    QString sortKey() const;
    void setSortKey(const QString &key);

    QString notice() const;
    void setNotice(const QString &text);

    QString lastError() const;

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void toggleSelected(const QString &binPath);
    Q_INVOKABLE void selectRange(int fromRow, int toRow);
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE QStringList selectedBinPaths() const;
    Q_INVOKABLE QStringList allBinPaths() const;
    Q_INVOKABLE QVariantMap previewInfo(const QStringList &binPaths) const;

    Q_INVOKABLE bool restoreItems(const QStringList &binPaths);
    Q_INVOKABLE bool restoreSelected();
    Q_INVOKABLE bool restoreAll();
    Q_INVOKABLE bool deleteItemsPermanently(const QStringList &binPaths);
    Q_INVOKABLE bool deleteSelectedPermanently();
    Q_INVOKABLE bool emptyRecycleBin();
    Q_INVOKABLE void cancelOperation();

signals:
    void loadingChanged();
    void busyChanged();
    void progressChanged();
    void countChanged();
    void summaryChanged();
    void selectionChanged();
    void filterQueryChanged();
    void sortKeyChanged();
    void noticeChanged();
    void lastErrorChanged();
    void operationFinished(const QVariantMap &report);

private:
    struct Private;

    LibraryController *m_controller = nullptr;
    std::unique_ptr<Private> d;
};

} // namespace accio::ui
