#include "HotkeyScopes.h"
#include "HotkeyManager.h"
#include "QtStringUtil.h"

#include <AzCore/std/utility/pair.h>

#include <AzToolsFramework/API/ToolsApplicationAPI.h>

#include <QAction>
#include <QApplication>
#include <QKeySequence>
#include <QObject>
#include <QSet>
#include <QString>
#include <QWidget>

namespace EditorTweaks
{
    namespace HotkeyScopes
    {
        namespace
        {
            //! Strips Qt's '&' accelerator markers so "&Save As..." reads as "Save As...".
            QString CleanText(const QString& text)
            {
                QString cleaned = text;
                cleaned.remove(QLatin1Char('&'));
                return cleaned.trimmed();
            }

            QWidget* EditorMainWindow()
            {
                QWidget* mainWindow = nullptr;
                AzToolsFramework::EditorRequestBus::BroadcastResult(
                    mainWindow, &AzToolsFramework::EditorRequests::GetMainWindow);
                return mainWindow;
            }

            //! Is this an action a user could sensibly bind a key to.
            //!
            //! Separators have no behaviour, submenu holders only open a menu, and an action with
            //! no text cannot be presented in a list - showing any of them would pad the list with
            //! rows that do nothing.
            bool IsBindable(const QAction* action)
            {
                return action != nullptr && !action->isSeparator() && action->menu() == nullptr &&
                    !CleanText(action->text()).isEmpty();
            }

            //! Key used to remember a binding within its scope.
            //!
            //! Object name first because it survives translation and relabelling; text only as a
            //! fallback, since most O3DE actions are created without one.
            AZStd::string ActionKey(const QAction* action)
            {
                const QString objectName = action->objectName();
                return ToAZString(objectName.isEmpty() ? CleanText(action->text()) : objectName);
            }

            //! Top-level windows worth offering, paired with their titles.
            //!
            //! The main editor window is deliberately absent - see the header.
            AZStd::vector<AZStd::pair<AZStd::string, QWidget*>> DiscoverScopes()
            {
                AZStd::vector<AZStd::pair<AZStd::string, QWidget*>> scopes;
                QWidget* mainWindow = EditorMainWindow();

                for (QWidget* topLevel : QApplication::topLevelWidgets())
                {
                    if (topLevel == mainWindow || !topLevel->isVisible())
                    {
                        continue;
                    }

                    const QString title = topLevel->windowTitle();
                    if (title.isEmpty())
                    {
                        continue; // popups, tooltips, and other things with nothing to call them
                    }

                    // A window with no bindable actions has nothing to offer, and listing it would
                    // just be a dead end in the picker.
                    bool hasBindable = false;
                    for (const QAction* action : topLevel->findChildren<QAction*>())
                    {
                        if (IsBindable(action))
                        {
                            hasBindable = true;
                            break;
                        }
                    }

                    if (hasBindable)
                    {
                        scopes.emplace_back(ToAZString(title), topLevel);
                    }
                }

                return scopes;
            }

            QWidget* FindScopeWindow(const AZStd::string& scope)
            {
                for (const auto& entry : DiscoverScopes())
                {
                    if (entry.first == scope)
                    {
                        return entry.second;
                    }
                }
                return nullptr;
            }

            //! Windows already dealt with, so focus moving in and out of one does not re-apply on
            //! every change. Raw pointers are only ever compared, never dereferenced.
            QSet<const QObject*>& AppliedWindows()
            {
                static QSet<const QObject*> applied;
                return applied;
            }

            QObject*& FocusWatcher()
            {
                static QObject* watcher = nullptr;
                return watcher;
            }
        } // namespace

        AZStd::vector<AZStd::string> OpenScopes()
        {
            AZStd::vector<AZStd::string> names;
            for (const auto& entry : DiscoverScopes())
            {
                names.push_back(entry.first);
            }
            return names;
        }

        AZStd::vector<ScopedAction> ActionsInScope(const AZStd::string& scope)
        {
            AZStd::vector<ScopedAction> actions;

            QWidget* window = FindScopeWindow(scope);
            if (window == nullptr)
            {
                return actions;
            }

            QSet<QString> seenKeys;

            for (QAction* action : window->findChildren<QAction*>())
            {
                if (!IsBindable(action))
                {
                    continue;
                }

                ScopedAction scoped;
                scoped.m_scope = scope;
                scoped.m_actionKey = ActionKey(action);
                scoped.m_displayName = ToAZString(CleanText(action->text()));
                scoped.m_currentKeySequence = ToAZString(action->shortcut().toString());

                // The same command often appears in both a menu and a toolbar as two QActions with
                // the same text. Showing both would let the user bind one and wonder why the other
                // still fires.
                const QString key = ToQString(scoped.m_actionKey);
                if (seenKeys.contains(key))
                {
                    continue;
                }
                seenKeys.insert(key);

                actions.push_back(AZStd::move(scoped));
            }

            return actions;
        }

        void ApplyBindingsToWindow(QWidget* window)
        {
            if (window == nullptr)
            {
                return;
            }

            // The main window is never a scope, and must not become one by accident: its actions
            // belong to the Action Manager, already bound by identifier. Setting a shortcut on one
            // directly here would give it two owners disagreeing about what key it has.
            if (window == EditorMainWindow())
            {
                return;
            }

            const AZStd::string scope = ToAZString(window->windowTitle());
            if (scope.empty())
            {
                return;
            }

            const AZStd::vector<HotkeyManager::Binding> bindings = HotkeyManager::LoadBindings();

            for (QAction* action : window->findChildren<QAction*>())
            {
                if (!IsBindable(action))
                {
                    continue;
                }

                const AZStd::string key = ActionKey(action);

                for (const HotkeyManager::Binding& binding : bindings)
                {
                    if (binding.m_scope == scope && binding.m_actionIdentifier == key)
                    {
                        action->setShortcut(QKeySequence(ToQString(binding.m_keySequence)));
                        break;
                    }
                }
            }

            AppliedWindows().insert(window);
        }

        void ApplyBindingsToOpenWindows()
        {
            for (const auto& entry : DiscoverScopes())
            {
                ApplyBindingsToWindow(entry.second);
            }
        }

        void StartWatching()
        {
            if (FocusWatcher() != nullptr)
            {
                return;
            }

            // A tool window's actions do not exist until it has been opened, so there is nothing to
            // bind at startup. Focus changing into a window is a cheap and reliable signal that it
            // now exists and is being used - far cheaper than an application-wide event filter,
            // which would see every mouse move to catch a handful of window openings.
            auto* watcher = new QObject(qApp);
            FocusWatcher() = watcher;

            QObject::connect(
                qApp, &QApplication::focusChanged, watcher,
                [](QWidget*, QWidget* now)
                {
                    if (now == nullptr)
                    {
                        return;
                    }

                    QWidget* window = now->window();
                    if (window != nullptr && !AppliedWindows().contains(window))
                    {
                        ApplyBindingsToWindow(window);

                        // Forget it again when it closes, so a tool reopened in the same session
                        // gets its bindings applied to the new QActions.
                        QObject::connect(
                            window, &QObject::destroyed, qApp,
                            [](QObject* dead) { AppliedWindows().remove(dead); });
                    }
                });
        }

        void StopWatching()
        {
            if (QObject* watcher = FocusWatcher())
            {
                watcher->deleteLater();
                FocusWatcher() = nullptr;
            }

            AppliedWindows().clear();
        }
    } // namespace HotkeyScopes
} // namespace EditorTweaks
