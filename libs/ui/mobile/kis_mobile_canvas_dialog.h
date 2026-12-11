/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef KIS_MOBILE_CANVAS_DIALOG_H
#define KIS_MOBILE_CANVAS_DIALOG_H

#include <QDialog>

class KisMainWindow;
class QComboBox;
class QSpinBox;

class KisMobileCanvasDialog : public QDialog
{
public:
    enum Option { Advanced = QDialog::Accepted + 1, NewFolder, Import };
    explicit KisMobileCanvasDialog(KisMainWindow *window);
    bool createDocument();

private:
    QSpinBox *m_width;
    QSpinBox *m_height;
    QSpinBox *m_dpi;
    QComboBox *m_background;
};

#endif
