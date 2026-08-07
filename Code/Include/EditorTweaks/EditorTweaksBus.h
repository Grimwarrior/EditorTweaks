#pragma once

#include <AzCore/EBus/EBus.h>
#include <AzCore/RTTI/RTTIMacros.h>
#include <AzCore/RTTI/TypeInfoSimple.h>
#include <AzCore/std/containers/vector.h>
#include <AzCore/std/string/string.h>

namespace EditorTweaks
{
    //! The small surface EditorTweaks reflects to Python.
    //!
    //! Deliberately small. Almost everything this gem does is reachable from Python already,
    //! because it registers ordinary Action Manager actions that show up as QActions in the
    //! editor's menus - a script that walks the menu bar finds them for free.
    //!
    //! Entity presets are the exception: their actions live only in the viewport and Entity
    //! Outliner *context* menus, which are built on demand and are not part of the menu bar. So
    //! there is no way to discover them by walking Qt, and they need announcing explicitly.
    //!
    //! Note what is *not* here: any way to create an entity from a preset. The actions are already
    //! registered, so a caller triggers one through the Action Manager's own
    //! TriggerAction - duplicating the creation path would mean two ways to do the same thing and
    //! two places for it to go wrong.
    class EditorTweaksRequests
    {
    public:
        AZ_RTTI(EditorTweaksRequests, "{3C7A1E64-9D2B-4F08-AE55-1B6C0D34F927}");

        virtual ~EditorTweaksRequests() = default;

        //! Human-readable labels for every preset, built-in and user, as "Category / Name".
        //! Parallel to GetEntityPresetActionIdentifiers - same order, same length.
        virtual AZStd::vector<AZStd::string> GetEntityPresetLabels() = 0;

        //! Action identifiers for every preset, to be passed to the Action Manager's TriggerAction.
        virtual AZStd::vector<AZStd::string> GetEntityPresetActionIdentifiers() = 0;
    };

    class EditorTweaksBusTraits : public AZ::EBusTraits
    {
    public:
        static constexpr AZ::EBusHandlerPolicy HandlerPolicy = AZ::EBusHandlerPolicy::Single;
        static constexpr AZ::EBusAddressPolicy AddressPolicy = AZ::EBusAddressPolicy::Single;
    };

    using EditorTweaksRequestBus = AZ::EBus<EditorTweaksRequests, EditorTweaksBusTraits>;

    //! Things EditorTweaks announces, for scripts to react to.
    //!
    //! This exists so a tool written in Python can still be driven by a proper editor action.
    //! Registering the action in C++ is what puts it in the Action Manager - so it gets a
    //! rebindable hotkey, appears in the editor's shortcut settings, and cannot silently collide
    //! with another binding the way a bare QShortcut does. The handler then just raises this, and
    //! whichever script owns the feature does the work.
    //!
    //! The alternative - having C++ call into Python directly - would mean depending on the
    //! EditorPythonBindings gem, and would put the name of a specific script inside the gem.
    class EditorTweaksNotifications : public AZ::EBusTraits
    {
    public:
        static constexpr AZ::EBusHandlerPolicy HandlerPolicy = AZ::EBusHandlerPolicy::Multiple;
        static constexpr AZ::EBusAddressPolicy AddressPolicy = AZ::EBusAddressPolicy::Single;

        //! The command palette action was triggered. Nothing happens unless something is listening,
        //! so the action is harmless when the script is not loaded.
        virtual void OnCommandPaletteRequested()
        {
        }
    };

    using EditorTweaksNotificationBus = AZ::EBus<EditorTweaksNotifications>;
} // namespace EditorTweaks
