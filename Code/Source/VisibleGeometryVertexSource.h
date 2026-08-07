#pragma once

#include <SnapApi/VertexSnapBus.h>

#include <AzCore/Component/EntityId.h>
#include <AzCore/Math/Transform.h>
#include <AzCore/Math/Vector3.h>
#include <AzCore/std/containers/unordered_map.h>
#include <AzCore/std/containers/vector.h>

namespace EditorTweaks
{
    // EditorTweaks *is* the implementation of the SnapApi contract, so its types are used
    // here constantly and unqualified. Scoped to this namespace rather than global, so the
    // names are only visible to code that is already inside EditorTweaks.
    using namespace SnapApi;
    //! Snap candidates for entities that do not implement VertexSourceRequestBus themselves.
    //!
    //! Rather than reading Atom model assets directly, this goes through
    //! AzFramework::VisibleGeometryRequestBus, which Atom's MeshComponentController implements
    //! (alongside anything else that wants to publish geometry). Two benefits: EditorTweaks needs
    //! no Atom dependency at all, and any future component implementing that bus becomes a snap
    //! source for free.
    //!
    //! What that bus hands back is an indexed triangle soup with no polygon topology, so edges and
    //! face centres have to be *reconstructed*: adjacent triangles are compared and only edges
    //! where the surface actually creases (or ends) are kept, which recovers the wireframe a
    //! modeller would recognise instead of every triangulation diagonal.
    //!
    //! BuildVisibleGeometry returns the whole soup and allocates while doing it, so it is far too
    //! expensive to call per mouse move. Everything is cached per entity, keyed on the world
    //! transform it was built with, and evicted once it stops being queried.
    class VisibleGeometryVertexSource
    {
    public:
        //!@{
        //! Append this entity's candidates that fall inside @p volume. Builds (or rebuilds) the
        //! entity's cache on demand; does nothing for entities with no visible geometry.
        void CollectSnapVertices(AZ::EntityId entityId, const SnapQueryVolume& volume, AZStd::vector<SnapVertex>& out);
        void CollectSnapEdges(AZ::EntityId entityId, const SnapQueryVolume& volume, AZStd::vector<SnapEdge>& out);
        void CollectSnapEdgeMidpoints(AZ::EntityId entityId, const SnapQueryVolume& volume, AZStd::vector<SnapVertex>& out);
        void CollectSnapFaceCenters(AZ::EntityId entityId, const SnapQueryVolume& volume, AZStd::vector<SnapVertex>& out);
        //!@}

        //! Drop caches for entities that have not been queried recently. Call once per query.
        void EvictStaleCaches();

        //! Forget everything. Used when snapping is switched off so the memory is not held.
        void Clear();

    private:
        //! A run of spatially adjacent items plus their bounding sphere. Testing the sphere against
        //! the query cone rejects the whole run at once, which is what keeps a large mesh from
        //! being walked item by item on every mouse move.
        struct Block
        {
            AZ::Vector3 m_center = AZ::Vector3::CreateZero();
            float m_radius = 0.0f;
            AZ::u32 m_begin = 0;
            AZ::u32 m_end = 0;
        };

        struct EntityCache
        {
            //! The transform the world positions were baked with - a mismatch means rebuild.
            AZ::Transform m_worldTransform = AZ::Transform::CreateIdentity();

            AZStd::vector<AZ::Vector3> m_worldPositions;
            AZStd::vector<Block> m_positionBlocks;

            //! Feature edges only - creases and boundaries, not triangulation diagonals.
            AZStd::vector<SnapEdge> m_edges;
            AZStd::vector<Block> m_edgeBlocks;

            //! Centroid of each group of coplanar connected triangles, i.e. the centre of the
            //! quad or n-gon a modeller would see rather than of one of its triangles.
            AZStd::vector<AZ::Vector3> m_faceCenters;
            AZStd::vector<Block> m_faceCenterBlocks;

            //! Query counter when this cache was last used, for eviction.
            AZ::u64 m_lastUsedQuery = 0;
            //! Query counter when this cache was last built. Used to retry entities that came back
            //! empty, since a model that is still streaming in reports no geometry and would
            //! otherwise never be looked at again.
            AZ::u64 m_lastBuildQuery = 0;
            //! The entity was inspected and had no usable geometry. Kept so it is not rebuilt on
            //! every single query.
            bool m_empty = false;
            //! Set once the cache has been built at least once, so a genuinely empty result is
            //! distinguishable from a default-constructed entry.
            bool m_built = false;
            //! Whether the edge/face arrays were populated. Reconstructing topology costs far more
            //! than collecting positions, so it is only done when a mode actually needs it.
            bool m_topologyBuilt = false;
        };

        //! Fetch the entity's cache, rebuilding it if the entity has moved or it is new.
        //! @param needTopology when true the edge and face-centre arrays are guaranteed populated,
        //! at the cost of the reconstruction pass. Vertex snapping does not need them.
        //! @return Null when the entity has no usable geometry.
        EntityCache* AcquireCache(AZ::EntityId entityId, bool needTopology);

        //! Build (or rebuild) the cache for @p entityId at @p worldTransform.
        void BuildCache(
            AZ::EntityId entityId, const AZ::Transform& worldTransform, bool buildTopology, EntityCache& cache);

        //! Group an already spatially sorted point list into bounding-sphere blocks.
        static void BuildPointBlocks(const AZStd::vector<AZ::Vector3>& positions, AZStd::vector<Block>& blocks);

        AZStd::unordered_map<AZ::EntityId, EntityCache> m_caches;
        AZ::u64 m_queryCounter = 0;
    };
} // namespace EditorTweaks
