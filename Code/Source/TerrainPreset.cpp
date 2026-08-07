#include "TerrainPreset.h"

#include <AzCore/Casting/numeric_cast.h>
#include <AzCore/Component/ComponentBus.h>
#include <AzCore/Math/Vector3.h>
#include <AzCore/std/any.h>
#include <AzCore/std/containers/vector.h>
#include <AzCore/std/string/string.h>

#include <AzToolsFramework/API/ToolsApplicationAPI.h>
#include <AzToolsFramework/Component/EditorComponentAPIBus.h>
#include <AzToolsFramework/Entity/EditorEntityAPIBus.h>
#include <AzToolsFramework/PropertyTreeEditor/PropertyTreeEditor.h>

namespace EditorTweaks
{
    namespace TerrainPreset
    {
        namespace
        {
            using EntityType = AzToolsFramework::EditorComponentAPIRequests::EntityType;

            // ── The shape of the terrain this builds ──────────────────────────────────
            //
            // A 1km square starting at the origin, 100m of vertical range, with gentle noise for
            // height. Big enough to be a landscape rather than a test patch, small enough that the
            // heightfield does not take a noticeable moment to build.

            constexpr float TerrainSizeMetres = 1024.0f;
            constexpr float TerrainHeightMetres = 100.0f;

            //! Vertical extent of the terrain *world*, which is a separate thing from the box: the
            //! box says where terrain exists, this says what range of heights can be represented.
            constexpr float WorldMinHeight = 0.0f;
            constexpr float WorldMaxHeight = 1024.0f;

            //! Metres between height samples. 1 is the engine default and a reasonable balance;
            //! lower is more detail and more memory.
            constexpr float HeightQueryResolution = 1.0f;

            //! Noise frequency. Low values give broad rolling hills; high values give a rough
            //! surface that reads as noise rather than terrain.
            constexpr float NoiseFrequency = 0.01f;

            //! Side length of the vegetation area. Smaller than the terrain on purpose - planting
            //! a full square kilometre on first click would take a noticeable while.
            constexpr float VegetationAreaMetres = 128.0f;

            // ── Component plumbing ────────────────────────────────────────────────────

            //! Resolve a component by display name, trying each category in turn.
            //!
            //! The category matters and is easy to get wrong. Components declare which Add
            //! Component menu they belong to, and level components such as Terrain World appear
            //! *only* under Level - asking for them as Game components returns nothing at all,
            //! which looks exactly like the owning gem being disabled.
            AZ::Uuid FindComponentTypeId(const char* componentName, const AZStd::vector<EntityType>& categories)
            {
                for (const EntityType category : categories)
                {
                    AZStd::vector<AZ::Uuid> typeIds;
                    AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                        typeIds, &AzToolsFramework::EditorComponentAPIRequests::FindComponentTypeIdsByEntityType,
                        AZStd::vector<AZStd::string>{ componentName }, category);

                    if (!typeIds.empty() && !typeIds.front().IsNull())
                    {
                        return typeIds.front();
                    }
                }

                return AZ::Uuid::CreateNull();
            }

            //! Components that go on an ordinary entity. Level is tried as a fallback because the
            //! categories are advisory and a component may be reachable from either.
            AZ::Uuid FindEntityComponentTypeId(const char* componentName)
            {
                return FindComponentTypeId(componentName, { EntityType::Game, EntityType::Level });
            }

            AZ::Uuid FindLevelComponentTypeId(const char* componentName)
            {
                return FindComponentTypeId(componentName, { EntityType::Level, EntityType::Game });
            }

            //! Add a component and hand back the instance, so its properties can be set.
            AZ::EntityComponentIdPair AddComponentOfType(
                const AZ::EntityId entityId, const char* componentName, const AZ::Uuid typeId)
            {
                if (typeId.IsNull())
                {
                    AZ_Warning(
                        "EditorTweaks", false,
                        "Terrain preset needs a '%s' component, which is not registered. Is the gem that "
                        "provides it enabled for this project?",
                        componentName);
                    return AZ::EntityComponentIdPair();
                }

                AzToolsFramework::EditorComponentAPIRequests::AddComponentsOutcome outcome =
                    AZ::Failure(AZStd::string());
                AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                    outcome, &AzToolsFramework::EditorComponentAPIRequests::AddComponentOfType, entityId, typeId);

                if (!outcome.IsSuccess() || outcome.GetValue().empty())
                {
                    AZ_Warning(
                        "EditorTweaks", false, "Terrain preset could not add '%s': %s", componentName,
                        outcome.IsSuccess() ? "no component returned" : outcome.GetError().c_str());
                    return AZ::EntityComponentIdPair();
                }

                return outcome.GetValue().front();
            }

            AZ::EntityComponentIdPair AddComponent(const AZ::EntityId entityId, const char* componentName)
            {
                return AddComponentOfType(entityId, componentName, FindEntityComponentTypeId(componentName));
            }

            //! Add a component unless the entity already has one.
            //!
            //! Needed for components that pull each other in. The two heightfield colliders depend
            //! on one another and Landscape Canvas adds them as a pair, so depending on how the
            //! entity was built one may already be there - and asking for it again just logs a
            //! failure that means nothing.
            void AddComponentIfMissing(const AZ::EntityId entityId, const char* componentName)
            {
                const AZ::Uuid typeId = FindEntityComponentTypeId(componentName);
                if (typeId.IsNull())
                {
                    AZ_Warning(
                        "EditorTweaks", false,
                        "Terrain preset needs a '%s' component, which is not registered. Is the gem that "
                        "provides it enabled for this project?",
                        componentName);
                    return;
                }

                bool alreadyPresent = false;
                AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                    alreadyPresent, &AzToolsFramework::EditorComponentAPIRequests::HasComponentOfType, entityId,
                    typeId);

                if (!alreadyPresent)
                {
                    AddComponentOfType(entityId, componentName, typeId);
                }
            }

            bool SetProperty(
                const AZ::EntityComponentIdPair& component, const char* propertyPath, const AZStd::any& value)
            {
                if (!component.GetEntityId().IsValid())
                {
                    return false;
                }

                AzToolsFramework::EditorComponentAPIRequests::PropertyOutcome outcome =
                    AZ::Failure(AZStd::string());
                AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                    outcome, &AzToolsFramework::EditorComponentAPIRequests::SetComponentProperty, component,
                    AZStd::string_view(propertyPath), value);

                AZ_Warning(
                    "EditorTweaks", outcome.IsSuccess(), "Terrain preset could not set '%s': %s", propertyPath,
                    outcome.IsSuccess() ? "" : outcome.GetError().c_str());

                return outcome.IsSuccess();
            }

            //! Append an entity id to a container property.
            //!
            //! SetComponentProperty cannot do this - it replaces a value, and a gradient list is a
            //! *container* of entity ids. Containers are only reachable through a
            //! PropertyTreeEditor, which has to be built for the component first.
            bool AppendToContainer(
                const AZ::EntityComponentIdPair& component, const char* propertyPath, const AZ::EntityId value)
            {
                if (!component.GetEntityId().IsValid())
                {
                    return false;
                }

                AzToolsFramework::EditorComponentAPIRequests::PropertyTreeOutcome treeOutcome =
                    AZ::Failure(AZStd::string());
                AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                    treeOutcome, &AzToolsFramework::EditorComponentAPIRequests::BuildComponentPropertyTreeEditor,
                    component);

                if (!treeOutcome.IsSuccess())
                {
                    AZ_Warning(
                        "EditorTweaks", false, "Terrain preset could not inspect '%s': %s", propertyPath,
                        treeOutcome.GetError().c_str());
                    return false;
                }

                AzToolsFramework::PropertyTreeEditor tree = treeOutcome.GetValue();
                const auto appendOutcome = tree.AppendContainerItem(propertyPath, AZStd::any(value));

                if (appendOutcome.IsSuccess())
                {
                    return true;
                }

                // Print the component's real property paths. Container schemas differ between
                // components that look alike, and a path that is merely *wrong* fails in exactly
                // the same way as one that is unsupported - this is the difference between a
                // one-line fix and guesswork.
                AZ_Warning(
                    "EditorTweaks", false, "Terrain preset could not fill '%s': %s. This component offers:",
                    propertyPath, appendOutcome.GetError().c_str());

                AZStd::vector<AZStd::string> available;
                AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                    available, &AzToolsFramework::EditorComponentAPIRequests::BuildComponentPropertyList,
                    component);

                for (const AZStd::string& path : available)
                {
                    AZ_Warning("EditorTweaks", false, "    %s", path.c_str());
                }

                return false;
            }

            //! Toggle a component off and on so it re-reads a container it was given after it was
            //! added. Without this the gradient list is populated but not acted on, and the
            //! terrain stays invisible - which looks exactly like the preset having failed.
            void ForceRefresh(const AZ::EntityComponentIdPair& component)
            {
                if (!component.GetEntityId().IsValid())
                {
                    return;
                }

                bool refreshed = false;
                AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                    refreshed, &AzToolsFramework::EditorComponentAPIRequests::EnableComponents,
                    AZStd::vector<AZ::EntityComponentIdPair>{ component });

                AZ_Warning(
                    "EditorTweaks", refreshed,
                    "Terrain preset could not refresh a gradient list. If nothing appears, disable and "
                    "re-enable that component on the new entity.");
            }

            AZ::EntityId CreateEntity(const char* name, const AZ::EntityId parentId)
            {
                AZ::EntityId entityId;
                AzToolsFramework::ToolsApplicationRequestBus::BroadcastResult(
                    entityId, &AzToolsFramework::ToolsApplicationRequests::CreateNewEntity, parentId);

                if (entityId.IsValid())
                {
                    AzToolsFramework::EditorEntityAPIBus::Event(
                        entityId, &AzToolsFramework::EditorEntityAPIRequests::SetName, AZStd::string(name));
                }

                return entityId;
            }

            AZ::EntityId LevelEntityId()
            {
                AZ::EntityId levelEntityId;
                AzToolsFramework::ToolsApplicationRequestBus::BroadcastResult(
                    levelEntityId, &AzToolsFramework::ToolsApplicationRequests::GetCurrentLevelEntityId);
                return levelEntityId;
            }

            //! Add a level component, unless the level already has one.
            //! @return The component, or an invalid pair if it was already present or unavailable.
            AZ::EntityComponentIdPair AddLevelComponent(const AZ::EntityId levelEntityId, const char* componentName)
            {
                const AZ::Uuid typeId = FindLevelComponentTypeId(componentName);
                if (typeId.IsNull())
                {
                    AZ_Warning(
                        "EditorTweaks", false,
                        "Terrain preset needs the level component '%s', which is not registered. Is the "
                        "gem that provides it enabled?",
                        componentName);
                    return AZ::EntityComponentIdPair();
                }

                bool alreadyPresent = false;
                AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                    alreadyPresent, &AzToolsFramework::EditorComponentAPIRequests::HasComponentOfType,
                    levelEntityId, typeId);

                if (alreadyPresent)
                {
                    return AZ::EntityComponentIdPair();
                }

                return AddComponentOfType(levelEntityId, componentName, typeId);
            }

            //! Terrain will not render at all without these, and they are easy to forget because
            //! they live on the level rather than on anything you selected.
            void EnsureTerrainLevelComponents()
            {
                const AZ::EntityId levelEntityId = LevelEntityId();
                if (!levelEntityId.IsValid())
                {
                    AZ_Warning(
                        "EditorTweaks", false,
                        "Terrain preset found no level entity - open a level before creating terrain.");
                    return;
                }

                // The world extents are configured here, on the Terrain World component; the box on
                // the spawner only decides *where* terrain exists within them.
                if (const AZ::EntityComponentIdPair world = AddLevelComponent(levelEntityId, "Terrain World");
                    world.GetEntityId().IsValid())
                {
                    SetProperty(world, "Configuration|Min Height", AZStd::any(WorldMinHeight));
                    SetProperty(world, "Configuration|Max Height", AZStd::any(WorldMaxHeight));
                    SetProperty(
                        world, "Configuration|Height Query Resolution (m)", AZStd::any(HeightQueryResolution));
                }

                AddLevelComponent(levelEntityId, "Terrain World Renderer");
            }

            void EnsureVegetationLevelComponents()
            {
                const AZ::EntityId levelEntityId = LevelEntityId();
                if (!levelEntityId.IsValid())
                {
                    return;
                }

                if (const AZ::EntityComponentIdPair settings =
                        AddLevelComponent(levelEntityId, "Vegetation System Settings");
                    settings.GetEntityId().IsValid())
                {
                    // Snap instances to sector centres. Without it, instance positions shift as the
                    // sector grid moves and counts drift - the automated tests set this for exactly
                    // that reason, and it makes hand-checking a planted area far less confusing.
                    SetProperty(
                        settings, "Configuration|Area System Settings|Sector Point Snap Mode", AZStd::any(1));
                }
            }

            //! The vegetation area: a box, a spawner, and a list of things to plant.
            void CreateVegetationArea(const AZ::EntityId parentId)
            {
                const AZ::EntityId vegetationId = CreateEntity("Vegetation", parentId);
                if (!vegetationId.IsValid())
                {
                    return;
                }

                const AZ::EntityComponentIdPair box = AddComponent(vegetationId, "Box Shape");
                AddComponent(vegetationId, "Vegetation Layer Spawner");
                AddComponent(vegetationId, "Vegetation Asset List");

                SetProperty(
                    box, "Box Shape|Box Configuration|Dimensions",
                    AZStd::any(AZ::Vector3(
                        VegetationAreaMetres, VegetationAreaMetres, TerrainHeightMetres)));

                // The asset list is deliberately left empty. There is no sensible default plant to
                // pick, and guessing at an engine asset path would break the moment it moved.
                AZ_TracePrintf(
                    "EditorTweaks",
                    "Vegetation area created. Add a mesh or prefab to its Vegetation Asset List to see "
                    "anything planted.\n");
            }
        } // namespace

        AZ::EntityId Create(const Variant variant)
        {
            const bool wantsLandscapeCanvas = variant != Variant::Simple;
            const bool wantsVegetation = variant == Variant::LandscapeWithVegetation;

            AzToolsFramework::ToolsApplicationRequestBus::Broadcast(
                &AzToolsFramework::ToolsApplicationRequests::BeginUndoBatch, "Create Terrain");

            EnsureTerrainLevelComponents();
            if (wantsVegetation)
            {
                EnsureVegetationLevelComponents();
            }

            // ── The graph root, for the Landscape Canvas variants ─────────────────────
            //
            // A Landscape Canvas "graph" is not a file - it is an entity carrying the Landscape
            // Canvas component, whose descendants' components become the nodes. So making the
            // terrain openable as a graph is a matter of parenting it under such an entity, and
            // needs no dependency on the Landscape Canvas gem at all.
            AZ::EntityId graphRootId;
            if (wantsLandscapeCanvas)
            {
                graphRootId = CreateEntity("Landscape Terrain", AZ::EntityId());
                if (graphRootId.IsValid())
                {
                    const AZ::EntityComponentIdPair canvas = AddComponent(graphRootId, "Landscape Canvas");

                    AZ_Warning(
                        "EditorTweaks", canvas.GetEntityId().IsValid(),
                        "The terrain was built, but without a Landscape Canvas component it will not open "
                        "as a graph. Enable the Landscape Canvas gem for this project.");
                }
            }

            // ── The spawner: a box saying where terrain exists ────────────────────────
            const AZ::EntityId spawnerId = CreateEntity("Terrain", graphRootId);
            if (!spawnerId.IsValid())
            {
                AZ_Warning("EditorTweaks", false, "Terrain preset could not create its entity.");
                AzToolsFramework::ToolsApplicationRequestBus::Broadcast(
                    &AzToolsFramework::ToolsApplicationRequests::EndUndoBatch);
                return AZ::EntityId();
            }

            const AZ::EntityComponentIdPair boxShape = AddComponent(spawnerId, "Axis Aligned Box Shape");
            AddComponent(spawnerId, "Terrain Layer Spawner");
            const AZ::EntityComponentIdPair heightGradientList =
                AddComponent(spawnerId, "Terrain Height Gradient List");

            // Both halves of the collider. Terrain Physics Heightfield Collider turns the terrain
            // into heightfield data; PhysX Heightfield Collider is what actually puts that data
            // into the physics scene. One without the other is terrain you fall straight through.
            AddComponentIfMissing(spawnerId, "Terrain Physics Heightfield Collider");
            AddComponentIfMissing(spawnerId, "PhysX Heightfield Collider");

            SetProperty(
                boxShape, "Axis Aligned Box Shape|Box Configuration|Dimensions",
                AZStd::any(AZ::Vector3(TerrainSizeMetres, TerrainSizeMetres, TerrainHeightMetres)));

            // ── The height provider: noise, shaped to the spawner's box ───────────────
            //
            // A child of the spawner so the two travel together, and so the setup reads as one
            // thing in the outliner rather than two unrelated entities.
            const AZ::EntityId heightProviderId = CreateEntity("Terrain Height", spawnerId);
            if (heightProviderId.IsValid())
            {
                const AZ::EntityComponentIdPair shapeReference = AddComponent(heightProviderId, "Shape Reference");
                AddComponent(heightProviderId, "Gradient Transform Modifier");
                const AZ::EntityComponentIdPair noise = AddComponent(heightProviderId, "FastNoise Gradient");

                // Point the gradient's shape back at the spawner's box, so the noise is sampled
                // across exactly the region the terrain covers.
                SetProperty(shapeReference, "Configuration|Shape Entity Id", AZStd::any(spawnerId));
                SetProperty(noise, "Configuration|Frequency", AZStd::any(NoiseFrequency));

                // ...and point the spawner's lists at the gradient. This is the connection that
                // makes terrain actually appear; without it there is a region with no data in it,
                // which renders as nothing.
                AppendToContainer(heightGradientList, "Configuration|Gradient Entities", heightProviderId);
                ForceRefresh(heightGradientList);
            }

            if (wantsVegetation)
            {
                CreateVegetationArea(spawnerId);
            }

            AzToolsFramework::ToolsApplicationRequestBus::Broadcast(
                &AzToolsFramework::ToolsApplicationRequests::SetSelectedEntities,
                AzToolsFramework::EntityIdList{ graphRootId.IsValid() ? graphRootId : spawnerId });

            AzToolsFramework::ToolsApplicationRequestBus::Broadcast(
                &AzToolsFramework::ToolsApplicationRequests::EndUndoBatch);

            return spawnerId;
        }
    } // namespace TerrainPreset
} // namespace EditorTweaks
