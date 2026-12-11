/*
 *  SPDX-FileCopyrightText: 2025 KriTap contributors
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "kis_mobile_ui_manager.h"

#include "kis_mobile_bars.h"
#include "kis_mobile_brush_sheet.h"
#include "kis_mobile_chrome_host.h"
#include "kis_mobile_color_sheet.h"
#include "kis_mobile_gallery.h"
#include "kis_mobile_layers_sheet.h"
#include "kis_mobile_sheets.h"
#include "kis_mobile_style.h"
#include "kis_mobile_widgets.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QDockWidget>
#include <QEvent>
#include <QLayout>
#include <QKeyEvent>
#include <QMenuBar>
#include <QMdiArea>
#include <QScreen>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTabBar>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

#include <KoColor.h>
#include <kis_action.h>
#include <kis_paintop_preset.h>
#include <klocalizedstring.h>

#include "KisMainWindow.h"
#include "KisPart.h"
#include "KisViewManager.h"
#include "KisView.h"
#include "canvas/kis_canvas_controller.h"
#include <kactioncollection.h>
#include "kis_action_manager.h"
#include "kis_canvas_resource_provider.h"
#include "kis_config.h"

KisMobileUiManager::KisMobileUiManager(QObject *parent)
    : QObject(parent)
{
}

KisMobileUiManager *KisMobileUiManager::instance()
{
    static KisMobileUiManager *s_instance = new KisMobileUiManager(QCoreApplication::instance());
    return s_instance;
}

bool KisMobileUiManager::shouldUseMobileUi()
{
    if (qEnvironmentVariableIsSet("KRITA_MOBILE_UI")) {
        return qEnvironmentVariableIntValue("KRITA_MOBILE_UI") != 0;
    }

    KisConfig cfg(true);
    return cfg.mobileUiEnabled();
}

void KisMobileUiManager::install(KisMainWindow *window)
{
    if (m_installed) return;

    if (!window) {
        window = m_window;
    }
    if (!window) return;

    m_window = window;
    m_installed = true;

    hideDesktopChrome();

    // make the canvas the window: no desktop margins around the central widget
    if (QLayout *layout = m_window->layout()) {
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
    }

    // dialogs and remaining desktop widgets follow the phone theme
    KisMobileStyle::applyApplicationTheme();

    // keep every popup window on the screen and finger-scrollable
    if (QCoreApplication::instance()) {
        QCoreApplication::instance()->installEventFilter(this);
    }

    m_gallery = new KisMobileGallery(window);
    window->setMobileGallery(m_gallery);
    m_chromeHost = new KisMobileChromeHost(window, this);
    m_chromeHost->setEditorActive(!window->isShowingWelcomeScreen());
    connect(window, &KisMainWindow::welcomeScreenVisibilityChanged, m_chromeHost,
            [chrome = m_chromeHost](bool visible) { chrome->setEditorActive(!visible); });
    wireChrome();

    connect(m_chromeHost, &KisMobileChromeHost::sheetClosed,
            this, &KisMobileUiManager::restoreDockerContent);

    KisViewManager *viewManager = window->viewManager();
    if (viewManager) {
        connect(viewManager, &KisViewManager::viewChanged,
                this, &KisMobileUiManager::slotViewChanged);

        if (KisAction *fullScreenAction = viewManager->actionManager()->actionByName("fullscreen")) {
            connect(fullScreenAction, &QAction::toggled,
                    this, &KisMobileUiManager::slotRehideDesktopChrome);
        }

        if (KisPart *part = KisPart::instance()) {
            connect(part, &KisPart::documentClosed,
                    this, [this](const QString &) { slotViewChanged(); });
        }
    }

    slotViewChanged();
}

void KisMobileUiManager::uninstall(KisMainWindow *closingWindow)
{
    if (!m_installed || (closingWindow && closingWindow != m_window)) return;

    if (QCoreApplication::instance()) {
        QCoreApplication::instance()->removeEventFilter(this);
    }

    restoreDockerContent();

    if (m_chromeHost) {
        m_chromeHost->hideSheet();
        delete m_chromeHost;
        m_chromeHost = nullptr;
    }

    destroySheets();
    if (m_window && m_gallery && !closingWindow) {
        for (KisView *view : m_window->findChildren<KisView *>()) {
            auto *canvas = view->canvasController();
            canvas->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
            canvas->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        }
        m_window->setMobileGallery(nullptr);
        delete m_gallery.data();
    }
    m_gallery = nullptr;

    if (m_provider) {
        disconnect(m_provider, nullptr, this, nullptr);
        m_provider = nullptr;
    }

    showDesktopChrome();
    KisMobileStyle::restoreApplicationTheme();

    m_installed = false;
}

bool KisMobileUiManager::isInstalled() const
{
    return m_installed;
}

bool KisMobileUiManager::openNewCanvas(KisMainWindow *window)
{
    if (window != m_window || !m_gallery) return false;
    m_gallery->openNewCanvas();
    return true;
}

KisMobileChromeHost *KisMobileUiManager::chromeHost() const
{
    return m_chromeHost;
}

void KisMobileUiManager::setMobileUiEnabled(bool enabled)
{
    KisConfig cfg(false);
    cfg.setMobileUiEnabled(enabled);

    if (enabled && !m_installed) {
        install(m_window);
    } else if (!enabled && m_installed) {
        uninstall();
    }
}

/******************************************************************/
/* desktop chrome handling                                        */
/******************************************************************/

void KisMobileUiManager::hideDesktopChrome()
{
    if (!m_window) return;

    rememberAndHide(m_window->menuBar());

    const QList<QToolBar *> toolBars = m_window->findChildren<QToolBar *>();
    for (QWidget *toolBar : toolBars) {
        rememberAndHide(toolBar);
    }

    const auto dockWidgets = m_window->dockWidgets();
    for (QWidget *dockWidget : dockWidgets) {
        rememberAndHide(dockWidget);
    }

    rememberAndHide(m_window->statusBar());
    for (auto *bar : m_window->findChildren<QTabBar *>()) {
        if (qobject_cast<QMdiArea *>(bar->parentWidget())) rememberAndHide(bar);
    }
}

void KisMobileUiManager::showDesktopChrome()
{
    const QHash<QWidget *, bool> widgets = m_desktopChrome;
    m_desktopChrome.clear();

    for (auto it = widgets.constBegin(); it != widgets.constEnd(); ++it) {
        QWidget *widget = it.key();
        if (!widget) continue;
        widget->removeEventFilter(this);
        if (QDockWidget *dock = qobject_cast<QDockWidget *>(widget)) {
            disconnect(dock->toggleViewAction(), nullptr, this, nullptr);
        }
        widget->setVisible(it.value());
    }
}

void KisMobileUiManager::rememberAndHide(QWidget *widget)
{
    if (!widget) return;

    if (!m_desktopChrome.contains(widget)) {
        m_desktopChrome.insert(widget, widget->isVisible());
        connect(widget, &QObject::destroyed, this, [this, widget] { m_desktopChrome.remove(widget); });
        widget->installEventFilter(this);
        if (QDockWidget *dock = qobject_cast<QDockWidget *>(widget)) {
            connect(dock->toggleViewAction(), &QAction::triggered, this, [this, dock]() {
                presentDockerInSheet(dock);
            });
        }
    }
    widget->hide();
}

bool KisMobileUiManager::eventFilter(QObject *watched, QEvent *event)
{
    if (m_installed && m_chromeHost && m_chromeHost->sheetVisible() && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(event)->key();
        if (key == Qt::Key_Back || key == Qt::Key_Escape) {
            if (!QApplication::activeModalWidget() && !QApplication::activePopupWidget()) {
                m_chromeHost->hideSheet();
                return true;
            }
        }
    }
    if (!m_installed || event->type() != QEvent::Show) {
        return QObject::eventFilter(watched, event);
    }

    QWidget *widget = qobject_cast<QWidget *>(watched);
    if (!widget) return QObject::eventFilter(watched, event);

    if (!m_desktopChrome.contains(widget) && m_window && m_window->isAncestorOf(widget)
            && qobject_cast<QTabBar *>(widget) && qobject_cast<QMdiArea *>(widget->parentWidget())) {
        rememberAndHide(widget);
        return true;
    }

    // Desktop chrome must never come back while the mobile UI owns the window:
    // Krita actions (canvas-only mode, view changes, …) try to re-show it.
    if (m_desktopChrome.contains(widget)) {
        widget->hide();
        return true;
    }

    // Popup windows: dialogs own the screen, tool windows clamp inside it.
    const Qt::WindowType type = widget->windowType();
    if (widget->isWindow() && !widget->property("kisMobileChrome").toBool()
        && (type == Qt::Dialog || type == Qt::Tool)) {
        fitPopupWindowToScreen(widget);
    }

    return QObject::eventFilter(watched, event);
}

void KisMobileUiManager::fitPopupWindowToScreen(QWidget *window)
{
    if (!window) return;

    QScreen *screen = window->screen();
    const QRect avail = screen ? screen->availableGeometry() : QRect();
    if (!avail.isValid()) return;

    // everything shown as a popup must be scrollable with a finger
    KisMobileTouch::enableTouchScrolling(window);

    const bool isDialog = window->windowType() == Qt::Dialog;
    const QSize target = isDialog
            ? avail.size() - QSize(16, 16)
            : window->size().boundedTo(avail.size() - QSize(8, 8));

    // Regardless of the fixed/minimum size the window was created with: the
    // screen size wins.  setFixedSize() first lifts whatever constraint the
    // widget was born with and then pins it, so its layout can never grow the
    // window out of the screen afterwards.
    window->setMinimumSize(0, 0);
    window->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    window->setFixedSize(target);

    QPoint pos = isDialog
            ? QPoint(avail.x() + 8, avail.y() + 8)
            : avail.center() - QPoint(target.width() / 2, target.height() / 2);
    pos.setX(qBound(avail.left(), pos.x(), avail.right() - target.width()));
    pos.setY(qBound(avail.top(), pos.y(), avail.bottom() - target.height()));
    window->move(pos);
}

void KisMobileUiManager::presentDockerInSheet(QDockWidget *dock)
{
    if (!dock || !m_chromeHost) return;

    restoreDockerContent();

    QWidget *content = dock->widget();
    if (!content) return;

    m_sheetDocker = dock;
    m_sheetDockerContent = content;

    const QString title = dock->windowTitle().isEmpty()
            ? i18n("Tool window") : dock->windowTitle();
    m_chromeHost->showSheetContent(content, title);
}

void KisMobileUiManager::restoreDockerContent()
{
    if (m_sheetDocker && m_sheetDockerContent) {
        m_sheetDocker->setWidget(m_sheetDockerContent);
        if (QAction *toggle = m_sheetDocker->toggleViewAction()) {
            QSignalBlocker blocker(toggle);
            toggle->setChecked(false);
        }
        m_sheetDocker->hide();
    }
    m_sheetDocker = nullptr;
    m_sheetDockerContent = nullptr;
}

void KisMobileUiManager::slotRehideDesktopChrome()
{
    // action-driven chrome changes (e.g. canvas-only mode) may re-show
    // the desktop widgets, so hide them again on the next event
    QTimer::singleShot(0, this, [this]() {
        hideDesktopChrome();
        if (m_chromeHost) {
            m_chromeHost->relayout();
        }
    });
}

/******************************************************************/
/* sheets                                                         */
/******************************************************************/

void KisMobileUiManager::destroySheets()
{
    delete m_toolsSheet.data();
    delete m_brushSheet.data();
    delete m_colorSheet.data();
    delete m_layersSheet.data();
    delete m_moreSheet.data();

    m_toolsSheet = nullptr;
    m_brushSheet = nullptr;
    m_colorSheet = nullptr;
    m_layersSheet = nullptr;
    m_moreSheet = nullptr;
}

void KisMobileUiManager::openSheet(QWidget *content, const QString &title)
{
    if (!m_chromeHost || !content) return;
    restoreDockerContent();
    m_chromeHost->showSheetContent(content, title);
}

void KisMobileUiManager::slotOpenToolsSheet()
{
    if (!m_toolsSheet) {
        m_toolsSheet = new KisMobileToolsSheet(m_window->viewManager());
        connect(m_toolsSheet, &KisMobileToolsSheet::finished,
                m_chromeHost, &KisMobileChromeHost::hideSheet);
    }
    openSheet(m_toolsSheet, i18n("Tools"));
}

void KisMobileUiManager::slotOpenBrushSheet()
{
    if (!m_brushSheet) {
        m_brushSheet = new KisMobileBrushSheet(m_window->viewManager());
        m_brushSheet->setResourceProvider(m_provider);
        m_brushSheet->setPaintOpBox(m_window->viewManager()->paintOpBox());
        connect(m_brushSheet, &KisMobileBrushSheet::finished,
                m_chromeHost, &KisMobileChromeHost::hideSheet);
    }
    m_brushSheet->aboutToShow();
    openSheet(m_brushSheet, i18n("Brushes"));
}

void KisMobileUiManager::slotOpenColorSheet()
{
    if (!m_colorSheet) {
        m_colorSheet = new KisMobileColorSheet();
        m_colorSheet->setResourceProvider(m_provider);
        connect(m_colorSheet, &KisMobileColorSheet::eyedropperRequested, this, [this] {
            KisViewManager *view = m_window->viewManager();
            if (QAction *action = view->actionCollection()->action(QStringLiteral("KritaSelected/KisToolColorSampler"))) {
                m_chromeHost->hideSheet();
                action->trigger();
            }
        });
    }
    m_colorSheet->aboutToShow();
    openSheet(m_colorSheet, i18n("Color"));
}

void KisMobileUiManager::slotOpenLayersSheet()
{
    if (!m_layersSheet) {
        m_layersSheet = new KisMobileLayersSheet();
        KisViewManager *viewManager = m_window->viewManager();
        m_layersSheet->setViewManager(viewManager);
        m_layersSheet->setCanvas(viewManager->canvasBase());
        connect(m_layersSheet, &KisMobileLayersSheet::dismissRequested, m_chromeHost, &KisMobileChromeHost::hideSheet);
    }
    m_layersSheet->aboutToShow();
    openSheet(m_layersSheet, i18n("Layers"));
}

void KisMobileUiManager::slotOpenMoreSheet()
{
    if (!m_moreSheet) {
        m_moreSheet = new KisMobileMoreSheet(m_window->viewManager());
        connect(m_moreSheet, &KisMobileMoreSheet::finished,
                m_chromeHost, &KisMobileChromeHost::hideSheet);
        connect(m_moreSheet, &KisMobileMoreSheet::hideUiRequested, m_chromeHost, [this]() {
            m_chromeHost->hideSheet();
            m_chromeHost->setBarsVisible(false);
        });
    }
    openSheet(m_moreSheet, i18n("Menu"));
}

/******************************************************************/
/* chrome wiring                                                  */
/******************************************************************/

void KisMobileUiManager::wireChrome()
{
    if (!m_chromeHost) return;

    KisViewManager *viewManager = m_window ? m_window->viewManager() : nullptr;
    KisKActionCollection *actionCollection = viewManager ? viewManager->actionCollection() : nullptr;
    KisActionManager *actionManager = viewManager ? viewManager->actionManager() : nullptr;

    KisMobileTopBar *topBar = m_chromeHost->topBar();
    KisMobileBottomBar *bottomBar = m_chromeHost->bottomBar();

    auto findAction = [actionCollection, actionManager](const QString &name) -> QAction * {
        if (actionCollection) {
            if (QAction *action = actionCollection->action(name)) {
                return action;
            }
        }
        return actionManager ? actionManager->actionByName(name) : nullptr;
    };

    if (QAction *undo = findAction("edit_undo")) {
        topBar->undoButton()->setDefaultAction(undo);
    }
    if (QAction *redo = findAction("edit_redo")) {
        topBar->redoButton()->setDefaultAction(redo);
    }
    auto bindTool = [&](QToolButton *button, const char *id) {
        if (QAction *action = findAction(QLatin1String(id))) {
            button->setDefaultAction(action);
        } else {
            button->hide();
        }
    };
    bindTool(topBar->selectButton(), "KisToolSelectRectangular");
    bindTool(topBar->panButton(), "PanTool");
    bindTool(topBar->rulerButton(), "KisAssistantTool");
    bindTool(topBar->referenceButton(), "ToolReferenceImages");
    if (QAction *eraser = findAction("eraser_preset_action")) {
        QToolButton *button = bottomBar->eraserButton();
        button->setDefaultAction(eraser);
        const auto shortLabel = [button]() { button->setText(i18n("Eraser")); };
        connect(eraser, &QAction::changed, button, shortLabel);
        shortLabel();
    }

    connect(topBar->menuButton(), &QAbstractButton::clicked,
            this, &KisMobileUiManager::slotOpenMoreSheet);
    connect(bottomBar->toolGridButton(), &QAbstractButton::clicked,
            this, &KisMobileUiManager::slotOpenToolsSheet);
    connect(bottomBar->brushButton(), &QAbstractButton::clicked,
            this, &KisMobileUiManager::slotOpenBrushSheet);
    connect(bottomBar->layersButton(), &QAbstractButton::clicked,
            this, &KisMobileUiManager::slotOpenLayersSheet);
    connect(bottomBar->colorSwatch(), &QAbstractButton::clicked,
            this, &KisMobileUiManager::slotOpenColorSheet);
    connect(bottomBar->saveButton(), &QAbstractButton::clicked, this, [this]() {
        if (m_gallery && m_window && m_window->activeView()) {
            m_gallery->saveArtwork(m_window->activeView()->document());
        }
    });
    connect(bottomBar->galleryButton(), &QAbstractButton::clicked,
            m_window, &KisMainWindow::returnToMobileGallery);

    connect(bottomBar->brushSizeSlider(), &KisMobileSliderRow::valueChanged,
            this, &KisMobileUiManager::slotBrushSizeChanged);
    connect(bottomBar->brushOpacitySlider(), &KisMobileSliderRow::valueChanged,
            this, &KisMobileUiManager::slotBrushOpacityChanged);
}

/******************************************************************/
/* state tracking                                                 */
/******************************************************************/

void KisMobileUiManager::slotViewChanged()
{
    if (!m_installed) return;
    if (m_window && m_window->activeView()) {
        auto *canvas = m_window->activeView()->canvasController();
        canvas->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        canvas->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }
    KisViewManager *viewManager = m_window ? m_window->viewManager() : nullptr;
    KisCanvasResourceProvider *provider = viewManager ? viewManager->canvasResourceProvider() : nullptr;

    if (provider != m_provider) {
        if (m_provider) {
            disconnect(m_provider, nullptr, this, nullptr);
        }
        m_provider = provider;

        if (m_provider) {
            connect(m_provider, &KisCanvasResourceProvider::sigPaintOpPresetChanged,
                    this, [this](const KisPaintOpPresetSP) {
                        slotUpdateBrushSliders();
                    });
            connect(m_provider, &KisCanvasResourceProvider::sigFGColorChanged,
                    this, [this](const KoColor &color) {
                        if (m_chromeHost) {
                            m_chromeHost->bottomBar()->colorSwatch()->setColor(color.toQColor());
                        }
                    });
        }
    }

    if (m_colorSheet) {
        m_colorSheet->setResourceProvider(provider);
    }

    if (m_brushSheet) {
        m_brushSheet->setResourceProvider(provider);
        m_brushSheet->setPaintOpBox(viewManager ? viewManager->paintOpBox() : nullptr);
    }

    if (m_layersSheet) {
        m_layersSheet->setCanvas(viewManager ? viewManager->canvasBase() : nullptr);
    }

    slotUpdateBrushSliders();
}

void KisMobileUiManager::slotUpdateBrushSliders()
{
    if (!m_chromeHost || !m_provider) return;

    KisMobileBottomBar *bottomBar = m_chromeHost->bottomBar();

    const qreal size = qMax<qreal>(1.0, m_provider->size());
    bottomBar->brushSizeSlider()->setRange(1.0, qMax<qreal>(1000.0, size * 1.5));
    bottomBar->brushSizeSlider()->setValue(size);
    bottomBar->brushOpacitySlider()->setValue(m_provider->opacity() * 100.0);

    bottomBar->colorSwatch()->setColor(m_provider->fgColor().toQColor());
}

void KisMobileUiManager::slotBrushSizeChanged(qreal value)
{
    if (m_provider) {
        m_provider->setSize(value);
    }
}

void KisMobileUiManager::slotBrushOpacityChanged(qreal value)
{
    if (m_provider) {
        m_provider->setOpacity(value / 100.0);
    }
}
