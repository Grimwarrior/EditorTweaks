#pragma once

#include <QByteArray>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QSet>
#include <QTimer>

class QDockWidget;
class QWidget;

namespace AzQtComponents
{
    class FancyDocking;
}

namespace EditorTweaks
{
    //! Watches the Asset Browser item views: when the user drags an asset out
    //! of the browser, the browser's dock is temporarily hidden so the
    //! viewport is unobstructed during the drag, and restored when the mouse
    //! button is released.
    //!
    //! Cost model: event filters are installed only on the asset browser item
    //! view viewports (low event volume) and on the main window itself (to
    //! notice newly created Asset Browser panes via ChildAdded of dock
    //! widgets) — never application-wide. The restore poll timer only runs
    //! while a dock is hidden.
    class AssetBrowserDragRetractor : public QObject
    {
    public:
        explicit AssetBrowserDragRetractor(QWidget* mainWindow);

        //! Find Asset Browser docks/views and install filters on any new ones.
        void Rescan();

        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        void BeginDragRetract(QWidget* view);
        void RestoreDock();

        QPointer<QWidget> m_mainWindow;
        QPointer<QDockWidget> m_hiddenDock;
        QPointer<AzQtComponents::FancyDocking> m_fancyDocking;
        QByteArray m_savedLayout;
        QTimer m_restorePoll;
        QTimer m_rescanDebounce;

        QSet<QObject*> m_filteredViewports;
        //! Windows being watched for new docks. More than one, because FancyDocking moves torn-off
        //! docks into their own QMainWindows.
        QSet<QObject*> m_filteredContainers;
        QPoint m_pressPos;
        QPointer<QWidget> m_dragCandidateView;
    };

    //! Adds an "Asset Browser" toggle button to the editor's status bar (next
    //! to "Ready"): opens the pane if hidden, closes it if visible. Also
    //! nudges the retractor to rescan after opening.
    void InstallStatusBarAssetBrowserButton(QWidget* mainWindow, AssetBrowserDragRetractor* retractor);

    //! Float the Asset Browser at the remembered rectangle.
    //!
    //! There is no way to ask the editor to open a pane *somewhere* - OpenViewPane takes a name
    //! and nothing else, and the pane's registered default rect belongs to whichever gem
    //! registered it. So placement has to be applied to the dock after the fact.
    //!
    //! Does nothing unless Settings::AssetBrowserPlaceOnOpen is set.
    void ApplyAssetBrowserPlacement(QWidget* mainWindow);

    //! Store where the Asset Browser is now as the remembered rectangle, so the user can drag it
    //! into place rather than typing coordinates.
    //! @return False if no floating browser was found to measure, with the reason logged.
    bool CaptureAssetBrowserPlacement(QWidget* mainWindow);
} // namespace EditorTweaks
