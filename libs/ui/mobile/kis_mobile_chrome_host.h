/*
 *  SPDX-FileCopyrightText: 2025 KriTap contributors
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef KIS_MOBILE_CHROME_HOST_H
#define KIS_MOBILE_CHROME_HOST_H

#include <QPointer>
#include <QObject>

class KisMainWindow;
class KisMobileBottomBar;
class KisMobileScrim;
class KisMobileSheet;
class KisMobileTopBar;
class QToolButton;
class QWidget;

/**
 * Lays out the editor bars and document surface. Temporary panels are hosted
 * in a sheet that leaves the editor's layout intact.
 */
class KisMobileChromeHost : public QObject
{
    Q_OBJECT
public:
    explicit KisMobileChromeHost(KisMainWindow *window, QObject *parent = nullptr);
    ~KisMobileChromeHost() override;

    KisMobileTopBar *topBar() const;
    KisMobileBottomBar *bottomBar() const;

    /// Show the sheet (a translucent scrim covers the canvas while it is open)
    void showSheetContent(QWidget *content, const QString &title);
    void hideSheet();
    bool sheetVisible() const;

    /// hide all chrome (immersive drawing mode), the restore button stays
    void setBarsVisible(bool visible);
    bool barsVisible() const;
    void setEditorActive(bool active);

    void relayout();

Q_SIGNALS:
    void barsVisibilityChanged(bool visible);
    void sheetClosed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void placeWidget(QWidget *widget, const QRect &geometry) const;
    QRect sheetGeometry() const;
    void updateChromeVisibility();

private:
    QPointer<KisMainWindow> m_window;
    QPointer<QWidget> m_centralWidget;
    QWidget *m_container {nullptr};
    bool m_useSeparateWindows {false};

    KisMobileTopBar *m_topBar {nullptr};
    KisMobileBottomBar *m_bottomBar {nullptr};
    KisMobileScrim *m_scrim {nullptr};
    KisMobileSheet *m_sheet {nullptr};
    QToolButton *m_restoreButton {nullptr};

    bool m_barsVisible {true};
    bool m_editorActive {false};
    bool m_sheetOpen {false};
};

#endif /* KIS_MOBILE_CHROME_HOST_H */
