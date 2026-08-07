#pragma once

#include <AzCore/std/containers/vector.h>
#include <AzCore/std/string/string.h>

namespace EditorTweaks
{
    //! User-defined keyboard shortcuts for editor actions.
    //!
    //! This is deliberately *not* a shortcut system of its own. O3DE's Action Manager already owns
    //! every action and its key binding, so all this does is remember which bindings the user
    //! chose and hand them back to `HotKeyManagerInterface::SetActionHotKey` on startup.
    //!
    //! That distinction matters. The obvious alternative - a bank of application-wide QShortcuts
    //! that fire callbacks - has to fight the editor for every key it wants: existing QActions
    //! keep their own shortcuts, so the two bindings collide and one of them has to be stripped
    //! out at runtime. Going through the Action Manager means there is only ever one binding per
    //! action, conflicts are Qt's problem rather than ours, and the result shows up in the
    //! editor's own keyboard shortcut settings like any other.
    //!
    //! Bindings are keyed by **action identifier**, not by key. An action has one shortcut; a key
    //! may be typed at many different actions across different contexts, and letting the key be
    //! the primary key of the map would quietly make those mutually exclusive.
    namespace HotkeyManager
    {
        //! One user-assigned shortcut.
        struct Binding
        {
            //! Which window the binding belongs to, empty for Action Manager actions.
            //!
            //! An empty scope means m_actionIdentifier is an Action Manager identifier, bound
            //! properly by the engine. A non-empty scope means it is a window title, and the
            //! identifier is an action *name* within that window - the weaker, name-matched route
            //! used for tools the Action Manager does not reach. See HotkeyScopes.h.
            AZStd::string m_scope;

            AZStd::string m_actionIdentifier;
            //! A Qt key sequence string ("Ctrl+Shift+I", "F11", "K"). Empty means the action is
            //! explicitly bound to nothing, which is how a default binding gets cleared.
            AZStd::string m_keySequence;
        };

        //! An action offered in the editor dialog's picker.
        //!
        //! There is no way to enumerate what the Action Manager has registered - the interface can
        //! confirm an identifier but not list them - so the picker is a curated catalogue plus a
        //! free-text field for anything not in it.
        struct CatalogueEntry
        {
            const char* m_name;
            const char* m_identifier;
        };

        //! The actions offered by name in the dialog. Anything else can still be bound by typing
        //! its identifier.
        AZStd::vector<CatalogueEntry> Catalogue();

        //! Every stored binding, in the order they were saved.
        AZStd::vector<Binding> LoadBindings();

        //! Replace the stored set wholesale. The dialog edits a copy and saves it in one go, so
        //! cancelling changes nothing.
        void SaveBindings(const AZStd::vector<Binding>& bindings);

        //! Push the stored bindings to the Action Manager.
        //!
        //! Must run after every gem has registered its actions - binding an identifier that does
        //! not exist yet simply fails. Applying an empty key sequence clears whatever default the
        //! owning gem set.
        void ApplyBindings();

        //! Whether the Action Manager knows this identifier. Used to tell the user they have
        //! mistyped one, rather than letting the binding fail silently at startup.
        bool IsActionRegistered(const AZStd::string& actionIdentifier);

        //! The action's friendly name, or an empty string if it is not registered.
        AZStd::string GetActionName(const AZStd::string& actionIdentifier);
    } // namespace HotkeyManager
} // namespace EditorTweaks
