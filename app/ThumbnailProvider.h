#pragma once

// QML image provider "image://thumbs/<entryId>/<mtimeMs>/<size>" (F-023). It asks the library for
// the path of the entry on the GUI thread (without blocking any thread) and then the thumbnail
// service for the picture.

#include "accio/thumbs/ThumbnailService.h"
#include "accio/ui/LibraryController.h"

#include <QQuickAsyncImageProvider>

class ThumbnailProvider final : public QQuickAsyncImageProvider
{
public:
    /// Both objects must outlive the QML engine that owns this provider.
    ThumbnailProvider(accio::ui::LibraryController *library, accio::thumbs::ThumbnailService *thumbs);

    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &requestedSize) override;

private:
    accio::ui::LibraryController *m_library;
    accio::thumbs::ThumbnailService *m_thumbs;
};
