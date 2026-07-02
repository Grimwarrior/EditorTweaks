#include "PinnedEntityComponent.h"
#include "PinnedEntitiesWidget.h"

#include <AzCore/Serialization/SerializeContext.h>

namespace EditorTweaks
{
    void PinnedEntityComponent::Reflect(AZ::ReflectContext* context)
    {
        if (auto* serialize = azrtti_cast<AZ::SerializeContext*>(context))
        {
            // Serialize context only — no edit context, so the Inspector never
            // shows a card for it. Same pattern as the engine's
            // EditorLockComponent (Lock/Unlock Entity).
            serialize->Class<PinnedEntityComponent, AzToolsFramework::Components::EditorComponentBase>()
                ->Version(1);
        }
    }

    void PinnedEntityComponent::GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& provided)
    {
        provided.push_back(AZ_CRC_CE("EditorTweaksPinnedService"));
    }

    void PinnedEntityComponent::GetIncompatibleServices(AZ::ComponentDescriptor::DependencyArrayType& incompatible)
    {
        // An entity can only be pinned once.
        incompatible.push_back(AZ_CRC_CE("EditorTweaksPinnedService"));
    }

    void PinnedEntityComponent::Activate()
    {
        PinnedEntitiesWidget::OnPinnedComponentActivated(GetEntityId());
    }

    void PinnedEntityComponent::Deactivate()
    {
        PinnedEntitiesWidget::OnPinnedComponentDeactivated(GetEntityId());
    }
} // namespace EditorTweaks
