/*
 * SnapApi - drag cancel.
 *
 * Blender-style "right click abandons the drag in progress". Tools that own a drag implement this
 * and revert whatever the drag has done so far.
 *
 * The reason this is a bus rather than each tool watching the mouse itself: while a manipulator
 * is interacting, ManipulatorManager::ConsumeViewportMousePress ends with
 * "return m_activeManipulator != nullptr", so it swallows every mouse press and the event never
 * reaches component modes or viewport tools. the snapper gem's viewport selection decorator sits
 * above the manipulator manager and does see the click, so it is the one place that can notice
 * the right button going down mid-drag - it broadcasts here.
 */

#pragma once

#include <AzCore/EBus/EBus.h>

namespace SnapApi
{
    //! Implemented by anything that owns a cancellable drag.
    class DragCancelRequests : public AZ::EBusTraits
    {
    public:
        static const AZ::EBusAddressPolicy AddressPolicy = AZ::EBusAddressPolicy::Single;
        static const AZ::EBusHandlerPolicy HandlerPolicy = AZ::EBusHandlerPolicy::Multiple;

        //! Abandon the drag in progress, restoring whatever it had modified.
        //! @return True if there was a drag to cancel. The caller consumes the click when any
        //! handler returns true, so a right click that cancelled a drag does not also start a
        //! camera look or open the context menu.
        virtual bool CancelActiveDrag() = 0;

    protected:
        ~DragCancelRequests() = default;
    };

    using DragCancelRequestBus = AZ::EBus<DragCancelRequests>;
} // namespace SnapApi
