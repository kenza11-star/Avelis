/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "kis_mobile_brush_sheet.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPainter>
#include <QPushButton>
#include <QSet>
#include <QScroller>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <KConfigGroup>
#include <KSharedConfig>
#include <KisResourceTypes.h>
#include <KisTagFilterResourceProxyModel.h>
#include <KisTagModel.h>
#include <kis_paintop_preset.h>
#include <kactioncollection.h>
#include <klocalizedstring.h>

#include "KisViewManager.h"
#include "kis_action.h"
#include "kis_action_manager.h"
#include "kis_canvas_resource_provider.h"
#include "kis_config.h"
#include "kis_mobile_widgets.h"
#include "kis_paintop_box.h"
#include "widgets/KisBrushStrokePreviewCache.h"

namespace
{
constexpr int NameRole = Qt::UserRole + KisAbstractResourceModel::Name;
constexpr int IdRole = Qt::UserRole + KisAbstractResourceModel::Id;
constexpr int FilenameRole = Qt::UserRole + KisAbstractResourceModel::Filename;

class StrokeRows final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return {180, 62};
    }

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const override
    {
        p->save();
        p->setClipRect(opt.rect);
        const bool selected = opt.state & QStyle::State_Selected;
        p->fillRect(opt.rect, opt.palette.color(selected ? QPalette::Highlight : QPalette::Base));
        const QRect row = opt.rect.adjusted(8, 4, -8, -4);
        const QRect preview = QRect(row.right() - row.width() / 2, row.top(), row.width() / 2, row.height());
        const int id = index.data(IdRole).toInt();
        if (id >= 0 && !preview.isEmpty()) {
            const QImage stroke = KisBrushStrokePreviewCache::instance()->getPreview(id, preview.size(), p->device()->devicePixelRatioF());
            if (!stroke.isNull()) p->drawImage(preview, stroke);
        }

        const QRect name = row.adjusted(0, 0, -preview.width() - 8, 0);
        p->setPen(opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text));
        p->drawText(name, Qt::AlignVCenter | Qt::AlignLeading,
                    opt.fontMetrics.elidedText(index.data(NameRole).toString(), Qt::ElideRight, name.width()));
        p->setPen(opt.palette.color(QPalette::Mid));
        p->drawLine(opt.rect.bottomLeft(), opt.rect.bottomRight());
        p->restore();
    }
};
}

class KisMobileBrushSheet::Presets : public KisTagFilterResourceProxyModel
{
public:
    explicit Presets(QObject *parent) : KisTagFilterResourceProxyModel(ResourceType::PaintOpPresets, parent)
    {
        setResourceFilter(KisAbstractResourceFilterInterface::ShowActiveResources);
    }

    void restrictTo(const QStringList &files, bool enabled)
    {
        m_files = QSet<QString>(files.cbegin(), files.cend());
        m_restricted = enabled;
        invalidateFilter();
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override
    {
        return (!m_restricted || m_files.contains(sourceModel()->index(row, 0, parent).data(FilenameRole).toString()))
            && KisTagFilterResourceProxyModel::filterAcceptsRow(row, parent);
    }

private:
    QSet<QString> m_files;
    bool m_restricted = false;
};

KisMobileBrushSheet::KisMobileBrushSheet(KisViewManager *viewManager, QWidget *parent)
    : QWidget(parent)
    , m_presets(new Presets(this))
    , m_list(new QListView(this))
    , m_category(new QComboBox(this))
    , m_smoothing(new QComboBox(this))
    , m_favorite(new QPushButton(this))
    , m_flow(new KisMobileSliderRow(i18n("Flow"), this))
{
    const KConfigGroup config(KSharedConfig::openConfig(), "AvelisMobileBrushes");
    m_favorites = config.readEntry("Favorites", QStringList());
    m_recent = config.readEntry("Recent", QStringList());

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto *search = new QLineEdit(this);
    search->setPlaceholderText(i18n("Search brushes"));
    search->setAccessibleName(i18n("Search brushes"));
    search->setMinimumHeight(44);
    layout->addWidget(search);
    connect(search, &QLineEdit::textChanged, m_presets, &KisTagFilterResourceProxyModel::setSearchText);

    m_category->addItems({i18n("All brushes"), i18n("Favorites"), i18n("Recently used")});
    KisTagModel tags(ResourceType::PaintOpPresets);
    for (int i = 0; i < tags.rowCount(); ++i) {
        const KisTagSP tag = tags.tagForIndex(tags.index(i, 0));
        if (tag && tag->id() >= 0 && tag->active()) {
            m_category->addItem(tag->name(), QVariant::fromValue(tag));
        }
    }
    m_category->setMinimumHeight(44);
    m_favorite->setMinimumHeight(44);
    auto *filters = new QHBoxLayout;
    filters->addWidget(m_category, 1);
    filters->addWidget(m_favorite);
    layout->addLayout(filters);
    connect(m_category, qOverload<int>(&QComboBox::currentIndexChanged), this, &KisMobileBrushSheet::selectCategory);
    connect(m_favorite, &QPushButton::clicked, this, [this] {
        const QString filename = m_list->currentIndex().data(FilenameRole).toString();
        if (filename.isEmpty()) return;
        if (!m_favorites.removeAll(filename)) m_favorites.append(filename);
        KSharedConfig::openConfig()->group("AvelisMobileBrushes").writeEntry("Favorites", m_favorites);
        selectCategory();
        updateFavoriteButton();
    });

    m_list->setModel(m_presets);
    m_list->setItemDelegate(new StrokeRows(m_list));
    m_list->setUniformItemSizes(true);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    QScroller::grabGesture(m_list->viewport(), QScroller::TouchGesture);
    layout->addWidget(m_list, 1);
    connect(KisBrushStrokePreviewCache::instance(), &KisBrushStrokePreviewCache::sigPreviewReady,
            m_list, [this] { if (isVisible()) m_list->viewport()->update(); });
    connect(m_list->selectionModel(), &QItemSelectionModel::currentChanged, this, &KisMobileBrushSheet::updateFavoriteButton);
    auto *apply = new QPushButton(i18n("Use brush"), this);
    apply->setMinimumHeight(44);
    layout->addWidget(apply);
    const auto updateApply = [this, apply] { apply->setEnabled(m_list->currentIndex().isValid()); };
    connect(m_list->selectionModel(), &QItemSelectionModel::currentChanged, this, updateApply);
    connect(apply, &QPushButton::clicked, this, [this, viewManager] {
        const QModelIndex index = m_list->currentIndex();
        if (!index.isValid()) return;
        KoResourceSP preset = m_presets->resourceForIndex(index);
        if (!preset) return;
        if (viewManager) {
            if (QAction *brush = viewManager->actionCollection()->action(QStringLiteral("KritaShape/KisToolBrush"))) {
                brush->trigger();
            }
        }
        if (m_paintOpBox) {
            m_paintOpBox->resourceSelected(preset);
        } else if (m_provider) {
            m_provider->setPaintOpPreset(preset.dynamicCast<KisPaintOpPreset>());
        }
        const QString filename = index.data(FilenameRole).toString();
        m_recent.removeAll(filename);
        m_recent.prepend(filename);
        m_recent = m_recent.mid(0, 20);
        KSharedConfig::openConfig()->group("AvelisMobileBrushes").writeEntry("Recent", m_recent);
        Q_EMIT finished();
    });
    updateApply();

    m_flow->setRange(0, 100, 100);
    layout->addWidget(m_flow);
    connect(m_flow, &KisMobileSliderRow::valueChanged, this, [this](qreal value) {
        if (m_provider) m_provider->setFlow(value / 100.0);
    });
    auto *smoothingRow = new QHBoxLayout;
    smoothingRow->addWidget(new QLabel(i18n("Stroke smoothing"), this));
    m_smoothing->setMinimumHeight(44);
    smoothingRow->addWidget(m_smoothing, 1);
    const QStringList actions {QStringLiteral("set_no_brush_smoothing"), QStringLiteral("set_simple_brush_smoothing"),
        QStringLiteral("set_weighted_brush_smoothing"), QStringLiteral("set_stabilizer_brush_smoothing"),
        QStringLiteral("set_pixel_perfect_smoothing")};
    for (int mode = 0; mode < actions.size(); ++mode) {
        QAction *action = viewManager ? viewManager->actionCollection()->action(actions[mode]) : nullptr;
        if (action) {
            QString label = action->text().remove(QLatin1Char('&'));
            if (label.contains(QLatin1Char(':'))) label = label.section(QLatin1Char(':'), 1).trimmed();
            m_smoothing->addItem(label, QVariant::fromValue(action));
            m_smoothing->setItemData(m_smoothing->count() - 1, mode, Qt::UserRole + 1);
        }
    }
    if (m_smoothing->count() > 0) {
        layout->addLayout(smoothingRow);
        connect(m_smoothing, qOverload<int>(&QComboBox::activated), this, [this](int index) {
            if (auto *action = m_smoothing->itemData(index).value<QAction *>()) action->trigger();
        });
    } else {
        delete smoothingRow->itemAt(0)->widget();
        m_smoothing->hide();
        delete smoothingRow;
    }
    updateFavoriteButton();
}

void KisMobileBrushSheet::setResourceProvider(KisCanvasResourceProvider *provider) { m_provider = provider; }
void KisMobileBrushSheet::setPaintOpBox(KisPaintopBox *paintOpBox) { m_paintOpBox = paintOpBox; }

void KisMobileBrushSheet::selectCategory()
{
    const int category = m_category->currentIndex();
    m_presets->setTagFilter(m_category->currentData().value<KisTagSP>());
    m_presets->restrictTo(category == 1 ? m_favorites : m_recent, category == 1 || category == 2);
}

void KisMobileBrushSheet::updateFavoriteButton()
{
    const QString filename = m_list->currentIndex().data(FilenameRole).toString();
    m_favorite->setEnabled(!filename.isEmpty());
    m_favorite->setText(m_favorites.contains(filename) ? i18n("Unfavorite") : i18n("Favorite"));
}

void KisMobileBrushSheet::aboutToShow()
{
    selectCategory();
    if (m_provider) {
        if (const KisPaintOpPresetSP preset = m_provider->currentPreset()) {
            const QModelIndex index = m_presets->indexForResourceId(preset->resourceId());
            if (index.isValid()) {
                m_list->setCurrentIndex(index);
                m_list->scrollTo(index, QAbstractItemView::PositionAtCenter);
            }
        }
        m_flow->setValue(m_provider->flow() * 100.0);
    }
    const QSignalBlocker block(m_smoothing);
    const int mode = m_smoothing->findData(KisConfig(true).lineSmoothingType(), Qt::UserRole + 1);
    if (mode >= 0) m_smoothing->setCurrentIndex(mode);
    updateFavoriteButton();
}
