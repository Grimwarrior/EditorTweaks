#pragma once

#include <QToolButton>
#include <QWidget>

// Hidden from moc (Qt 5.15 moc can mis-parse engine headers; it doesn't need
// these declarations — the real compiler still sees them).
#ifndef Q_MOC_RUN
#include <AzCore/Component/EntityId.h>
#include <AzCore/std/containers/vector.h>
#endif

class QMouseEvent;

namespace EditorTweaks
{
    //! Chip button: click = select entity, double-click = select + frame.
    class PinnedEntityChip : public QToolButton
    {
        Q_OBJECT
    public:
        explicit PinnedEntityChip(const QString& text, QWidget* parent = nullptr);

    Q_SIGNALS:
        void doubleClicked();

    protected:
        void mouseDoubleClickEvent(QMouseEvent* event) override;
    };

    //! A row of pinned-entity chips injected into the Entity Outliner.
    //! The pinned set is defined by which entities carry a
    //! PinnedEntityComponent — persisted in the prefab, so it survives
    //! restarts. The component reports in on Activate/Deactivate.
    class PinnedEntitiesWidget : public QWidget
    {
        Q_OBJECT
    public:
        explicit PinnedEntitiesWidget(QWidget* parent = nullptr);
        ~PinnedEntitiesWidget() override;

        //! Pin: adds a PinnedEntityComponent to each entity (undoable, dirties
        //! the prefab so saving the level persists the pin).
        static void PinEntities(const AZStd::vector<AZ::EntityId>& entityIds);

        //! Unpin: removes the PinnedEntityComponent (undoable).
        static void UnpinEntities(const AZStd::vector<AZ::EntityId>& entityIds);

        //! Whether the entity currently carries a PinnedEntityComponent.
        static bool IsPinned(AZ::EntityId entityId);

        //! Called by PinnedEntityComponent on activation/deactivation.
        static void OnPinnedComponentActivated(AZ::EntityId entityId);
        static void OnPinnedComponentDeactivated(AZ::EntityId entityId);

    private:
        void Rebuild();
        static void RequestRebuild();
        static void Unpin(AZ::EntityId entityId);
        static void SelectEntity(AZ::EntityId entityId);

        // Mirrors the set of active PinnedEntityComponents.
        static AZStd::vector<AZ::EntityId> s_pinned;
        static PinnedEntitiesWidget* s_instance;
        static bool s_rebuildPending;
    };
} // namespace EditorTweaks
