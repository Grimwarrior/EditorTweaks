#include "EditorTweaksSystemComponent.h"
#include "AssetBrowserTweaks.h"
#include "EditorTweaksPanel.h"
#include "EditorTweaksSettings.h"
#include "EntityPresetMenu.h"
#include "EntityPresets.h"
#include "HotkeyManager.h"
#include "HotkeyScopes.h"
#include "MoveToViewportTool.h"
#include "PinnedEntitiesWidget.h"
#include "ZenModeTool.h"

#include <AzCore/Component/TransformBus.h>
#include <AzCore/Interface/Interface.h>
#include <AzCore/RTTI/BehaviorContext.h>
#include <AzCore/Serialization/SerializeContext.h>
#include <AzCore/std/algorithm.h>
#include <AzCore/std/containers/unordered_set.h>
#include <AzToolsFramework/ActionManager/Action/ActionManagerInterface.h>
#include <AzToolsFramework/ActionManager/HotKey/HotKeyManagerInterface.h>
#include <AzToolsFramework/ActionManager/Menu/MenuManagerInterface.h>
#include <AzToolsFramework/Entity/EditorEntityInfoBus.h>
#include <AzToolsFramework/UI/Outliner/EntityOutlinerTreeView.hxx>
#include <AzToolsFramework/UI/Outliner/EntityOutlinerWidget.hxx>
#include <AzToolsFramework/UI/PropertyEditor/ComponentEditor.hxx>
#include <AzToolsFramework/UI/PropertyEditor/EntityPropertyEditor.hxx>
#include <AzToolsFramework/ViewportSelection/EditorInteractionSystemViewportSelectionRequestBus.h>

#include <QBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimer>

namespace EditorTweaks
{
    static constexpr const char* PinSelectionActionIdentifier = "o3de.action.editorTweaks.pinSelection";
    static constexpr const char* UnpinSelectionActionIdentifier = "o3de.action.editorTweaks.unpinSelection";
    static constexpr const char* SelectChildrenActionIdentifier = "o3de.action.editorTweaks.selectChildren";
    //! One action per snap mode. They behave as radio buttons: the check state reports whether
    //! that mode is the active one, and triggering a mode that is already active turns snapping
    //! off, so the same click both selects and clears.
    struct SnapModeAction
    {
        const char* m_identifier;
        const char* m_name;
        const char* m_description;
        SnapMode m_mode;
    };

    static constexpr SnapModeAction SnapModeActions[] = {
        { "o3de.action.editorTweaks.snapMode.vertex", "Vertex",
          "Snap to the nearest mesh vertex under the cursor.", SnapMode::Vertex },
        { "o3de.action.editorTweaks.snapMode.edge", "Edge",
          "Snap to the closest point along the nearest edge under the cursor.", SnapMode::Edge },
        { "o3de.action.editorTweaks.snapMode.edgeMidpoint", "Edge Midpoint",
          "Snap to the centre of the nearest edge under the cursor.", SnapMode::EdgeMidpoint },
        { "o3de.action.editorTweaks.snapMode.face", "Face",
          "Snap to the surface under the cursor.", SnapMode::Face },
        { "o3de.action.editorTweaks.snapMode.faceCenter", "Face Centre",
          "Snap to the centre of the nearest face under the cursor.", SnapMode::FaceCenter },
    };
    //! Sub-menu holding the snap modes, so they occupy one entry in the parent menus rather than
    //! five - the same shape as the viewport's own "Render Options".
    static constexpr const char* SnapModeMenuIdentifier = "o3de.menu.editorTweaks.snapModes";

    static constexpr const char* IsolateSelectionActionIdentifier = "o3de.action.editorTweaks.isolateSelection";
    static constexpr const char* MoveToViewportActionIdentifier = "o3de.action.editorTweaks.moveToViewport";
    static constexpr const char* ZenModeActionIdentifier = "o3de.action.editorTweaks.zenMode";

    static constexpr const char* PinnedStateUpdaterIdentifier = "o3de.updater.editorTweaks.onPinnedStateChanged";
    static constexpr const char* EntitySelectionChangedUpdaterIdentifier = "o3de.updater.onEntitySelectionChanged";

    static constexpr const char* CommandPaletteActionIdentifier = "o3de.action.editorTweaks.commandPalette";

    EditorTweaksSystemComponent* EditorTweaksSystemComponent::s_instance = nullptr;

    //! Lets Python implement EditorTweaksNotificationBus.
    //!
    //! AZ_EBUS_BEHAVIOR_BINDER is what makes a C++ notification bus something a script can
    //! connect() to and hang callbacks off - the same mechanism the editor's own
    //! ActionManagerRegistrationNotificationBusHandler uses.
    class EditorTweaksNotificationBusHandler
        : public EditorTweaksNotificationBus::Handler
        , public AZ::BehaviorEBusHandler
    {
    public:
        AZ_EBUS_BEHAVIOR_BINDER(
            EditorTweaksNotificationBusHandler, "{D1F5A83C-7B26-4E90-9C41-0A8E5B372FD4}", AZ::SystemAllocator,
            OnCommandPaletteRequested);

        void OnCommandPaletteRequested() override
        {
            Call(FN_OnCommandPaletteRequested);
        }
    };

    static AzToolsFramework::EntityIdList GetSelectedEntityIds()
    {
        AzToolsFramework::EntityIdList selected;
        AzToolsFramework::ToolsApplicationRequestBus::BroadcastResult(
            selected, &AzToolsFramework::ToolsApplicationRequests::GetSelectedEntities);
        return selected;
    }

    //! True if any currently selected entity has at least one child in the hierarchy.
    static bool AnySelectedEntityHasChildren()
    {
        const auto selected = GetSelectedEntityIds();
        return AZStd::any_of(
            selected.begin(), selected.end(),
            [](AZ::EntityId id)
            {
                AZStd::vector<AZ::EntityId> children;
                AZ::TransformBus::EventResult(children, id, &AZ::TransformBus::Events::GetChildren);
                return !children.empty();
            });
    }

    //! The current selection expanded to include every descendant (whole subtree) of each
    //! selected entity. The originally selected entities are kept so the parents stay selected.
    static AzToolsFramework::EntityIdList GetSelectionWithDescendants()
    {
        const auto selected = GetSelectedEntityIds();

        AzToolsFramework::EntityIdList result;
        AZStd::unordered_set<AZ::EntityId> seen;
        auto add = [&result, &seen](AZ::EntityId id)
        {
            if (id.IsValid() && seen.insert(id).second)
            {
                result.push_back(id);
            }
        };

        for (const AZ::EntityId id : selected)
        {
            add(id);

            AZStd::vector<AZ::EntityId> descendants;
            AZ::TransformBus::EventResult(descendants, id, &AZ::TransformBus::Events::GetAllDescendants);
            for (const AZ::EntityId descendant : descendants)
            {
                add(descendant);
            }
        }

        return result;
    }

    // ── Helpers ────────────────────────────────────────────────────────────────

    static QWidget* GetEditorMainWindow()
    {
        QWidget* mainWindow = nullptr;
        AzToolsFramework::EditorRequestBus::BroadcastResult(
            mainWindow, &AzToolsFramework::EditorRequests::GetMainWindow);
        return mainWindow;
    }

    //! Recursively find the QBoxLayout that directly owns `target`, and the
    //! index of `target` within it.
    static QBoxLayout* FindOwningBoxLayout(QLayout* layout, QWidget* target, int& indexOut)
    {
        if (!layout)
        {
            return nullptr;
        }
        for (int i = 0; i < layout->count(); ++i)
        {
            QLayoutItem* item = layout->itemAt(i);
            if (!item)
            {
                continue;
            }
            if (item->widget() == target)
            {
                indexOut = i;
                return qobject_cast<QBoxLayout*>(layout);
            }
            if (QLayout* sub = item->layout())
            {
                if (QBoxLayout* found = FindOwningBoxLayout(sub, target, indexOut))
                {
                    return found;
                }
            }
        }
        return nullptr;
    }

    //! Insert `widget` directly above `target` in the layout hierarchy.
    static bool InsertWidgetAbove(QWidget* widget, QWidget* target)
    {
        // Try the layout of the target's parent widget first, then walk up.
        for (QWidget* host = target->parentWidget(); host; host = host->parentWidget())
        {
            int index = -1;
            if (QBoxLayout* box = FindOwningBoxLayout(host->layout(), target, index))
            {
                widget->setParent(host);
                box->insertWidget(index, widget);
                return true;
            }
            target = host; // keep walking up, looking for whoever owns this chain
        }
        return false;
    }

    // ── Component boilerplate ──────────────────────────────────────────────────

    void EditorTweaksSystemComponent::Reflect(AZ::ReflectContext* context)
    {
        if (auto* serialize = azrtti_cast<AZ::SerializeContext*>(context))
        {
            serialize->Class<EditorTweaksSystemComponent, AZ::Component>()->Version(1);
        }

        if (auto* behavior = azrtti_cast<AZ::BehaviorContext*>(context))
        {
            // Reflected so the Python command palette can offer entity presets. Everything else
            // this gem registers is an Action Manager action that already appears as a QAction in
            // a menu, and a script walking the menu bar finds those without any help; preset
            // actions live only in context menus, so they have to be announced.
            behavior->EBus<EditorTweaksRequestBus>("EditorTweaksRequestBus")
                ->Attribute(AZ::Script::Attributes::Scope, AZ::Script::Attributes::ScopeFlags::Automation)
                ->Attribute(AZ::Script::Attributes::Category, "EditorTweaks")
                ->Attribute(AZ::Script::Attributes::Module, "editortweaks")
                ->Event("GetEntityPresetLabels", &EditorTweaksRequestBus::Events::GetEntityPresetLabels)
                ->Event(
                    "GetEntityPresetActionIdentifiers",
                    &EditorTweaksRequestBus::Events::GetEntityPresetActionIdentifiers);

            behavior->EBus<EditorTweaksNotificationBus>("EditorTweaksNotificationBus")
                ->Attribute(AZ::Script::Attributes::Scope, AZ::Script::Attributes::ScopeFlags::Automation)
                ->Attribute(AZ::Script::Attributes::Category, "EditorTweaks")
                ->Attribute(AZ::Script::Attributes::Module, "editortweaks")
                ->Handler<EditorTweaksNotificationBusHandler>();
        }
    }

    AZStd::vector<AZStd::string> EditorTweaksSystemComponent::GetEntityPresetLabels()
    {
        AZStd::vector<AZStd::string> labels;

        for (const EntityPresets::Preset& preset : EntityPresets::All())
        {
            const AZStd::string category = preset.m_category.empty() ? AZStd::string("Other") : preset.m_category;
            labels.push_back(category + " / " + preset.m_name);
        }

        // Terrain is hand-written rather than data-driven, so it is not in the preset list - but
        // it is offered in the same menu and should be findable in the same searches.
        for (const auto& terrain : EntityPresetMenu::TerrainActions())
        {
            labels.push_back("Terrain / " + terrain.first);
        }

        return labels;
    }

    AZStd::vector<AZStd::string> EditorTweaksSystemComponent::GetEntityPresetActionIdentifiers()
    {
        AZStd::vector<AZStd::string> identifiers;

        // Parallel to the labels above - same order, same length - so a caller can zip them.
        for (const EntityPresets::Preset& preset : EntityPresets::All())
        {
            identifiers.push_back(EntityPresetMenu::ActionIdentifierFor(preset));
        }

        for (const auto& terrain : EntityPresetMenu::TerrainActions())
        {
            identifiers.push_back(terrain.second);
        }

        return identifiers;
    }

    void EditorTweaksSystemComponent::Activate()
    {
        s_instance = this;

        // Registered before any bus connections so consumers in other gems can find the
        // interface as soon as their own components activate.
        m_vertexSnapper.Register();

        AzToolsFramework::EditorEvents::Bus::Handler::BusConnect();
        AzToolsFramework::ToolsApplicationNotificationBus::Handler::BusConnect();
        AzToolsFramework::ActionManagerRegistrationNotificationBus::Handler::BusConnect();
        EditorTweaksRequestBus::Handler::BusConnect();
    }

    void EditorTweaksSystemComponent::InstallViewportSelectionDecorator()
    {
        using AzToolsFramework::EditorInteractionSystemViewportSelectionRequestBus;

        EditorInteractionSystemViewportSelectionRequestBus::Event(
            AzToolsFramework::GetEntityContextId(),
            &AzToolsFramework::EditorInteractionSystemViewportSelection::SetHandler,
            [](const AzToolsFramework::EditorVisibleEntityDataCacheInterface* entityDataCache,
               AzToolsFramework::ViewportEditorModeTrackerInterface* viewportEditorModeTracker)
                -> AZStd::unique_ptr<AzToolsFramework::ViewportInteraction::InternalViewportSelectionRequests>
            {
                return AZStd::make_unique<VertexSnapSelectionDecorator>(entityDataCache, viewportEditorModeTracker);
            });

        m_viewportSelectionDecoratorInstalled = true;
    }

    void EditorTweaksSystemComponent::Deactivate()
    {
        // Before anything else: isolation hides entities. Shutting down with that still in place
        // would leave the level looking broken.
        m_isolationTool.Exit();

        // The watcher is parented to the application, so it would outlive this gem's code being
        // unloaded and leave the lambda pointing at nothing.
        HotkeyScopes::StopWatching();

        if (m_viewPaneRegistered)
        {
            EditorTweaksPanel::UnregisterViewPane();
            m_viewPaneRegistered = false;
        }

        if (m_viewportSelectionDecoratorInstalled)
        {
            // Hand the viewport back to the stock handler - our decorator is about to be unloaded.
            AzToolsFramework::EditorInteractionSystemViewportSelectionRequestBus::Event(
                AzToolsFramework::GetEntityContextId(),
                &AzToolsFramework::EditorInteractionSystemViewportSelection::SetDefaultHandler);

            m_viewportSelectionDecoratorInstalled = false;
        }

        EditorTweaksRequestBus::Handler::BusDisconnect();
        AzToolsFramework::ActionManagerRegistrationNotificationBus::Handler::BusDisconnect();
        AzToolsFramework::ToolsApplicationNotificationBus::Handler::BusDisconnect();
        AzToolsFramework::EditorEvents::Bus::Handler::BusDisconnect();

        m_vertexSnapper.Unregister();

        s_instance = nullptr;
    }

    void EditorTweaksSystemComponent::NotifyRegisterViews()
    {
        // This hook exists precisely for this, and the timing is not optional.
        //
        // The editor restores its saved dock layout during startup, and that layout names every
        // pane that was open when it was written. A name it cannot resolve to a registered pane is
        // not something it recovers from - so registering later (from NotifyEditorInitialized, or
        // worse, deferred onto the event loop) means the editor tries to restore a pane that does
        // not exist yet and takes the whole startup down with it. The symptom is an editor that
        // crashes on launch until the saved layout is deleted, then crashes again as soon as a
        // layout containing this pane is saved.
        EditorTweaksPanel::RegisterViewPane();
        m_viewPaneRegistered = true;
    }

    void EditorTweaksSystemComponent::NotifyEditorInitialized()
    {
        // Deferred deliberately: a binding can only be applied to an action that already exists,
        // and other gems register theirs in their own hook. By the time the editor is initialised
        // and this event loop turn has finished, every gem has had its turn - so a user binding
        // can target any action in the editor, not just ours.
        QTimer::singleShot(0, []() { HotkeyManager::ApplyBindings(); });

        // Bindings that target a tool window cannot be applied here at all: Script Canvas and the
        // rest build their QActions when they are first opened, so there is nothing to bind until
        // then. This watches for a window being used and applies to it at that point.
        HotkeyScopes::StartWatching();

        // The Inspector / Outliner may not be fully constructed yet; retry on
        // the event loop.
        TryInjectInspectorButtons(20);
        TryInjectOutlinerPinnedBar(20);

        // The editor installs its own default handler from NotifyCentralWidgetInitialized, which
        // may not have run yet - defer to the end of the event loop turn so ours wraps theirs
        // rather than being replaced by it.
        QTimer::singleShot(0, [this]() { InstallViewportSelectionDecorator(); });

        if (QWidget* mainWindow = GetEditorMainWindow())
        {
            // Parented to the main window — owned and cleaned up by Qt.
            m_assetBrowserRetractor = new AssetBrowserDragRetractor(mainWindow);
            InstallStatusBarAssetBrowserButton(mainWindow, m_assetBrowserRetractor);
        }
    }

    // ── Inspector collapse/expand buttons ──────────────────────────────────────

    AzToolsFramework::EntityPropertyEditor* EditorTweaksSystemComponent::FindEntityPropertyEditor()
    {
        QWidget* mainWindow = GetEditorMainWindow();
        return mainWindow ? mainWindow->findChild<AzToolsFramework::EntityPropertyEditor*>() : nullptr;
    }

    void EditorTweaksSystemComponent::TryInjectInspectorButtons(int attemptsLeft)
    {
        if (m_buttonContainer)
        {
            return; // already injected
        }

        // Nothing is built while the buttons are switched off - no widget, no retry timers. The
        // panel calls RefreshInspectorButtons when the setting changes, which comes back through
        // here and injects them then.
        if (!Settings::InspectorCollapseButtons.Get())
        {
            return;
        }

        AzToolsFramework::EntityPropertyEditor* epw = FindEntityPropertyEditor();
        QScrollArea* scroll = epw ? epw->findChild<QScrollArea*>(QStringLiteral("m_componentList")) : nullptr;
        if (!scroll)
        {
            if (attemptsLeft > 0)
            {
                QTimer::singleShot(500, [this, attemptsLeft]() { TryInjectInspectorButtons(attemptsLeft - 1); });
            }
            return;
        }

        auto* container = new QWidget(epw);
        container->setObjectName("EditorTweaksCollapseContainer");

        auto* row = new QHBoxLayout(container);
        row->setContentsMargins(4, 2, 4, 2);
        row->setSpacing(4);

        auto* collapseBtn = new QPushButton(QStringLiteral("⊟ Collapse All"), container);
        collapseBtn->setFixedHeight(22);
        collapseBtn->setToolTip(QStringLiteral("Collapse all components"));
        QObject::connect(collapseBtn, &QPushButton::clicked, container, []() { SetAllComponentsExpanded(false); });

        auto* expandBtn = new QPushButton(QStringLiteral("⊞ Expand All"), container);
        expandBtn->setFixedHeight(22);
        expandBtn->setToolTip(QStringLiteral("Expand all components"));
        QObject::connect(expandBtn, &QPushButton::clicked, container, []() { SetAllComponentsExpanded(true); });

        row->addWidget(collapseBtn);
        row->addWidget(expandBtn);
        row->addStretch();

        if (!InsertWidgetAbove(container, scroll))
        {
            delete container;
            AZ_Warning("EditorTweaks", false, "Could not find a layout to host the collapse buttons.");
            return;
        }

        m_buttonContainer = container;
        UpdateInspectorButtonsVisibility();
    }

    void EditorTweaksSystemComponent::UpdateInspectorButtonsVisibility()
    {
        if (!m_buttonContainer)
        {
            return;
        }

        // Two independent reasons to hide: the user has switched the buttons off, or there is
        // nothing selected so the inspector is empty anyway.
        const bool wanted = Settings::InspectorCollapseButtons.Get();
        m_buttonContainer->setVisible(wanted && !GetSelectedEntityIds().empty());
    }

    void EditorTweaksSystemComponent::OnViewPaneOpened(const char* viewPaneName)
    {
        // Every Asset Browser instance should retract on drag, not just the first one. A pane
        // opened from the Tools menu constructs its widgets during this call, so the rescan is
        // deferred a beat to let the item views inside it exist before they are looked for.
        if (viewPaneName != nullptr && AZStd::string_view(viewPaneName).starts_with("Asset Browser"))
        {
            QTimer::singleShot(500, []() { RescanAssetBrowsers(); });
        }
    }

    void EditorTweaksSystemComponent::RescanAssetBrowsers()
    {
        if (s_instance != nullptr && s_instance->m_assetBrowserRetractor)
        {
            s_instance->m_assetBrowserRetractor->Rescan();
        }
    }

    void EditorTweaksSystemComponent::RefreshInspectorButtons()
    {
        if (s_instance != nullptr)
        {
            // Injection is skipped entirely while the buttons are switched off, so turning them
            // back on has to be able to inject them for the first time, not just unhide them.
            s_instance->TryInjectInspectorButtons(0);
            s_instance->UpdateInspectorButtonsVisibility();
        }
    }

    void EditorTweaksSystemComponent::SetAllComponentsExpanded(bool expanded)
    {
        AzToolsFramework::EntityPropertyEditor* epw = FindEntityPropertyEditor();
        if (!epw)
        {
            return;
        }

        // Why not just toggle the expander checkboxes: each toggle emits
        // OnExpansionContractionDone, and the EPW's handler for it runs a
        // SYNCHRONOUS full-inspector relayout + style repolish PER CARD
        // (see EntityPropertyEditor::CreateComponentEditor) — quadratic work
        // that stalls the editor. Instead we block that signal, replicate the
        // one thing the signal chain does that matters (persisting expansion
        // via EditorEntityInfoRequestBus, exactly like
        // ComponentEditor::OnExpanderChanged), and relayout ONCE at the end.
        const auto editors = epw->findChildren<AzToolsFramework::ComponentEditor*>();

        epw->setUpdatesEnabled(false);
        for (AzToolsFramework::ComponentEditor* componentEditor : editors)
        {
            if (componentEditor->IsExpanded() == expanded)
            {
                continue;
            }

            {
                const QSignalBlocker blocker(componentEditor);
                componentEditor->SetExpanded(expanded);
            }

            for (AZ::Component* component : componentEditor->GetComponents())
            {
                AzToolsFramework::EditorEntityInfoRequestBus::Event(
                    component->GetEntityId(),
                    &AzToolsFramework::EditorEntityInfoRequestBus::Events::SetComponentExpanded,
                    component->GetId(),
                    expanded);
            }
        }

        // The single layout pass the EPW would otherwise do N times.
        epw->layout()->update();
        epw->layout()->activate();
        epw->setUpdatesEnabled(true);
    }

    void EditorTweaksSystemComponent::AfterEntitySelectionChanged(
        const AzToolsFramework::EntityIdList& newlySelectedEntities,
        [[maybe_unused]] const AzToolsFramework::EntityIdList& newlyDeselectedEntities)
    {
        if (m_buttonContainer)
        {
            UpdateInspectorButtonsVisibility();
        }
        else if (!newlySelectedEntities.empty())
        {
            TryInjectInspectorButtons(0);
        }
    }

    // ── Pinned entities bar in the Entity Outliner ─────────────────────────────

    void EditorTweaksSystemComponent::TryInjectOutlinerPinnedBar(int attemptsLeft)
    {
        if (m_pinnedBar)
        {
            return;
        }

        QWidget* mainWindow = GetEditorMainWindow();
        auto* outliner = mainWindow ? mainWindow->findChild<AzToolsFramework::EntityOutlinerWidget*>() : nullptr;
        auto* treeView = outliner ? outliner->findChild<AzToolsFramework::EntityOutlinerTreeView*>() : nullptr;
        if (!treeView)
        {
            if (attemptsLeft > 0)
            {
                QTimer::singleShot(500, [this, attemptsLeft]() { TryInjectOutlinerPinnedBar(attemptsLeft - 1); });
            }
            else
            {
                AZ_Warning("EditorTweaks", false, "Entity Outliner tree view not found; pinned bar not installed.");
            }
            return;
        }

        auto* bar = new PinnedEntitiesWidget(outliner);
        if (!InsertWidgetAbove(bar, treeView))
        {
            delete bar;
            AZ_Warning("EditorTweaks", false, "Could not find a layout to host the pinned entities bar.");
            return;
        }
        m_pinnedBar = bar;
    }

    // ── "Pin Selection" action (Outliner context menu) ─────────────────────────

    void EditorTweaksSystemComponent::OnActionUpdaterRegistrationHook()
    {
        if (auto* actionManager = AZ::Interface<AzToolsFramework::ActionManagerInterface>::Get())
        {
            // Triggered by PinnedEntitiesWidget whenever the pinned set changes.
            actionManager->RegisterActionUpdater(PinnedStateUpdaterIdentifier);
        }
    }

    void EditorTweaksSystemComponent::OnMenuRegistrationHook()
    {
        auto* menuManager = AZ::Interface<AzToolsFramework::MenuManagerInterface>::Get();
        if (!menuManager)
        {
            return;
        }

        AzToolsFramework::MenuProperties properties;
        properties.m_name = "Snap To";
        menuManager->RegisterMenu(SnapModeMenuIdentifier, properties);

        EntityPresetMenu::RegisterMenus();
    }

    void EditorTweaksSystemComponent::OnActionRegistrationHook()
    {
        auto* actionManager = AZ::Interface<AzToolsFramework::ActionManagerInterface>::Get();
        if (!actionManager)
        {
            return;
        }

        // Pin: enabled (and therefore visible — HideWhenDisabled is the menu
        // default) when at least one selected entity is not pinned yet.
        {
            AzToolsFramework::ActionProperties properties;
            properties.m_name = "Pin Entity";
            properties.m_description = "Pin the selected entities to the bar at the top of the Entity Outliner.";
            properties.m_category = "Editor Tweaks";

            actionManager->RegisterAction(
                "o3de.context.editor.mainwindow",
                PinSelectionActionIdentifier,
                properties,
                []() { PinnedEntitiesWidget::PinEntities(GetSelectedEntityIds()); });

            actionManager->InstallEnabledStateCallback(
                PinSelectionActionIdentifier,
                []() -> bool
                {
                    const auto selected = GetSelectedEntityIds();
                    return AZStd::any_of(selected.begin(), selected.end(),
                        [](AZ::EntityId id) { return !PinnedEntitiesWidget::IsPinned(id); })
                        && !selected.empty();
                });
        }

        // Unpin: enabled when at least one selected entity is pinned.
        {
            AzToolsFramework::ActionProperties properties;
            properties.m_name = "Unpin Entity";
            properties.m_description = "Remove the selected entities from the pinned bar.";
            properties.m_category = "Editor Tweaks";

            actionManager->RegisterAction(
                "o3de.context.editor.mainwindow",
                UnpinSelectionActionIdentifier,
                properties,
                []() { PinnedEntitiesWidget::UnpinEntities(GetSelectedEntityIds()); });

            actionManager->InstallEnabledStateCallback(
                UnpinSelectionActionIdentifier,
                []() -> bool
                {
                    const auto selected = GetSelectedEntityIds();
                    return AZStd::any_of(selected.begin(), selected.end(),
                        [](AZ::EntityId id) { return PinnedEntitiesWidget::IsPinned(id); });
                });
        }

        // Select Children: enabled (and therefore visible) when at least one selected entity has
        // a child. Expands the selection to include the whole subtree beneath each selected entity.
        {
            AzToolsFramework::ActionProperties properties;
            properties.m_name = "Select Children";
            properties.m_description =
                "Select all descendants of the selected entities (the selected entities stay selected).";
            properties.m_category = "Editor Tweaks";

            actionManager->RegisterAction(
                "o3de.context.editor.mainwindow",
                SelectChildrenActionIdentifier,
                properties,
                []()
                {
                    AzToolsFramework::ToolsApplicationRequestBus::Broadcast(
                        &AzToolsFramework::ToolsApplicationRequests::SetSelectedEntities,
                        GetSelectionWithDescendants());
                });

            actionManager->InstallEnabledStateCallback(
                SelectChildrenActionIdentifier, []() -> bool { return AnySelectedEntityHasChildren(); });
        }

        // Vertex Snapping: a checkable toggle. Deliberately a toggle rather than a held key --
        // ViewportInteraction::QueryKeyboardModifiers only reports Alt/Ctrl/Shift, and all three
        // are already spoken for (multi-select, box select, WhiteBox live carve).
        for (const SnapModeAction& snapModeAction : SnapModeActions)
        {
            AzToolsFramework::ActionProperties properties;
            properties.m_name = snapModeAction.m_name;
            properties.m_description = snapModeAction.m_description;
            properties.m_category = "Editor Tweaks";

            const SnapMode mode = snapModeAction.m_mode;

            actionManager->RegisterCheckableAction(
                "o3de.context.editor.mainwindow",
                snapModeAction.m_identifier,
                properties,
                [mode]()
                {
                    // Captures only the mode by value - actions outlive any particular component
                    // instance, so the service itself is reached through the interface.
                    if (auto* snapper = VertexSnapInterface::Get())
                    {
                        // Selecting the active mode again switches snapping off, so one click both
                        // picks a mode and clears it.
                        snapper->SetSnapMode(snapper->GetSnapMode() == mode ? SnapMode::Off : mode);
                    }

                    // Every mode's check state depends on the shared mode, so refresh them all.
                    if (auto* manager = AZ::Interface<AzToolsFramework::ActionManagerInterface>::Get())
                    {
                        for (const SnapModeAction& other : SnapModeActions)
                        {
                            manager->UpdateAction(other.m_identifier);
                        }
                    }
                },
                [mode]() -> bool
                {
                    const auto* snapper = VertexSnapInterface::Get();
                    return snapper != nullptr && snapper->GetSnapMode() == mode;
                });
        }

        // Isolate Selection: a checkable toggle, because "am I isolated right now" is a state the
        // user needs to be able to see - it is easy to forget you have half the level hidden.
        {
            AzToolsFramework::ActionProperties properties;
            properties.m_name = "Isolate Selection";
            properties.m_description =
                "Hide what is in the way of the selection and grey out the rest. Toggling it off "
                "restores everything.";
            properties.m_category = "Editor Tweaks";

            actionManager->RegisterCheckableAction(
                "o3de.context.editor.mainwindow",
                IsolateSelectionActionIdentifier,
                properties,
                []()
                {
                    if (s_instance != nullptr)
                    {
                        s_instance->m_isolationTool.Toggle();
                    }

                    if (auto* manager = AZ::Interface<AzToolsFramework::ActionManagerInterface>::Get())
                    {
                        manager->UpdateAction(IsolateSelectionActionIdentifier);
                    }
                },
                []() -> bool { return s_instance != nullptr && s_instance->m_isolationTool.IsActive(); });

            // Leaving isolation always works; entering it needs something selected.
            actionManager->InstallEnabledStateCallback(
                IsolateSelectionActionIdentifier,
                []() -> bool
                {
                    const bool isolated = s_instance != nullptr && s_instance->m_isolationTool.IsActive();
                    return isolated || !GetSelectedEntityIds().empty();
                });

            actionManager->AddActionToUpdater(
                EntitySelectionChangedUpdaterIdentifier, IsolateSelectionActionIdentifier);
        }

        // Move To Viewport.
        {
            AzToolsFramework::ActionProperties properties;
            properties.m_name = "Move To Viewport";
            properties.m_description =
                "Move the selected entities to a fixed distance in front of the viewport camera. "
                "Set the distance in the Editor Tweaks panel.";
            properties.m_category = "Editor Tweaks";

            actionManager->RegisterAction(
                "o3de.context.editor.mainwindow", MoveToViewportActionIdentifier, properties,
                []() { MoveToViewportTool::MoveSelectionToCamera(); });

            actionManager->InstallEnabledStateCallback(
                MoveToViewportActionIdentifier, []() -> bool { return !GetSelectedEntityIds().empty(); });

            actionManager->AddActionToUpdater(
                EntitySelectionChangedUpdaterIdentifier, MoveToViewportActionIdentifier);
        }

        // Zen Mode.
        {
            AzToolsFramework::ActionProperties properties;
            properties.m_name = "Zen Mode";
            properties.m_description =
                "Switch between the work layout and the zen layout. Pick them in the Editor Tweaks "
                "panel.";
            properties.m_category = "Editor Tweaks";

            actionManager->RegisterCheckableAction(
                "o3de.context.editor.mainwindow",
                ZenModeActionIdentifier,
                properties,
                []()
                {
                    ZenModeTool::Toggle();

                    if (auto* manager = AZ::Interface<AzToolsFramework::ActionManagerInterface>::Get())
                    {
                        manager->UpdateAction(ZenModeActionIdentifier);
                    }
                },
                []() -> bool { return ZenModeTool::InZenMode(); });
        }

        // Command Palette.
        //
        // The palette itself is a Python tool, but its *key* belongs here. Bound as a QShortcut on
        // the main window it was invisible to the editor's shortcut settings, unrebindable in the
        // Hotkey Editor, and silently in conflict with anything else that wanted the same key. As
        // an action it is none of those things, and the script only has to listen.
        {
            AzToolsFramework::ActionProperties properties;
            properties.m_name = "Command Palette";
            properties.m_description = "Search and run any editor command, tool or entity preset.";
            properties.m_category = "Editor Tweaks";

            actionManager->RegisterAction(
                "o3de.context.editor.mainwindow", CommandPaletteActionIdentifier, properties,
                []()
                {
                    EditorTweaksNotificationBus::Broadcast(
                        &EditorTweaksNotifications::OnCommandPaletteRequested);
                });
        }

        if (auto* hotKeyManager = AZ::Interface<AzToolsFramework::HotKeyManagerInterface>::Get())
        {
            // Ctrl+Shift+V toggles vertex snapping, the mode this started as. Single letters are
            // claimed by component modes (White Box binds most of the alphabet in its own context).
            hotKeyManager->SetActionHotKey(SnapModeActions[0].m_identifier, "Ctrl+Shift+V");

            // Defaults only. Anything the user has set in the Hotkey Editor is applied after every
            // gem has finished registering (see NotifyEditorInitialized) and overrides these.
            //
            // The keys these tools used as Python scripts, kept so muscle memory carries over.
            hotKeyManager->SetActionHotKey(IsolateSelectionActionIdentifier, "I");
            hotKeyManager->SetActionHotKey(MoveToViewportActionIdentifier, "Shift+F");
            hotKeyManager->SetActionHotKey(ZenModeActionIdentifier, "F11");
            hotKeyManager->SetActionHotKey(CommandPaletteActionIdentifier, "V");
        }

        // Re-evaluate the pin actions when the selection or the pinned set changes.
        for (const char* actionId : { PinSelectionActionIdentifier, UnpinSelectionActionIdentifier })
        {
            actionManager->AddActionToUpdater(EntitySelectionChangedUpdaterIdentifier, actionId);
            actionManager->AddActionToUpdater(PinnedStateUpdaterIdentifier, actionId);
        }

        // Select Children only depends on the current selection and its hierarchy.
        actionManager->AddActionToUpdater(EntitySelectionChangedUpdaterIdentifier, SelectChildrenActionIdentifier);

        EntityPresetMenu::RegisterActions();
    }

    void EditorTweaksSystemComponent::OnMenuBindingHook()
    {
        auto* menuManager = AZ::Interface<AzToolsFramework::MenuManagerInterface>::Get();
        if (!menuManager)
        {
            return;
        }

        // Identifier verified against this engine version:
        // EditorMenuIdentifiers.h: EntityOutlinerContextMenuIdentifier
        menuManager->AddActionToMenu(
            "o3de.menu.editor.entityOutliner.context", PinSelectionActionIdentifier, 50000);
        menuManager->AddActionToMenu(
            "o3de.menu.editor.entityOutliner.context", UnpinSelectionActionIdentifier, 50001);
        menuManager->AddActionToMenu(
            "o3de.menu.editor.entityOutliner.context", SelectChildrenActionIdentifier, 50002);

        // Both act on the selection, so they belong next to the other selection commands.
        menuManager->AddActionToMenu(
            "o3de.menu.editor.entityOutliner.context", IsolateSelectionActionIdentifier, 50003);
        menuManager->AddActionToMenu(
            "o3de.menu.editor.entityOutliner.context", MoveToViewportActionIdentifier, 50004);

        // Zen mode is about the editor's own layout, which is what the View menu is for.
        // EditorMenuIdentifiers.h: ViewMenuIdentifier
        menuManager->AddActionToMenu("o3de.menu.editor.view", ZenModeActionIdentifier, 5000);

        // The modes live in their own sub-menu, which is then hung off both the Edit menu and the
        // viewport dropdown - one entry each rather than five.
        int snapModeSortKey = 100;
        for (const SnapModeAction& snapModeAction : SnapModeActions)
        {
            menuManager->AddActionToMenu(SnapModeMenuIdentifier, snapModeAction.m_identifier, snapModeSortKey);
            snapModeSortKey += 100;
        }

        // Sits alongside the built-in grid/angle snap toggles.
        // EditorMenuIdentifiers.h: EditModifySnapMenuIdentifier
        // The engine binds grid snapping at 100 and angle snapping at 200 in this menu
        // (EditorActionsHandler.cpp), so 1000 puts this after both.
        menuManager->AddSubMenuToMenu("o3de.menu.editor.edit.modify.snap", SnapModeMenuIdentifier, 1000);

        // ...and in the viewport's own snapping dropdown, next to Grid snapping / Angle snapping.
        // EditorMenuIdentifiers.h: ViewportOptionsMenuIdentifier
        //
        // @note The sort key is a considered guess. Neither EditorActionsHandler.cpp nor
        // ViewportTitleDlg.cpp populates that menu, so its keys could not be read from the engine
        // source. Going by the order the viewport shows (Grid snapping, Show Grid, Grid Snapping
        // Size, Angle snapping, Angle Snapping Size, Render Options) and this codebase's habit of
        // spacing keys by 100, 550 should land after the angle snapping size and before the
        // Render Options submenu. If it appears in the wrong place, this number is the only thing
        // that needs changing.
        menuManager->AddSubMenuToMenu("o3de.menu.editor.viewport.options", SnapModeMenuIdentifier, 550);

        EntityPresetMenu::BindMenus();
    }
} // namespace EditorTweaks
