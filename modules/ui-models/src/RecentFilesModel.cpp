#include "accio/ui/RecentFilesModel.h"

#include "ViewKeys.h"
#include "accio/ui/LibraryController.h"

#include <unordered_map>
#include <vector>

namespace accio::ui {
namespace {

QString toQString(const std::u16string &text)
{
    return QString::fromUtf16(text.data(), qsizetype(text.size()));
}

QString leafFolderOrRoot(const QString &folderPath)
{
    if (folderPath.isEmpty())
        return {};
    if (folderPath.endsWith(QLatin1Char('\\')))
        return folderPath;
    const qsizetype cut = folderPath.lastIndexOf(QLatin1Char('\\'));
    return cut >= 0 ? folderPath.mid(cut + 1) : folderPath;
}

} // namespace

struct RecentFilesModel::Private {
    struct Row {
        core::EntryRow entry;
        QString folderName;
    };

    std::vector<Row> rows;
    std::unordered_map<core::VolumeId, LibraryController::VolumePresentation> volumes;

    void load(LibraryController &controller)
    {
        rows.clear();
        volumes = controller.volumePresentationMap();
        if (!controller.reader())
            return;

        const auto view = controller.reader()->openView(detail::viewSpecForKey(
            QStringLiteral("recent"), core::SortOrder::NewestFirst, controller.nowMs()));
        if (!view)
            return;

        std::vector<core::EntryRow> entries = view->rows(0, kMaxItems);
        if (entries.size() > std::size_t(kMaxItems))
            entries.resize(std::size_t(kMaxItems));
        rows.reserve(entries.size());
        for (core::EntryRow &entry : entries) {
            const QString folderName = leafFolderOrRoot(controller.entryFolder(qint64(entry.id)));
            rows.push_back({std::move(entry), folderName});
        }
    }
};

RecentFilesModel::RecentFilesModel(QObject *parent)
    : QAbstractListModel(parent), m_controller(LibraryController::instance()),
      d(std::make_unique<Private>())
{
    if (!m_controller)
        return;
    d->load(*m_controller);
    connect(m_controller, &LibraryController::countsChanged, this, [this] {
        if (!m_controller->scanning())
            reload();
    });
    connect(m_controller, &LibraryController::volumesChanged, this, &RecentFilesModel::reload);
    connect(m_controller, &LibraryController::languageChanged, this, &RecentFilesModel::reload);
}

RecentFilesModel::~RecentFilesModel() = default;

int RecentFilesModel::count() const
{
    return int(d->rows.size());
}

int RecentFilesModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(d->rows.size());
}

QVariant RecentFilesModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.column() != 0 || index.row() < 0
        || index.row() >= int(d->rows.size()) || !m_controller) {
        return {};
    }
    const Private::Row &item = d->rows[std::size_t(index.row())];
    const core::EntryRow &row = item.entry;
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return toQString(row.name);
    case EntryIdRole:
        return qint64(row.id);
    case FolderNameRole:
        return item.folderName;
    case CategoryKeyRole:
        return QString::fromLatin1(core::categoryId(row.category));
    case ThumbKeyRole:
        if (row.category != core::Category::Image || (row.flags & core::EntryFlags::OnlineOnly) != 0)
            return QString();
        return QStringLiteral("%1/%2/%3").arg(row.id).arg(row.mtimeMs).arg(row.size);
    case DriveConnectedRole: {
        const auto it = d->volumes.find(row.volume);
        return it != d->volumes.end() ? it->second.connected : true;
    }
    case DriveLabelRole: {
        const auto it = d->volumes.find(row.volume);
        return it != d->volumes.end() ? it->second.label : QString();
    }
    default:
        break;
    }
    return {};
}

QHash<int, QByteArray> RecentFilesModel::roleNames() const
{
    return {{EntryIdRole, "entryId"},
            {NameRole, "name"},
            {FolderNameRole, "folderName"},
            {CategoryKeyRole, "categoryKey"},
            {ThumbKeyRole, "thumbKey"},
            {DriveConnectedRole, "driveConnected"},
            {DriveLabelRole, "driveLabel"},
            {Qt::DisplayRole, "display"}};
}

qint64 RecentFilesModel::entryIdAt(int row) const
{
    if (row < 0 || row >= int(d->rows.size()))
        return 0;
    return qint64(d->rows[std::size_t(row)].entry.id);
}

void RecentFilesModel::reload()
{
    if (!m_controller)
        return;
    const int before = count();
    beginResetModel();
    d->load(*m_controller);
    endResetModel();
    if (count() != before)
        emit countChanged();
}

} // namespace accio::ui
