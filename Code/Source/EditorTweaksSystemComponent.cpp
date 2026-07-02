#include "EditorTweaksSystemComponent.h"
#include "AssetBrowserTweaks.h"
#include "PinnedEntitiesWidget.h"

#include <AzCore/Interface/Interface.h>
#include <AzCore/Serialization/SerializeContext.h>
#include <AzCore/std/algorithm.h>
#include <AzToolsFramework/ActionManager/Action/ActionManagerInterface.h>
#include <AzToolsFramework/ActionManager/Menu/MenuManagerInterface.h>
#include <AzToolsFramework/Entity/EditorEntityInfoBus.h>
#include <AzToolsFramework/UI/Outliner/EntityOutlinerTreeView.hxx>
#include <AzToolsFramework/UI/Outliner/EntityOutlinerWidget.hxx>
#include <AzToolsFramework/UI/PropertyEditor/ComponentEditor.hxx>
#include <AzToolsFramework/UI/PropertyEditor/EntityPropertyEditor.hxx>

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
    static constexpr const char* PinnedStateUpdaterIdentifier = "o3de.updater.editorTweaks.onPinnedStateChanged";
    static constexpr const char* EntitySelectionChangedUpdaterIdentifier = "o3de.updater.onEntitySelectionChanged";

    static AzToolsFramework::EntityIdList GetSelectedEntityIds()
    {
        AzToolsFramework::EntityIdList selected;
        AzToolsFramework::ToolsApplicationRequestBus::BroadcastResult(
            selected, &AzToolsFramework::ToolsApplicationRequests::GetSelectedEntities);
        return selected;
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
    }

    void EditorTweaksSystemComponent::Activate()
    {
        AzToolsFramework::EditorEvents::Bus::Handler::BusConnect();
        AzToolsFramework::ToolsApplicationNotificationBus::Handler::BusConnect();
        AzToolsFramework::ActionManagerRegistrationNotificationBus::Handler::BusConnect();
    }

    void EditorTweaksSystemComponent::Deactivate()
    {
        AzToolsFramework::ActionManagerRegistrationNotificationBus::Handler::BusDisconnect();
        AzToolsFramework::ToolsApplicationNotificationBus::Handler::BusDisconnect();
        AzToolsFramework::EditorEvents::Bus::Handler::BusDisconnect();
    }

    void EditorTweaksSystemComponent::NotifyEditorInitialized()
    {
        // The Inspector / Outliner may not be fully constructed yet; retry on
        // the event loop.
        TryInjectInspectorButtons(20);
        TryInjectOutlinerPinnedBar(20);

        if (QWidget* mainWindow = GetEditorMainWindow())
        {
            // Parented to the main window — owned and cleaned up by Qt.
            auto* retractor = new AssetBrowserDragRetractor(mainWindow);
            InstallStatusBarAssetBrowserButton(mainWindow, retractor);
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

        AzToolsFramework::EntityIdList selected;
        AzToolsFramework::ToolsApplicationRequestBus::BroadcastResult(
            selected, &AzToolsFramework::ToolsApplicationRequests::GetSelectedEntities);
        container->setVisible(!selected.empty());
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
            AzToolsFramework::EntityIdList selected;
            AzToolsFramework::ToolsApplicationRequestBus::BroadcastResult(
                selected, &AzToolsFramework::ToolsApplicationRequests::GetSelectedEntities);
            m_buttonContainer->setVisible(!selected.empty());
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

        // Re-evaluate both actions when the selection or the pinned set changes.
        for (const char* actionId : { PinSelectionActionIdentifier, UnpinSelectionActionIdentifier })
        {
            actionManager->AddActionToUpdater(EntitySelectionChangedUpdaterIdentifier, actionId);
            actionManager->AddActionToUpdater(PinnedStateUpdaterIdentifier, actionId);
        }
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
    }
} // namespace EditorTweaks
