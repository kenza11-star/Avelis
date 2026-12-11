/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "kis_mobile_bars.h"

#include "kis_mobile_style.h"
#include "kis_mobile_widgets.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QToolButton>
#include <QVBoxLayout>

#include <kis_icon.h>
#include <klocalizedstring.h>

namespace
{
QToolButton *addIcon(QHBoxLayout *layout, const QString &name, const char *icon)
{
    auto *button = KisMobileStyle::createIconButton(layout->parentWidget(), name, 44, 22);
    button->setAccessibleName(name);
    button->setIcon(KisIconUtils::loadIcon(icon));
    layout->addWidget(button);
    return button;
}

QFrame *rule(QWidget *parent)
{
    auto *line = new QFrame(parent);
    line->setObjectName(QStringLiteral("avelisWorkspaceRule"));
    line->setFixedHeight(1);
    return line;
}

void styleBar(QWidget *bar)
{
    bar->setAutoFillBackground(true);
    bar->setStyleSheet(KisMobileStyle::rootStyleSheet() + QStringLiteral(
        "QFrame#avelisWorkspaceRule { background: palette(mid); }"
        "QToolButton { padding: 1px; border-radius: 5px; background: transparent; }"));
}
}

KisMobileTopBar::KisMobileTopBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("avelisEditorTop"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *toolbar = new QHBoxLayout;
    m_toolbar = toolbar;
    toolbar->setContentsMargins(3, 2, 3, 2);
    toolbar->setSpacing(0);
    layout->addLayout(toolbar);
    m_undo = addIcon(toolbar, i18n("Undo"), "edit-undo");
    m_redo = addIcon(toolbar, i18n("Redo"), "edit-redo");
    toolbar->addStretch();
    m_select = addIcon(toolbar, i18n("Selection"), "tool_rect_selection");
    m_pan = addIcon(toolbar, i18n("Pan canvas"), "tool_pan");
    m_ruler = addIcon(toolbar, i18n("Drawing assistants"), "krita_tool_assistant");
    m_reference = addIcon(toolbar, i18n("Reference images"), "krita_tool_reference_images");
    toolbar->addStretch();
    m_menu = addIcon(toolbar, i18n("Editor menu"), "application-menu");

    layout->addWidget(rule(this));
    styleBar(this);
}

KisMobileBottomBar::KisMobileBottomBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("avelisEditorBottom"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(rule(this));

    auto *size = new KisMobileSliderRow(i18n("Size"), this);
    auto *opacity = new KisMobileSliderRow(i18n("Opacity"), this);
    m_size = size;
    m_opacity = opacity;
    size->setRange(1, 1000);
    opacity->setRange(0, 100);
    size->showStepButtons();
    opacity->showStepButtons();
    layout->addWidget(size);
    layout->addWidget(opacity);
    layout->addWidget(rule(this));

    auto *toolbar = new QHBoxLayout;
    m_toolbar = toolbar;
    toolbar->setContentsMargins(3, 2, 3, 2);
    toolbar->setSpacing(0);
    layout->addLayout(toolbar);
    toolbar->addStretch();
    m_eraser = addIcon(toolbar, i18n("Eraser"), "draw-eraser");
    m_eraser->setCheckable(true);
    m_brush = addIcon(toolbar, i18n("Brushes"), "krita_tool_brush");
    m_tools = addIcon(toolbar, i18n("Tools"), "view-grid");
    m_color = new KisMobileColorSwatch(this);
    m_color->setFixedSize(44, 44);
    m_color->setToolTip(i18n("Color"));
    m_color->setAccessibleName(i18n("Color"));
    toolbar->addWidget(m_color);
    m_layers = addIcon(toolbar, i18n("Layers"), "paintLayer");
    m_save = addIcon(toolbar, i18n("Save artwork"), "document-save");
    m_gallery = addIcon(toolbar, i18n("Return to gallery"), "go-previous");
    toolbar->addStretch();
    styleBar(this);
}

void KisMobileTopBar::setLeftHanded(bool enabled)
{
    m_toolbar->setDirection(enabled ? QBoxLayout::RightToLeft : QBoxLayout::LeftToRight);
}

void KisMobileBottomBar::setLeftHanded(bool enabled)
{
    m_toolbar->setDirection(enabled ? QBoxLayout::RightToLeft : QBoxLayout::LeftToRight);
}
