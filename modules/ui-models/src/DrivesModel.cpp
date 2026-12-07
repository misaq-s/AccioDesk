#include "accio/ui/DrivesModel.h"

#include "VolumeMatch.h"
#include "accio/ui/LibraryController.h"

#include <algorithm>
#include <vector>

namespace accio::ui {
namespace {

QString toQString(const std::u16string &text)
{
    return QString::fromUtf16(text.data(), qsizetype(text.size()));
}

struct Row {
    QString rootPath;
    QString label;
    bool connected = false;
    bool removable = false;
    bool included = false;
    bool indexed = false;
    int volumeId = 0;
    bool scanComplete = false;
    qint64 files = 0;
    qint64 indexedBytes = 0;
    bool hasSpace = false;
    quint64 totalBytes = 0;
    quint64 freeBytes = 0;

    bool operator==(const Row &) const = default;
    /// Rows with the same identity are the same row; any other difference is a data change.
    bool sameRow(const Row &other) const
    {
        return rootPath == other.rootPath && connected == other.connected;
    }
};

void fillFromVolume(Row &row, const core::VolumeSummary &volume)
{
    row.indexed = true;
    row.volumeId = int(volume.id);
    row.scanComplete = volume.scanComplete;
    // Folders are not counted: the files text means files.
    for (std::size_t i = 1; i < volume.counts.entries.size(); ++i) {
        row.files += volume.counts.entries[i];
        row.indexedBytes += volume.counts.bytes[i];
    }
}

} // namespace

struct DrivesModel::Private {
    std::vector<Row> rows;

    std::vector<Row> read(LibraryController &controller)
    {
        std::vector<core::VolumeSummary> volumes;
        if (controller.reader())
            volumes = controller.reader()->volumes();
        std::sort(volumes.begin(), volumes.end(), [](const auto &a, const auto &b) {
            return a.info.rootPath < b.info.rootPath;
        });
        std::vector<bool> used(volumes.size(), false);

        std::vector<Row> out;
        if (IScanPlan *plan = controller.plan()) {
            for (const DriveChoice &drive : plan->drives()) {
                Row row;
                const core::VolumeInfo &info = drive.root.volume;
                row.rootPath = toQString(info.rootPath);
                row.label = toQString(info.label);
                row.connected = true;
                row.removable = drive.removable;
                row.included = drive.included;
                for (std::size_t i = 0; i < volumes.size(); ++i) {
                    const core::VolumeInfo &known = volumes[i].info;
                    if (used[i] || !detail::sameVolume(known, info)) {
                        continue;
                    }
                    used[i] = true;
                    fillFromVolume(row, volumes[i]);
                    if (row.label.isEmpty())
                        row.label = toQString(known.label);
                    break;
                }
                const auto &diskSpace = controller.services().diskSpace;
                if (diskSpace) {
                    quint64 total = 0;
                    quint64 free = 0;
                    if (diskSpace(info.rootPath, total, free)) {
                        row.hasSpace = true;
                        row.totalBytes = total;
                        row.freeBytes = free;
                    }
                }
                out.push_back(std::move(row));
            }
        }
        for (std::size_t i = 0; i < volumes.size(); ++i) {
            if (used[i])
                continue;
            Row row;
            row.rootPath = toQString(volumes[i].info.rootPath);
            row.label = toQString(volumes[i].info.label);
            fillFromVolume(row, volumes[i]);
            out.push_back(std::move(row));
        }
        return out;
    }
};

DrivesModel::DrivesModel(QObject *parent)
    : QAbstractListModel(parent), m_controller(LibraryController::instance()),
      d(std::make_unique<Private>())
{
    if (!m_controller)
        return;
    d->rows = d->read(*m_controller);
    connect(m_controller, &LibraryController::volumesChanged, this, &DrivesModel::reload);
    connect(m_controller, &LibraryController::countsChanged, this, [this] {
        if (!m_controller->scanning())
            reload();
    });
    connect(m_controller, &LibraryController::languageChanged, this, [this] {
        if (!d->rows.empty()) {
            emit dataChanged(index(0), index(int(d->rows.size()) - 1),
                             {FilesTextRole, IndexedBytesTextRole, TotalTextRole, FreeTextRole});
        }
    });
}

DrivesModel::~DrivesModel() = default;

int DrivesModel::count() const
{
    return int(d->rows.size());
}

bool DrivesModel::hasUnplugged() const
{
    for (const Row &row : d->rows) {
        if (!row.connected && row.indexed)
            return true;
    }
    return false;
}

QString DrivesModel::unpluggedLabel() const
{
    for (const Row &row : d->rows) {
        if (!row.connected && row.indexed)
            return LibraryController::formatDriveLabel(row.label, row.rootPath);
    }
    return {};
}

int DrivesModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(d->rows.size());
}

QVariant DrivesModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.column() != 0 || index.row() < 0
        || index.row() >= int(d->rows.size()) || !m_controller) {
        return {};
    }
    const Row &row = d->rows[std::size_t(index.row())];
    const locale::Language language = m_controller->language();
    switch (role) {
    case Qt::DisplayRole:
    case RootPathRole:
        return row.rootPath;
    case LabelRole:
        return row.label;
    case ConnectedRole:
        return row.connected;
    case RemovableRole:
        return row.removable;
    case IncludedRole:
        return row.included;
    case IndexedRole:
        return row.indexed;
    case VolumeIdRole:
        return row.volumeId;
    case ScanCompleteRole:
        return row.scanComplete;
    case FilesTextRole:
        return row.indexed ? locale::formatCount(row.files, language) : QString();
    case IndexedBytesTextRole:
        return row.indexed ? locale::formatSize(row.indexedBytes, language) : QString();
    case TotalTextRole:
        return row.hasSpace ? locale::formatSize(qint64(row.totalBytes), language) : QString();
    case FreeTextRole:
        return row.hasSpace ? locale::formatSize(qint64(row.freeBytes), language) : QString();
    case UsedFractionRole: {
        if (!row.hasSpace || row.totalBytes == 0)
            return 0.0;
        const quint64 used = row.freeBytes < row.totalBytes ? row.totalBytes - row.freeBytes : 0;
        return double(used) / double(row.totalBytes);
    }
    default:
        break;
    }
    return {};
}

QHash<int, QByteArray> DrivesModel::roleNames() const
{
    return {{RootPathRole, "rootPath"},
            {LabelRole, "label"},
            {ConnectedRole, "connected"},
            {RemovableRole, "removable"},
            {IncludedRole, "included"},
            {IndexedRole, "indexed"},
            {VolumeIdRole, "volumeId"},
            {ScanCompleteRole, "scanComplete"},
            {FilesTextRole, "filesText"},
            {IndexedBytesTextRole, "indexedBytesText"},
            {TotalTextRole, "totalText"},
            {FreeTextRole, "freeText"},
            {UsedFractionRole, "usedFraction"},
            {Qt::DisplayRole, "display"}};
}

bool DrivesModel::setIncluded(int row, bool included)
{
    if (!m_controller || !m_controller->plan() || row < 0 || row >= int(d->rows.size()))
        return false;
    const Row &target = d->rows[std::size_t(row)];
    if (!target.connected)
        return false;
    if (!m_controller->plan()->setIncluded(target.rootPath.toStdU16String(), included))
        return false;
    reload();
    return true;
}

bool DrivesModel::removeFromLibrary(int row)
{
    if (!m_controller || row < 0 || row >= int(d->rows.size()))
        return false;
    const Row &target = d->rows[std::size_t(row)];
    return target.indexed && m_controller->removeVolume(target.volumeId);
}

void DrivesModel::reload()
{
    if (!m_controller)
        return;
    std::vector<Row> fresh = d->read(*m_controller);
    const bool hadUnplugged = hasUnplugged();
    const QString oldUnpluggedLabel = unpluggedLabel();

    const bool sameSet = fresh.size() == d->rows.size()
        && std::equal(fresh.begin(), fresh.end(), d->rows.begin(),
                      [](const Row &a, const Row &b) { return a.sameRow(b); });
    if (!sameSet) {
        const int before = count();
        beginResetModel();
        d->rows = std::move(fresh);
        endResetModel();
        if (count() != before || hasUnplugged() != hadUnplugged
            || unpluggedLabel() != oldUnpluggedLabel) {
            emit countChanged();
        }
        return;
    }
    for (std::size_t i = 0; i < fresh.size(); ++i) {
        if (fresh[i] == d->rows[i])
            continue;
        d->rows[i] = std::move(fresh[i]);
        emit dataChanged(index(int(i)), index(int(i)));
    }
    if (hasUnplugged() != hadUnplugged || unpluggedLabel() != oldUnpluggedLabel)
        emit countChanged();
}

} // namespace accio::ui
