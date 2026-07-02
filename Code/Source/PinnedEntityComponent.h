#pragma once

#include <AzToolsFramework/ToolsComponents/EditorComponentBase.h>

namespace EditorTweaks
{
    //! Marker component: its presence on an entity means "pinned in the Entity
    //! Outliner". Because it's a regular editor component it serializes into
    //! the prefab, so pins survive editor restarts and travel with the level.
    //! It self-registers with the pinned bar on Activate/Deactivate, so the UI
    //! always reflects whatever is loaded (including undo/redo of pinning).
    class PinnedEntityComponent
        : public AzToolsFramework::Components::EditorComponentBase
    {
    public:
        AZ_EDITOR_COMPONENT(PinnedEntityComponent, "{B2E7C5D1-9A44-4F8B-8C63-7E1D2A90F5B4}");

        static void Reflect(AZ::ReflectContext* context);

        static void GetProvidedServices(AZ::ComponentDescriptor::DependencyArrayType& provided);
        static void GetIncompatibleServices(AZ::ComponentDescriptor::DependencyArrayType& incompatible);

        void Activate() override;
        void Deactivate() override;
    };
} // namespace EditorTweaks
