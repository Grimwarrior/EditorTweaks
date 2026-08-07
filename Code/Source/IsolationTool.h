#pragma once

#include <AzCore/Component/EntityId.h>
#include <AzCore/Math/Transform.h>
#include <AzCore/std/containers/unordered_map.h>
#include <AzCore/std/containers/unordered_set.h>
#include <AzCore/std/containers/vector.h>
#include <AzCore/std/optional.h>

namespace EditorTweaks
{
    //! Isolate the selection: hide what is in the way, grey out the rest, and frame what is left.
    //!
    //! Four mechanisms are combined, because none of them gives the result on its own:
    //!
    //! * **Hiding.** Entities are hidden outright via their editor visibility flag. This is the
    //!   only way to get something out of the way completely - the grey-out below still draws it.
    //! * **Focus root.** Used for a single-entity selection only. Focus mode is what
    //!   EditorModeFeedback keys its effects off, and it also stops you selecting things outside
    //!   the isolated set by accident. It takes one entity, which is why a multi-entity selection
    //!   does not use it and hides everything instead.
    //! * **Grey-out.** The focus-mode editor state, tuned through EditorModeEffects.
    //! * **Sky.** A hidden, editor-only entity carrying a Sky Atmosphere, shown only while
    //!   isolated. Without it, hiding the level leaves the isolated object floating in whatever
    //!   the empty background happens to be.
    //!
    //! Everything is put back on exit: visibility flags, the focus root, the effects, the sky, and
    //! the camera.
    //!
    //! @note Isolation is a *view* state, not a document edit. Every visibility change is wrapped
    //! in AddIgnoredEntity/RemoveIgnoredEntity so the level is not marked dirty and the change
    //! never lands in the undo stack - entering isolation must not make you look like you have
    //! unsaved work. Creating the sky entity is the one exception, and it happens once.
    class IsolationTool
    {
    public:
        ~IsolationTool();

        //! Isolate the current selection, or leave isolation if already in it.
        void Toggle();

        //! Leave isolation and restore everything. Safe to call when not isolated.
        void Exit();

        bool IsActive() const
        {
            return m_active;
        }

        //! Push the grey-out parameters from their CVARs to the engine's pass CVARs. Called on
        //! entry; also useful from the console after changing one of them mid-isolation.
        static void ApplyEffectSettings();

    private:
        void Enter(const AZStd::vector<AZ::EntityId>& selection);

        //! Record every editor entity's visibility, then hide the ones this isolation should hide.
        void SnapshotAndHide(const AZStd::vector<AZ::EntityId>& selection, bool useFocusMode);

        //! Entities that must stay visible: the selection, its relatives, anything carrying a sky
        //! component, and our own sky entity.
        AZStd::unordered_set<AZ::EntityId> BuildProtectedSet(const AZStd::vector<AZ::EntityId>& selection) const;

        //! Find the isolation sky entity, creating it if this level has not got one yet.
        //! @return An invalid id if it could not be created, in which case isolation carries on
        //! without a sky rather than refusing to run.
        AZ::EntityId AcquireSkyEntity();

        //! Point the camera at the selection from a raised three-quarter angle.
        void FrameSelection(const AZStd::vector<AZ::EntityId>& selection) const;

        void SaveCamera();
        void RestoreCamera();

        bool m_active = false;

        //! Whether the focus root was used for this isolation - only true for a single-entity
        //! selection, so exit knows whether there is one to clear.
        bool m_usedFocusMode = false;

        //! Visibility flags as they were before we touched them, so exit is exact rather than
        //! "make everything visible" - which would reveal things the user had hidden themselves.
        AZStd::unordered_map<AZ::EntityId, bool> m_previousVisibility;

        //! The level's isolation sky entity, while isolated.
        AZ::EntityId m_skyEntityId;

        //! Camera transform from the moment isolation was entered. Empty when the camera could not
        //! be read, in which case exit leaves it alone rather than moving it somewhere arbitrary.
        AZStd::optional<AZ::Transform> m_savedCamera;
    };
} // namespace EditorTweaks
