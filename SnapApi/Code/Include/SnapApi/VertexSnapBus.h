/*
 * SnapApi - Vertex Snapping
 *
 * The "provider" half of the vertex snapping API. Any component that owns geometry can
 * implement VertexSourceRequestBus to contribute snappable vertices to the editor-wide
 * snapper.
 *
 * This header must stay free of anything that would require linking: everything here is
 * either an EBus declaration or an inline definition. That is what lets a provider gem
 * (WhiteBox) and the gem that implements the snapper (EditorTweaks) share these types
 * without either one depending on the other, and lets a provider build and run when the
 * snapper is not installed at all.
 */

#pragma once

#include <AzCore/Component/ComponentBus.h>
#include <AzCore/Math/Aabb.h>
#include <AzCore/Math/MathUtils.h>
#include <AzCore/Math/Vector3.h>
#include <AzCore/std/containers/vector.h>

namespace SnapApi
{
    //! A single candidate snap point contributed by a component.
    struct SnapVertex
    {
        SnapVertex() = default;
        SnapVertex(const AZ::Vector3& worldPosition, const AZ::EntityId entityId, const AZ::s64 sourceIndex)
            : m_worldPosition(worldPosition)
            , m_entityId(entityId)
            , m_sourceIndex(sourceIndex)
        {
        }

        AZ::Vector3 m_worldPosition = AZ::Vector3::CreateZero(); //!< Position in world space.
        AZ::EntityId m_entityId; //!< The entity that contributed this vertex.
        //! Opaque, source-defined identifier. WhiteBox stores the VertexHandle index here so a
        //! consumer can tell "same vertex" from "coincident vertex" if it cares. Consumers that
        //! do not understand the source should ignore this.
        //! @note Signed because the source indices it wraps (e.g. White Box handles) use -1 as
        //! their invalid value, and a numeric cast to an unsigned type would assert on that.
        AZ::s64 m_sourceIndex = 0;
    };

    //! A candidate edge contributed by a component, in world space.
    struct SnapEdge
    {
        SnapEdge() = default;
        SnapEdge(const AZ::Vector3& start, const AZ::Vector3& end, const AZ::EntityId entityId, const AZ::s64 sourceIndex)
            : m_start(start)
            , m_end(end)
            , m_entityId(entityId)
            , m_sourceIndex(sourceIndex)
        {
        }

        AZ::Vector3 m_start = AZ::Vector3::CreateZero();
        AZ::Vector3 m_end = AZ::Vector3::CreateZero();
        AZ::EntityId m_entityId;
        AZ::s64 m_sourceIndex = 0;
    };

    //! The region a snap query cares about: a thin cone around the cursor ray.
    //!
    //! Sources test each of their vertices against this before adding it to the result. The test
    //! is a handful of flops and rejects effectively everything, which matters because this runs
    //! for every vertex of every nearby mesh on every mouse move. An AABB around the whole ray
    //! would be far cheaper to test but barely rejects anything - a long ray's bounding box swaps
    //! most of the scene - which just pushes the cost into the (much more expensive) screen-space
    //! projection stage.
    struct SnapQueryVolume
    {
        AZ::Vector3 m_rayOrigin = AZ::Vector3::CreateZero();
        AZ::Vector3 m_rayDirection = AZ::Vector3::CreateAxisY(); //!< Normalised.
        float m_maxDistance = 0.0f;
        //! Cone radius grows with distance under perspective...
        float m_radiusPerDistance = 0.0f;
        //! ...and is constant under orthographic. Summing covers both.
        float m_radiusConstant = 0.0f;
        //! Conservative AABB of the whole cone, for rejecting an entire source cheaply before
        //! touching its vertices at all.
        AZ::Aabb m_bounds = AZ::Aabb::CreateNull();

        //! Is @p worldPosition inside the cone.
        bool Contains(const AZ::Vector3& worldPosition) const
        {
            const AZ::Vector3 toPoint = worldPosition - m_rayOrigin;

            const float distanceAlongRay = toPoint.Dot(m_rayDirection);
            if (distanceAlongRay < 0.0f || distanceAlongRay > m_maxDistance)
            {
                return false;
            }

            const float radius = m_radiusConstant + m_radiusPerDistance * distanceAlongRay;
            const AZ::Vector3 offsetFromRay = toPoint - m_rayDirection * distanceAlongRay;

            return offsetFromRay.GetLengthSq() <= radius * radius;
        }

        //! Could a segment overlap the cone. Conservative: tests the segment's bounding sphere,
        //! which is cheap and never rejects a segment that really does intersect.
        bool IntersectsSegment(const AZ::Vector3& start, const AZ::Vector3& end) const
        {
            const AZ::Vector3 center = (start + end) * 0.5f;
            const float radius = (end - start).GetLength() * 0.5f;
            return IntersectsSphere(center, radius);
        }

        //! Could a sphere overlap the cone. Conservative - false means definitely no overlap.
        //! Lets a source reject a whole block of vertices at once by testing their bounding
        //! sphere, so large meshes do not have to be walked point by point.
        bool IntersectsSphere(const AZ::Vector3& center, const float radius) const
        {
            const AZ::Vector3 toCenter = center - m_rayOrigin;

            const float distanceAlongRay = toCenter.Dot(m_rayDirection);
            if (distanceAlongRay < -radius || distanceAlongRay > m_maxDistance + radius)
            {
                return false;
            }

            // Clamp to the segment so spheres straddling either end are still measured against
            // the nearest point on the cone axis rather than an extrapolated one.
            const float clampedDistance = AZ::GetClamp(distanceAlongRay, 0.0f, m_maxDistance);
            const float coneRadius = m_radiusConstant + m_radiusPerDistance * clampedDistance;
            const AZ::Vector3 offsetFromRay = toCenter - m_rayDirection * clampedDistance;

            const float allowed = coneRadius + radius;
            return offsetFromRay.GetLengthSq() <= allowed * allowed;
        }
    };

    //! Implemented by components that can contribute snappable vertices.
    //! Addressed by EntityId (AZ::ComponentBus), handler policy Multiple, so several components
    //! on the same entity may each contribute.
    class VertexSourceRequests : public AZ::ComponentBus
    {
    public:
        //! Append every vertex inside @p volume to @p out.
        //!
        //! @note Runs on every mouse move while snapping is active, so implementations should
        //! keep their world-space vertex positions cached (invalidated when the mesh or transform
        //! changes) and do nothing here but a tight loop of SnapQueryVolume::Contains. Rebuilding
        //! the positions, allocating, or making per-vertex EBus/API calls in here is what makes
        //! dragging feel heavy.
        virtual void CollectSnapVertices(const SnapQueryVolume& volume, AZStd::vector<SnapVertex>& out) const = 0;

        //!@{
        //! Optional extra candidate sets, for the snap modes beyond plain vertices.
        //!
        //! Edge midpoints and face centres are *points*, so they run through exactly the same
        //! pipeline as vertices - a source that can provide them gets those modes for free.
        //! Edges are segments and are queried differently (closest point along the segment to the
        //! cursor ray).
        //!
        //! All three default to contributing nothing, so a source only implements what it can
        //! describe well. A source that only knows triangles, for instance, has no meaningful
        //! notion of a polygon border and is better off leaving edges alone.
        virtual void CollectSnapEdges(
            [[maybe_unused]] const SnapQueryVolume& volume, [[maybe_unused]] AZStd::vector<SnapEdge>& out) const
        {
        }

        virtual void CollectSnapEdgeMidpoints(
            [[maybe_unused]] const SnapQueryVolume& volume, [[maybe_unused]] AZStd::vector<SnapVertex>& out) const
        {
        }

        virtual void CollectSnapFaceCenters(
            [[maybe_unused]] const SnapQueryVolume& volume, [[maybe_unused]] AZStd::vector<SnapVertex>& out) const
        {
        }
        //!@}

        //! Coarse world-space bounds of everything this source could contribute.
        //! Used to reject the source before CollectSnapVertices is called. Return a null Aabb
        //! (AZ::Aabb::CreateNull()) when the source has nothing to offer or is not ready yet.
        virtual AZ::Aabb GetSnapVertexBounds() const = 0;

    protected:
        ~VertexSourceRequests() = default;
    };

    using VertexSourceRequestBus = AZ::EBus<VertexSourceRequests>;
} // namespace SnapApi
