#include "VertexSnapSelectionDecorator.h"
#include "ActiveViewport.h"

#include <SnapApi/DragCancelBus.h>

#include <AzCore/Casting/numeric_cast.h>
#include <AzCore/Component/TransformBus.h>
#include <AzCore/Console/IConsole.h>
#include <AzCore/Math/Color.h>
#include <AzCore/std/algorithm.h>
#include <AzCore/std/limits.h>
#include <AzFramework/Entity/EntityDebugDisplayBus.h>
#include <AzFramework/Viewport/CameraState.h>
#include <AzFramework/Viewport/ViewportScreen.h>
#include <AzToolsFramework/API/ToolsApplicationAPI.h>
#include <AzToolsFramework/ComponentMode/EditorComponentModeBus.h>
#include <AzToolsFramework/Manipulators/ManipulatorBus.h>
#include <AzToolsFramework/Manipulators/ManipulatorManager.h>
#include <AzToolsFramework/Viewport/ViewportMessages.h>
#include <AzToolsFramework/Viewport/ViewportTypes.h>
#include <AzToolsFramework/ViewportSelection/EditorSelectionUtil.h>
#include <AzToolsFramework/ViewportSelection/EditorTransformComponentSelectionRequestBus.h>

AZ_CVAR(
    AZ::Color, cl_editorTweaksEntitySnapTargetColor, AZ::Color::CreateFromRgba(0, 255, 160, 255), nullptr,
    AZ::ConsoleFunctorFlags::Null, "The color of the highlight drawn on the vertex an entity drag is snapping to");
AZ_CVAR(
    float, cl_editorTweaksEntitySnapTargetSize, 0.06f, nullptr, AZ::ConsoleFunctorFlags::Null,
    "The radius of the highlight drawn on the vertex an entity drag is snapping to");

namespace EditorTweaks
{
    namespace
    {
        //! Is the transform gizmo (or any manipulator) currently mid-interaction.
        bool ManipulatorInteracting()
        {
            bool interacting = false;
            AzToolsFramework::ManipulatorManagerRequestBus::EventResult(
                interacting, AzToolsFramework::GetMainManipulatorManagerId(),
                &AzToolsFramework::ManipulatorManagerRequests::Interacting);
            return interacting;
        }

        bool TranslateModeActive()
        {
            using AzToolsFramework::EditorTransformComponentSelectionRequestBus;
            using AzToolsFramework::EditorTransformComponentSelectionRequests;

            // Seeded with Translation: with no handler EventResult leaves this untouched, and
            // callers only reach here while a manipulator is interacting, which cannot happen
            // without a transform selection to own it.
            auto mode = EditorTransformComponentSelectionRequests::Mode::Translation;
            EditorTransformComponentSelectionRequestBus::EventResult(
                mode, AzToolsFramework::GetEntityContextId(),
                &EditorTransformComponentSelectionRequests::GetTransformMode);

            return mode == EditorTransformComponentSelectionRequests::Mode::Translation;
        }

        AZStd::optional<AZ::Vector3> ManipulatorPivot()
        {
            using AzToolsFramework::EditorTransformComponentSelectionRequestBus;
            using AzToolsFramework::EditorTransformComponentSelectionRequests;

            AZStd::optional<AZ::Transform> manipulatorTransform;
            EditorTransformComponentSelectionRequestBus::EventResult(
                manipulatorTransform, AzToolsFramework::GetEntityContextId(),
                &EditorTransformComponentSelectionRequests::GetManipulatorTransform);

            if (manipulatorTransform.has_value())
            {
                return manipulatorTransform->GetTranslation();
            }

            return AZStd::nullopt;
        }

        AZStd::vector<AZ::EntityId> SelectedEntities()
        {
            AzToolsFramework::EntityIdList selected;
            AzToolsFramework::ToolsApplicationRequestBus::BroadcastResult(
                selected, &AzToolsFramework::ToolsApplicationRequests::GetSelectedEntities);
            return selected;
        }

        //! Drop any entity that is a descendant of another entity in the same list. Moving a
        //! parent already moves its children, so applying the offset to both would double it.
        AZStd::vector<AZ::EntityId> WithoutDescendantsOfSelection(const AZStd::vector<AZ::EntityId>& entities)
        {
            AZStd::vector<AZ::EntityId> topLevel;
            topLevel.reserve(entities.size());

            for (const AZ::EntityId entityId : entities)
            {
                bool hasSelectedAncestor = false;

                AZ::EntityId parentId;
                AZ::TransformBus::EventResult(parentId, entityId, &AZ::TransformBus::Events::GetParentId);

                while (parentId.IsValid())
                {
                    if (AZStd::find(entities.begin(), entities.end(), parentId) != entities.end())
                    {
                        hasSelectedAncestor = true;
                        break;
                    }

                    AZ::EntityId nextParentId;
                    AZ::TransformBus::EventResult(nextParentId, parentId, &AZ::TransformBus::Events::GetParentId);
                    parentId = nextParentId;
                }

                if (!hasSelectedAncestor)
                {
                    topLevel.push_back(entityId);
                }
            }

            return topLevel;
        }

        //! A volume that accepts everything in front of the camera - used to gather all of the
        //! dragged entities' vertices so the one nearest the cursor can be picked as the anchor.
        SnapQueryVolume CreateAcceptAllVolume(const AzFramework::CameraState& cameraState)
        {
            // Large but finite - FLT_MAX would overflow to infinity in the radius multiply inside
            // Contains, which happens to still compare true but is not something to rely on.
            constexpr float VeryLarge = 1.0e9f;

            SnapQueryVolume volume;
            volume.m_rayOrigin = cameraState.m_position;
            volume.m_rayDirection = cameraState.m_forward;
            volume.m_maxDistance = VeryLarge;
            volume.m_radiusPerDistance = VeryLarge;
            volume.m_radiusConstant = VeryLarge;
            volume.m_bounds = AZ::Aabb::CreateNull();
            return volume;
        }

        //! The vertex of @p entities whose screen projection is nearest the cursor. This is the
        //! point that will be placed on the snap target, so it is resolved once at drag start and
        //! held - re-picking every frame would let the anchor flip mid-drag.
        AZStd::optional<AZ::Vector3> FindAnchorWorld(
            const AZStd::vector<AZ::EntityId>& entities,
            const AzFramework::CameraState& cameraState,
            const AzFramework::ScreenPoint& screenPoint)
        {
            const SnapQueryVolume acceptAll = CreateAcceptAllVolume(cameraState);

            AZStd::vector<SnapVertex> vertices;
            for (const AZ::EntityId entityId : entities)
            {
                VertexSourceRequestBus::Event(entityId, &VertexSourceRequests::CollectSnapVertices, acceptAll, vertices);
            }

            if (vertices.empty())
            {
                return AZStd::nullopt;
            }

            const float cursorX = aznumeric_cast<float>(screenPoint.m_x);
            const float cursorY = aznumeric_cast<float>(screenPoint.m_y);

            AZStd::optional<AZ::Vector3> nearest;
            float nearestDistanceSq = AZStd::numeric_limits<float>::max();

            for (const SnapVertex& vertex : vertices)
            {
                const AzFramework::ScreenPoint projected = AzFramework::WorldToScreen(vertex.m_worldPosition, cameraState);
                const float deltaX = aznumeric_cast<float>(projected.m_x) - cursorX;
                const float deltaY = aznumeric_cast<float>(projected.m_y) - cursorY;
                const float distanceSq = deltaX * deltaX + deltaY * deltaY;

                if (distanceSq < nearestDistanceSq)
                {
                    nearestDistanceSq = distanceSq;
                    nearest = vertex.m_worldPosition;
                }
            }

            return nearest;
        }
    } // namespace

    VertexSnapSelectionDecorator::VertexSnapSelectionDecorator(
        const AzToolsFramework::EditorVisibleEntityDataCacheInterface* entityDataCache,
        AzToolsFramework::ViewportEditorModeTrackerInterface* viewportEditorModeTracker)
        : m_inner(AZStd::make_unique<AzToolsFramework::EditorDefaultSelection>(entityDataCache, viewportEditorModeTracker))
    {
    }

    bool VertexSnapSelectionDecorator::TryCancelDrag(
        const AzToolsFramework::ViewportInteraction::MouseInteractionEvent& mouseInteraction)
    {
        using AzToolsFramework::ViewportInteraction::MouseEvent;

        if (mouseInteraction.m_mouseEvent != MouseEvent::Down || !mouseInteraction.m_mouseInteraction.m_mouseButtons.Right())
        {
            return false;
        }

        bool cancelled = false;
        DragCancelRequestBus::BroadcastResult(cancelled, &DragCancelRequests::CancelActiveDrag);

        if (cancelled)
        {
            // Our own entity drag is a drag too - abandon it on the same click.
            ResetEntityDrag();
        }

        return cancelled;
    }

    bool VertexSnapSelectionDecorator::InternalHandleMouseManipulatorInteraction(
        const AzToolsFramework::ViewportInteraction::MouseInteractionEvent& mouseInteraction)
    {
        // Checked before forwarding: while a manipulator is interacting the manipulator manager
        // consumes the press, so this is the last point at which a right click is still visible.
        if (TryCancelDrag(mouseInteraction))
        {
            return true;
        }

        const bool handled = Inner()->InternalHandleMouseManipulatorInteraction(mouseInteraction);

        // Run after forwarding: the gizmo has just written this frame's unsnapped positions, and
        // the correction is applied on top of them.
        UpdateEntitySnap(mouseInteraction);

        return handled;
    }

    bool VertexSnapSelectionDecorator::InternalHandleMouseViewportInteraction(
        const AzToolsFramework::ViewportInteraction::MouseInteractionEvent& mouseInteraction)
    {
        // Every viewport interaction passes through here, which makes this the natural place to
        // remember which viewport the user is working in. Menu actions have no viewport of their
        // own, so camera-relative commands read it back from here.
        ActiveViewport::Set(mouseInteraction.m_mouseInteraction.m_interactionId.m_viewportId);

        if (TryCancelDrag(mouseInteraction))
        {
            return true;
        }

        return Inner()->InternalHandleMouseViewportInteraction(mouseInteraction);
    }

    void VertexSnapSelectionDecorator::ResetEntityDrag()
    {
        m_entityDrag = EntityDragState{};
        m_snapTargetWorld.reset();
    }

    void VertexSnapSelectionDecorator::UpdateEntitySnap(
        const AzToolsFramework::ViewportInteraction::MouseInteractionEvent& mouseInteraction)
    {
        const auto* snapper = VertexSnapInterface::Get();
        if (snapper == nullptr || !snapper->IsSnappingEnabled())
        {
            ResetEntityDrag();
            return;
        }

        // Component modes register their manipulators with the same manager, so a White Box
        // vertex drag also reports "interacting". Without this guard we would move the whole
        // selected entity while the user is dragging one of its vertices. Sub-element snapping is
        // the component mode's own job anyway.
        if (AzToolsFramework::ComponentModeFramework::InComponentMode())
        {
            ResetEntityDrag();
            return;
        }

        if (!ManipulatorInteracting())
        {
            // The drag just ended. The manipulator manager clears its active manipulator inside
            // the forwarded call above, so this - not the mouse up event - is where a finished
            // drag is observed. Resync the gizmo, which has been trailing the geometry by the
            // snap delta, now that it is safe to move it.
            if (m_entityDrag.m_active)
            {
                AzToolsFramework::EditorTransformComponentSelectionRequestBus::Event(
                    AzToolsFramework::GetEntityContextId(),
                    &AzToolsFramework::EditorTransformComponentSelectionRequests::RefreshManipulators,
                    AzToolsFramework::EditorTransformComponentSelectionRequests::RefreshType::Translation);
            }

            ResetEntityDrag();
            return;
        }

        // Only translation snaps. Rotating or scaling onto a vertex is not meaningful here.
        if (!TranslateModeActive())
        {
            ResetEntityDrag();
            return;
        }

        // Ctrl belongs to the editor's own transform behaviour during a gizmo drag, so stand down
        // while it is held rather than have two snapping systems fight over the same drag.
        //
        // Resetting rather than merely skipping is deliberate: the drag state caches the offset
        // from the gizmo pivot to the anchor vertex, and anything Ctrl does to the pivot would
        // leave that stale. Clearing it means releasing Ctrl re-resolves both from wherever things
        // now are, so snapping resumes correctly rather than from a remembered position.
        if (mouseInteraction.m_mouseInteraction.m_keyboardModifiers.Ctrl())
        {
            ResetEntityDrag();
            return;
        }

        const auto pivot = ManipulatorPivot();
        if (!pivot.has_value())
        {
            ResetEntityDrag();
            return;
        }

        const int viewportId = mouseInteraction.m_mouseInteraction.m_interactionId.m_viewportId;
        const AzFramework::ScreenPoint screenPoint = mouseInteraction.m_mouseInteraction.m_mousePick.m_screenCoordinates;
        const AzFramework::CameraState cameraState = AzToolsFramework::GetCameraState(viewportId);

        if (!m_entityDrag.m_active)
        {
            const AZStd::vector<AZ::EntityId> selected = SelectedEntities();
            if (selected.empty())
            {
                return;
            }

            m_entityDrag.m_entities = WithoutDescendantsOfSelection(selected);
            m_entityDrag.m_excludeEntities = selected;

            // Prefer a real vertex as the anchor; fall back to the gizmo pivot for entities that
            // publish no vertices (anything that is not a White Box mesh, until Phase 4).
            const auto anchorWorld = FindAnchorWorld(m_entityDrag.m_entities, cameraState, screenPoint);
            m_entityDrag.m_anchorOffsetFromPivot = anchorWorld.value_or(pivot.value()) - pivot.value();
            m_entityDrag.m_active = true;
        }

        // The gizmo rewrites entity transforms from its own mouse-down baseline every frame, so
        // whatever correction we applied last frame has already been undone - the pivot and anchor
        // read here are unsnapped, and the delta below is absolute rather than incremental. That
        // is also what makes the snap let go cleanly when the cursor leaves range.
        const AZ::Vector3 anchorWorld = pivot.value() + m_entityDrag.m_anchorOffsetFromPivot;

        SnapQueryConfig config;
        config.m_excludeEntities = m_entityDrag.m_excludeEntities;

        const auto snapResult = snapper->QuerySnapTarget(viewportId, screenPoint, config);
        m_snapTargetWorld = snapResult.has_value() ? AZStd::optional<AZ::Vector3>(snapResult->m_worldPosition)
                                                   : AZStd::nullopt;

        if (!m_snapTargetWorld.has_value())
        {
            return;
        }

        const AZ::Vector3 delta = m_snapTargetWorld.value() - anchorWorld;
        if (delta.IsZero())
        {
            return;
        }

        for (const AZ::EntityId entityId : m_entityDrag.m_entities)
        {
            AZ::Vector3 worldTranslation = AZ::Vector3::CreateZero();
            AZ::TransformBus::EventResult(worldTranslation, entityId, &AZ::TransformBus::Events::GetWorldTranslation);

            AZ::TransformBus::Event(
                entityId, &AZ::TransformBus::Events::SetWorldTranslation, worldTranslation + delta);

            // The gizmo already opened an undo batch on mouse down; make sure the transforms we
            // changed behind its back are part of it.
            AzToolsFramework::ScopedUndoBatch::MarkEntityDirty(entityId);
        }

        // note: the gizmo is deliberately left where the mouse put it, so it trails the geometry by
        // the snap delta for the duration of the drag. Moving it mid-drag would mean calling
        // OverrideManipulatorTranslation - which sets a persistent pivot override and regenerates
        // the manipulators - on every mouse move, while that same manipulator is mid-interaction.
        // It is resynced when the drag ends (see the ManipulatorInteracting check above).
    }

    void VertexSnapSelectionDecorator::DisplayViewportSelection(
        const AzFramework::ViewportInfo& viewportInfo, AzFramework::DebugDisplayRequests& debugDisplay)
    {
        Inner()->DisplayViewportSelection(viewportInfo, debugDisplay);

        if (m_snapTargetWorld.has_value())
        {
            debugDisplay.DepthTestOff();
            debugDisplay.SetColor(cl_editorTweaksEntitySnapTargetColor);
            debugDisplay.DrawBall(m_snapTargetWorld.value(), cl_editorTweaksEntitySnapTargetSize);
            debugDisplay.DepthTestOn();
        }
    }

    void VertexSnapSelectionDecorator::DisplayViewportSelection2d(
        const AzFramework::ViewportInfo& viewportInfo, AzFramework::DebugDisplayRequests& debugDisplay)
    {
        Inner()->DisplayViewportSelection2d(viewportInfo, debugDisplay);
    }
} // namespace EditorTweaks
