/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef KIS_MOBILE_BRUSH_SHEET_H
#define KIS_MOBILE_BRUSH_SHEET_H

#include <QPointer>
#include <QStringList>
#include <QWidget>

class KisCanvasResourceProvider;
class KisPaintopBox;
class KisViewManager;
class KisMobileSliderRow;
class QListView;
class QPushButton;
class QComboBox;

class KisMobileBrushSheet : public QWidget
{
    Q_OBJECT
public:
    explicit KisMobileBrushSheet(KisViewManager *viewManager, QWidget *parent = nullptr);
    void setResourceProvider(KisCanvasResourceProvider *provider);
    void setPaintOpBox(KisPaintopBox *paintOpBox);
    void aboutToShow();

Q_SIGNALS:
    void finished();

private:
    class Presets;
    void selectCategory();
    void updateFavoriteButton();

    Presets *m_presets;
    QListView *m_list;
    QComboBox *m_category;
    QComboBox *m_smoothing;
    QPushButton *m_favorite;
    KisMobileSliderRow *m_flow;
    QStringList m_favorites;
    QStringList m_recent;
    QPointer<KisCanvasResourceProvider> m_provider;
    QPointer<KisPaintopBox> m_paintOpBox;
};

#endif
