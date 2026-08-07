#include "ZenModeTool.h"
#include "EditorTweaksSettings.h"

#include <AzCore/Casting/numeric_cast.h>
#include <AzCore/std/string/string_view.h>

#include <AzToolsFramework/API/ToolsApplicationAPI.h>

#include <QAction>
#include <QMenu>
#include <QMenuBar>
#include <QMainWindow>
#include <QMetaObject>
#include <QString>
#include <QWidget>

namespace EditorTweaks
{
    namespace ZenModeTool
    {
        namespace
        {
            bool g_inZenMode = false;

            QWidget* EditorMainWindow()
            {
                QWidget* mainWindow = nullptr;
                AzToolsFramework::EditorRequestBus::BroadcastResult(
                    mainWindow, &AzToolsFramework::EditorRequests::GetMainWindow);
                return mainWindow;
            }

            //! Find a top-level menu by its title, ignoring the '&' accelerator markers Qt puts in
            //! menu text ("&View" has to match a search for "View").
            QMenu* FindMenu(const QList<QAction*>& actions, const QString& title)
            {
                for (QAction* action : actions)
                {
                    QMenu* subMenu = action->menu();
                    if (subMenu == nullptr)
                    {
                        continue;
                    }

                    QString text = action->text();
                    text.remove(QLatin1Char('&'));

                    if (text.compare(title, Qt::CaseInsensitive) == 0)
                    {
                        return subMenu;
                    }
                }

                return nullptr;
            }

            //! The View > Layouts menu, or null if the editor has not built it.
            QMenu* LayoutsMenu()
            {
                auto* mainWindow = qobject_cast<QMainWindow*>(EditorMainWindow());
                if (mainWindow == nullptr || mainWindow->menuBar() == nullptr)
                {
                    return nullptr;
                }

                QMenu* viewMenu = FindMenu(mainWindow->menuBar()->actions(), QStringLiteral("View"));
                if (viewMenu == nullptr)
                {
                    return nullptr;
                }

                return FindMenu(viewMenu->actions(), QStringLiteral("Layouts"));
            }

            //! Apply a saved layout by name.
            //!
            //! Each saved layout appears in the Layouts menu as a sub-menu of its own (Load,
            //! Save, Rename, Delete...), so applying one means finding that sub-menu and
            //! triggering its Load entry. If the entry is not called "Load" - a different editor
            //! version, a translation - the first enabled action is used, since Load is
            //! consistently listed first.
            bool ApplyLayout(const QString& layoutName)
            {
                if (layoutName.isEmpty())
                {
                    return false;
                }

                QMenu* layoutsMenu = LayoutsMenu();
                if (layoutsMenu == nullptr)
                {
                    AZ_Warning(
                        "EditorTweaks", false,
                        "Zen mode could not find the View > Layouts menu, so it cannot switch layouts.");
                    return false;
                }

                QMenu* layoutMenu = FindMenu(layoutsMenu->actions(), layoutName);

                if (layoutMenu == nullptr)
                {
                    // Only now, and only because the alternative is failing outright: the editor
                    // fills this menu in from an aboutToShow handler, so before it has ever been
                    // opened the layout entries do not exist yet. Forcing another system's menu to
                    // build itself is not something to do speculatively - it runs whatever that
                    // handler does, at a moment the editor did not choose - so it is kept to the
                    // one case where the layout genuinely could not be found.
                    QMetaObject::invokeMethod(layoutsMenu, "aboutToShow", Qt::DirectConnection);
                    layoutMenu = FindMenu(layoutsMenu->actions(), layoutName);
                }

                if (layoutMenu == nullptr)
                {
                    AZ_Warning(
                        "EditorTweaks", false,
                        "Zen mode found no saved layout called '%s'. Save a layout with that name "
                        "under View > Layouts, or pick an existing one in the Editor Tweaks panel.",
                        layoutName.toUtf8().constData());
                    return false;
                }

                QAction* fallback = nullptr;
                for (QAction* action : layoutMenu->actions())
                {
                    if (action->isSeparator() || !action->isEnabled() || action->menu() != nullptr)
                    {
                        continue;
                    }

                    QString text = action->text();
                    text.remove(QLatin1Char('&'));

                    if (text.startsWith(QStringLiteral("Load"), Qt::CaseInsensitive))
                    {
                        action->trigger();
                        return true;
                    }

                    if (fallback == nullptr)
                    {
                        fallback = action;
                    }
                }

                if (fallback != nullptr)
                {
                    fallback->trigger();
                    return true;
                }

                AZ_Warning(
                    "EditorTweaks", false, "Zen mode found the layout '%s' but no way to apply it.",
                    layoutName.toUtf8().constData());
                return false;
            }
        } // namespace

        bool InZenMode()
        {
            return g_inZenMode;
        }

        AZStd::vector<AZStd::string> AvailableLayouts()
        {
            AZStd::vector<AZStd::string> names;

            QMenu* layoutsMenu = LayoutsMenu();
            if (layoutsMenu == nullptr)
            {
                return names;
            }

            QMetaObject::invokeMethod(layoutsMenu, "aboutToShow", Qt::DirectConnection);

            // Saved layouts are the entries that are themselves sub-menus (Load, Save, Rename...).
            // Plain actions in this menu are the commands that apply to the list as a whole.
            for (QAction* action : layoutsMenu->actions())
            {
                if (action->menu() == nullptr)
                {
                    continue;
                }

                QString text = action->text();
                text.remove(QLatin1Char('&'));
                if (text.isEmpty())
                {
                    continue;
                }

                const QByteArray utf8 = text.toUtf8();
                names.emplace_back(utf8.constData(), aznumeric_cast<size_t>(utf8.size()));
            }

            return names;
        }

        void Toggle()
        {
            const AZStd::string target =
                g_inZenMode ? Settings::ZenWorkLayout.Get() : Settings::ZenZenLayout.Get();

            if (target.empty())
            {
                AZ_Warning(
                    "EditorTweaks", false,
                    "Zen mode has no %s layout configured. Pick one in the Editor Tweaks panel.",
                    g_inZenMode ? "work" : "zen");
                return;
            }

            // Only flip the state if the switch actually happened, so a typo in a layout name
            // leaves you where you were rather than out of sync with what is on screen.
            if (ApplyLayout(QString::fromUtf8(target.c_str(), aznumeric_cast<int>(target.size()))))
            {
                g_inZenMode = !g_inZenMode;
            }
        }
    } // namespace ZenModeTool
} // namespace EditorTweaks
