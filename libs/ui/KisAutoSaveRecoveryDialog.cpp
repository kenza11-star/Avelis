/*
 * SPDX-FileCopyrightText: 2012 Boudewijn Rempt <boud@valdyas.org>
 * SPDX-License-Identifier: LGPL-2.0-or-later
 */
#include "KisAutoSaveRecoveryDialog.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QScroller>
#include <QStandardPaths>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <kis_icon.h>
#include <klocalizedstring.h>
#include "mobile/kis_mobile_artwork.h"

namespace
{
enum Role { Filename = Qt::UserRole, Modified, Requested };

class RecoveryRows : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return {180, 66};
    }

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const override
    {
        QStyleOptionViewItem row(opt);
        initStyleOption(&row, index);
        row.features &= ~QStyleOptionViewItem::HasDisplay;
        row.decorationSize = QSize(44, 44);
        const QStyle *style = row.widget->style();
        style->drawControl(QStyle::CE_ItemViewItem, &row, p, row.widget);
        QRect decoration = style->subElementRect(QStyle::SE_ItemViewItemDecoration, &row, row.widget);
        const QRect text = opt.rect.adjusted(decoration.width() + 28, 6, -8, -6);
        p->save();
        p->setClipRect(opt.rect);
        p->setPen(opt.palette.color(QPalette::Text));
        p->drawText(text.adjusted(0, 0, 0, -text.height() / 2), Qt::AlignLeading | Qt::AlignVCenter,
                    opt.fontMetrics.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideMiddle, text.width()));
        p->setPen(opt.palette.color(QPalette::PlaceholderText));
        p->drawText(text.adjusted(0, text.height() / 2, 0, 0), Qt::AlignLeading | Qt::AlignVCenter,
                    opt.fontMetrics.elidedText(index.data(Modified).toString(), Qt::ElideRight, text.width()));
        p->restore();
    }
};
}

KisAutoSaveRecoveryDialog::KisAutoSaveRecoveryDialog(const QStringList &filenames, QWidget *parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("avelisRecovery"));
    setWindowTitle(i18n("Recover artwork"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 8, 10, 8);
    auto *title = new QLabel(i18n("Recover artwork"), this);
    QFont titleFont = title->font();
    titleFont.setPointSize(16);
    titleFont.setBold(true);
    title->setFont(titleFont);
    layout->addWidget(title);
    auto *description = new QLabel(i18n("Choose the autosaves to open. The rest stay available."), this);
    description->setWordWrap(true);
    layout->addWidget(description);

    m_files = new QListWidget(this);
    m_files->setAccessibleName(i18n("Recoverable artworks"));
    m_files->setItemDelegate(new RecoveryRows(m_files));
    m_files->setIconSize(QSize(44, 44));
    m_files->setUniformItemSizes(true);
    m_files->setSelectionMode(QAbstractItemView::NoSelection);
    m_files->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_files->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    QScroller::grabGesture(m_files->viewport(), QScroller::TouchGesture);
    layout->addWidget(m_files, 1);
    connect(m_files->verticalScrollBar(), &QScrollBar::valueChanged, this, &KisAutoSaveRecoveryDialog::loadVisiblePreviews);

    const QIcon placeholder = KisIconUtils::loadIcon("document-open");
    for (const QString &filename : filenames) {
        const QFileInfo file(filename);
        auto *item = new QListWidgetItem(placeholder, file.fileName(), m_files);
        item->setCheckState(Qt::Checked);
        item->setData(Filename, filename);
        item->setData(Modified, QLocale().toString(file.lastModified(), QLocale::ShortFormat));
    }
    connect(m_files, &QListWidget::itemClicked, this, [this](QListWidgetItem *) {
        m_recover->setEnabled(!recoverableFiles().isEmpty());
    });
    connect(m_files, &QListWidget::itemChanged, this, [this] {
        m_recover->setEnabled(!recoverableFiles().isEmpty());
    });

    m_recover = new QPushButton(i18n("Recover selected"), this);
    m_recover->setMinimumHeight(46);
    m_recover->setDefault(true);
    connect(m_recover, &QPushButton::clicked, this, &QDialog::accept);
    layout->addWidget(m_recover);
    auto *row = new QHBoxLayout;
    auto *cancel = new QPushButton(i18n("Cancel"), this);
    auto *discard = new QPushButton(i18n("Discard all"), this);
    cancel->setMinimumHeight(44);
    discard->setMinimumHeight(44);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(discard, &QPushButton::clicked, this, &KisAutoSaveRecoveryDialog::discardAll);
    row->addWidget(cancel, 1);
    row->addWidget(discard, 1);
    layout->addLayout(row);

    const QSize available = parent ? parent->size() : QGuiApplication::primaryScreen()->availableGeometry().size();
    resize(qMin(available.width(), 500), qMin(available.height(), 560));
    QTimer::singleShot(0, this, &KisAutoSaveRecoveryDialog::loadVisiblePreviews);
}

void KisAutoSaveRecoveryDialog::loadVisiblePreviews()
{
    if (!m_files->isVisible()) return;
    const QRect visible = m_files->viewport()->rect();
    for (int i = 0; i < m_files->count() && m_previewJobs < 2; ++i) {
        QListWidgetItem *item = m_files->item(i);
        if (item->data(Requested).toBool() || !visible.intersects(m_files->visualItemRect(item))) continue;
        item->setData(Requested, true);
        const QString path = item->data(Filename).toString();
        auto *watcher = new QFutureWatcher<QImage>(this);
        ++m_previewJobs;
        connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, item] {
            const auto image = watcher->result();
            watcher->deleteLater();
            --m_previewJobs;
            if (!image.isNull()) item->setIcon(QIcon(QPixmap::fromImage(image)));
            loadVisiblePreviews();
        });
        watcher->setFuture(QtConcurrent::run([path] { return KisMobileArtwork::readPreview(path); }));
    }
}

void KisAutoSaveRecoveryDialog::discardAll()
{
    if (QMessageBox::question(this, i18n("Discard recovery files"),
                              i18n("Permanently discard every autosave in this list?"),
                              QMessageBox::Discard | QMessageBox::Cancel,
                              QMessageBox::Cancel) == QMessageBox::Discard) {
        m_discardAllConfirmed = true;
        accept();
    }
}

QStringList KisAutoSaveRecoveryDialog::recoverableFiles() const
{
    QStringList files;
    for (int i = 0; i < m_files->count(); ++i) {
        const auto *item = m_files->item(i);
        if (item->checkState() == Qt::Checked) files << item->data(Filename).toString();
    }
    return files;
}

QString KisAutoSaveRecoveryDialog::autoSaveLocation()
{
#if defined(Q_OS_WIN)
    return QDir::tempPath();
#elif defined(Q_OS_ANDROID)
    const QString path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation).append("/krita-backup");
    if (!QDir(path).exists()) QDir().mkpath(path);
    return path;
#else
    return QDir::homePath();
#endif
}

#ifdef Q_OS_ANDROID
QString KisAutoSaveRecoveryDialog::legacyAndroidAutoSaveLocation()
{
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation).append("/krita-backup");
}
#endif
