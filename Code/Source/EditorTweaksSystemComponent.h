#pragma once

#include <AzCore/Component/Component.h>
#include <AzToolsFramework/API/ToolsApplicationAPI.h>
#include <AzToolsFramework/ActionManager/ActionManagerRegistrationNotificationBus.h>

#include <QPointer>

class QWidget;

namespace AzToolsFramework
{
    class EntityPropertyEditor;
}

namespace EditorTweaks
{
    class EditorTweaksSystemComponent
        : public AZ::Component
        , private AzToolsFramework::EditorEvents::Bus::Handler
        , private AzToolsFramework::ToolsApplicationNotificationBus::Handler
        , private AzToolsFramework::ActionManagerRegistrationNotificationBus::Handler
    {
    public:
        AZ_COMPONENT(EditorTweaksSystemComponent, "{8F4E2A19-6B3D-4C77-9E12-5A0BD8C43F6A}");

        static void Reflect(AZ::ReflectContext* context);

        void Activate() override;
        void Deactivate() override;

    private:
        // AzToolsFramework::EditorEvents
        void NotifyEditorInitialized() override;

        // AzToolsFramework::ToolsApplicationNotificationBus
        void AfterEntitySelectionChanged(
            const AzToolsFramework::EntityIdList& newlySelectedEntities,
            const AzToolsFramework::EntityIdList& newlyDeselectedEntities) override;

        // AzToolsFramework::ActionManagerRegistrationNotificationBus
        void OnActionUpdaterRegistrationHook() override;
        void OnActionRegistrationHook() override;
        void OnMenuBindingHook() override;

        // UI injection (retries while the editor finishes building its UI)
        void TryInjectInspectorButtons(int attemptsLeft);
        void TryInjectOutlinerPinnedBar(int attemptsLeft);
        static AzToolsFramework::EntityPropertyEditor* FindEntityPropertyEditor();
        static void SetAllComponentsExpanded(bool expanded);

        QPointer<QWidget> m_buttonContainer;
        QPointer<QWidget> m_pinnedBar;
    };
} // namespace EditorTweaks
