#pragma once

// Thumbnails of image files (F-023; D48 scaled decode, D49 thread pool, D50 memory cache,
// D51 saved cache).

#include <QImage>
#include <QString>

#include <cstdint>
#include <functional>
#include <memory>

namespace accio::thumbs {

/// Which thumbnail is wanted. A thumbnail is reused only while path, mtimeMs, size and edge are equal.
struct ThumbRequest {
    QString path;             ///< absolute path of the image file
    std::int64_t mtimeMs = 0; ///< last write time from the index
    std::int64_t size = 0;    ///< file size in bytes from the index
    int edge = 128;           ///< longest side of the thumbnail in pixels (16 to 1024)
};

struct ThumbStats {
    std::int64_t memoryBytes = 0; ///< bytes held by the memory cache
    std::int64_t memoryCount = 0;
    std::int64_t diskBytes = 0;   ///< bytes of image data in the saved cache
    std::int64_t decoded = 0;     ///< thumbnails made from the image file since start
    std::int64_t diskHits = 0;    ///< thumbnails read from the saved cache since start
    std::int64_t memoryHits = 0;
    std::int64_t failed = 0;      ///< files that gave no thumbnail
};

/// Makes thumbnails on its own worker threads and keeps them in two caches.
/// Every function may be called from any thread. Image files are only read, never changed.
class ThumbnailService {
public:
    struct Options {
        /// File of the saved cache (a SQLite database of AccioDesk). Empty: no saved cache.
        QString cacheFile;
        int threads = 2;                                    ///< worker threads, 1 to 8 (D49)
        std::int64_t memoryLimitBytes = 32ll * 1024 * 1024; ///< D50; values below 1 MB mean 1 MB
        std::int64_t diskLimitBytes = 500ll * 1024 * 1024;  ///< saved cache size limit
        std::int64_t maxPixels = 100ll * 1000 * 1000;       ///< larger images are refused (D48)
    };

    /// Called once per request, on a worker thread, with the thumbnail or a null image.
    using Callback = std::function<void(const QImage &image)>;

    explicit ThumbnailService(Options options);
    /// Cancels waiting requests (their callbacks are not called) and waits for running ones.
    ~ThumbnailService();

    ThumbnailService(const ThumbnailService &) = delete;
    ThumbnailService &operator=(const ThumbnailService &) = delete;

    /// The thumbnail if it is in the memory cache, else a null image. Never blocks on disk.
    QImage cached(const ThumbRequest &request);

    /// Asks for a thumbnail. Returns a ticket (never 0) for cancel().
    std::uint64_t request(const ThumbRequest &request, Callback callback);

    /// Drops a request that has not started yet; its callback is then never called.
    /// A request that already runs finishes and calls its callback. Unknown tickets are ignored.
    void cancel(std::uint64_t ticket);

    /// Blocks until no request is waiting or running (for tests and shutdown).
    void waitForIdle();

    ThumbStats stats();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace accio::thumbs
