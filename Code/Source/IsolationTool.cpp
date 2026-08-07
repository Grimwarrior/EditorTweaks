#include "IsolationTool.h"
#include "ActiveViewport.h"
#include "EditorModeEffects.h"
#include "EditorTweaksSettings.h"

#include <AzCore/Component/ComponentApplicationBus.h>
#include <AzCore/Component/Entity.h>
#include <AzCore/Component/TransformBus.h>
#include <AzCore/Console/IConsole.h>
#include <AzCore/Interface/Interface.h>
#include <AzCore/Math/Aabb.h>
#include <AzCore/Math/MathUtils.h>
#include <AzCore/Math/Transform.h>
#include <AzCore/Math/Vector3.h>
#include <AzCore/std/algorithm.h>

#include <AzFramework/Viewport/ViewportBus.h>
#include <AzFramework/Visibility/BoundsBus.h>

#include <AzToolsFramework/API/ToolsApplicationAPI.h>
#include <AzToolsFramework/Component/EditorComponentAPIBus.h>
#include <AzToolsFramework/Entity/EditorEntityAPIBus.h>
#include <AzToolsFramework/Entity/EditorEntityContextBus.h>
#include <AzToolsFramework/Entity/EditorEntityHelpers.h>
#include <AzToolsFramework/Entity/EditorEntityStartStatus.h>
#include <AzToolsFramework/FocusMode/FocusModeInterface.h>
#include <AzToolsFramework/ToolsComponents/EditorVisibilityBus.h>

namespace EditorTweaks
{
    namespace
    {
        //! Name of the entity that carries the isolation sky. Double underscores mark it as
        //! machine-owned; it is found by this name on subsequent isolations rather than recreated.
        constexpr const char* SkyEntityName = "__EditorTweaksIsolationSky__";

        //! Anything with one of these on it is left visible while isolated - hiding the level's own
        //! sky and then adding ours would be a pointless swap, and worse if the level's is nicer.
        const AZStd::vector<AZStd::string> SkyComponentNames = {
            "Global Skylight (IBL)", "HDRi Skybox", "Sky Atmosphere", "Physical Sky"
        };

        AzToolsFramework::EntityIdList SelectedEntitiesForIsolation()
        {
            AzToolsFramework::EntityIdList selected;
            AzToolsFramework::ToolsApplicationRequestBus::BroadcastResult(
                selected, &AzToolsFramework::ToolsApplicationRequests::GetSelectedEntities);
            return selected;
        }

        //! Set an entity's visibility flag without dirtying the level.
        //!
        //! The ignore list is what makes this a view change rather than an edit: while an entity
        //! is ignored, ToolsApplication drops the dirty notification the visibility change would
        //! otherwise raise, so the level does not end up with unsaved changes just because
        //! something was looked at.
        void SetVisibilityQuietly(const AZ::EntityId entityId, const bool visible)
        {
            AzToolsFramework::ToolsApplicationRequestBus::Broadcast(
                &AzToolsFramework::ToolsApplicationRequests::AddIgnoredEntity, entityId);

            AzToolsFramework::EditorVisibilityRequestBus::Event(
                entityId, &AzToolsFramework::EditorVisibilityRequests::SetVisibilityFlag, visible);

            AzToolsFramework::ToolsApplicationRequestBus::Broadcast(
                &AzToolsFramework::ToolsApplicationRequests::RemoveIgnoredEntity, entityId);
        }

        bool GetVisibilityFlag(const AZ::EntityId entityId)
        {
            bool visible = true;
            AzToolsFramework::EditorVisibilityRequestBus::EventResult(
                visible, entityId, &AzToolsFramework::EditorVisibilityRequests::GetVisibilityFlag);
            return visible;
        }

        AZ::Aabb WorldBounds(const AZ::EntityId entityId)
        {
            AZ::Aabb bounds = AZ::Aabb::CreateNull();
            AzFramework::BoundsRequestBus::EventResult(
                bounds, entityId, &AzFramework::BoundsRequests::GetWorldBounds);
            return bounds;
        }

        //! Every editor entity in the level.
        //!
        //! There is no bus that just hands this over, so the component application's entity
        //! enumeration is filtered down to the ones the editor context owns - that drops runtime
        //! and system entities, which have no business being hidden.
        AZStd::vector<AZ::EntityId> AllEditorEntities()
        {
            AZStd::vector<AZ::EntityId> candidates;
            AZ::ComponentApplicationBus::Broadcast(
                &AZ::ComponentApplicationRequests::EnumerateEntities,
                [&candidates](AZ::Entity* entity)
                {
                    if (entity != nullptr)
                    {
                        candidates.push_back(entity->GetId());
                    }
                });

            AZStd::vector<AZ::EntityId> editorEntities;
            editorEntities.reserve(candidates.size());

            for (const AZ::EntityId entityId : candidates)
            {
                bool isEditorEntity = false;
                AzToolsFramework::EditorEntityContextRequestBus::BroadcastResult(
                    isEditorEntity, &AzToolsFramework::EditorEntityContextRequests::IsEditorEntity, entityId);

                if (isEditorEntity)
                {
                    editorEntities.push_back(entityId);
                }
            }

            return editorEntities;
        }

        //! Resolve component type ids from their display names.
        //!
        //! Looking them up by name is the only option from here - these components live in Atom
        //! gems this one deliberately does not link against.
        AZStd::vector<AZ::Uuid> ResolveComponentTypeIds(const AZStd::vector<AZStd::string>& componentNames)
        {
            AZStd::vector<AZ::Uuid> typeIds;
            AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                typeIds, &AzToolsFramework::EditorComponentAPIRequests::FindComponentTypeIdsByEntityType,
                componentNames, AzToolsFramework::EditorComponentAPIRequests::EntityType::Game);

            // A name that matched nothing comes back as a null uuid; keeping those would make
            // HasComponentOfType answer for "no component at all".
            typeIds.erase(
                AZStd::remove_if(
                    typeIds.begin(), typeIds.end(), [](const AZ::Uuid& typeId) { return typeId.IsNull(); }),
                typeIds.end());

            return typeIds;
        }

        //! Everything that counts as "this entity already provides a sky", for the protection set.
        const AZStd::vector<AZ::Uuid>& SkyComponentTypeIds()
        {
            static const AZStd::vector<AZ::Uuid> typeIds = ResolveComponentTypeIds(SkyComponentNames);
            return typeIds;
        }

        //! The one component the isolation sky entity is built from.
        //!
        //! Resolved separately from the detection list on purpose. Asking for all four names at
        //! once and taking the first result would add whichever the lookup happened to return
        //! first - quite possibly Global Skylight (IBL), which contributes lighting but draws no
        //! sky, leaving isolation looking exactly as empty as it did without one.
        AZ::Uuid SkyAtmosphereTypeId()
        {
            static const AZStd::vector<AZ::Uuid> typeIds =
                ResolveComponentTypeIds(AZStd::vector<AZStd::string>{ "Sky Atmosphere" });

            return typeIds.empty() ? AZ::Uuid::CreateNull() : typeIds.front();
        }

        bool HasSkyComponent(const AZ::EntityId entityId)
        {
            for (const AZ::Uuid& typeId : SkyComponentTypeIds())
            {
                bool hasComponent = false;
                AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                    hasComponent, &AzToolsFramework::EditorComponentAPIRequests::HasComponentOfType, entityId, typeId);

                if (hasComponent)
                {
                    return true;
                }
            }

            return false;
        }

        //! Centre and radius of a selection, falling back to entity origins for anything with no
        //! bounds (lights, empty entities).
        void SelectionCentreAndRadius(
            const AZStd::vector<AZ::EntityId>& selection, AZ::Vector3& centreOut, float& radiusOut)
        {
            AZ::Aabb bounds = AZ::Aabb::CreateNull();

            for (const AZ::EntityId entityId : selection)
            {
                const AZ::Aabb entityBounds = WorldBounds(entityId);
                if (entityBounds.IsValid())
                {
                    bounds.AddAabb(entityBounds);
                }
                else
                {
                    bounds.AddPoint(AzToolsFramework::GetWorldTranslation(entityId));
                }
            }

            if (!bounds.IsValid())
            {
                centreOut = AZ::Vector3::CreateZero();
                radiusOut = 1.0f;
                return;
            }

            centreOut = bounds.GetCenter();

            // Half the *longest side*, not the diagonal, floored at 1 metre. A point-like selection
            // would otherwise have zero reach and hide nothing at all.
            radiusOut = AZ::GetMax(bounds.GetExtents().GetMaxElement() * 0.5f, 1.0f);
        }
    } // namespace

    IsolationTool::~IsolationTool()
    {
        Exit();
    }

    void IsolationTool::ApplyEffectSettings()
    {
        EditorModeEffects::Params params;
        params.m_tintAmount = Settings::IsolationTintAmount.Get();
        params.m_tintFinalBlend = Settings::IsolationTintFinalBlend.Get();
        params.m_tintDepthTransition = Settings::IsolationTintDepthTransition.Get();
        params.m_desaturationAmount = Settings::IsolationDesaturationAmount.Get();
        params.m_desaturationDepthTransition = Settings::IsolationDesaturationDepthTransition.Get();
        params.m_blurKernelHalfWidth = Settings::IsolationBlurKernel.Get();

        EditorModeEffects::ApplyAll(params);
    }

    void IsolationTool::Toggle()
    {
        if (m_active)
        {
            Exit();
            return;
        }

        const AzToolsFramework::EntityIdList selection = SelectedEntitiesForIsolation();
        if (selection.empty())
        {
            AZ_Warning("EditorTweaks", false, "Isolation needs a selection - nothing to isolate.");
            return;
        }

        Enter(selection);
    }

    void IsolationTool::Enter(const AZStd::vector<AZ::EntityId>& selection)
    {
        SaveCamera();

        EditorModeEffects::SetFocusModeEffectEnabled(true);
        ApplyEffectSettings();

        // Focus mode takes a single root entity. Rather than inventing a parent for a multi-entity
        // selection, isolation falls back to hiding everything - which gets to the same place by a
        // blunter route, and avoids reshaping the user's hierarchy behind their back.
        const bool single = selection.size() == 1;
        m_usedFocusMode = false;

        if (single)
        {
            if (auto* focusModeInterface = AZ::Interface<AzToolsFramework::FocusModeInterface>::Get())
            {
                focusModeInterface->SetFocusRoot(selection.front());
                m_usedFocusMode = true;
            }
        }

        m_skyEntityId = Settings::IsolationSky.Get() ? AcquireSkyEntity() : AZ::EntityId();

        SnapshotAndHide(selection, m_usedFocusMode);

        if (m_skyEntityId.IsValid())
        {
            SetVisibilityQuietly(m_skyEntityId, true);
        }

        if (Settings::IsolationFrameSelection.Get())
        {
            FrameSelection(selection);
        }

        m_active = true;
    }

    void IsolationTool::Exit()
    {
        if (!m_active)
        {
            return;
        }

        if (m_usedFocusMode)
        {
            if (auto* focusModeInterface = AZ::Interface<AzToolsFramework::FocusModeInterface>::Get())
            {
                focusModeInterface->ClearFocusRoot(AzFramework::EntityContextId());
            }
            m_usedFocusMode = false;
        }

        EditorModeEffects::SetFocusModeEffectEnabled(false);

        // The sky goes back to hidden before anything else, so it is never briefly visible
        // alongside the restored level.
        if (m_skyEntityId.IsValid())
        {
            SetVisibilityQuietly(m_skyEntityId, false);
            m_skyEntityId.SetInvalid();
        }

        for (const auto& entry : m_previousVisibility)
        {
            SetVisibilityQuietly(entry.first, entry.second);
        }
        m_previousVisibility.clear();

        if (Settings::IsolationFrameSelection.Get())
        {
            RestoreCamera();
        }
        m_savedCamera.reset();

        m_active = false;
    }

    AZStd::unordered_set<AZ::EntityId> IsolationTool::BuildProtectedSet(
        const AZStd::vector<AZ::EntityId>& selection) const
    {
        AZStd::unordered_set<AZ::EntityId> protectedEntities;

        for (const AZ::EntityId entityId : selection)
        {
            protectedEntities.insert(entityId);

            // Descendants are part of what is being looked at - isolating a building should not
            // hide the building's own walls.
            AZStd::vector<AZ::EntityId> descendants;
            AZ::TransformBus::EventResult(descendants, entityId, &AZ::TransformBus::Events::GetAllDescendants);
            protectedEntities.insert(descendants.begin(), descendants.end());

            // Ancestors matter because visibility resolves down the hierarchy: hiding a parent
            // takes its children with it, so hiding an ancestor would hide the isolated entity.
            for (AZ::EntityId walk = entityId; walk.IsValid();)
            {
                AZ::EntityId parentId;
                AZ::TransformBus::EventResult(parentId, walk, &AZ::TransformBus::Events::GetParentId);
                if (!parentId.IsValid() || !protectedEntities.insert(parentId).second)
                {
                    break; // reached the root, or a branch already walked
                }
                walk = parentId;
            }
        }

        if (m_skyEntityId.IsValid())
        {
            protectedEntities.insert(m_skyEntityId);
        }

        return protectedEntities;
    }

    void IsolationTool::SnapshotAndHide(const AZStd::vector<AZ::EntityId>& selection, const bool useFocusMode)
    {
        const AZStd::unordered_set<AZ::EntityId> protectedEntities = BuildProtectedSet(selection);

        // Nearby mode only applies when focus mode is doing the grey-out for a single entity.
        // Without a focus root there is nothing dimming the distance, so a partial hide would just
        // look like a level with holes in it.
        const bool hideEverything = Settings::IsolationHideAll.Get() || !useFocusMode;

        AZ::Vector3 selectionCentre = AZ::Vector3::CreateZero();
        float selectionRadius = 1.0f;
        float reach = 0.0f;

        if (!hideEverything)
        {
            SelectionCentreAndRadius(selection, selectionCentre, selectionRadius);
            reach = selectionRadius * Settings::IsolationNearbyDistance.Get();
        }

        for (const AZ::EntityId entityId : AllEditorEntities())
        {
            if (protectedEntities.find(entityId) != protectedEntities.end())
            {
                continue;
            }

            // Already hidden by the user - leave it alone, so exit does not reveal something they
            // chose to hide themselves.
            if (!GetVisibilityFlag(entityId))
            {
                continue;
            }

            if (HasSkyComponent(entityId))
            {
                continue;
            }

            if (!hideEverything)
            {
                const AZ::Vector3 position = AzToolsFramework::GetWorldTranslation(entityId);
                if (selectionCentre.GetDistance(position) >= reach)
                {
                    continue;
                }
            }

            m_previousVisibility[entityId] = true;
            SetVisibilityQuietly(entityId, false);
        }
    }

    AZ::EntityId IsolationTool::AcquireSkyEntity()
    {
        // Reuse the level's existing one if isolation has run here before.
        for (const AZ::EntityId entityId : AllEditorEntities())
        {
            if (AzToolsFramework::GetEntityName(entityId) == SkyEntityName)
            {
                return entityId;
            }
        }

        const AZ::Uuid skyAtmosphereTypeId = SkyAtmosphereTypeId();
        if (skyAtmosphereTypeId.IsNull())
        {
            AZ_Warning(
                "EditorTweaks", false,
                "Isolation found no 'Sky Atmosphere' component to build its sky entity from - is "
                "the Atom sky gem enabled? Isolating without a sky; untick 'Show a sky while "
                "isolated' in the Editor Tweaks panel to stop trying.");
            return AZ::EntityId();
        }

        AZ::EntityId skyEntityId;
        AzToolsFramework::EditorEntityContextRequestBus::BroadcastResult(
            skyEntityId, &AzToolsFramework::EditorEntityContextRequests::CreateNewEditorEntity, SkyEntityName);

        if (!skyEntityId.IsValid())
        {
            AZ_Warning("EditorTweaks", false, "Isolation could not create its sky entity.");
            return AZ::EntityId();
        }

        // Editor-only, so it never ships in a built level - it exists purely to look at.
        AzToolsFramework::EditorEntityAPIBus::Event(
            skyEntityId, &AzToolsFramework::EditorEntityAPIRequests::SetStartStatus,
            AzToolsFramework::EditorEntityStartStatus::EditorOnly);

        AzToolsFramework::EditorComponentAPIRequests::AddComponentsOutcome outcome = AZ::Failure(AZStd::string());
        AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
            outcome, &AzToolsFramework::EditorComponentAPIRequests::AddComponentOfType, skyEntityId,
            skyAtmosphereTypeId);

        AZ_Warning(
            "EditorTweaks", outcome.IsSuccess(), "Isolation could not add a sky component: %s",
            outcome.IsSuccess() ? "" : outcome.GetError().c_str());

        SetVisibilityQuietly(skyEntityId, false);

        return skyEntityId;
    }

    void IsolationTool::FrameSelection(const AZStd::vector<AZ::EntityId>& selection) const
    {
        const AzFramework::ViewportId viewportId = ActiveViewport::Get();
        if (viewportId == AzFramework::InvalidViewportId)
        {
            return;
        }

        AZ::Vector3 centre = AZ::Vector3::CreateZero();
        float radius = 1.0f;
        SelectionCentreAndRadius(selection, centre, radius);

        // A raised three-quarter view: far enough out to see the whole thing, high enough to read
        // its shape rather than its silhouette.
        constexpr float ElevationDegrees = 30.0f;
        constexpr float AzimuthDegrees = 45.0f;

        const float distance = AZ::GetMax(radius * 3.0f, 2.0f);
        const float elevation = AZ::DegToRad(ElevationDegrees);
        const float azimuth = AZ::DegToRad(AzimuthDegrees);

        const AZ::Vector3 cameraPosition(
            centre.GetX() + distance * AZ::Cos(elevation) * AZ::Sin(azimuth),
            centre.GetY() - distance * AZ::Cos(elevation) * AZ::Cos(azimuth),
            centre.GetZ() + distance * AZ::Sin(elevation));

        // O3DE cameras look down +Y.
        const AZ::Transform cameraTransform =
            AZ::Transform::CreateLookAt(cameraPosition, centre, AZ::Transform::Axis::YPositive);

        AzFramework::ViewportRequestBus::Event(
            viewportId, &AzFramework::ViewportRequests::SetCameraTransform, cameraTransform);
    }

    void IsolationTool::SaveCamera()
    {
        m_savedCamera.reset();

        const AzFramework::ViewportId viewportId = ActiveViewport::Get();
        if (viewportId == AzFramework::InvalidViewportId)
        {
            return;
        }

        AZ::Transform cameraTransform = AZ::Transform::CreateIdentity();
        AzFramework::ViewportRequestBus::EventResult(
            cameraTransform, viewportId, &AzFramework::ViewportRequests::GetCameraTransform);

        m_savedCamera = cameraTransform;
    }

    void IsolationTool::RestoreCamera()
    {
        const AzFramework::ViewportId viewportId = ActiveViewport::Get();
        if (viewportId == AzFramework::InvalidViewportId || !m_savedCamera.has_value())
        {
            return;
        }

        AzFramework::ViewportRequestBus::Event(
            viewportId, &AzFramework::ViewportRequests::SetCameraTransform, m_savedCamera.value());
    }
} // namespace EditorTweaks
