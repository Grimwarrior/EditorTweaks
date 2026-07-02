#include "PinnedEntitiesWidget.h"
#include "PinnedEntityComponent.h"

#include <AzCore/Component/ComponentApplicationBus.h>
#include <AzCore/Component/Entity.h>
#include <AzCore/Interface/Interface.h>
#include <AzToolsFramework/API/EntityCompositionRequestBus.h>
#include <AzToolsFramework/API/ToolsApplicationAPI.h>
#include <AzToolsFramework/ActionManager/Action/ActionManagerInterface.h>

#include <QHBoxLayout>
#include <QLayout>
#include <QMouseEvent>
#include <QTimer>

namespace EditorTweaks
{
    // ── Minimal flow layout (chips wrap to the next row when they run out of
    //    horizontal space) — adapted from the classic Qt FlowLayout example. ──
    class FlowLayout : public QLayout
    {
    public:
        explicit FlowLayout(QWidget* parent = nullptr, int margin = 0, int hSpacing = 4, int vSpacing = 4)
            : QLayout(parent)
            , m_hSpace(hSpacing)
            , m_vSpace(vSpacing)
        {
            setContentsMargins(margin, margin, margin, margin);
        }

        ~FlowLayout() override
        {
            while (QLayoutItem* item = takeAt(0))
            {
                delete item;
            }
        }

        void addItem(QLayoutItem* item) override { m_items.append(item); }
        int count() const override { return m_items.size(); }
        QLayoutItem* itemAt(int index) const override { return m_items.value(index); }

        QLayoutItem* takeAt(int index) override
        {
            return (index >= 0 && index < m_items.size()) ? m_items.takeAt(index) : nullptr;
        }

        Qt::Orientations expandingDirections() const override { return {}; }
        bool hasHeightForWidth() const override { return true; }
        int heightForWidth(int width) const override { return DoLayout(QRect(0, 0, width, 0), true); }
        QSize sizeHint() const override { return minimumSize(); }

        QSize minimumSize() const override
        {
            QSize size;
            for (const QLayoutItem* item : m_items)
            {
                size = size.expandedTo(item->minimumSize());
            }
            const QMargins margins = contentsMargins();
            size += QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
            return size;
        }

        void setGeometry(const QRect& rect) override
        {
            QLayout::setGeometry(rect);
            DoLayout(rect, false);
        }

    private:
        int DoLayout(const QRect& rect, bool testOnly) const
        {
            const QMargins margins = contentsMargins();
            const QRect effective = rect.adjusted(margins.left(), margins.top(), -margins.right(), -margins.bottom());
            int x = effective.x();
            int y = effective.y();
            int lineHeight = 0;

            for (QLayoutItem* item : m_items)
            {
                const QSize hint = item->sizeHint();
                int nextX = x + hint.width() + m_hSpace;
                if (nextX - m_hSpace > effective.right() && lineHeight > 0)
                {
                    x = effective.x();
                    y = y + lineHeight + m_vSpace;
                    nextX = x + hint.width() + m_hSpace;
                    lineHeight = 0;
                }
                if (!testOnly)
                {
                    item->setGeometry(QRect(QPoint(x, y), hint));
                }
                x = nextX;
                lineHeight = qMax(lineHeight, hint.height());
            }
            return y + lineHeight - rect.y() + margins.bottom();
        }

        QList<QLayoutItem*> m_items;
        int m_hSpace;
        int m_vSpace;
    };

    // ── Chip ───────────────────────────────────────────────────────────────────

    PinnedEntityChip::PinnedEntityChip(const QString& text, QWidget* parent)
        : QToolButton(parent)
    {
        setText(text);
        setAutoRaise(true);
        setToolTip(QStringLiteral("Click: select. Double-click: select and frame in viewport. The ✕ unpins."));
        setStyleSheet(QStringLiteral(
            "QToolButton {"
            "  background-color: rgba(255, 255, 255, 20);"
            "  border: 1px solid rgba(255, 255, 255, 40);"
            "  border-radius: 3px;"
            "  padding: 2px 6px;"
            "}"
            "QToolButton:hover { background-color: rgba(255, 255, 255, 40); }"));
    }

    void PinnedEntityChip::mouseDoubleClickEvent(QMouseEvent* event)
    {
        Q_EMIT doubleClicked();
        event->accept();
    }

    // ── Pinned bar ─────────────────────────────────────────────────────────────

    AZStd::vector<AZ::EntityId> PinnedEntitiesWidget::s_pinned;
    PinnedEntitiesWidget* PinnedEntitiesWidget::s_instance = nullptr;
    bool PinnedEntitiesWidget::s_rebuildPending = false;

    namespace
    {
        QString EntityDisplayName(AZ::EntityId entityId)
        {
            AZStd::string name;
            AZ::ComponentApplicationBus::BroadcastResult(
                name, &AZ::ComponentApplicationRequests::GetEntityName, entityId);
            return QString::fromUtf8(name.c_str());
        }
    } // namespace

    PinnedEntitiesWidget::PinnedEntitiesWidget(QWidget* parent)
        : QWidget(parent)
    {
        s_instance = this;
        setObjectName("EditorTweaksPinnedBar");
        auto* layout = new FlowLayout(this, /*margin=*/2);
        setLayout(layout);
        setVisible(false); // hidden until something is pinned
        Rebuild();         // components may have activated before the bar existed
    }

    PinnedEntitiesWidget::~PinnedEntitiesWidget()
    {
        if (s_instance == this)
        {
            s_instance = nullptr;
        }
    }

    // ── Component-driven pinned set ────────────────────────────────────────────

    namespace
    {
        void TriggerPinnedStateUpdater()
        {
            // Re-evaluate the Pin/Unpin actions' enabled state (they hide when disabled).
            if (auto* actionManager = AZ::Interface<AzToolsFramework::ActionManagerInterface>::Get())
            {
                actionManager->TriggerActionUpdater("o3de.updater.editorTweaks.onPinnedStateChanged");
            }
        }
    } // namespace

    void PinnedEntitiesWidget::OnPinnedComponentActivated(AZ::EntityId entityId)
    {
        if (AZStd::find(s_pinned.begin(), s_pinned.end(), entityId) == s_pinned.end())
        {
            s_pinned.push_back(entityId);
        }
        RequestRebuild();
        TriggerPinnedStateUpdater();
    }

    void PinnedEntitiesWidget::OnPinnedComponentDeactivated(AZ::EntityId entityId)
    {
        s_pinned.erase(AZStd::remove(s_pinned.begin(), s_pinned.end(), entityId), s_pinned.end());
        RequestRebuild();
        TriggerPinnedStateUpdater();
    }

    bool PinnedEntitiesWidget::IsPinned(AZ::EntityId entityId)
    {
        AZ::Entity* entity = nullptr;
        AZ::ComponentApplicationBus::BroadcastResult(
            entity, &AZ::ComponentApplicationRequests::FindEntity, entityId);
        return entity && entity->FindComponent<PinnedEntityComponent>() != nullptr;
    }

    void PinnedEntitiesWidget::UnpinEntities(const AZStd::vector<AZ::EntityId>& entityIds)
    {
        for (const AZ::EntityId& id : entityIds)
        {
            Unpin(id);
        }
    }

    void PinnedEntitiesWidget::RequestRebuild()
    {
        // Coalesce bursts (level load activates many components at once).
        if (s_rebuildPending || !s_instance)
        {
            return;
        }
        s_rebuildPending = true;
        QTimer::singleShot(0, s_instance, [instance = s_instance]() {
            s_rebuildPending = false;
            instance->Rebuild();
        });
    }

    // ── Pin / unpin via the (undoable) composition API ─────────────────────────

    void PinnedEntitiesWidget::PinEntities(const AZStd::vector<AZ::EntityId>& entityIds)
    {
        AzToolsFramework::EntityIdList toPin;
        for (const AZ::EntityId& id : entityIds)
        {
            AZ::Entity* entity = nullptr;
            AZ::ComponentApplicationBus::BroadcastResult(
                entity, &AZ::ComponentApplicationRequests::FindEntity, id);
            if (entity && !entity->FindComponent<PinnedEntityComponent>())
            {
                toPin.push_back(id);
            }
        }
        if (toPin.empty())
        {
            return;
        }

        AzToolsFramework::EntityCompositionRequests::AddComponentsOutcome outcome =
            AZ::Failure(AZStd::string("EntityCompositionRequestBus unavailable"));
        AzToolsFramework::EntityCompositionRequestBus::BroadcastResult(
            outcome,
            &AzToolsFramework::EntityCompositionRequests::AddComponentsToEntities,
            toPin,
            AZ::ComponentTypeList{ azrtti_typeid<PinnedEntityComponent>() });
        AZ_Warning("EditorTweaks", outcome.IsSuccess(), "Pinning failed: %s", outcome.GetError().c_str());
    }

    void PinnedEntitiesWidget::Unpin(AZ::EntityId entityId)
    {
        AZ::Entity* entity = nullptr;
        AZ::ComponentApplicationBus::BroadcastResult(
            entity, &AZ::ComponentApplicationRequests::FindEntity, entityId);
        if (!entity)
        {
            // Entity already gone; just drop it from the list.
            OnPinnedComponentDeactivated(entityId);
            return;
        }
        if (AZ::Component* component = entity->FindComponent<PinnedEntityComponent>())
        {
            AZ::Component* components[] = { component };
            AzToolsFramework::EntityCompositionRequests::RemoveComponentsOutcome outcome =
                AZ::Failure(AZStd::string("EntityCompositionRequestBus unavailable"));
            AzToolsFramework::EntityCompositionRequestBus::BroadcastResult(
                outcome, &AzToolsFramework::EntityCompositionRequests::RemoveComponents,
                AZStd::span<AZ::Component* const>(components, 1));
            AZ_Warning("EditorTweaks", outcome.IsSuccess(), "Unpinning failed.");
        }
    }

    void PinnedEntitiesWidget::SelectEntity(AZ::EntityId entityId)
    {
        AzToolsFramework::ToolsApplicationRequestBus::Broadcast(
            &AzToolsFramework::ToolsApplicationRequests::SetSelectedEntities,
            AzToolsFramework::EntityIdList{ entityId });
    }

    // ── UI ─────────────────────────────────────────────────────────────────────

    void PinnedEntitiesWidget::Rebuild()
    {
        while (QLayoutItem* item = layout()->takeAt(0))
        {
            delete item->widget();
            delete item;
        }

        for (const AZ::EntityId& id : s_pinned)
        {
            const QString name = EntityDisplayName(id);
            auto* chip = new PinnedEntityChip(
                QStringLiteral("\U0001F4CC %1  ✕").arg(name.isEmpty() ? QStringLiteral("(unnamed)") : name), this);

            connect(chip, &QToolButton::clicked, this, [chip, id]() {
                // A click on the right edge (the ✕ glyph) unpins; anywhere else selects.
                const QPoint pos = chip->mapFromGlobal(QCursor::pos());
                if (pos.x() > chip->width() - 18)
                {
                    Unpin(id);
                }
                else
                {
                    SelectEntity(id);
                }
            });
            connect(chip, &PinnedEntityChip::doubleClicked, this, [id]() {
                SelectEntity(id);
                AzToolsFramework::EditorRequestBus::Broadcast(
                    &AzToolsFramework::EditorRequests::GoToSelectedEntitiesInViewports);
            });

            layout()->addWidget(chip);
        }

        setVisible(!s_pinned.empty());
        updateGeometry();
    }
} // namespace EditorTweaks
