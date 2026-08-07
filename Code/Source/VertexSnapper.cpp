#include "VertexSnapper.h"

#include <AzCore/Casting/numeric_cast.h>
#include <AzCore/Math/Aabb.h>
#include <AzCore/Memory/SystemAllocator.h>
#include <AzCore/std/algorithm.h>
#include <AzCore/std/math.h>
#include <AzFramework/Viewport/CameraState.h>
#include <AzFramework/Viewport/ScreenGeometry.h>
#include <AzFramework/Viewport/ViewportScreen.h>
#include <AzCore/Console/IConsole.h>
#include <AzCore/Math/MathUtils.h>
#include <AzCore/std/sort.h>
#include <AzFramework/Render/GeometryIntersectionStructures.h>
#include <AzFramework/Visibility/BoundsBus.h>
#include <AzToolsFramework/Viewport/ViewportMessages.h>
#include <AzToolsFramework/Viewport/ViewportTypes.h>
#include <AzToolsFramework/ViewportSelection/EditorSelectionUtil.h>

AZ_CVAR(
    bool, cl_editorTweaksSnapOcclusion, true, nullptr, AZ::ConsoleFunctorFlags::Null,
    "Vertex snapping ignores vertices hidden behind geometry. Turn off to snap to interior or "
    "back-facing corners.");
AZ_CVAR(
    int, cl_editorTweaksSnapMaxOcclusionTests, 8, nullptr, AZ::ConsoleFunctorFlags::Null,
    "Most candidates to occlusion test per snap query. Each test is a scene raycast; once the "
    "budget is spent the remaining candidates are accepted untested.");
AZ_CVAR(
    float, cl_editorTweaksSnapOcclusionBias, 0.005f, nullptr, AZ::ConsoleFunctorFlags::Null,
    "Occlusion depth tolerance as a fraction of the distance to the vertex. A vertex lies on its "
    "own surface, so some slack is needed or everything reports itself occluded.");
AZ_CVAR(
    float, cl_editorTweaksSnapOcclusionMinBias, 0.01f, nullptr, AZ::ConsoleFunctorFlags::Null,
    "Floor for the occlusion depth tolerance in metres, for vertices very close to the camera.");

namespace EditorTweaks
{
    //! Build the query cone around the cursor ray. Handles both perspective (the radius grows
    //! with distance) and orthographic (the rays are parallel but offset, so the cone is a
    //! cylinder) cameras.
    static SnapQueryVolume BuildSnapQueryVolume(
        const AzFramework::CameraState& cameraState, const AzFramework::ScreenPoint& screenPoint, const SnapQueryConfig& config)
    {
        using AzToolsFramework::ViewportInteraction::ViewportScreenToWorldRay;

        const auto centreRay = ViewportScreenToWorldRay(cameraState, screenPoint);

        // static_cast, not aznumeric_cast: a fractional radius is legal and must not trip the
        // round-trip assert. +1 rather than a ceil - this only has to be an over-estimate.
        const AzFramework::ScreenPoint offsetScreenPoint{
            screenPoint.m_x + static_cast<int>(config.m_screenRadiusPixels) + 1, screenPoint.m_y
        };
        const auto offsetRay = ViewportScreenToWorldRay(cameraState, offsetScreenPoint);

        SnapQueryVolume volume;
        volume.m_rayOrigin = centreRay.m_origin;
        volume.m_rayDirection = centreRay.m_direction;
        volume.m_maxDistance = config.m_maxWorldDistance;
        volume.m_radiusPerDistance = (offsetRay.m_direction - centreRay.m_direction).GetLength();
        volume.m_radiusConstant = (offsetRay.m_origin - centreRay.m_origin).GetLength() + 0.01f;

        // Conservative AABB of the cone, used only to reject a whole source before its vertices
        // are touched.
        const float padding = volume.m_radiusConstant + volume.m_radiusPerDistance * volume.m_maxDistance;
        AZ::Aabb bounds = AZ::Aabb::CreateFromPoint(centreRay.m_origin);
        bounds.AddPoint(centreRay.m_origin + centreRay.m_direction * volume.m_maxDistance);

        const AZ::Vector3 pad(padding);
        volume.m_bounds = AZ::Aabb::CreateFromMinMax(bounds.GetMin() - pad, bounds.GetMax() + pad);

        return volume;
    }

    //! The point on segment [start, end] closest to the infinite ray from @p rayOrigin.
    //!
    //! Standard closest-approach of two lines, with the segment parameter clamped to its ends and
    //! a fallback for the degenerate parallel case. Used to turn an edge into the single position
    //! it would snap to.
    static AZ::Vector3 ClosestPointOnSegmentToRay(
        const AZ::Vector3& start, const AZ::Vector3& end, const AZ::Vector3& rayOrigin, const AZ::Vector3& rayDirection)
    {
        const AZ::Vector3 segment = end - start;
        const float segmentLengthSq = segment.GetLengthSq();
        if (segmentLengthSq <= AZ::Constants::FloatEpsilon)
        {
            return start;
        }

        const AZ::Vector3 originToStart = start - rayOrigin;
        const float segmentDotRay = segment.Dot(rayDirection);
        const float startDotSegment = originToStart.Dot(segment);
        const float startDotRay = originToStart.Dot(rayDirection);

        // rayDirection is normalised, so its own dot product is 1 and drops out of the usual
        // formula's denominator.
        const float denominator = segmentLengthSq - segmentDotRay * segmentDotRay;

        float segmentParameter = 0.0f;
        if (denominator > AZ::Constants::FloatEpsilon)
        {
            segmentParameter = (segmentDotRay * startDotRay - startDotSegment) / denominator;
        }
        else
        {
            // Edge is parallel to the line of sight - any point is equally close, so take the end
            // nearest the camera to keep the result stable.
            segmentParameter = startDotSegment < 0.0f ? 1.0f : 0.0f;
        }

        return start + segment * AZ::GetClamp(segmentParameter, 0.0f, 1.0f);
    }

    void VertexSnapper::Register()
    {
        if (!m_registered)
        {
            VertexSnapInterface::Register(this);
            m_registered = true;
        }
    }

    void VertexSnapper::Unregister()
    {
        if (m_registered)
        {
            VertexSnapInterface::Unregister(this);
            m_registered = false;
        }
    }

    SnapMode VertexSnapper::GetSnapMode() const
    {
        return m_mode;
    }

    void VertexSnapper::SetSnapMode(const SnapMode mode)
    {
        m_mode = mode;

        if (m_mode == SnapMode::Off)
        {
            // Do not hold mesh caches while the feature is off.
            m_visibleGeometrySource.Clear();
        }
    }

    bool VertexSnapper::IsSnappingEnabled() const
    {
        return m_mode != SnapMode::Off;
    }

    AZStd::optional<SnapResult> VertexSnapper::QuerySnapTarget(
        const AzFramework::ViewportId viewportId,
        const AzFramework::ScreenPoint& screenPoint,
        const SnapQueryConfig& config) const
    {
        if (m_mode == SnapMode::Off)
        {
            m_visibleGeometrySource.Clear();
            return AZStd::nullopt;
        }

        m_visibleGeometrySource.EvictStaleCaches();

        const AzFramework::CameraState cameraState = AzToolsFramework::GetCameraState(viewportId);
        if (cameraState.m_viewportSize.m_width <= 0 || cameraState.m_viewportSize.m_height <= 0)
        {
            // No valid viewport - GetCameraState returned a default-constructed state.
            return AZStd::nullopt;
        }

        const SnapQueryVolume volume = BuildSnapQueryVolume(cameraState, screenPoint, config);

        // Face snapping is entirely a scene raycast - it needs no candidate gathering at all.
        if (m_mode == SnapMode::Face)
        {
            return QueryFaceSnap(cameraState, volume, config);
        }

        CollectVisibleSourceEntities(viewportId, volume, config);

        if (m_mode == SnapMode::Edge)
        {
            return QueryEdgeSnap(cameraState, screenPoint, volume, config);
        }

        return QueryPointSnap(cameraState, screenPoint, config);
    }

    void VertexSnapper::CollectVisibleSourceEntities(
        const AzFramework::ViewportId viewportId, const SnapQueryVolume& volume, const SnapQueryConfig& config) const
    {
        m_visibleEntities.clear();
        AzToolsFramework::ViewportInteraction::EditorEntityViewportInteractionRequestBus::Event(
            viewportId,
            &AzToolsFramework::ViewportInteraction::EditorEntityViewportInteractionRequests::FindVisibleEntities,
            m_visibleEntities);

        m_candidates.clear();
        m_edgeCandidates.clear();

        for (const AZ::EntityId entityId : m_visibleEntities)
        {
            if (entityId == config.m_excludeEntity && !config.m_includeExcludedEntity)
            {
                continue;
            }

            if (!config.m_excludeEntities.empty() &&
                AZStd::find(config.m_excludeEntities.begin(), config.m_excludeEntities.end(), entityId) !=
                    config.m_excludeEntities.end())
            {
                continue;
            }

            if (!VertexSourceRequestBus::HasHandlers(entityId))
            {
                // No dedicated source - fall back to generic visible geometry (Atom meshes and
                // anything else publishing on AzFramework::VisibleGeometryRequestBus). Rejected
                // on its own bounds first so entities nowhere near the cursor are never built.
                AZ::Aabb visibleGeometryBounds = AZ::Aabb::CreateNull();
                AzFramework::BoundsRequestBus::EventResult(
                    visibleGeometryBounds, entityId, &AzFramework::BoundsRequests::GetWorldBounds);

                if (!visibleGeometryBounds.IsValid() || !visibleGeometryBounds.Overlaps(volume.m_bounds))
                {
                    continue;
                }

                // The source hands back a triangle soup with no polygon topology, so it
                // reconstructs the edges and faces a modeller would recognise - see
                // VisibleGeometryVertexSource. Every mode is therefore served here, not just
                // Vertex.
                switch (m_mode)
                {
                case SnapMode::Edge:
                    m_visibleGeometrySource.CollectSnapEdges(entityId, volume, m_edgeCandidates);
                    break;
                case SnapMode::EdgeMidpoint:
                    m_visibleGeometrySource.CollectSnapEdgeMidpoints(entityId, volume, m_candidates);
                    break;
                case SnapMode::FaceCenter:
                    m_visibleGeometrySource.CollectSnapFaceCenters(entityId, volume, m_candidates);
                    break;
                case SnapMode::Vertex:
                default:
                    m_visibleGeometrySource.CollectSnapVertices(entityId, volume, m_candidates);
                    break;
                }

                continue;
            }

            // Coarse rejection before walking any vertices.
            // @note With several sources on one entity EventResult only reports the last one's
            // bounds, so the check is deliberately conservative: an invalid/absent result falls
            // through to the collect call rather than skipping the entity. The per-vertex
            // cone test inside CollectSnapVertices is what guarantees correctness; this is
            // purely an optimisation.
            AZ::Aabb sourceBounds = AZ::Aabb::CreateNull();
            VertexSourceRequestBus::EventResult(
                sourceBounds, entityId, &VertexSourceRequests::GetSnapVertexBounds);

            if (sourceBounds.IsValid() && !sourceBounds.Overlaps(volume.m_bounds))
            {
                continue;
            }

            switch (m_mode)
            {
            case SnapMode::Edge:
                VertexSourceRequestBus::Event(
                    entityId, &VertexSourceRequests::CollectSnapEdges, volume, m_edgeCandidates);
                break;
            case SnapMode::EdgeMidpoint:
                VertexSourceRequestBus::Event(
                    entityId, &VertexSourceRequests::CollectSnapEdgeMidpoints, volume, m_candidates);
                break;
            case SnapMode::FaceCenter:
                VertexSourceRequestBus::Event(
                    entityId, &VertexSourceRequests::CollectSnapFaceCenters, volume, m_candidates);
                break;
            case SnapMode::Vertex:
            default:
                VertexSourceRequestBus::Event(
                    entityId, &VertexSourceRequests::CollectSnapVertices, volume, m_candidates);
                break;
            }
        }

    }

    bool VertexSnapper::IsExcludedBySourceIndex(const SnapVertex& candidate, const SnapQueryConfig& config) const
    {
        // The exclusion list is a set of *vertex* handles - it exists so the vertex being dragged
        // cannot snap to itself. In every other mode the candidate index means something else
        // entirely (an edge handle, a polygon ordinal), so applying it there would arbitrarily
        // blank out whichever edge or face happened to share a number with the dragged vertex.
        if (m_mode != SnapMode::Vertex || config.m_excludeSourceIndices.empty())
        {
            return false;
        }

        return candidate.m_entityId == config.m_excludeEntity &&
            AZStd::find(
                   config.m_excludeSourceIndices.begin(), config.m_excludeSourceIndices.end(),
                   candidate.m_sourceIndex) != config.m_excludeSourceIndices.end();
    }

    AZStd::optional<SnapResult> VertexSnapper::QueryPointSnap(
        const AzFramework::CameraState& cameraState,
        const AzFramework::ScreenPoint& screenPoint,
        const SnapQueryConfig& config) const
    {
        if (m_candidates.empty())
        {
            return AZStd::nullopt;
        }

        const float cursorX = aznumeric_cast<float>(screenPoint.m_x);
        const float cursorY = aznumeric_cast<float>(screenPoint.m_y);

        // Score every candidate that survives the screen-space test, then consider them in order.
        // Scoring and picking are separated because the occlusion test below needs to be able to
        // fall through to the next best candidate, which a single-pass "keep the best" loop
        // cannot do.
        m_scored.clear();
        for (const SnapVertex& candidate : m_candidates)
        {
            if (IsExcludedBySourceIndex(candidate, config))
            {
                continue;
            }

            const AZ::Vector3 cameraToVertex = candidate.m_worldPosition - cameraState.m_position;
            const float depth = cameraToVertex.Dot(cameraState.m_forward);
            if (depth < cameraState.m_nearClip || depth > config.m_maxWorldDistance)
            {
                continue;
            }

            const AzFramework::ScreenPoint projected = AzFramework::WorldToScreen(candidate.m_worldPosition, cameraState);
            const float deltaX = aznumeric_cast<float>(projected.m_x) - cursorX;
            const float deltaY = aznumeric_cast<float>(projected.m_y) - cursorY;
            const float screenDistance = AZStd::sqrt(deltaX * deltaX + deltaY * deltaY);
            if (screenDistance > config.m_screenRadiusPixels)
            {
                continue;
            }

            m_scored.push_back(ScoredCandidate{ candidate, screenDistance, depth });
        }

        return PickBestUnoccluded(cameraState, config);
    }

    AZStd::optional<SnapResult> VertexSnapper::QueryEdgeSnap(
        const AzFramework::CameraState& cameraState,
        const AzFramework::ScreenPoint& screenPoint,
        const SnapQueryVolume& volume,
        const SnapQueryConfig& config) const
    {
        if (m_edgeCandidates.empty())
        {
            return AZStd::nullopt;
        }

        const float cursorX = aznumeric_cast<float>(screenPoint.m_x);
        const float cursorY = aznumeric_cast<float>(screenPoint.m_y);

        // Unlike a vertex, an edge has no single position - the target is wherever along the
        // segment comes closest to the line of sight. Each edge is reduced to that one point and
        // then scored exactly like a vertex candidate, so ranking and occlusion are shared.
        m_scored.clear();
        for (const SnapEdge& edge : m_edgeCandidates)
        {
            const AZ::Vector3 closestOnEdge =
                ClosestPointOnSegmentToRay(edge.m_start, edge.m_end, volume.m_rayOrigin, volume.m_rayDirection);

            if (!volume.Contains(closestOnEdge))
            {
                continue;
            }

            const AZ::Vector3 cameraToPoint = closestOnEdge - cameraState.m_position;
            const float depth = cameraToPoint.Dot(cameraState.m_forward);
            if (depth < cameraState.m_nearClip || depth > config.m_maxWorldDistance)
            {
                continue;
            }

            const AzFramework::ScreenPoint projected = AzFramework::WorldToScreen(closestOnEdge, cameraState);
            const float deltaX = aznumeric_cast<float>(projected.m_x) - cursorX;
            const float deltaY = aznumeric_cast<float>(projected.m_y) - cursorY;
            const float screenDistance = AZStd::sqrt(deltaX * deltaX + deltaY * deltaY);
            if (screenDistance > config.m_screenRadiusPixels)
            {
                continue;
            }

            m_scored.push_back(
                ScoredCandidate{ SnapVertex(closestOnEdge, edge.m_entityId, edge.m_sourceIndex), screenDistance, depth });
        }

        return PickBestUnoccluded(cameraState, config);
    }

    AZStd::optional<SnapResult> VertexSnapper::QueryFaceSnap(
        const AzFramework::CameraState& cameraState, const SnapQueryVolume& volume, const SnapQueryConfig& config) const
    {
        AzFramework::RenderGeometry::RayRequest rayRequest;
        rayRequest.m_startWorldPosition = volume.m_rayOrigin;
        rayRequest.m_endWorldPosition = volume.m_rayOrigin + volume.m_rayDirection * volume.m_maxDistance;
        rayRequest.m_onlyVisible = true;

        // Whatever is being dragged must not be its own snap target.
        if (config.m_excludeEntity.IsValid() && !config.m_includeExcludedEntity)
        {
            rayRequest.m_entityFilter.m_ignoreEntities.insert(config.m_excludeEntity);
        }

        for (const AZ::EntityId entityId : config.m_excludeEntities)
        {
            rayRequest.m_entityFilter.m_ignoreEntities.insert(entityId);
        }

        const AZStd::optional<AZ::Vector3> hit = AzToolsFramework::FindClosestPickIntersection(rayRequest);
        if (!hit.has_value())
        {
            return AZStd::nullopt;
        }

        // No occlusion test needed: the raycast already returns the *first* surface along the ray,
        // so the result is visible by construction.
        SnapResult result;
        result.m_worldPosition = hit.value();
        result.m_screenDistance = 0.0f;

        // The intersector reports a position, not which entity owned it, through this overload -
        // the snapped point is all a consumer needs for face snapping.
        (void)cameraState;
        return result;
    }

    AZStd::optional<SnapResult> VertexSnapper::PickBestUnoccluded(
        const AzFramework::CameraState& cameraState, const SnapQueryConfig& config) const
    {
        if (m_scored.empty())
        {
            return AZStd::nullopt;
        }

        // Nearest to the cursor wins. Within half a pixel treat it as a tie and prefer the one
        // closest to the camera, so front faces snap before the geometry behind them.
        AZStd::sort(
            m_scored.begin(), m_scored.end(),
            [](const ScoredCandidate& lhs, const ScoredCandidate& rhs)
            {
                if (lhs.m_screenDistance < rhs.m_screenDistance - 0.5f)
                {
                    return true;
                }
                if (rhs.m_screenDistance < lhs.m_screenDistance - 0.5f)
                {
                    return false;
                }
                return lhs.m_depth < rhs.m_depth;
            });

        const bool occlusionEnabled = cl_editorTweaksSnapOcclusion;
        const int maxOcclusionTests = cl_editorTweaksSnapMaxOcclusionTests;
        int occlusionTests = 0;

        for (const ScoredCandidate& scored : m_scored)
        {
            if (occlusionEnabled && occlusionTests < maxOcclusionTests)
            {
                ++occlusionTests;
                if (IsOccluded(scored.m_vertex, cameraState, config))
                {
                    continue;
                }
            }

            SnapResult result;
            result.m_worldPosition = scored.m_vertex.m_worldPosition;
            result.m_entityId = scored.m_vertex.m_entityId;
            result.m_sourceIndex = scored.m_vertex.m_sourceIndex;
            result.m_screenDistance = scored.m_screenDistance;
            return result;
        }

        return AZStd::nullopt;
    }

    bool VertexSnapper::IsOccluded(
        const SnapVertex& candidate, const AzFramework::CameraState& cameraState, const SnapQueryConfig& config) const
    {
        const AZ::Vector3 cameraToVertex = candidate.m_worldPosition - cameraState.m_position;
        const float distanceToVertex = cameraToVertex.GetLength();
        if (distanceToVertex <= AZ::Constants::FloatEpsilon)
        {
            return false;
        }

        // A vertex sits *on* a surface, so a ray run all the way to it would reliably hit the very
        // face it belongs to and report every vertex as occluded. Stopping the ray short by a bias
        // means anything it does hit is genuinely in front, and the test reduces to "did we hit
        // something". The bias scales with distance so it stays meaningful at any zoom level.
        // Read the CVARs into plain floats first. AZ_CVAR declares a wrapper type, and passing two
        // of them (or one plus a float) straight to AZStd::max leaves T ambiguous between the
        // wrapper and its base type.
        const float biasFraction = cl_editorTweaksSnapOcclusionBias;
        const float minimumBias = cl_editorTweaksSnapOcclusionMinBias;
        const float bias = AZStd::max(biasFraction * distanceToVertex, minimumBias);

        if (distanceToVertex <= bias)
        {
            return false;
        }

        const AZ::Vector3 directionToVertex = cameraToVertex / distanceToVertex;

        AzFramework::RenderGeometry::RayRequest rayRequest;
        rayRequest.m_startWorldPosition = cameraState.m_position;
        rayRequest.m_endWorldPosition = cameraState.m_position + directionToVertex * (distanceToVertex - bias);
        rayRequest.m_onlyVisible = true;

        // Never let the geometry being dragged occlude its own target. The entity that *owns* the
        // candidate is deliberately not ignored - that is what makes a vertex on the far side of a
        // solid correctly count as hidden.
        if (config.m_excludeEntity.IsValid())
        {
            rayRequest.m_entityFilter.m_ignoreEntities.insert(config.m_excludeEntity);
        }

        for (const AZ::EntityId entityId : config.m_excludeEntities)
        {
            rayRequest.m_entityFilter.m_ignoreEntities.insert(entityId);
        }

        return AzToolsFramework::FindClosestPickIntersection(rayRequest).has_value();
    }
} // namespace EditorTweaks
