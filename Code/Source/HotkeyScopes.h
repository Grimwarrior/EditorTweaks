#pragma once

// See EditorTweaksPanel.h - the engine's convention for keeping AZ headers away from moc.
#if !defined(Q_MOC_RUN)
#include <AzCore/std/containers/vector.h>
#include <AzCore/std/string/string.h>

#include <QPointer>
#include <QString>
#endif

class QAction;
class QWidget;

namespace EditorTweaks
{
    //! Rebinding shortcuts in tool windows the Action Manager does not reach.
    //!
    //! O3DE has four shortcut systems. The Action Manager covers the main window and its docked
    //! panels; the rest - Script Canvas, the UI Editor, Landscape Canvas, the Atom tools, the
    //! Animation Editor - set shortcuts directly on their own QActions in their own constructors,
    //! and are invisible to it. That is roughly thirty files across the gems.
    //!
    //! Rather than wait for those to be converted, this reaches them the only way available from
    //! outside: every one of those shortcuts lives on a QAction owned by a window, and QActions
    //! are enumerable. So a window is a "scope", its QActions are its bindable commands, and
    //! rebinding is a setShortcut call.
    //!
    //! Two consequences worth knowing, both inherent rather than incidental:
    //!
    //! * **Only open windows can be seen.** A tool that has never been opened has no QActions yet,
    //!   so it cannot be listed or rebound until it is. Bindings are therefore applied as windows
    //!   appear rather than once at startup.
    //! * **Identity is by name, not identifier.** A QAction has no stable id, so a binding is
    //!   stored against the window title and the action's object name (falling back to its text).
    //!   Renaming or translating either loses the binding. This is exactly the problem action
    //!   identifiers exist to solve, and the reason tier 1 is preferable wherever it reaches.
    namespace HotkeyScopes
    {
        //! One rebindable command found in a window.
        struct ScopedAction
        {
            //! The window's title, used as the scope name and half of the stored key.
            AZStd::string m_scope;
            //! Stable-ish key within the scope: object name if the action has one, else its text.
            AZStd::string m_actionKey;
            //! What to show in the UI - the action's text, without accelerator markers.
            AZStd::string m_displayName;
            //! The shortcut it currently carries.
            AZStd::string m_currentKeySequence;
        };

        //! Titles of every open top-level window that has rebindable actions.
        //!
        //! The main editor window is excluded: its commands belong to the Action Manager, which
        //! binds them properly by identifier, and offering both routes to the same shortcut would
        //! mean two stored bindings racing to set it.
        AZStd::vector<AZStd::string> OpenScopes();

        //! Rebindable actions inside the named scope, or empty if that window is not open.
        AZStd::vector<ScopedAction> ActionsInScope(const AZStd::string& scope);

        //! Apply the user's stored scope bindings to one window.
        void ApplyBindingsToWindow(QWidget* window);

        //! Apply stored bindings to every window currently open.
        void ApplyBindingsToOpenWindows();

        //! Start watching for windows appearing, so their bindings are applied when they do.
        //!
        //! Hooked to focus changes rather than an application-wide event filter: focus moves a few
        //! times a second at worst, where an event filter would see every mouse move in the editor.
        void StartWatching();
        void StopWatching();
    } // namespace HotkeyScopes
} // namespace EditorTweaks
