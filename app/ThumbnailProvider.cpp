#include "ThumbnailProvider.h"

#include <QMetaObject>
#include <QQuickTextureFactory>
#include <QStringList>

#include <algorithm>
#include <memory>
#include <mutex>

namespace {

class Response;

/// State shared by the response object, the GUI-thread step and the thumbnail worker.
/// Qt Quick keeps a response alive until its finished() signal; `response` is cleared in the
/// same step that emits the signal, so nobody can touch the object afterwards.
struct Shared {
    std::mutex mutex;
    Response *response = nullptr;
    QImage image;
    bool cancelled = false;
    std::uint64_t ticket = 0;
};

void finish(const std::shared_ptr<Shared> &shared, const QImage &image);

class Response final : public QQuickImageResponse
{
public:
    explicit Response(accio::thumbs::ThumbnailService *thumbs) : m_thumbs(thumbs)
    {
        m_shared->response = this;
    }

    QQuickTextureFactory *textureFactory() const override
    {
        const std::lock_guard<std::mutex> lock(m_shared->mutex);
        return QQuickTextureFactory::textureFactoryForImage(m_shared->image);
    }

    QString errorString() const override
    {
        const std::lock_guard<std::mutex> lock(m_shared->mutex);
        return m_shared->image.isNull() ? QStringLiteral("no thumbnail") : QString();
    }

    void cancel() override
    {
        std::uint64_t ticket = 0;
        {
            const std::lock_guard<std::mutex> lock(m_shared->mutex);
            m_shared->cancelled = true;
            ticket = m_shared->ticket;
        }
        if (ticket != 0)
            m_thumbs->cancel(ticket);
        finish(m_shared, QImage());
    }

    void emitFinished() { emit finished(); }

    std::shared_ptr<Shared> shared() const { return m_shared; }

private:
    accio::thumbs::ThumbnailService *m_thumbs;
    std::shared_ptr<Shared> m_shared = std::make_shared<Shared>();
};

/// Any thread, any number of times; only the first call has an effect.
void finish(const std::shared_ptr<Shared> &shared, const QImage &image)
{
    Response *response = nullptr;
    {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        if (!shared->response)
            return;
        response = shared->response;
        shared->response = nullptr;
        shared->image = image;
    }
    response->emitFinished();
}

/// Thumbnails are kept in a few sizes only, so the caches are shared between views.
int edgeFor(const QSize &requested)
{
    const int wanted = std::max(requested.width(), requested.height());
    if (wanted <= 0)
        return 128;
    for (const int edge : {64, 128, 256, 512}) {
        if (wanted <= edge)
            return edge;
    }
    return 1024;
}

} // namespace

ThumbnailProvider::ThumbnailProvider(accio::ui::LibraryController *library,
                                     accio::thumbs::ThumbnailService *thumbs)
    : m_library(library), m_thumbs(thumbs)
{
}

QQuickImageResponse *ThumbnailProvider::requestImageResponse(const QString &id,
                                                             const QSize &requestedSize)
{
    auto *response = new Response(m_thumbs);
    const std::shared_ptr<Shared> shared = response->shared();

    const QStringList parts = id.split(QLatin1Char('/'));
    bool okId = false, okTime = false, okSize = false;
    const qint64 entryId = parts.value(0).toLongLong(&okId);
    const qint64 mtimeMs = parts.value(1).toLongLong(&okTime);
    const qint64 size = parts.value(2).toLongLong(&okSize);
    const bool valid = parts.size() == 3 && okId && okTime && okSize;
    const int edge = edgeFor(requestedSize);
    accio::ui::LibraryController *library = m_library;
    accio::thumbs::ThumbnailService *thumbs = m_thumbs;

    // The index reader belongs to the GUI thread: look the path up there (queued, so the caller
    // has connected to finished() by then), then hand over to the thumbnail workers. Nothing waits
    // for anything, so this cannot block the window or the shut-down.
    QMetaObject::invokeMethod(
        library,
        [library, shared, thumbs, valid, entryId, mtimeMs, size, edge] {
            {
                const std::lock_guard<std::mutex> lock(shared->mutex);
                if (shared->cancelled)
                    return;
            }
            accio::core::ILibraryReader *reader = valid ? library->reader() : nullptr;
            const std::u16string path = reader ? reader->fullPath(entryId) : std::u16string();
            if (path.empty()) {
                finish(shared, QImage());
                return;
            }
            accio::thumbs::ThumbRequest request;
            request.path = QString::fromUtf16(path.data(), qsizetype(path.size()));
            request.mtimeMs = mtimeMs;
            request.size = size;
            request.edge = edge;
            const std::uint64_t ticket = thumbs->request(
                request, [shared](const QImage &image) { finish(shared, image); });
            const std::lock_guard<std::mutex> lock(shared->mutex);
            shared->ticket = ticket;
        },
        Qt::QueuedConnection);
    return response;
}
