/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "kis_mobile_gallery.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QHash>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListView>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollBar>
#include <QScroller>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <klocalizedstring.h>
#include <kis_icon.h>
#include <kis_image_config.h>
#include <KConfigGroup>
#include <KSharedConfig>
#include "KisDocument.h"
#include "KisAndroidTraceScope.h"
#include "KisAndroidUtils.h"
#include "KisMainWindow.h"
#include "KisPart.h"
#include "KisRecentFilesManager.h"
#include "KisView.h"
#include "kis_mobile_canvas_dialog.h"
#include "kis_mobile_artwork.h"
#include "kis_mobile_style.h"

#include <algorithm>

namespace
{
enum ItemRole { PathRole = Qt::UserRole + 1, FolderRole, ManagedRole, PreviewKeyRole };

constexpr int MiB = 1024 * 1024;

int thumbnailCacheBudget(int profile)
{
    if (profile == 0) return 6 * MiB;
    if (profile == 1) return 12 * MiB;
    if (profile == 2) return 24 * MiB;
    const int memory = KisImageConfig::totalRAM();
    return memory > 0 && memory < 4096 ? 6 * MiB : 12 * MiB;
}

class GalleryArtworkItem final : public QStandardItem
{
public:
    GalleryArtworkItem(const QIcon &placeholder, const QString &label, QCache<QString, QIcon> &previews)
        : QStandardItem(placeholder, label), m_previews(previews)
    {
    }

    QVariant data(int role) const override
    {
        if (role == Qt::DecorationRole) {
            const QString key = QStandardItem::data(PreviewKeyRole).toString();
            if (const QIcon *preview = m_previews.object(key); preview && !preview->isNull()) {
                return *preview;
            }
        }
        return QStandardItem::data(role);
    }

private:
    QCache<QString, QIcon> &m_previews;
};

QPushButton *button(const QString &label, QWidget *parent)
{
    auto *control = new QPushButton(label, parent);
    control->setMinimumHeight(46);
    control->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    return control;
}
}

KisMobileGallery::KisMobileGallery(KisMainWindow *window)
    : QWidget(window)
    , m_window(window)
    , m_root(QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("Artworks")))
    , m_folder(m_root)
    , m_previews(thumbnailCacheBudget(KSharedConfig::openConfig()->group("AvelisMobileAppearance")
                                                   .readEntry("ThumbnailCacheProfile", -1)))
{
    setObjectName(QStringLiteral("avelisArtworkGallery"));
    m_thumbnailPool.setMaxThreadCount(1);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *header = new QWidget(this);
    header->setObjectName(QStringLiteral("avelisGalleryBar"));
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(10, 4, 10, 4);
    headerLayout->setSpacing(8);
    m_back = button(i18n("Back"), header);
    m_back->setIcon(KisIconUtils::loadIcon("go-previous"));
    connect(m_back, &QPushButton::clicked, this, [this] {
        QDir folder(m_folder);
        if (folder.cdUp() && (folder.absolutePath() == m_root || insideGallery(folder.absolutePath()))) {
            m_folder = folder.absolutePath();
            refresh();
        }
    });
    headerLayout->addWidget(m_back);

    m_title = new QLabel(header);
    m_title->setAlignment(Qt::AlignCenter);
    m_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    QFont titleFont = m_title->font();
    titleFont.setBold(true);
    titleFont.setPointSize(15);
    m_title->setFont(titleFont);
    headerLayout->addWidget(m_title, 1);

    m_select = button(i18n("Select"), header);
    m_select->setCheckable(true);
    connect(m_select, &QPushButton::toggled, this, [this](bool enabled) {
        m_grid->clearSelection();
        m_grid->setSelectionMode(enabled ? QAbstractItemView::MultiSelection : QAbstractItemView::SingleSelection);
        m_select->setText(enabled ? i18n("Done") : i18n("Select"));
        updateSelection();
    });
    headerLayout->addWidget(m_select);
    layout->addWidget(header);

    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(i18n("Search artwork in this folder"));
    m_search->setAccessibleName(i18n("Search artwork"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumHeight(44);
    layout->addWidget(m_search);
    connect(m_search, &QLineEdit::textChanged, this, &KisMobileGallery::filterArtwork);

    m_model = new QStandardItemModel(this);
    m_grid = new QListView(this);
    m_grid->setObjectName(QStringLiteral("avelisGalleryGrid"));
    m_grid->setModel(m_model);
    m_grid->setViewMode(QListView::IconMode);
    m_grid->setResizeMode(QListView::Adjust);
    m_grid->setLayoutMode(QListView::Batched);
    m_grid->setMovement(QListView::Static);
    m_grid->setWrapping(true);
    m_grid->setWordWrap(false);
    m_grid->setTextElideMode(Qt::ElideMiddle);
    m_grid->setUniformItemSizes(true);
    m_grid->setFrameShape(QFrame::NoFrame);
    m_grid->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_grid->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QScroller::grabGesture(m_grid->viewport(), QScroller::TouchGesture);
    connect(m_grid, &QListView::clicked, this, [this](const QModelIndex &index) {
        if (!m_select->isChecked()) open(index);
    });
    connect(m_grid->selectionModel(), &QItemSelectionModel::selectionChanged, this, &KisMobileGallery::updateSelection);
    connect(m_grid->verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
        requestVisiblePreviews();
    });
    layout->addWidget(m_grid, 1);

    m_empty = new QLabel(i18n("Create or import artwork to start your gallery."), this);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setWordWrap(true);
    layout->addWidget(m_empty, 1);

    auto *bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("avelisGalleryBar"));
    auto *controls = new QHBoxLayout(bar);
    controls->setContentsMargins(8, 4, 8, 4);
    controls->setSpacing(6);
    auto *create = button(i18n("New"), bar);
    create->setIcon(KisIconUtils::loadIcon("document-new"));
    auto *import = button(i18n("Import"), bar);
    import->setIcon(KisIconUtils::loadIcon("document-open"));
    auto *more = button(i18n("More"), bar);
    m_edit = button(i18n("Edit"), bar);
    controls->addWidget(create, 1);
    controls->addWidget(import, 1);
    controls->addWidget(more, 1);
    controls->addWidget(m_edit, 1);
    layout->addWidget(bar);
    connect(create, &QPushButton::clicked, this, &KisMobileGallery::openNewCanvas);
    connect(import, &QPushButton::clicked, window, &KisMainWindow::slotImportFile);
    connect(more, &QPushButton::clicked, this, &KisMobileGallery::showActions);
    connect(m_edit, &QPushButton::clicked, this, [this] {
        const auto selected = m_grid->selectionModel()->selectedIndexes();
        if (selected.size() == 1) open(selected.first());
    });

    setStyleSheet(QStringLiteral(
        "#avelisGalleryBar { background: palette(window); }"
        "#avelisGalleryBar QPushButton { padding: 0 7px; }"
        "#avelisGalleryGrid { background: palette(base); padding: 3px; }"
        "#avelisGalleryGrid::item { margin: 4px; border: 1px solid palette(mid); padding: 6px; }"
        "#avelisGalleryGrid::item:selected { border: 2px solid palette(highlight); }"));
}

void KisMobileGallery::paintEvent(QPaintEvent *event)
{
    QWidget::paintEvent(event);
#ifdef Q_OS_ANDROID
    if (!m_loggedFirstPaint) {
        m_loggedFirstPaint = true;
        KisAndroidUtils::logStartupMilestone("Gallery first paint");
    }
#endif
}

void KisMobileGallery::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
}

void KisMobileGallery::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const int columns = width() > 700 ? 3 : 2;
    const int cell = qMax(90, (m_grid->width() - 20) / columns);
    const int previewHeight = qMin(cell - 20, 220);
    m_grid->setGridSize({cell, previewHeight + 48});
    m_grid->setIconSize({cell - 18, previewHeight});
    QTimer::singleShot(0, this, &KisMobileGallery::requestVisiblePreviews);
}

void KisMobileGallery::refresh()
{
    const KisAndroidTraceScope trace("Avelis: refresh gallery metadata");
    if (!QFileInfo::exists(m_folder) && m_folder != m_root) {
        m_folder = m_root;
    }
    QDir folder(m_folder);
    QFileInfoList entries = folder.entryInfoList({QStringLiteral("*.kra"), QStringLiteral("*.KRA")},
                      QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::AllDirs | QDir::NoSymLinks,
                      QDir::DirsFirst | QDir::Name);
    QSet<QString> realPaths;
    QHash<QString, QString> recentTitles;
    for (const QFileInfo &file : entries) realPaths.insert(file.canonicalFilePath());
    if (m_folder == m_root) {
        const auto recent = KisRecentFilesManager::instance()->recentFiles();
        for (const auto &entry : recent) {
            const QString path = entry.m_url.isLocalFile() ? entry.m_url.toLocalFile() : entry.m_url.toString();
            const QFileInfo file(path);
            const bool content = path.startsWith(QLatin1String("content://"));
            if (!file.isFile() && !content) continue;
            const QString title = entry.m_displayName.isEmpty() ? file.fileName() : entry.m_displayName;
            if (QFileInfo(title).suffix().compare(QStringLiteral("kra"), Qt::CaseInsensitive) != 0
                    && file.suffix().compare(QStringLiteral("kra"), Qt::CaseInsensitive) != 0) continue;
            const QString local = file.canonicalFilePath();
            const QString identity = local.isEmpty() ? path : local;
            if (!realPaths.contains(identity) && !insideGallery(identity)) {
                realPaths.insert(identity);
                recentTitles.insert(path, QFileInfo(title).completeBaseName());
                entries.append(file);
            }
        }
    }
    std::stable_sort(entries.begin(), entries.end(), [this](const QFileInfo &a, const QFileInfo &b) {
        if (a.isDir() != b.isDir()) return a.isDir();
        if (m_sort != Name) {
            const QDateTime ta = m_sort == Created && a.birthTime().isValid() ? a.birthTime() : a.lastModified();
            const QDateTime tb = m_sort == Created && b.birthTime().isValid() ? b.birthTime() : b.lastModified();
            if (ta != tb) return ta > tb;
        }
        return QString::localeAwareCompare(a.fileName(), b.fileName()) < 0;
    });

    const QIcon artworkIcon = KisIconUtils::loadIcon("document-new");
    const QIcon folderIcon = KisIconUtils::loadIcon("folder");
    m_model->clear();
    int artworks = 0;
    for (const QFileInfo &file : entries) {
        const bool isFolder = file.isDir();
        const QString path = file.filePath();
        const QString name = isFolder ? file.fileName() : recentTitles.value(path, file.completeBaseName());
        QStandardItem *item = isFolder ? new QStandardItem(folderIcon, name)
                                      : new GalleryArtworkItem(artworkIcon, name, m_previews);
        item->setEditable(false);
        item->setData(path, PathRole);
        item->setData(isFolder, FolderRole);
        item->setData(insideGallery(file.absoluteFilePath()), ManagedRole);
        item->setToolTip(name);
        if (!isFolder) {
            ++artworks;
            if (!path.startsWith(QLatin1String("content://"))) {
                const QString key = QStringLiteral("%1:%2:%3").arg(path)
                                        .arg(file.lastModified().toMSecsSinceEpoch()).arg(file.size());
                item->setData(key, PreviewKeyRole);
            }
        }
        m_model->appendRow(item);
    }
    m_title->setText(m_folder == m_root ? i18n("My Gallery (%1)", artworks)
                                          : i18n("%1 (%2)", folder.dirName(), artworks));
    m_back->setVisible(m_folder != m_root);
    filterArtwork();
}

void KisMobileGallery::filterArtwork()
{
    const QString query = m_search->text().trimmed();
    m_grid->clearSelection();
    int visible = 0;
    for (int row = 0; row < m_model->rowCount(); ++row) {
        const bool matches = m_model->item(row)->text().contains(query, Qt::CaseInsensitive);
        m_grid->setRowHidden(row, !matches);
        if (matches) ++visible;
    }
    m_empty->setText(query.isEmpty() ? i18n("Create or import artwork to start your gallery.")
                                    : i18n("No artwork matches this search."));
    m_grid->setVisible(visible > 0);
    m_empty->setVisible(visible == 0);
    updateSelection();
    QTimer::singleShot(0, this, &KisMobileGallery::requestVisiblePreviews);
}

void KisMobileGallery::requestVisiblePreviews()
{
    if (!m_grid->isVisible() || m_loading.size() >= 4) return;
    const QRect viewport = m_grid->viewport()->rect();
    for (int i = 0; i < m_model->rowCount() && m_loading.size() < 4; ++i) {
        const QModelIndex index = m_model->index(i, 0);
        if (!viewport.intersects(m_grid->visualRect(index))) continue;
        const QString key = index.data(PreviewKeyRole).toString();
        if (key.isEmpty() || m_previews.contains(key) || m_loading.contains(key)) continue;
        const QString path = index.data(PathRole).toString();
        m_loading.insert(key);
        auto *watcher = new QFutureWatcher<QImage>(this);
        connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, key] {
            QImage image = watcher->result();
            watcher->deleteLater();
            m_loading.remove(key);
            const QIcon preview = image.isNull() ? QIcon() : QIcon(QPixmap::fromImage(image));
            m_previews.insert(key, new QIcon(preview), qMax(1, int(image.sizeInBytes())));
            if (!image.isNull()) m_grid->viewport()->update();
            requestVisiblePreviews();
        });
        watcher->setFuture(QtConcurrent::run(&m_thumbnailPool, [path] { return KisMobileArtwork::readPreview(path); }));
    }
}

void KisMobileGallery::open(const QModelIndex &index)
{
    const QString path = index.data(PathRole).toString();
    if (path.isEmpty()) return;
    if (index.data(FolderRole).toBool()) {
        if (insideGallery(path)) {
            m_folder = path;
            refresh();
        }
    } else {
        const auto documents = KisPart::instance()->documents();
        for (KisDocument *document : documents) {
            if (document->path() == path) {
                m_window->showWelcomeScreen(false);
                m_window->showDocument(document);
                return;
            }
        }
        m_window->openDocument(path, KisMainWindow::None);
    }
}

void KisMobileGallery::openNewCanvas()
{
    KisMobileCanvasDialog dialog(m_window);
    switch (dialog.exec()) {
    case QDialog::Accepted:
        dialog.createDocument();
        break;
    case KisMobileCanvasDialog::Advanced:
        m_window->slotFileNewDesktop();
        break;
    case KisMobileCanvasDialog::NewFolder:
        newFolder();
        break;
    case KisMobileCanvasDialog::Import:
        m_window->slotImportFile();
        break;
    }
}

bool KisMobileGallery::insideGallery(const QString &path) const
{
    const QString real = QFileInfo(path).canonicalFilePath();
    const QString base = QFileInfo(m_root).canonicalFilePath();
    return !base.isEmpty() && real.startsWith(base + QLatin1Char('/'));
}

QString KisMobileGallery::requestName(const QString &title, const QString &initial)
{
    bool accepted = false;
    const QString name = QInputDialog::getText(this, title, i18n("Name"),
           QLineEdit::Normal, initial, &accepted).trimmed();
    if (!accepted || name.isEmpty()) return {};
    if (name.startsWith(QLatin1Char('.')) || name.contains(QLatin1Char('/')) ||
            name.contains(QLatin1Char('\\')) || name.contains(QChar::Null)) {
        QMessageBox::warning(this, i18n("Invalid name"), i18n("Choose a name without path separators or a leading period."));
        return {};
    }
    return name;
}

void KisMobileGallery::newFolder()
{
    const QString name = requestName(i18n("New folder"));
    if (name.isEmpty()) return;
    if (!QDir().mkpath(m_folder) || !QDir(m_folder).mkdir(name)) {
        QMessageBox::warning(this, i18n("Could not create folder"), i18n("Check whether the name is already in use."));
    }
    refresh();
}

void KisMobileGallery::saveArtwork(KisDocument *document)
{
    if (!document) return;
    if (!document->path().isEmpty() && !document->isRecovered()) {
        m_window->saveDocument(document, false, false);
        return;
    }
    const QString name = requestName(i18n("Save to My Gallery"), i18n("Untitled"));
    if (name.isEmpty()) return;
    const QString path = QDir(m_folder).filePath(name + QStringLiteral(".kra"));
    if (!QDir().mkpath(m_folder) || QFileInfo::exists(path)) {
        QMessageBox::warning(this, i18n("Could not save artwork"), i18n("Check whether the name is already in use."));
        return;
    }
    m_window->saveDocument(document, true, false, false, path);
}

void KisMobileGallery::updateSelection()
{
    m_edit->setEnabled(m_grid->selectionModel()->selectedIndexes().size() == 1);
}

void KisMobileGallery::showActions()
{
    const QModelIndexList selected = m_grid->selectionModel()->selectedIndexes();
    const QModelIndex first = selected.value(0);
    const QString path = first.data(PathRole).toString();
    const bool oneArtwork = selected.size() == 1 && !first.data(FolderRole).toBool();
    const bool managed = first.data(ManagedRole).toBool();
    const auto documents = KisPart::instance()->documents();
    auto isOpen = [&](const QString &candidate) {
        return std::any_of(documents.cbegin(), documents.cend(), [&](KisDocument *doc) { return doc->path() == candidate; });
    };
    const bool canDelete = !selected.isEmpty() && std::all_of(selected.cbegin(), selected.cend(), [&](const QModelIndex &index) {
        return index.data(ManagedRole).toBool() && !index.data(FolderRole).toBool() && !isOpen(index.data(PathRole).toString());
    });

    QMenu menu(this);
    QAction *folder = menu.addAction(i18n("New folder"));
    QAction *light = menu.addAction(i18n("Light appearance"));
    light->setCheckable(true);
    light->setChecked(KisMobileStyle::lightTheme());
    auto *left = menu.addAction(i18n("Left-handed editor"));
    left->setCheckable(true);
    left->setChecked(KSharedConfig::openConfig()->group("AvelisMobileAppearance").readEntry("LeftHanded", false));
    connect(left, &QAction::toggled, this, [](bool checked) {
        KSharedConfig::openConfig()->group("AvelisMobileAppearance").writeEntry("LeftHanded", checked);
    });
    auto *cacheMenu = menu.addMenu(i18n("Thumbnail memory"));
    const int profile = KSharedConfig::openConfig()->group("AvelisMobileAppearance")
                                .readEntry("ThumbnailCacheProfile", -1);
    const QStringList profiles {i18n("Automatic"), i18n("Light"), i18n("Balanced"), i18n("Large cache")};
    for (int i = 0; i < profiles.size(); ++i) {
        auto *choice = cacheMenu->addAction(profiles[i]);
        choice->setCheckable(true);
        choice->setChecked(profile == i - 1);
        connect(choice, &QAction::triggered, this, [this, i] {
            KSharedConfig::openConfig()->group("AvelisMobileAppearance").writeEntry("ThumbnailCacheProfile", i - 1);
            m_previews.setMaxCost(thumbnailCacheBudget(i - 1));
            m_grid->viewport()->update();
            requestVisiblePreviews();
        });
    }
    QMenu *sort = menu.addMenu(i18n("Sort by"));
    QAction *modified = sort->addAction(i18n("Modified date"));
    QAction *created = sort->addAction(i18n("Creation date"));
    QAction *alphabetical = sort->addAction(i18n("Name"));
    menu.addSeparator();
    QAction *info = menu.addAction(i18n("Artwork information"));
    QAction *rename = menu.addAction(i18n("Rename"));
    QAction *copy = menu.addAction(i18n("Duplicate"));
    QAction *exportFile = menu.addAction(i18n("Open and export"));
#ifdef Q_OS_ANDROID
    QAction *share = menu.addAction(i18n("Share artwork"));
    share->setEnabled(oneArtwork && (managed || path.startsWith(QLatin1String("content://"))));
#endif
    QAction *move = menu.addAction(i18n("Move to folder"));
    move->setEnabled(canDelete);
    QAction *erase = menu.addAction(i18n("Delete selected artwork"));
    info->setEnabled(oneArtwork);
    rename->setEnabled(oneArtwork && managed && !isOpen(path));
    copy->setEnabled(oneArtwork);
    exportFile->setEnabled(oneArtwork);
    erase->setEnabled(canDelete);
    const QAction *action = menu.exec(mapToGlobal(QPoint(width() / 2, height() - 52)));
    if (!action) return;
    if (action == light) {
        KisMobileStyle::setLightTheme(light->isChecked());
        return;
    }
    if (action == folder) {
        newFolder();
        return;
    }
    if (action == modified || action == created || action == alphabetical) {
        m_sort = action == modified ? Modified : action == created ? Created : Name;
    } else if (action == info) {
        const QFileInfo file(path);
        QMessageBox::information(this, i18n("Artwork information"),
               i18n("%1\n%2 KiB\nModified %3", file.fileName(), (file.size() + 1023) / 1024,
                    QLocale().toString(file.lastModified(), QLocale::ShortFormat)));
    } else if (action == rename || action == copy) {
        const QFileInfo file(path);
        const QString initial = action == rename ? file.completeBaseName() : i18n("%1 copy", file.completeBaseName());
        const QString name = requestName(action->text(), initial);
        if (name.isEmpty()) return;
        const QString destination = QDir(m_folder).filePath(name + QStringLiteral(".kra"));
        if (destination == path) return;
        const bool ok = QDir().mkpath(m_folder) && (action == rename ? QFile::rename(path, destination) : QFile::copy(path, destination));
        if (!ok) {
            QMessageBox::warning(this, i18n("Could not update artwork"), i18n("Check whether the name is already in use."));
        } else if (action == rename) {
            KisRecentFilesManager::instance()->remove(QUrl::fromLocalFile(path));
        }
    } else if (action == exportFile) {
        open(first);
        if (m_window->activeView() && m_window->activeView()->document()->path() == path) m_window->slotExportFile();
        return;
#ifdef Q_OS_ANDROID
    } else if (action == share) {
        if (!KisAndroidUtils::shareArtwork(path)) {
            QMessageBox::warning(this, i18n("Artwork unavailable"), i18n("The artwork could not be shared."));
        }
        return;
#endif
    } else if (action == move) {
        const QDir root(m_root);
        QStringList folders {QStringLiteral(".")};
        QDirIterator iterator(m_root, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (iterator.hasNext()) folders.append(root.relativeFilePath(iterator.next()));
        bool accepted = false;
        const QString target = QInputDialog::getItem(this, i18n("Move to folder"), i18n("Gallery folder"),
                                                       folders, 0, false, &accepted);
        if (!accepted) return;
        const QDir destination(root.filePath(target));
        int failures = 0;
        for (const QModelIndex &index : selected) {
            const QString file = index.data(PathRole).toString();
            const QString targetPath = QDir::cleanPath(destination.filePath(QFileInfo(file).fileName()));
            if (file == targetPath) continue;
            if (!insideGallery(file) || !QFile::rename(file, targetPath)) {
                ++failures;
            } else {
                KisRecentFilesManager::instance()->remove(QUrl::fromLocalFile(file));
            }
        }
        if (failures) QMessageBox::warning(this, i18n("Artwork could not be moved"), i18n("Some filenames may already exist in that folder."));
    } else if (action == erase && QMessageBox::question(this, i18n("Delete artwork"),
               i18np("Permanently delete the selected artwork?", "Permanently delete %1 selected artworks?", selected.size()),
               QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes) {
        int failures = 0;
        for (const QModelIndex &index : selected) {
            const QString file = index.data(PathRole).toString();
            if (insideGallery(file) && QFile::remove(file)) {
                KisRecentFilesManager::instance()->remove(QUrl::fromLocalFile(file));
            } else {
                ++failures;
            }
        }
        if (failures) QMessageBox::warning(this, i18n("Artwork could not be deleted"), i18n("Some selected files are still in the gallery."));
    }
    refresh();
}
