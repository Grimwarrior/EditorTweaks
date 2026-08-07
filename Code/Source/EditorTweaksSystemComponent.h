#pragma once

#include "AssetBrowserTweaks.h"
#include "IsolationTool.h"
#include "VertexSnapper.h"
#include "VertexSnapSelectionDecorator.h"

#include <EditorTweaks/EditorTweaksBus.h>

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
        , private EditorTweaksRequestBus::Handler
    {
    public:
        AZ_COMPONENT(EditorTweaksSystemComponent, "{8F4E2A19-6B3D-4C77-9E12-5A0BD8C43F6A}");

        static void Reflect(AZ::ReflectContext* context);

        void Activate() override;
        void Deactivate() override;

    private:
        // AzToolsFramework::EditorEvents
        void NotifyRegisterViews() override;
        void NotifyEditorInitialized() override;

        // AzToolsFramework::ToolsApplicationNotificationBus
        void AfterEntitySelectionChanged(
            const AzToolsFramework::EntityIdList& newlySelectedEntities,
            const AzToolsFramework::EntityIdList& newlyDeselectedEntities) override;

        //! A view pane has been opened. Used to notice new Asset Browser instances - a pane opened
        //! from the Tools menu builds its widgets right then, and they need filters installing.
        void OnViewPaneOpened(const char* viewPaneName) override;

        // EditorTweaksRequestBus - the surface reflected to Python.
        AZStd::vector<AZStd::string> GetEntityPresetLabels() override;
        AZStd::vector<AZStd::string> GetEntityPresetActionIdentifiers() override;

        // AzToolsFramework::ActionManagerRegistrationNotificationBus
        void OnActionUpdaterRegistrationHook() override;
        void OnMenuRegistrationHook() override;
        void OnActionRegistrationHook() override;
        void OnMenuBindingHook() override;

    public:
        //! Re-evaluate the Entity Inspector collapse/expand buttons after the setting changes.
        //! Injects them if they are being switched on for the first time this session.
        static void RefreshInspectorButtons();

        //! Ask every Asset Browser instance to be re-scanned for drag retraction, after one has
        //! been opened or moved.
        static void RescanAssetBrowsers();

    private:
        // UI injection (retries while the editor finishes building its UI)
        void TryInjectInspectorButtons(int attemptsLeft);

        //! Show or hide the collapse buttons based on the setting and the current selection.
        void UpdateInspectorButtonsVisibility();
        void TryInjectOutlinerPinnedBar(int attemptsLeft);
        static AzToolsFramework::EntityPropertyEditor* FindEntityPropertyEditor();
        static void SetAllComponentsExpanded(bool expanded);

        QPointer<QWidget> m_buttonContainer;
        QPointer<QWidget> m_pinnedBar;

        //! Hides the Asset Browser dock while an asset is being dragged out of it. Held so new
        //! browser instances can be handed to it as they appear.
        QPointer<AssetBrowserDragRetractor> m_assetBrowserRetractor;

        //! Editor-wide vertex snapping service. Registered with AZ::Interface in Activate so it
        //! is available to other gems (WhiteBox) for the whole editor session.
        VertexSnapper m_vertexSnapper;

        //! Isolation state. Held here rather than statically so leaving the editor (or reloading
        //! the gem) restores visibility through the destructor instead of stranding hidden
        //! entities in the level.
        IsolationTool m_isolationTool;

        //! The isolation actions need to reach the tool instance, but actions are registered with
        //! stateless callbacks that outlive any component. This points at the active component for
        //! as long as one is activated.
        static EditorTweaksSystemComponent* s_instance;

        //! Install the viewport selection decorator (entity snapping + right click drag cancel).
        //! Must run after the editor has installed its own default handler.
        void InstallViewportSelectionDecorator();

        //! Has the decorator been installed - so Deactivate knows whether to restore the default.
        bool m_viewportSelectionDecoratorInstalled = false;

        //! Has the settings pane been registered, so Deactivate only unregisters what exists.
        bool m_viewPaneRegistered = false;
    };
} // namespace EditorTweaks
