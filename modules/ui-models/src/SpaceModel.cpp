#include "accio/ui/SpaceModel.h"

#include "accio/ui/LibraryController.h"

namespace accio::ui {
namespace {

// Rows are the categories Image (1) to Other (6) of core::Category, in this order.
core::Category categoryOfRow(int row)
{
    return static_cast<core::Category>(row + 1);
}

std::int64_t totalBytes(const core::LibraryCounts &counts)
{
    std::int64_t sum = 0;
    for (int row = 0; row < SpaceModel::kRowCount; ++row)
        sum += counts.bytes[std::size_t(categoryOfRow(row))];
    return sum;
}

std::int64_t totalCount(const core::LibraryCounts &counts)
{
    std::int64_t sum = 0;
    for (int row = 0; row < SpaceModel::kRowCount; ++row)
        sum += counts.entries[std::size_t(categoryOfRow(row))];
    return sum;
}

} // namespace

SpaceModel::SpaceModel(QObject *parent)
    : QAbstractListModel(parent), m_controller(LibraryController::instance())
{
    if (!m_controller)
        return;
    m_counts = m_controller->counts();
    connect(m_controller, &LibraryController::countsChanged, this, &SpaceModel::onCountsChanged);
    connect(m_controller, &LibraryController::languageChanged, this,
            &SpaceModel::onLanguageChanged);
}

QString SpaceModel::totalBytesText() const
{
    return m_controller ? locale::formatSize(totalBytes(m_counts), m_controller->language())
                        : QString::number(totalBytes(m_counts));
}

QString SpaceModel::totalCountText() const
{
    return m_controller ? locale::formatCount(totalCount(m_counts), m_controller->language())
                        : QString::number(totalCount(m_counts));
}

int SpaceModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : kRowCount;
}

QVariant SpaceModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.column() != 0 || index.row() < 0 || index.row() >= kRowCount)
        return {};
    const core::Category category = categoryOfRow(index.row());
    const qint64 bytes = m_counts.bytes[std::size_t(category)];
    switch (role) {
    case KeyRole:
        return QString::fromLatin1(core::categoryId(category));
    case BytesRole:
        return bytes;
    case BytesTextRole:
        return m_controller ? locale::formatSize(bytes, m_controller->language())
                            : QString::number(bytes);
    case CountTextRole: {
        const qint64 count = m_counts.entries[std::size_t(category)];
        return m_controller ? locale::formatCount(count, m_controller->language())
                            : QString::number(count);
    }
    case FractionRole: {
        const std::int64_t total = totalBytes(m_counts);
        return total > 0 ? double(bytes) / double(total) : 0.0;
    }
    default:
        break;
    }
    return {};
}

QHash<int, QByteArray> SpaceModel::roleNames() const
{
    return {{KeyRole, "key"},
            {BytesRole, "bytes"},
            {BytesTextRole, "bytesText"},
            {CountTextRole, "countText"},
            {FractionRole, "fraction"}};
}

void SpaceModel::onCountsChanged()
{
    const core::LibraryCounts fresh = m_controller->counts();
    if (fresh == m_counts)
        return;
    const bool bytesTotalChanged = totalBytes(fresh) != totalBytes(m_counts);
    const bool countTotalChanged = totalCount(fresh) != totalCount(m_counts);
    const core::LibraryCounts old = m_counts;
    m_counts = fresh;

    if (bytesTotalChanged) {
        // Every fraction depends on the total.
        emit dataChanged(index(0), index(kRowCount - 1));
    } else {
        for (int row = 0; row < kRowCount; ++row) {
            const auto i = std::size_t(categoryOfRow(row));
            if (old.bytes[i] != fresh.bytes[i] || old.entries[i] != fresh.entries[i])
                emit dataChanged(index(row), index(row));
        }
    }
    if (bytesTotalChanged || countTotalChanged)
        emit totalsChanged();
}

void SpaceModel::onLanguageChanged()
{
    emit dataChanged(index(0), index(kRowCount - 1), {BytesTextRole, CountTextRole});
    emit totalsChanged();
}

} // namespace accio::ui
