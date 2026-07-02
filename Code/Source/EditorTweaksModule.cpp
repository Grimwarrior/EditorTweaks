#include <AzCore/Memory/SystemAllocator.h>
#include <AzCore/Module/Module.h>

#include "EditorTweaksSystemComponent.h"
#include "PinnedEntityComponent.h"

namespace EditorTweaks
{
    class EditorTweaksModule : public AZ::Module
    {
    public:
        AZ_RTTI(EditorTweaksModule, "{C7A1BD6C-1DA4-4A5C-8B3E-2D5F0A9E4B31}", AZ::Module);
        AZ_CLASS_ALLOCATOR(EditorTweaksModule, AZ::SystemAllocator);

        EditorTweaksModule()
        {
            m_descriptors.insert(m_descriptors.end(), {
                EditorTweaksSystemComponent::CreateDescriptor(),
                PinnedEntityComponent::CreateDescriptor(),
            });
        }

        AZ::ComponentTypeList GetRequiredSystemComponents() const override
        {
            return AZ::ComponentTypeList{
                azrtti_typeid<EditorTweaksSystemComponent>(),
            };
        }
    };
} // namespace EditorTweaks

AZ_DECLARE_MODULE_CLASS(Gem_EditorTweaks, EditorTweaks::EditorTweaksModule)
