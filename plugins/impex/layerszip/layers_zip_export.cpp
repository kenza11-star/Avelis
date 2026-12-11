/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <KPluginFactory>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <quazip.h>
#include <quazipfile.h>
#include <quazipnewinfo.h>
#include <KisDocument.h>
#include <KisImportExportFilter.h>
#include <kis_group_layer.h>
#include <kis_image.h>
#include <kis_layer.h>
#include <kis_paint_device.h>
#include <kis_png_converter.h>

class LayerZipExport final : public KisImportExportFilter
{
    Q_OBJECT
public:
    LayerZipExport(QObject *parent, const QVariantList &) : KisImportExportFilter(parent) {}

    KisImportExportErrorCode convert(KisDocument *document, QIODevice *destination,
                                    KisPropertiesConfigurationSP) override
    {
        KisImageSP image = document->savingImage();
        if (!image) return ImportExportCodes::InternalError;
        QuaZip archive(destination);
        archive.setAutoClose(false);
        archive.setZip64Enabled(true);
        if (!archive.open(QuaZip::mdCreate)) return ImportExportCodes::CannotCreateFile;

        QJsonArray nodes;
        int next = 0;
        const auto result = writeChildren(image, image->root(), 0, archive, nodes, next);
        if (!result.isOk()) return result;

        const QJsonObject manifest {
            {QStringLiteral("version"), 1},
            {QStringLiteral("width"), image->width()},
            {QStringLiteral("height"), image->height()},
            {QStringLiteral("xDpi"), image->xRes() * 72},
            {QStringLiteral("yDpi"), image->yRes() * 72},
            {QStringLiteral("nodes"), nodes}
        };
        const QByteArray json = QJsonDocument(manifest).toJson();
        QuaZipFile metadata(&archive);
        if (!metadata.open(QIODevice::WriteOnly, QuaZipNewInfo(QStringLiteral("layers.json")))) {
            return ImportExportCodes::ErrorWhileWriting;
        }
        const bool written = metadata.write(json) == json.size();
        metadata.close();
        if (!written || metadata.getZipError() != 0) return ImportExportCodes::ErrorWhileWriting;
        archive.close();
        if (archive.getZipError() != 0) return ImportExportCodes::ErrorWhileWriting;
        setProgress(100);
        return ImportExportCodes::OK;
    }

private:
    KisImportExportErrorCode writeChildren(KisImageSP &image, KisNodeSP parent, int parentId,
            QuaZip &archive, QJsonArray &nodes, int &next)
    {
        for (KisNodeSP node = parent->firstChild(); node; node = node->nextSibling()) {
            const int id = ++next;
            QJsonObject entry {
                {QStringLiteral("id"), id},
                {QStringLiteral("parent"), parentId},
                {QStringLiteral("name"), node->name()},
                {QStringLiteral("type"), QString::fromLatin1(node->metaObject()->className())},
                {QStringLiteral("visible"), node->visible()},
                {QStringLiteral("opacity"), static_cast<int>(node->opacity())},
                {QStringLiteral("blendMode"), node->compositeOpId()}
            };
            if (qobject_cast<KisLayer *>(node.data()) && !qobject_cast<KisGroupLayer *>(node.data())) {
                if (const KisPaintDeviceSP projection = node->projection()) {
                    QString safe = node->name().left(48);
                    safe.replace(QRegularExpression(QStringLiteral("[^a-zA-Z0-9_-]+")), QStringLiteral("-"));
                    const QString path = QStringLiteral("layers/%1-%2.png").arg(id, 4, 10, QLatin1Char('0')).arg(safe);
                    QuaZipFile stream(&archive);
                    if (!stream.open(QIODevice::WriteOnly, QuaZipNewInfo(path), nullptr, 0, 0, 0)) {
                        return ImportExportCodes::ErrorWhileWriting;
                    }
                    KisPNGOptions options;
                    options.alpha = true;
                    options.tryToSaveAsIndexed = false;
                    options.compression = 3;
                    KisPNGConverter png(nullptr, true);
                    const auto status = png.buildFile(&stream, image->bounds(), image->xRes(), image->yRes(),
                            projection, image->beginAnnotations(), image->endAnnotations(), options, nullptr);
                    stream.close();
                    if (!status.isOk()) return status;
                    if (stream.getZipError() != 0) return ImportExportCodes::ErrorWhileWriting;
                    entry.insert(QStringLiteral("png"), path);
                }
            }
            nodes.append(entry);
            const auto childStatus = writeChildren(image, node, id, archive, nodes, next);
            if (!childStatus.isOk()) return childStatus;
        }
        return ImportExportCodes::OK;
    }
};

K_PLUGIN_FACTORY_WITH_JSON(LayerZipFactory, "layers_zip_export.json", registerPlugin<LayerZipExport>();)

#include "layers_zip_export.moc"
