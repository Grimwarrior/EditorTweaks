#include "MoveToViewportTool.h"
#include "ActiveViewport.h"
#include "EditorTweaksSettings.h"

#include <AzCore/Casting/numeric_cast.h>
#include <AzCore/Component/TransformBus.h>
#include <AzCore/Console/IConsole.h>
#include <AzCore/Math/Vector3.h>

#include <AzFramework/Viewport/CameraState.h>

#include <AzToolsFramework/API/ToolsApplicationAPI.h>
#include <AzToolsFramework/Entity/EditorEntityHelpers.h>
#include <AzToolsFramework/Viewport/ViewportMessages.h>
// GetCameraState lives here rather than in ViewportMessages.h, despite being a viewport query.
#include <AzToolsFramework/ViewportSelection/EditorSelectionUtil.h>

namespace EditorTweaks
{
    namespace MoveToViewportTool
    {
        namespace
        {
            AzToolsFramework::EntityIdList SelectedEntities()
            {
                AzToolsFramework::EntityIdList selected;
                AzToolsFramework::ToolsApplicationRequestBus::BroadcastResult(
                    selected, &AzToolsFramework::ToolsApplicationRequests::GetSelectedEntities);
                return selected;
            }

            //! Where the selection currently "is": the average of the entities' origins.
            //!
            //! Origins rather than bounding-box centres, so that a single entity lands with its
            //! pivot exactly on the target point. Using bounds would put the *visual* centre there
            //! instead, which is less predictable for anything whose pivot is off to one side -
            //! a door hinged at its edge, say.
            AZ::Vector3 SelectionCentre(const AzToolsFramework::EntityIdList& entities)
            {
                if (entities.empty())
                {
                    return AZ::Vector3::CreateZero();
                }

                AZ::Vector3 sum = AZ::Vector3::CreateZero();
                for (const AZ::EntityId entityId : entities)
                {
                    sum += AzToolsFramework::GetWorldTranslation(entityId);
                }

                return sum / aznumeric_cast<float>(entities.size());
            }
        } // namespace

        void MoveSelectionToCamera()
        {
            const AzToolsFramework::EntityIdList selection = SelectedEntities();
            if (selection.empty())
            {
                AZ_Warning("EditorTweaks", false, "Move To Viewport needs a selection.");
                return;
            }

            const AzFramework::ViewportId viewportId = ActiveViewport::Get();
            if (viewportId == AzFramework::InvalidViewportId)
            {
                AZ_Warning(
                    "EditorTweaks", false,
                    "Move To Viewport does not know which viewport you mean yet. Move the mouse "
                    "over a viewport once and try again.");
                return;
            }

            const AzFramework::CameraState cameraState = AzToolsFramework::GetCameraState(viewportId);
            if (cameraState.m_viewportSize.m_width <= 0)
            {
                AZ_Warning("EditorTweaks", false, "Move To Viewport could not read the viewport camera.");
                return;
            }

            const float distance = Settings::MoveToViewportDistance.Get();
            const AZ::Vector3 target = cameraState.m_position + cameraState.m_forward * distance;
            const AZ::Vector3 offset = target - SelectionCentre(selection);

            // Only move the top of each branch. A child whose parent is also selected already
            // follows its parent, and moving it as well would apply the offset to it twice.
            const AzToolsFramework::EntityIdSet roots = AzToolsFramework::GetCulledEntityHierarchy(selection);

            AzToolsFramework::ScopedUndoBatch undoBatch("Move To Viewport");

            for (const AZ::EntityId entityId : roots)
            {
                AZ::Transform worldTransform = AzToolsFramework::GetWorldTransform(entityId);
                worldTransform.SetTranslation(worldTransform.GetTranslation() + offset);
                AzToolsFramework::SetWorldTransform(entityId, worldTransform);

                undoBatch.MarkEntityDirty(entityId);
            }
        }
    } // namespace MoveToViewportTool
} // namespace EditorTweaks
