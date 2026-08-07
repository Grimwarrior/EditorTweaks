#pragma once

#include <SnapApi/VertexSnapInterface.h>

#include <AzCore/Component/EntityId.h>
#include <AzCore/Math/Vector3.h>
#include <AzCore/std/containers/vector.h>
#include <AzCore/std/optional.h>
#include <AzCore/std/smart_ptr/unique_ptr.h>
#include <AzToolsFramework/ViewportSelection/EditorDefaultSelection.h>

namespace EditorTweaks
{
    // EditorTweaks *is* the implementation of the SnapApi contract, so its types are used
    // here constantly and unqualified. Scoped to this namespace rather than global, so the
    // names are only visible to code that is already inside EditorTweaks.
    using namespace SnapApi;
    //! Wraps the editor's default viewport selection handler.
    //!
    //! EditorInteractionSystemComponent routes every viewport mouse event and every viewport
    //! draw call through a single InternalViewportSelectionRequests object, and lets it be
    //! replaced via EditorInteractionSystemViewportSelectionRequestBus::SetHandler. Rather than
    //! replacing EditorDefaultSelection (which owns component mode dispatch and the entity
    //! transform gizmo) this *decorates* it: everything is forwarded unchanged, and we add two
    //! behaviours on top.
    //!
    //! 1. Right click cancels a drag in progress (broadcast on DragCancelRequestBus). This has to
    //!    happen here because the manipulator manager swallows mouse presses while a manipulator
    //!    is interacting - see DragCancelBus.h.
    //! 2. Entity-level vertex snapping: while the transform gizmo is translating a selection with
    //!    Snap to Vertex on, the selected entities are nudged so an anchor vertex lands on the
    //!    vertex under the cursor.
    //!
    //! @note Only one handler can occupy this slot. If another gem calls SetHandler afterwards
    //! this decorator is silently dropped, which is why Uninstall logs rather than asserts.
    class VertexSnapSelectionDecorator : public AzToolsFramework::ViewportInteraction::InternalViewportSelectionRequests
    {
    public:
        VertexSnapSelectionDecorator(
            const AzToolsFramework::EditorVisibleEntityDataCacheInterface* entityDataCache,
            AzToolsFramework::ViewportEditorModeTrackerInterface* viewportEditorModeTracker);
        ~VertexSnapSelectionDecorator() override = default;

    private:
        // ViewportInteraction::InternalMouseViewportRequests ...
        bool InternalHandleMouseViewportInteraction(
            const AzToolsFramework::ViewportInteraction::MouseInteractionEvent& mouseInteraction) override;
        bool InternalHandleMouseManipulatorInteraction(
            const AzToolsFramework::ViewportInteraction::MouseInteractionEvent& mouseInteraction) override;

        // ViewportInteraction::ViewportDisplayNotifications ...
        void DisplayViewportSelection(
            const AzFramework::ViewportInfo& viewportInfo, AzFramework::DebugDisplayRequests& debugDisplay) override;
        void DisplayViewportSelection2d(
            const AzFramework::ViewportInfo& viewportInfo, AzFramework::DebugDisplayRequests& debugDisplay) override;

        //! EditorDefaultSelection declares its overrides private, but they are public on the base
        //! interface - dispatching through a base pointer is legal (access is checked on the
        //! static type of the expression) and is how everything gets forwarded.
        AzToolsFramework::ViewportInteraction::InternalViewportSelectionRequests* Inner()
        {
            return m_inner.get();
        }

        //! Right button just went down - ask any tool with a drag in flight to abandon it.
        //! @return True if a drag was cancelled, in which case the click is consumed.
        bool TryCancelDrag(const AzToolsFramework::ViewportInteraction::MouseInteractionEvent& mouseInteraction);

        //! Snap the entity selection while the transform gizmo is translating it. Called after the
        //! inner handler has moved the entities for this frame.
        void UpdateEntitySnap(const AzToolsFramework::ViewportInteraction::MouseInteractionEvent& mouseInteraction);

        //! Forget the in-progress drag and drop the snap marker.
        void ResetEntityDrag();

        AZStd::unique_ptr<AzToolsFramework::EditorDefaultSelection> m_inner;

        //! State for the entity drag in progress. Resolved on the first mouse move of a gizmo
        //! translate and held until the manipulator stops interacting.
        struct EntityDragState
        {
            bool m_active = false;
            //! The entities we move. Descendants of other selected entities are filtered out -
            //! they follow their parent, and moving both would apply the offset twice.
            AZStd::vector<AZ::EntityId> m_entities;
            //! Every selected entity, so none of them can be snapped to.
            AZStd::vector<AZ::EntityId> m_excludeEntities;
            //! Offset from the gizmo pivot to the vertex leading the drag, fixed for the drag.
            AZ::Vector3 m_anchorOffsetFromPivot = AZ::Vector3::CreateZero();
        };

        EntityDragState m_entityDrag;
        //! World position of the vertex currently snapped to, for the viewport marker.
        AZStd::optional<AZ::Vector3> m_snapTargetWorld;
    };
} // namespace EditorTweaks
