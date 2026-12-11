/*
 *  SPDX-FileCopyrightText: 2025 KriTap contributors
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef KIS_MOBILE_COLOR_SHEET_H
#define KIS_MOBILE_COLOR_SHEET_H

#include <QColor>
#include <QList>
#include <QPointer>
#include <QWidget>

class KisCanvasResourceProvider;
class KisMobileColorPicker;
class KoColor;

class KisMobileColorSheet : public QWidget
{
    Q_OBJECT
public:
    explicit KisMobileColorSheet(QWidget *parent = nullptr);

    void setResourceProvider(KisCanvasResourceProvider *provider);

Q_SIGNALS:
    void eyedropperRequested();

public Q_SLOTS:
    void aboutToShow();

private Q_SLOTS:
    void slotFgColorChanged(const KoColor &color);
    void slotPickerColorChanged(const QColor &color);
    void slotPickerColorCommitted(const QColor &color);

private:
    void addHistoryColor(const QColor &color);

private:
    QPointer<KisCanvasResourceProvider> m_provider;
    KisMobileColorPicker *m_picker {nullptr};
    QList<QColor> m_history;
    bool m_editBackground = false;
    bool m_blockProviderUpdates {false};
};

#endif /* KIS_MOBILE_COLOR_SHEET_H */
