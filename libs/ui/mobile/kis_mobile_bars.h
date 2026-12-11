/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef KIS_MOBILE_BARS_H
#define KIS_MOBILE_BARS_H

#include <QWidget>

class KisMobileColorSwatch;
class KisMobileSliderRow;
class QToolButton;
class QHBoxLayout;

class KisMobileTopBar : public QWidget
{
    Q_OBJECT
public:
    explicit KisMobileTopBar(QWidget *parent = nullptr);
    void setLeftHanded(bool enabled);

    QToolButton *menuButton() const { return m_menu; }
    QToolButton *undoButton() const { return m_undo; }
    QToolButton *redoButton() const { return m_redo; }
    QToolButton *selectButton() const { return m_select; }
    QToolButton *panButton() const { return m_pan; }
    QToolButton *rulerButton() const { return m_ruler; }
    QToolButton *referenceButton() const { return m_reference; }

private:
    QHBoxLayout *m_toolbar;
    QToolButton *m_menu;
    QToolButton *m_undo;
    QToolButton *m_redo;
    QToolButton *m_select;
    QToolButton *m_pan;
    QToolButton *m_ruler;
    QToolButton *m_reference;
};

class KisMobileBottomBar : public QWidget
{
    Q_OBJECT
public:
    explicit KisMobileBottomBar(QWidget *parent = nullptr);
    void setLeftHanded(bool enabled);

    QToolButton *toolGridButton() const { return m_tools; }
    QToolButton *brushButton() const { return m_brush; }
    QToolButton *eraserButton() const { return m_eraser; }
    QToolButton *layersButton() const { return m_layers; }
    QToolButton *saveButton() const { return m_save; }
    QToolButton *galleryButton() const { return m_gallery; }
    KisMobileColorSwatch *colorSwatch() const { return m_color; }

    KisMobileSliderRow *brushSizeSlider() const { return m_size; }
    KisMobileSliderRow *brushOpacitySlider() const { return m_opacity; }

private:
    QHBoxLayout *m_toolbar;
    QToolButton *m_tools;
    QToolButton *m_brush;
    QToolButton *m_eraser;
    QToolButton *m_layers;
    QToolButton *m_save;
    QToolButton *m_gallery;
    KisMobileColorSwatch *m_color;
    KisMobileSliderRow *m_size;
    KisMobileSliderRow *m_opacity;
};

#endif
