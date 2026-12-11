/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "kis_mobile_color_sheet.h"

#include <QComboBox>
#include <QConicalGradient>
#include <QGridLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QScroller>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTableView>
#include <QVBoxLayout>
#include <QtMath>

#include <KisPaletteModel.h>
#include <KisResourceTypes.h>
#include <KisTagFilterResourceProxyModel.h>
#include <KoColor.h>
#include <klocalizedstring.h>
#include <kis_icon.h>

#include "kis_canvas_resource_provider.h"
#include "kis_mobile_widgets.h"

namespace
{
class ColorWheel final : public QWidget
{
    Q_OBJECT
public:
    explicit ColorWheel(QWidget *parent) : QWidget(parent)
    {
        setAccessibleName(i18n("Hue and saturation"));
        setMinimumSize(102, 102);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setColor(qreal hue, qreal saturation, qreal value)
    {
        m_hue = hue;
        m_saturation = saturation;
        m_value = value;
        update();
    }

Q_SIGNALS:
    void selected(qreal hue, qreal saturation, qreal value, bool committed);

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF ring = ringRect();
        QConicalGradient gradient(ring.center(), 0);
        for (int i = 0; i <= 12; ++i) {
            gradient.setColorAt(i / 12.0, QColor::fromHsvF((i % 12) / 12.0, 1, 1));
        }
        p.setPen(QPen(QBrush(gradient), 16));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(ring);

        const QRectF square = colorRect();
        QLinearGradient saturation(square.topLeft(), square.topRight());
        saturation.setColorAt(0, Qt::white);
        saturation.setColorAt(1, QColor::fromHsvF(m_hue, 1, 1));
        p.fillRect(square, saturation);
        QLinearGradient shade(square.topLeft(), square.bottomLeft());
        shade.setColorAt(0, QColor(0, 0, 0, 0));
        shade.setColorAt(1, Qt::black);
        p.fillRect(square, shade);

        const qreal angle = m_hue * 2 * M_PI;
        const QPointF huePoint = ring.center() + QPointF(qCos(angle), -qSin(angle)) * (ring.width() / 2);
        const QPointF svPoint(square.left() + square.width() * m_saturation,
                              square.top() + square.height() * (1 - m_value));
        for (const QPointF &point : {huePoint, svPoint}) {
            p.setPen(QPen(Qt::black, 4));
            p.drawEllipse(point, 5, 5);
            p.setPen(QPen(Qt::white, 2));
            p.drawEllipse(point, 5, 5);
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) return;
        m_selectHue = !colorRect().contains(event->pos());
        apply(event->localPos(), false);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (event->buttons() & Qt::LeftButton) apply(event->localPos(), false);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton) apply(event->localPos(), true);
    }

private:
    QRectF ringRect() const
    {
        const qreal edge = qMax(1, qMin(qMin(width(), height()), 282) - 22);
        return {(width() - edge) / 2, (height() - edge) / 2, edge, edge};
    }

    QRectF colorRect() const
    {
        const auto ring = ringRect();
        const qreal edge = ring.width() * 0.59;
        return {ring.center().x() - edge / 2, ring.center().y() - edge / 2, edge, edge};
    }

    void apply(const QPointF &point, bool committed)
    {
        if (m_selectHue) {
            const QPointF relative = point - ringRect().center();
            const qreal theta = qAtan2(-relative.y(), relative.x()) / (2 * M_PI);
            m_hue = theta < 0 ? theta + 1 : theta;
        } else {
            const QRectF square = colorRect();
            m_saturation = qBound(0.0, (point.x() - square.left()) / square.width(), 1.0);
            m_value = qBound(0.0, 1 - (point.y() - square.top()) / square.height(), 1.0);
        }
        setColor(m_hue, m_saturation, m_value);
        Q_EMIT selected(m_hue, m_saturation, m_value, committed);
    }

    bool m_selectHue = false;
    qreal m_hue = 0;
    qreal m_saturation = 0;
    qreal m_value = 1;
};

class SwatchDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        if (index.data(KisPaletteModel::IsGroupNameRole).toBool()) {
            QStyledItemDelegate::paint(p, option, index);
        } else if (index.data(KisPaletteModel::CheckSlotRole).toBool()) {
            p->fillRect(option.rect.adjusted(1, 1, -1, -1), index.data(Qt::BackgroundRole).value<QBrush>());
        }
    }
};
}

class KisMobileColorPicker : public QWidget
{
    Q_OBJECT
public:
    explicit KisMobileColorPicker(QWidget *parent) : QWidget(parent)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        m_tabs = new QTabWidget(this);
        m_tabs->setDocumentMode(true);
        layout->addWidget(m_tabs);

        auto *wheelPage = new QWidget(m_tabs);
        m_body = new QBoxLayout(QBoxLayout::TopToBottom, wheelPage);
        m_body->setContentsMargins(0, 4, 0, 0);
        m_body->setSpacing(4);
        m_wheel = new ColorWheel(wheelPage);
        m_body->addWidget(m_wheel, 1);

        auto *channels = new QWidget(wheelPage);
        auto *controls = new QVBoxLayout(channels);
        controls->setContentsMargins(0, 0, 0, 0);
        controls->setSpacing(3);
        auto *previews = new QHBoxLayout;
        m_previous = new KisMobileColorSwatch(channels);
        m_previous->setAccessibleName(i18n("Previous color"));
        m_current = new KisMobileColorSwatch(channels);
        m_current->setAccessibleName(i18n("Current color"));
        m_hex = new QLineEdit(channels);
        m_hex->setAccessibleName(i18n("Hexadecimal color"));
        m_hex->setMaxLength(9);
        previews->addWidget(m_previous);
        previews->addWidget(m_current);
        previews->addWidget(m_hex, 1);
        controls->addLayout(previews);

        auto *values = new QHBoxLayout;
        m_mode = new QComboBox(channels);
        m_mode->addItems({QStringLiteral("RGB"), QStringLiteral("HSV")});
        m_mode->setAccessibleName(i18n("Color channel format"));
        values->addWidget(m_mode);
        for (int i = 0; i < 4; ++i) {
            m_values[i] = new QSpinBox(channels);
            m_values[i]->setButtonSymbols(QAbstractSpinBox::NoButtons);
            m_values[i]->setMinimumWidth(34);
            m_values[i]->setMinimumHeight(42);
            values->addWidget(m_values[i], 1);
            connect(m_values[i], qOverload<int>(&QSpinBox::valueChanged), this, [this] {
                if (m_updating) return;
                const int alpha = m_values[3]->value();
                QColor color = m_mode->currentIndex() == 0
                    ? QColor(m_values[0]->value(), m_values[1]->value(), m_values[2]->value(), alpha)
                    : QColor::fromHsv(m_values[0]->value(), m_values[1]->value(), m_values[2]->value(), alpha);
                setCurrentColor(color, true);
            });
        }
        controls->addLayout(values);

        auto *recent = new QHBoxLayout;
        for (int i = 0; i < 5; ++i) {
            auto *swatch = new KisMobileColorSwatch(channels);
            swatch->setAccessibleName(i18n("Recent color %1", i + 1));
            swatch->hide();
            connect(swatch, &QAbstractButton::clicked, this, [this, swatch] { setCurrentColor(swatch->color(), true); });
            m_history.append(swatch);
            recent->addWidget(swatch);
        }
        recent->addStretch();
        controls->addLayout(recent);
        m_body->addWidget(channels, 0);
        m_tabs->addTab(wheelPage, i18n("Color"));

        auto *palettePage = new QWidget(m_tabs);
        auto *paletteLayout = new QVBoxLayout(palettePage);
        paletteLayout->setContentsMargins(0, 4, 0, 0);
        auto *palettes = new KisTagFilterResourceProxyModel(ResourceType::Palettes, palettePage);
        palettes->setResourceFilter(KisAbstractResourceFilterInterface::ShowActiveResources);
        auto *paletteChoice = new QComboBox(palettePage);
        paletteChoice->setModel(palettes);
        paletteChoice->setModelColumn(KisAbstractResourceModel::Name);
        paletteChoice->setAccessibleName(i18n("Saved palettes"));
        paletteChoice->setMinimumHeight(44);
        paletteLayout->addWidget(paletteChoice);

        auto *grid = new QTableView(palettePage);
        auto *colors = new KisPaletteModel(grid);
        grid->setModel(colors);
        grid->setItemDelegate(new SwatchDelegate(grid));
        grid->horizontalHeader()->hide();
        grid->verticalHeader()->hide();
        grid->horizontalHeader()->setDefaultSectionSize(44);
        grid->verticalHeader()->setDefaultSectionSize(44);
        grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
        grid->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        grid->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        QScroller::grabGesture(grid->viewport(), QScroller::TouchGesture);
        paletteLayout->addWidget(grid, 1);
        m_tabs->addTab(palettePage, i18n("Palettes"));

        auto selectPalette = [=]() {
            if (m_tabs->currentWidget() != palettePage) return;
            const QModelIndex index = palettes->index(paletteChoice->currentIndex(), 0);
            colors->setColorSet(palettes->resourceForIndex(index).dynamicCast<KoColorSet>());
        };
        connect(paletteChoice, qOverload<int>(&QComboBox::currentIndexChanged), this, selectPalette);
        connect(m_tabs, &QTabWidget::currentChanged, this, selectPalette);
        connect(grid, &QTableView::clicked, this, [this, colors](const QModelIndex &index) {
            if (!index.data(KisPaletteModel::IsGroupNameRole).toBool()) {
                const KisSwatch swatch = colors->getSwatch(index);
                if (swatch.isValid()) Q_EMIT paletteColorSelected(swatch.color());
            }
        });

        auto *sample = new QPushButton(i18n("Eyedropper"), this);
        sample->setIcon(KisIconUtils::loadIcon("krita_tool_color_sampler"));
        sample->setMinimumHeight(44);
        layout->addWidget(sample);
        connect(sample, &QPushButton::clicked, this, &KisMobileColorPicker::eyedropperRequested);
        connect(m_mode, qOverload<int>(&QComboBox::currentIndexChanged), this, &KisMobileColorPicker::updateControls);
        connect(m_wheel, &ColorWheel::selected, this, [this](qreal hue, qreal sat, qreal value, bool commit) {
            m_hue = hue;
            m_color = QColor::fromHsvF(hue, sat, value, m_color.alphaF());
            updateControls();
            Q_EMIT colorChanged(m_color);
            if (commit) Q_EMIT colorCommitted(m_color);
        });
        connect(m_previous, &QAbstractButton::clicked, this, [this] { setCurrentColor(m_previous->color(), true); });
        connect(m_hex, &QLineEdit::editingFinished, this, [this] {
            QString value = m_hex->text().trimmed();
            if (!value.startsWith(QLatin1Char('#'))) value.prepend(QLatin1Char('#'));
            QColor color(value);
            if (color.isValid()) {
                if (value.size() != 9) color.setAlpha(m_color.alpha());
                setCurrentColor(color, true);
            } else {
                updateControls();
            }
        });
        setCurrentColor(Qt::black, false);
    }

    void setCurrentColor(const QColor &color, bool notify)
    {
        if (!color.isValid()) return;
        const qreal hue = color.hsvHueF();
        if (hue >= 0) m_hue = hue;
        m_color = color;
        updateControls();
        if (notify) {
            Q_EMIT colorChanged(color);
            Q_EMIT colorCommitted(color);
        }
    }

    void snapshotPrevious()
    {
        m_previous->setColor(m_color);
    }

    void setHistory(const QList<QColor> &colors)
    {
        for (int i = 0; i < m_history.size(); ++i) {
            const int index = colors.size() - i - 1;
            m_history[i]->setVisible(index >= 0);
            if (index >= 0) m_history[i]->setColor(colors[index]);
        }
    }

Q_SIGNALS:
    void colorChanged(const QColor &color);
    void colorCommitted(const QColor &color);
    void paletteColorSelected(const KoColor &color);
    void eyedropperRequested();

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        m_body->setDirection(width() > 440 && height() < 420 ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    }

private:
    void updateControls()
    {
        m_updating = true;
        m_current->setColor(m_color);
        m_wheel->setColor(m_hue, m_color.hsvSaturationF(), m_color.valueF());
        if (!m_hex->hasFocus()) m_hex->setText(m_color.name(QColor::HexRgb));
        const bool rgb = m_mode->currentIndex() == 0;
        const QStringList names = rgb ? QStringList{i18n("Red"), i18n("Green"), i18n("Blue"), i18n("Alpha")}
                                      : QStringList{i18n("Hue"), i18n("Saturation"), i18n("Value"), i18n("Alpha")};
        const QList<int> values = rgb ? QList<int>{m_color.red(), m_color.green(), m_color.blue(), m_color.alpha()}
                                      : QList<int>{qRound(m_hue * 359), m_color.hsvSaturation(), m_color.value(), m_color.alpha()};
        for (int i = 0; i < 4; ++i) {
            m_values[i]->setRange(0, !rgb && i == 0 ? 359 : 255);
            m_values[i]->setValue(values[i]);
            m_values[i]->setToolTip(names[i]);
            m_values[i]->setAccessibleName(names[i]);
        }
        m_updating = false;
    }

    QColor m_color;
    qreal m_hue = 0;
    bool m_updating = false;
    QTabWidget *m_tabs;
    QBoxLayout *m_body;
    ColorWheel *m_wheel;
    KisMobileColorSwatch *m_previous;
    KisMobileColorSwatch *m_current;
    QLineEdit *m_hex;
    QComboBox *m_mode;
    QSpinBox *m_values[4];
    QList<KisMobileColorSwatch *> m_history;
};

KisMobileColorSheet::KisMobileColorSheet(QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *target = new QComboBox(this);
    target->addItems({i18n("Foreground color"), i18n("Background color")});
    target->setAccessibleName(i18n("Color to edit"));
    target->setMinimumHeight(44);
    layout->addWidget(target);
    m_picker = new KisMobileColorPicker(this);
    layout->addWidget(m_picker);
    connect(target, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
        m_editBackground = index == 1;
        aboutToShow();
    });
    connect(m_picker, &KisMobileColorPicker::colorChanged, this, &KisMobileColorSheet::slotPickerColorChanged);
    connect(m_picker, &KisMobileColorPicker::colorCommitted, this, &KisMobileColorSheet::slotPickerColorCommitted);
    connect(m_picker, &KisMobileColorPicker::eyedropperRequested, this, &KisMobileColorSheet::eyedropperRequested);
    connect(m_picker, &KisMobileColorPicker::paletteColorSelected, this, [this](const KoColor &color) {
        if (m_provider) {
            if (m_editBackground) m_provider->setBGColor(color);
            else m_provider->setFGColor(color);
            addHistoryColor(color.toQColor());
        }
    });
}

void KisMobileColorSheet::setResourceProvider(KisCanvasResourceProvider *provider)
{
    if (m_provider) disconnect(m_provider, nullptr, this, nullptr);
    m_provider = provider;
    if (!m_provider) return;
    connect(m_provider, &KisCanvasResourceProvider::sigFGColorChanged, this, [this](const KoColor &color) {
        if (!m_editBackground) slotFgColorChanged(color);
    });
    connect(m_provider, &KisCanvasResourceProvider::sigBGColorChanged, this, [this](const KoColor &color) {
        if (m_editBackground) slotFgColorChanged(color);
    });
    connect(m_provider, &KisCanvasResourceProvider::sigFGColorUsed, this, [this](const KoColor &color) {
        addHistoryColor(color.toQColor());
    });
    slotFgColorChanged(m_editBackground ? m_provider->bgColor() : m_provider->fgColor());
}

void KisMobileColorSheet::aboutToShow()
{
    if (m_provider) slotFgColorChanged(m_editBackground ? m_provider->bgColor() : m_provider->fgColor());
    m_picker->snapshotPrevious();
}

void KisMobileColorSheet::slotFgColorChanged(const KoColor &color)
{
    if (!m_blockProviderUpdates) m_picker->setCurrentColor(color.toQColor(), false);
}

void KisMobileColorSheet::slotPickerColorChanged(const QColor &color)
{
    if (!m_provider) return;
    KoColor value = m_editBackground ? m_provider->bgColor() : m_provider->fgColor();
    value.fromQColor(color);
    m_blockProviderUpdates = true;
    if (m_editBackground) m_provider->setBGColor(value);
    else m_provider->setFGColor(value);
    m_blockProviderUpdates = false;
}

void KisMobileColorSheet::slotPickerColorCommitted(const QColor &color)
{
    addHistoryColor(color);
}

void KisMobileColorSheet::addHistoryColor(const QColor &color)
{
    m_history.removeAll(color);
    m_history.append(color);
    while (m_history.size() > 10) m_history.removeFirst();
    m_picker->setHistory(m_history);
}

#include "kis_mobile_color_sheet.moc"
