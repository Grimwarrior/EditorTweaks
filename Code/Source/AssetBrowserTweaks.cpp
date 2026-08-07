#include "AssetBrowserTweaks.h"
#include "EditorTweaksSettings.h"

#include <AzQtComponents/Components/FancyDocking.h>
#include <AzToolsFramework/API/ToolsApplicationAPI.h>

#include <QAbstractItemView>
#include <QApplication>
#include <QChildEvent>
#include <QDockWidget>
#include <QEvent>
#include <QList>
#include <QMainWindow>
#include <QMouseEvent>
#include <QRect>
#include <QStatusBar>
#include <QToolButton>

namespace EditorTweaks
{
    static constexpr const char* AssetBrowserPaneName = "Asset Browser";

    static bool IsAssetBrowserDock(const QDockWidget* dock)
    {
        return dock->windowTitle().startsWith(QStringLiteral("Asset Browser")) ||
            dock->objectName().startsWith(QStringLiteral("Asset Browser"));
    }

    //! All docks that host an Asset Browser instance ("Asset Browser",
    //! "Asset Browser (2)", ...), wherever they currently live.
    //!
    //! Searching the primary main window alone is not enough. O3DE's FancyDocking moves docks into
    //! *separate* floating QMainWindows as soon as they are undocked or grouped, so a browser the
    //! user has torn off is not a descendant of the main window at all. Walking the top level
    //! windows is what makes every instance visible to this rather than only whichever one
    //! happens to still be docked in the primary window.
    static QList<QDockWidget*> FindAssetBrowserDocks(QWidget* mainWindow)
    {
        QList<QDockWidget*> result;

        const auto collectFrom = [&result](QWidget* root)
        {
            if (root == nullptr)
            {
                return;
            }

            if (auto* rootDock = qobject_cast<QDockWidget*>(root); rootDock && IsAssetBrowserDock(rootDock))
            {
                result.push_back(rootDock);
            }

            for (QDockWidget* dock : root->findChildren<QDockWidget*>())
            {
                if (IsAssetBrowserDock(dock) && !result.contains(dock))
                {
                    result.push_back(dock);
                }
            }
        };

        collectFrom(mainWindow);

        for (QWidget* topLevel : QApplication::topLevelWidgets())
        {
            if (topLevel != mainWindow)
            {
                collectFrom(topLevel);
            }
        }

        return result;
    }

    // ── Placement ──────────────────────────────────────────────────────────────

    //! The browser to act on when several are open: the visible one, preferring a floating one.
    static QDockWidget* FindPlaceableAssetBrowserDock(QWidget* mainWindow)
    {
        QDockWidget* firstVisible = nullptr;

        for (QDockWidget* dock : FindAssetBrowserDocks(mainWindow))
        {
            if (!dock->isVisible())
            {
                continue;
            }
            if (dock->isFloating())
            {
                return dock;
            }
            if (firstVisible == nullptr)
            {
                firstVisible = dock;
            }
        }

        return firstVisible;
    }

    void ApplyAssetBrowserPlacement(QWidget* mainWindow)
    {
        if (!Settings::AssetBrowserPlaceOnOpen.Get())
        {
            return;
        }

        QDockWidget* dock = FindPlaceableAssetBrowserDock(mainWindow);
        if (dock == nullptr)
        {
            return;
        }

        dock->setFloating(true);

        const QRect rect(
            Settings::AssetBrowserX.Get(), Settings::AssetBrowserY.Get(), Settings::AssetBrowserWidth.Get(),
            Settings::AssetBrowserHeight.Get());

        // Geometry goes on the *window*, not the dock. FancyDocking does not float a dock the way
        // plain Qt does - it re-parents it into a container window of its own - so setting the
        // dock's geometry would size a widget inside that window rather than the window itself.
        if (QWidget* window = dock->window())
        {
            window->setGeometry(rect);
        }
        else
        {
            dock->setGeometry(rect);
        }
    }

    bool CaptureAssetBrowserPlacement(QWidget* mainWindow)
    {
        QDockWidget* dock = FindPlaceableAssetBrowserDock(mainWindow);
        if (dock == nullptr)
        {
            AZ_Warning("EditorTweaks", false, "No Asset Browser is open to take a position from.");
            return false;
        }

        if (!dock->isFloating())
        {
            // Its window is the editor itself, so measuring it would store the main window's
            // rectangle - which then flings the browser across the whole screen on next open.
            AZ_Warning(
                "EditorTweaks", false,
                "The Asset Browser is docked. Drag it out into its own window first, put it where "
                "you want it, then capture.");
            return false;
        }

        QWidget* window = dock->window();
        const QRect rect = window != nullptr ? window->geometry() : dock->geometry();

        Settings::AssetBrowserX.Set(rect.x());
        Settings::AssetBrowserY.Set(rect.y());
        Settings::AssetBrowserWidth.Set(rect.width());
        Settings::AssetBrowserHeight.Set(rect.height());

        return true;
    }

    // ── Status bar button ──────────────────────────────────────────────────────

    void InstallStatusBarAssetBrowserButton(QWidget* mainWindow, AssetBrowserDragRetractor* retractor)
    {
        auto* mainWindowAsMainWindow = qobject_cast<QMainWindow*>(mainWindow);
        QStatusBar* statusBar = mainWindowAsMainWindow ? mainWindowAsMainWindow->statusBar() : nullptr;
        if (!statusBar)
        {
            AZ_Warning("EditorTweaks", false, "No status bar found; Asset Browser button not installed.");
            return;
        }
        if (statusBar->findChild<QToolButton*>(QStringLiteral("EditorTweaksAssetBrowserButton")))
        {
            return; // already installed
        }

        auto* button = new QToolButton(statusBar);
        button->setObjectName(QStringLiteral("EditorTweaksAssetBrowserButton"));
        button->setText(QStringLiteral("Asset Browser"));
        button->setToolTip(QStringLiteral("Toggle the Asset Browser"));
        button->setAutoRaise(true);

        QPointer<QWidget> mainWindowGuard(mainWindow);
        QPointer<AssetBrowserDragRetractor> retractorGuard(retractor);
        QObject::connect(button, &QToolButton::clicked, button, [mainWindowGuard, retractorGuard]() {
            // Toggle: close every visible Asset Browser dock; if none was
            // visible, open the pane.
            bool closedAny = false;
            for (QDockWidget* dock : FindAssetBrowserDocks(mainWindowGuard))
            {
                if (dock->isVisible())
                {
                    dock->close();
                    closedAny = true;
                }
            }
            if (!closedAny)
            {
                AzToolsFramework::EditorRequestBus::Broadcast(
                    &AzToolsFramework::EditorRequests::OpenViewPane, AssetBrowserPaneName);

                // Placed on the next event loop turn: the dock exists by the time OpenViewPane
                // returns, but the editor is still settling it into place, and moving it in the
                // middle of that gets undone again.
                QTimer::singleShot(0, [mainWindowGuard]() {
                    if (mainWindowGuard)
                    {
                        ApplyAssetBrowserPlacement(mainWindowGuard);
                    }
                });

                if (retractorGuard)
                {
                    // The pane's widgets are created on first open; pick them up.
                    QTimer::singleShot(1000, retractorGuard, [retractorGuard]() {
                        if (retractorGuard)
                        {
                            retractorGuard->Rescan();
                        }
                    });
                }
            }
        });

        // addWidget: left section of the status bar, i.e. next to "Ready".
        statusBar->addWidget(button);
    }

    // ── Drag retract ───────────────────────────────────────────────────────────

    AssetBrowserDragRetractor::AssetBrowserDragRetractor(QWidget* mainWindow)
        : QObject(mainWindow)
        , m_mainWindow(mainWindow)
    {
        // Poll runs only while a dock is retracted: restore on mouse release.
        m_restorePoll.setInterval(50);
        connect(&m_restorePoll, &QTimer::timeout, this, [this]() {
            if ((QApplication::mouseButtons() & Qt::LeftButton) == 0)
            {
                RestoreDock();
            }
        });

        // Coalesce ChildAdded bursts when new panes get created.
        m_rescanDebounce.setSingleShot(true);
        m_rescanDebounce.setInterval(1000);
        connect(&m_rescanDebounce, &QTimer::timeout, this, &AssetBrowserDragRetractor::Rescan);

        // Rescan installs the ChildAdded filters on every window that holds docks, which is how
        // newly opened Asset Browser panes get noticed - still a handful of objects rather than an
        // application-wide filter.
        Rescan();
        // The browser's inner views are often constructed after editor init.
        QTimer::singleShot(3000, this, &AssetBrowserDragRetractor::Rescan);
    }

    void AssetBrowserDragRetractor::Rescan()
    {
        // Watch every window that currently holds docks, not just the primary one. A browser torn
        // off into its own floating window lives under a different QMainWindow, and ChildAdded on
        // the primary window would never mention it.
        for (QWidget* topLevel : QApplication::topLevelWidgets())
        {
            if (qobject_cast<QMainWindow*>(topLevel) != nullptr && !m_filteredContainers.contains(topLevel))
            {
                topLevel->installEventFilter(this);
                m_filteredContainers.insert(topLevel);
                connect(
                    topLevel, &QObject::destroyed, this,
                    [this](QObject* object) { m_filteredContainers.remove(object); });
            }
        }

        // Filter EVERY item view inside the Asset Browser docks: the draggable
        // asset area is a thumbnail/table view (AssetBrowserThumbnailView /
        // AssetBrowserTableView internals), not just the folder tree.
        for (QDockWidget* dock : FindAssetBrowserDocks(m_mainWindow))
        {
            const auto views = dock->findChildren<QAbstractItemView*>();
            for (QAbstractItemView* view : views)
            {
                QWidget* viewport = view->viewport();
                if (viewport && !m_filteredViewports.contains(viewport))
                {
                    viewport->installEventFilter(this);
                    m_filteredViewports.insert(viewport);
                    connect(viewport, &QObject::destroyed, this, [this](QObject* obj) {
                        m_filteredViewports.remove(obj);
                    });
                }
            }
        }
    }

    bool AssetBrowserDragRetractor::eventFilter(QObject* watched, QEvent* event)
    {
        // Any watched window: notice new dock widgets (new Asset Browser panes, or an existing one
        // being re-parented as the user docks and undocks it).
        if (m_filteredContainers.contains(watched))
        {
            if (event->type() == QEvent::ChildAdded &&
                qobject_cast<QDockWidget*>(static_cast<QChildEvent*>(event)->child()))
            {
                m_rescanDebounce.start(); // contents are built after ChildAdded
            }
            return false;
        }

        // Asset browser item view viewports:
        switch (event->type())
        {
        case QEvent::MouseButtonPress:
        {
            auto* mouseEvent = static_cast<QMouseEvent*>(event);
            m_dragCandidateView = nullptr;
            if (mouseEvent->button() == Qt::LeftButton)
            {
                auto* viewport = qobject_cast<QWidget*>(watched);
                auto* view = viewport ? qobject_cast<QAbstractItemView*>(viewport->parentWidget()) : nullptr;
                // Only a press on an actual item can begin an asset drag.
                if (view && view->indexAt(mouseEvent->pos()).isValid())
                {
                    m_dragCandidateView = view;
                    m_pressPos = mouseEvent->pos();
                }
            }
            break;
        }
        case QEvent::MouseMove:
        {
            auto* mouseEvent = static_cast<QMouseEvent*>(event);
            if (m_dragCandidateView && (mouseEvent->buttons() & Qt::LeftButton) &&
                (mouseEvent->pos() - m_pressPos).manhattanLength() >= QApplication::startDragDistance())
            {
                QWidget* view = m_dragCandidateView;
                m_dragCandidateView = nullptr;
                BeginDragRetract(view);
            }
            break;
        }
        case QEvent::MouseButtonRelease:
            m_dragCandidateView = nullptr;
            break;
        default:
            break;
        }
        return false; // never consume — the drag itself must proceed normally
    }

    void AssetBrowserDragRetractor::BeginDragRetract(QWidget* view)
    {
        // Give the view a moment to actually enter QDrag::exec before hiding
        // its dock; hiding the source of an active drag is safe, hiding it
        // before the drag starts would cancel it.
        QPointer<QWidget> viewGuard(view);
        QTimer::singleShot(100, this, [this, viewGuard]() {
            if (!viewGuard || m_hiddenDock)
            {
                return;
            }
            // Only retract if the button is still held (i.e. a drag is really
            // in flight, not a click that already ended).
            if ((QApplication::mouseButtons() & Qt::LeftButton) == 0)
            {
                return;
            }
            // Find the dock that hosts this view.
            for (QWidget* w = viewGuard->parentWidget(); w; w = w->parentWidget())
            {
                if (auto* dock = qobject_cast<QDockWidget*>(w))
                {
                    if (dock->isVisible())
                    {
                        // O3DE's FancyDocking restructures its containers when
                        // a dock hides, so a plain show() later re-inserts the
                        // dock at a default position. Snapshot the layout now
                        // and restore the snapshot on release instead.
                        if (!m_fancyDocking && m_mainWindow)
                        {
                            m_fancyDocking = m_mainWindow->findChild<AzQtComponents::FancyDocking*>();
                        }
                        m_savedLayout = m_fancyDocking ? m_fancyDocking->saveState() : QByteArray();

                        m_hiddenDock = dock;
                        dock->hide();
                        m_restorePoll.start();
                    }
                    return;
                }
            }
        });
    }

    void AssetBrowserDragRetractor::RestoreDock()
    {
        m_restorePoll.stop();
        if (!m_hiddenDock)
        {
            return;
        }

        bool restored = false;
        if (m_fancyDocking && !m_savedLayout.isEmpty())
        {
            restored = m_fancyDocking->restoreState(m_savedLayout);
        }
        if (!restored)
        {
            m_hiddenDock->show(); // fallback: at least make it visible again
        }
        m_savedLayout.clear();
        m_hiddenDock = nullptr;
    }
} // namespace EditorTweaks
