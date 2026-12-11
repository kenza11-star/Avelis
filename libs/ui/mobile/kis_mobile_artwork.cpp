/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "kis_mobile_artwork.h"

#include <QBuffer>
#include <QImageReader>
#include <KoStore.h>

#include <memory>

QImage KisMobileArtwork::readPreview(const QString &path)
{
    constexpr qint64 maxPreviewBytes = 2 * 1024 * 1024;
    std::unique_ptr<KoStore> store(KoStore::createStore(path, KoStore::Read));
    if (!store || store->bad()) return {};
    const QString modern = QStringLiteral("Thumbnails/thumbnail.png");
    const QString legacy = QStringLiteral("preview.png");
    if (!store->open(store->hasFile(modern) ? modern : legacy)) return {};
    if (store->size() <= 0 || store->size() > maxPreviewBytes) return {};
    QByteArray bytes = store->read(store->size());
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "png");
    const QSize size = reader.size();
    if (size.isEmpty() || size.width() > 1024 || size.height() > 1024) return {};
    reader.setScaledSize(size.scaled({240, 240}, Qt::KeepAspectRatio));
    return reader.read();
}

