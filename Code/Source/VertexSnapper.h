#pragma once

#include "VisibleGeometryVertexSource.h"

#include <SnapApi/VertexSnapInterface.h>

#include <AzCore/Memory/SystemAllocator.h>
#include <AzCore/std/containers/vector.h>
#include <AzFramework/Viewport/CameraState.h>

namespace EditorTweaks
{
    // EditorTweaks *is* the implementation of the SnapApi contract, so its types are used
    // here constantly and unqualified. Scoped to this namespace rather than global, so the
    // names are only visible to code that is already inside EditorTweaks.
    using namespace SnapApi;
    //! Editor-wide vertex snapping service.
    //!
    //! Owned by EditorTweaksSystemComponent, which registers it with AZ::Interface for the
    //! lifetime of the editor. Query cost is bounded by EditorEntityViewportInteractionRequestBus
    //! ::FindVisibleEntities (frustum culled) followed by a cheap per-entity bounds rejection,
    //! so only geometry actually near the cursor is walked vertex by vertex.
    class VertexSnapper : public IVertexSnapper
    {
    public:
        AZ_RTTI(VertexSnapper, "{3C8E27D6-9B44-4A15-8E0F-C2A6D719B043}", IVertexSnapper);
        AZ_CLASS_ALLOCATOR(VertexSnapper, AZ::SystemAllocator);

        VertexSnapper() = default;
        ~VertexSnapper() override = default;

        void Register();
        void Unregister();

        // IVertexSnapper overrides ...
        SnapMode GetSnapMode() const override;
        void SetSnapMode(SnapMode mode) override;
        bool IsSnappingEnabled() const override;
        AZStd::optional<SnapResult> QuerySnapTarget(
            AzFramework::ViewportId viewportId,
            const AzFramework::ScreenPoint& screenPoint,
            const SnapQueryConfig& config) const override;

    private:
        //! Gather candidates from every visible source into m_candidates / m_edgeCandidates,
        //! according to the active mode.
        void CollectVisibleSourceEntities(
            AzFramework::ViewportId viewportId, const SnapQueryVolume& volume, const SnapQueryConfig& config) const;

        //! Vertex, edge-midpoint and face-centre modes: pick the gathered point nearest the cursor.
        AZStd::optional<SnapResult> QueryPointSnap(
            const AzFramework::CameraState& cameraState,
            const AzFramework::ScreenPoint& screenPoint,
            const SnapQueryConfig& config) const;

        //! Edge mode: reduce each candidate edge to its closest point to the line of sight, then
        //! rank those the same way points are ranked.
        AZStd::optional<SnapResult> QueryEdgeSnap(
            const AzFramework::CameraState& cameraState,
            const AzFramework::ScreenPoint& screenPoint,
            const SnapQueryVolume& volume,
            const SnapQueryConfig& config) const;

        //! Face mode: a scene raycast, which already returns the nearest visible surface point.
        AZStd::optional<SnapResult> QueryFaceSnap(
            const AzFramework::CameraState& cameraState,
            const SnapQueryVolume& volume,
            const SnapQueryConfig& config) const;

        //! Should this candidate be skipped because it is the geometry currently being dragged.
        bool IsExcludedBySourceIndex(const SnapVertex& candidate, const SnapQueryConfig& config) const;

        //! Sort m_scored and return the best candidate that is not occluded.
        AZStd::optional<SnapResult> PickBestUnoccluded(
            const AzFramework::CameraState& cameraState, const SnapQueryConfig& config) const;

        //! Is @p candidate hidden behind geometry from the camera's point of view.
        //!
        //! Casts a ray from the camera to the vertex and compares the first hit's distance. The
        //! entities being dragged are filtered out so they cannot occlude their own target.
        bool IsOccluded(
            const SnapVertex& candidate,
            const AzFramework::CameraState& cameraState,
            const SnapQueryConfig& config) const;

        //! A candidate that passed the screen-space test, with the values used to rank it.
        struct ScoredCandidate
        {
            SnapVertex m_vertex;
            float m_screenDistance = 0.0f;
            float m_depth = 0.0f;
        };

        SnapMode m_mode = SnapMode::Off;
        bool m_registered = false;

        //! Scratch buffers reused across queries so a per-frame query does not allocate.
        //! Mutable because QuerySnapTarget is logically const.
        mutable AZStd::vector<AZ::EntityId> m_visibleEntities;
        mutable AZStd::vector<SnapVertex> m_candidates;
        mutable AZStd::vector<SnapEdge> m_edgeCandidates;
        mutable AZStd::vector<ScoredCandidate> m_scored;

        //! Fallback source for entities that do not publish vertices themselves - ordinary Atom
        //! meshes and anything else implementing AzFramework::VisibleGeometryRequestBus.
        mutable VisibleGeometryVertexSource m_visibleGeometrySource;
    };
} // namespace EditorTweaks
