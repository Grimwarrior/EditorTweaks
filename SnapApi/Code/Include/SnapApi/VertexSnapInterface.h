/*
 * SnapApi - Vertex Snapping
 *
 * The "consumer" half of the vertex snapping API. Tools ask the snapper for the vertex
 * nearest the cursor; the snapper gathers candidates from every VertexSourceRequestBus
 * handler (see VertexSnapBus.h).
 *
 * Reached through AZ::Interface rather than a free function on purpose. The gem that
 * implements the snapper is a GEM_MODULE, and CMake MODULE libraries cannot be linked
 * against, so every cross-gem call has to be virtual dispatch through the shared
 * AZ::Environment. That indirection is also what makes the snapper optional: with it
 * uninstalled, Get() simply returns null and every wrapper below degrades to a no-op.
 */

#pragma once

#include <SnapApi/VertexSnapBus.h>

#include <AzCore/Component/EntityId.h>
#include <AzCore/Interface/Interface.h>
#include <AzCore/Math/Vector3.h>
#include <AzCore/RTTI/RTTI.h>
#include <AzCore/base.h>
#include <AzCore/std/containers/vector.h>
#include <AzCore/std/optional.h>
#include <AzFramework/Viewport/ScreenGeometry.h>
#include <AzFramework/Viewport/ViewportId.h>

namespace SnapApi
{
    //! Tuning for a single snap query.
    struct SnapQueryConfig
    {
        //! How close (in viewport pixels) a vertex must project to the cursor to be a candidate.
        float m_screenRadiusPixels = 12.0f;
        //! Vertices further than this from the camera are ignored.
        float m_maxWorldDistance = 200.0f;
        //! Skip this entity entirely. Normally the entity currently being dragged.
        AZ::EntityId m_excludeEntity;
        //! Skip all of these entities entirely, unconditionally. Used when dragging a whole
        //! selection: every selected entity moves together, so none of them are valid targets.
        //! @note Unlike m_excludeEntity these are never re-included by m_includeExcludedEntity.
        AZStd::vector<AZ::EntityId> m_excludeEntities;
        //! When set, vertices from m_excludeEntity are considered after all. Sub-element editing
        //! (dragging one WhiteBox vertex onto another in the same mesh) wants this.
        bool m_includeExcludedEntity = false;
        //! Vertices of m_excludeEntity whose SnapVertex::m_sourceIndex appears here are rejected.
        //! Lets a sub-element tool exclude the geometry it is currently dragging - one entry for
        //! a single vertex, several for an edge or polygon - while still snapping to the rest of
        //! its own mesh. Empty means nothing is excluded.
        //! @note A flat scan; kept as a vector because these are always tiny (1-8 entries).
        AZStd::vector<AZ::s64> m_excludeSourceIndices;
    };

    //! The vertex chosen by a snap query.
    struct SnapResult
    {
        AZ::Vector3 m_worldPosition = AZ::Vector3::CreateZero();
        AZ::EntityId m_entityId;
        AZ::s64 m_sourceIndex = 0;
        float m_screenDistance = 0.0f; //!< Distance in pixels from the cursor to the chosen vertex.
    };

    //! What kind of geometry snapping targets. One mode is active at a time, the way Blender's
    //! snap-to selector works.
    //!
    //! Vertex, EdgeMidpoint and FaceCenter are all *point* modes - the source publishes a set of
    //! discrete positions and the same pipeline picks the nearest to the cursor. Edge and Face are
    //! continuous: the target is a position computed along a segment or across a surface, so they
    //! each need their own query.
    enum class SnapMode
    {
        Off,
        Vertex,
        Edge,
        EdgeMidpoint,
        Face,
        FaceCenter
    };

    //! Editor-wide vertex snapping service. Registered by whichever gem implements it (EditorTweaks).
    class IVertexSnapper
    {
    public:
        AZ_RTTI(IVertexSnapper, "{6B1F4C3A-2D57-4E88-9A0C-71E5D3B84F12}");

        virtual ~IVertexSnapper() = default;

        //! The active snap mode, or SnapMode::Off when snapping is switched off.
        virtual SnapMode GetSnapMode() const = 0;
        virtual void SetSnapMode(SnapMode mode) = 0;

        //! Is any snap mode active. Callers should check this before querying so they can skip
        //! building exclusion lists and so on entirely.
        virtual bool IsSnappingEnabled() const = 0;

        //! Find the snap target under the cursor for the active mode.
        //! @return The chosen position, or nothing when snapping is off or nothing is in range.
        virtual AZStd::optional<SnapResult> QuerySnapTarget(
            AzFramework::ViewportId viewportId,
            const AzFramework::ScreenPoint& screenPoint,
            const SnapQueryConfig& config) const = 0;
    };

    using VertexSnapInterface = AZ::Interface<IVertexSnapper>;

    //! Convenience wrapper. Safe to call when the snapper gem is not installed - returns nothing.
    inline AZStd::optional<SnapResult> QuerySnapTarget(
        const AzFramework::ViewportId viewportId,
        const AzFramework::ScreenPoint& screenPoint,
        const SnapQueryConfig& config)
    {
        if (const auto* snapper = VertexSnapInterface::Get())
        {
            return snapper->QuerySnapTarget(viewportId, screenPoint, config);
        }
        return AZStd::nullopt;
    }

    //! Convenience wrapper. False when the snapper gem is not installed.
    inline bool IsSnappingEnabled()
    {
        const auto* snapper = VertexSnapInterface::Get();
        return snapper != nullptr && snapper->IsSnappingEnabled();
    }

    //! Convenience wrapper. SnapMode::Off when the snapper gem is not installed.
    inline SnapMode GetSnapMode()
    {
        const auto* snapper = VertexSnapInterface::Get();
        return snapper != nullptr ? snapper->GetSnapMode() : SnapMode::Off;
    }
} // namespace SnapApi
