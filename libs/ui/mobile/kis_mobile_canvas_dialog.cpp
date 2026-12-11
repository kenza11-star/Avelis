/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "kis_mobile_canvas_dialog.h"

#include <QComboBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWindow>

#include <KConfigGroup>
#include <KSharedConfig>
#include <KoColor.h>
#include <KoColorSpaceRegistry.h>
#include <klocalizedstring.h>

#include "KisDocument.h"
#include "KisMainWindow.h"
#include "KisPart.h"
#include "kis_config.h"
#include "kis_mobile_widgets.h"
#include <kis_icon.h>

namespace
{
constexpr int MaxDimension = 32768;

QPushButton *row(const QString &label, QWidget *parent)
{
    auto *button = new QPushButton(label, parent);
    button->setMinimumHeight(48);
    button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    button->setStyleSheet(QStringLiteral("text-align: left; padding: 6px 12px;"));
    return button;
}
}

KisMobileCanvasDialog::KisMobileCanvasDialog(KisMainWindow *window)
    : QDialog(window)
{
    setWindowTitle(i18n("New artwork"));
    setWindowFlags(windowFlags() | Qt::FramelessWindowHint);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 8, 12, 8);
    auto *header = new QHBoxLayout;
    auto *title = new QLabel(i18n("New artwork"), this);
    QFont font = title->font();
    font.setBold(true);
    font.setPointSize(16);
    title->setFont(font);
    auto *close = new QPushButton(i18n("Cancel"), this);
    close->setMinimumHeight(44);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    header->addWidget(title, 1);
    header->addWidget(close);
    layout->addLayout(header);

    auto *scroll = new KisMobileScrollArea(this);
    auto *content = new QWidget;
    auto *choices = new QVBoxLayout(content);
    choices->setContentsMargins(0, 0, 0, 0);
    choices->setSpacing(4);
    auto addAction = [&](const QString &label, const char *icon, Option option) {
        auto *button = row(label, content);
        button->setIcon(KisIconUtils::loadIcon(icon));
        choices->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, option] { done(option); });
    };
    addAction(i18n("New folder"), "folder-new", NewFolder);
    addAction(i18n("Import artwork"), "document-open", Import);

    auto *form = new QFormLayout;
    auto addSizeField = [&](const QString &label, int low, int high, int value) {
        auto *field = new QSpinBox(content);
        field->setRange(low, high);
        field->setValue(value);
        field->setMinimumHeight(44);
        form->addRow(label, field);
        return field;
    };
    m_width = addSizeField(i18n("Width (px)"), 1, MaxDimension, 2048);
    m_height = addSizeField(i18n("Height (px)"), 1, MaxDimension, 2048);
    m_dpi = addSizeField(i18n("DPI"), 1, 2400, 300);
    m_background = new QComboBox(content);
    m_background->addItems({i18n("White"), i18n("Transparent")});
    m_background->setMinimumHeight(44);
    form->addRow(i18n("Background"), m_background);

    auto *estimate = new QLabel(content);
    estimate->setWordWrap(true);
    auto updateEstimate = [=]() {
        const qint64 bytes = qint64(m_width->value()) * m_height->value() * 4;
        const qint64 mib = (bytes + 1048575) / 1048576;
        estimate->setText(mib >= 64
            ? i18n("Large canvas. One RGBA pixel buffer is about %1 MiB. Layers and undo can use more.", mib)
            : i18n("One RGBA pixel buffer is about %1 MiB.", mib));
    };
    connect(m_width, qOverload<int>(&QSpinBox::valueChanged), this, updateEstimate);
    connect(m_height, qOverload<int>(&QSpinBox::valueChanged), this, updateEstimate);
    updateEstimate();

    auto addPreset = [&](const QString &name, QSize size, int dpi) {
        auto *button = row(i18nc("Canvas preset and pixel dimensions", "%1  ·  %2 × %3",
                                name, size.width(), size.height()), content);
        button->setIcon(KisIconUtils::loadIcon("document-new"));
        choices->addWidget(button);
        connect(button, &QPushButton::clicked, this, [=]() {
            m_width->setValue(size.width());
            m_height->setValue(size.height());
            m_dpi->setValue(dpi);
            // Keep confirmation visible and show a large-canvas estimate before allocation.
            scroll->ensureWidgetVisible(m_width);
        });
    };

    choices->addWidget(new QLabel(i18n("Canvas settings"), content));
    choices->addLayout(form);
    choices->addWidget(estimate);
    choices->addWidget(new QLabel(i18n("Canvas sizes"), content));
    const QScreen *screen = window->windowHandle() ? window->windowHandle()->screen() : QGuiApplication::primaryScreen();
    if (screen) {
        addPreset(i18n("Screen"), screen->size() * screen->devicePixelRatio(), 96);
    }
    addPreset(i18n("Square"), {2048, 2048}, 300);
    addPreset(i18n("Portrait 3:4"), {1536, 2048}, 300);
    addPreset(i18n("Portrait 9:16"), {1080, 1920}, 300);
    addPreset(i18n("Landscape 16:9"), {1920, 1080}, 300);
    addPreset(i18n("Vertical comic"), {690, 4096}, 150);
    addPreset(i18n("Manga"), {2894, 4093}, 350);
    addPreset(i18n("A4"), {2480, 3508}, 300);
    addPreset(i18n("A5"), {1748, 2480}, 300);

    const KConfigGroup config(KSharedConfig::openConfig(), "AvelisMobileCanvas");
    const QStringList sizes = config.readEntry("RecentSizes", QStringList());
    for (const QString &entry : sizes) {
        const QStringList parts = entry.split(QLatin1Char('x'));
        if (parts.size() == 3) {
            const QSize size(parts[0].toInt(), parts[1].toInt());
            const int dpi = parts[2].toInt();
            if (!size.isEmpty() && size.width() <= MaxDimension && size.height() <= MaxDimension && dpi > 0) {
                addPreset(i18n("Recent"), size, dpi);
            }
        }
    }

    addAction(i18n("Templates and advanced settings"), "configure", Advanced);
    scroll->setWidget(content);
    layout->addWidget(scroll, 1);

    auto *create = new QPushButton(i18n("Create canvas"), this);
    create->setMinimumHeight(48);
    create->setDefault(true);
    connect(create, &QPushButton::clicked, this, &QDialog::accept);
    layout->addWidget(create);

    const QSize available = window->contentsRect().size();
    resize(qMin(available.width(), 540), qMin(available.height(), 700));
    scroll->setMinimumSize(0, 72);
}

bool KisMobileCanvasDialog::createDocument()
{
    const auto *space = KoColorSpaceRegistry::instance()->rgb8();
    const int width = m_width->value();
    const int height = m_height->value();
    const int dpi = m_dpi->value();
    const bool transparent = m_background->currentIndex() == 1;
    const KoColor background(QColor(255, 255, 255, transparent ? 0 : 255), space);
    KisPart *part = KisPart::instance();
    KisDocument *document = part->createDocument();
    const auto style = transparent ? KisConfig::CANVAS_COLOR : KisConfig::RASTER_LAYER;
    if (!document->newImage(i18n("Unnamed"), width, height, space, background, style,
                            transparent ? 1 : 2, QString(), dpi / 72.0)) {
        delete document;
        return false;
    }
    part->startCustomDocument(document);

    KConfigGroup config(KSharedConfig::openConfig(), "AvelisMobileCanvas");
    QStringList recent = config.readEntry("RecentSizes", QStringList());
    const QString value = QStringLiteral("%1x%2x%3").arg(width).arg(height).arg(dpi);
    recent.removeAll(value);
    recent.prepend(value);
    config.writeEntry("RecentSizes", recent.mid(0, 3));
    return true;
}
