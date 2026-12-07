#include "accio/ui/LibraryHomeModel.h"

#include "ViewKeys.h"
#include "accio/ui/LibraryController.h"

namespace accio::ui {
namespace {

constexpr std::size_t kRecentRow = 6;

/// Files changed in the last 30 days: the row count of the Recent view (the kept counts cannot
/// tell). 0 without a reader.
qint64 recentCount(LibraryController &controller)
{
    if (!controller.reader())
        return 0;
    const auto view = controller.reader()->openView(detail::viewSpecForKey(
        QStringLiteral("recent"), core::SortOrder::NewestFirst, controller.nowMs()));
    return view ? qint64(view->rowCount()) : 0;
}

qint64 bytesForKey(const core::LibraryCounts &counts, const QString &key)
{
    if (detail::isRecentKey(key))
        return 0;
    if (const auto category = detail::categoryForKey(key))
        return counts.bytes[std::size_t(*category)];
    if (key == QLatin1String("all")) {
        qint64 sum = 0;
        for (int c = 1; c < core::kCategoryCount; ++c)
            sum += counts.bytes[std::size_t(c)];
        return sum;
    }
    return 0;
}

} // namespace

LibraryHomeModel::LibraryHomeModel(QObject *parent)
    : QAbstractListModel(parent), m_controller(LibraryController::instance())
{
    if (!m_controller)
        return;
    const core::LibraryCounts &counts = m_controller->counts();
    for (int i = 0; i < kTileCount; ++i) {
        const QString key = QString::fromLatin1(detail::kViewKeys[std::size_t(i)]);
        m_counts[std::size_t(i)] = detail::countForKey(counts, key);
        m_bytes[std::size_t(i)] = bytesForKey(counts, key);
    }
    m_counts[kRecentRow] = recentCount(*m_controller);
    m_scanning = m_controller->scanning();

    connect(m_controller, &LibraryController::countsChanged, this,
            &LibraryHomeModel::onCountsChanged);
    connect(m_controller, &LibraryController::stateChanged, this,
            &LibraryHomeModel::onStateChanged);
    connect(m_controller, &LibraryController::languageChanged, this,
            &LibraryHomeModel::onLanguageChanged);
}

int LibraryHomeModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : kTileCount;
}

QVariant LibraryHomeModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= kTileCount || index.column() != 0)
        return {};
    const auto row = std::size_t(index.row());
    const qint64 count = m_counts[row];
    switch (role) {
    case KeyRole:
        return QString::fromLatin1(detail::kViewKeys[row]);
    case CountRole:
        return count;
    case CountTextRole:
        return m_controller ? locale::formatCount(count, m_controller->language())
                            : QString::number(count);
    case LookingRole:
        return m_scanning && count == 0;
    case BytesTextRole:
        if (row == kRecentRow)
            return QString();
        return m_controller ? locale::formatSize(m_bytes[row], m_controller->language())
                            : QString::number(m_bytes[row]);
    default:
        break;
    }
    return {};
}

QHash<int, QByteArray> LibraryHomeModel::roleNames() const
{
    return {{KeyRole, "key"},
            {CountRole, "count"},
            {CountTextRole, "countText"},
            {LookingRole, "looking"},
            {BytesTextRole, "bytesText"}};
}

void LibraryHomeModel::onCountsChanged()
{
    const core::LibraryCounts &counts = m_controller->counts();
    for (int i = 0; i < kTileCount; ++i) {
        const auto row = std::size_t(i);
        const QString key = QString::fromLatin1(detail::kViewKeys[row]);
        qint64 fresh = m_counts[row];
        if (row != kRecentRow)
            fresh = detail::countForKey(counts, key);
        else if (!m_controller->scanning())
            fresh = recentCount(*m_controller); // not during a scan: it keeps its last value
        const qint64 freshBytes = bytesForKey(counts, key);
        const bool countDiff = fresh != m_counts[row];
        const bool bytesDiff = freshBytes != m_bytes[row];
        if (!countDiff && !bytesDiff)
            continue;
        m_counts[row] = fresh;
        m_bytes[row] = freshBytes;
        QList<int> roles;
        if (countDiff)
            roles << CountRole << CountTextRole << LookingRole;
        roles << BytesTextRole;
        const QModelIndex idx = index(i);
        emit dataChanged(idx, idx, roles);
    }
}

void LibraryHomeModel::onStateChanged()
{
    if (m_scanning == m_controller->scanning())
        return;
    m_scanning = m_controller->scanning();
    emit dataChanged(index(0), index(kTileCount - 1), {LookingRole});
}

void LibraryHomeModel::onLanguageChanged()
{
    emit dataChanged(index(0), index(kTileCount - 1), {CountTextRole, BytesTextRole});
}

} // namespace accio::ui
