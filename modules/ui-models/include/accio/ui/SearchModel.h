#pragma once

// File name search results for the search box (F-025, F-035).

#include "accio/ui/FileListModel.h"

#include <QAbstractListModel>
#include <QString>
#include <QStringList>
#include <QtQmlIntegration/qqmlintegration.h>

#include <memory>

namespace accio::ui {

class LibraryController;

/// Results of the newest query. The search runs on a private worker thread; the rows change with
/// one model reset when the newest search ends. Older results are ignored.
class SearchModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    /// "" or "all" = every category; "image", "video", ... = one category.
    Q_PROPERTY(QString categoryKey READ categoryKey WRITE setCategoryKey NOTIFY categoryKeyChanged)
    /// The selected types ("folder", "image", "video", "audio", "document", "archive", "other"); empty = every type.
    Q_PROPERTY(QStringList categoryKeys READ categoryKeys WRITE setCategoryKeys NOTIFY categoryKeysChanged)
    /// A search is waiting for the typing pause or is running.
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int count READ count NOTIFY resultChanged)
    Q_PROPERTY(QString countText READ countText NOTIFY resultChanged)
    /// More files matched than the result holds.
    Q_PROPERTY(bool truncated READ truncated NOTIFY resultChanged)
    /// The query has text, the search is done and nothing matched.
    Q_PROPERTY(bool empty READ empty NOTIFY resultChanged)
    Q_PROPERTY(accio::ui::FileListModel::SortOrder sortOrder READ sortOrder WRITE setSortOrder NOTIFY sortOrderChanged)
    /// When true, results are ordered by keyword match relevance instead of sortOrder.
    Q_PROPERTY(bool sortByRelevance READ sortByRelevance WRITE setSortByRelevance NOTIFY sortByRelevanceChanged)
    /// Non-empty when a fallback query (such as keyboard-layout swap or separator split) produced the results.
    Q_PROPERTY(QString effectiveQuery READ effectiveQuery NOTIFY resultChanged)
    /// True when strict all-word matching returned nothing and results come from partial keyword matches.
    Q_PROPERTY(bool partialMatch READ partialMatch NOTIFY resultChanged)

public:
    enum Role {
        EntryIdRole = Qt::UserRole + 1, ///< qint64
        NameRole,                       ///< file name as stored
        SizeTextRole,                   ///< formatted size
        DateTextRole,                   ///< formatted modified date and time
        CategoryKeyRole,                ///< "image", "video", ...
        ProgramRole,                    ///< bool: a program or script (warn before opening)
        OnlineOnlyRole,                 ///< bool: cloud placeholder
        ThumbKeyRole,                   ///< "<entryId>/<mtimeMs>/<size>" for an image that is not online-only, else ""
        HighlightsRole,                 ///< QVariantList of QPoint(start, length) in UTF-16 units of the name
        DriveConnectedRole,             ///< bool: false when the entry's volume is unplugged
        DriveLabelRole,                 ///< QString: volume label + root ("Backup 4TB (E:)" or "E:")
        SizeBytesRole                   ///< qint64: raw logical file size in bytes
    };

    /// Uses LibraryController::instance(), which must exist and outlive the model.
    explicit SearchModel(QObject *parent = nullptr);
    /// Cancels the running search and waits for the worker thread.
    ~SearchModel() override;

    QString query() const { return m_query; }
    void setQuery(const QString &text);
    /// The single selected key, or "" when zero or several are selected.
    QString categoryKey() const { return m_categoryKeys.size() == 1 ? m_categoryKeys.first() : QString(); }
    void setCategoryKey(const QString &key);
    QStringList categoryKeys() const { return m_categoryKeys; }
    void setCategoryKeys(const QStringList &keys);
    bool busy() const;
    int count() const;
    QString countText() const;
    bool truncated() const;
    bool empty() const;
    FileListModel::SortOrder sortOrder() const;
    void setSortOrder(FileListModel::SortOrder order);
    bool sortByRelevance() const;
    void setSortByRelevance(bool enabled);
    QString effectiveQuery() const;
    bool partialMatch() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// Matches of the last result in one category ("all" or "": the sum), formatted.
    Q_INVOKABLE QString matchCountText(const QString &categoryKey) const;
    /// Entry id of a row, 0 when the row does not exist.
    Q_INVOKABLE qint64 entryIdAt(int row) const;
    /// Adds or removes one type; "all" or "" clears the list.
    Q_INVOKABLE void toggleCategory(const QString &key);
    /// True when the type is selected; "all" is selected when the list is empty.
    Q_INVOKABLE bool isSelected(const QString &key) const;
    /// Cancels the running search; busy becomes false and the old rows stay.
    Q_INVOKABLE void stop();

signals:
    void queryChanged();
    void categoryKeyChanged();
    void categoryKeysChanged();
    void busyChanged();
    void resultChanged();
    void sortOrderChanged();
    void sortByRelevanceChanged();

private:
    struct Private;

    LibraryController *m_controller = nullptr;
    QString m_query;
    QString m_allSpelling; ///< last "" or "all" given to setCategoryKey (only for its signal)
    QStringList m_categoryKeys; ///< canonical: fixed order, no duplicates, never all six
    std::unique_ptr<Private> d;
};

} // namespace accio::ui
