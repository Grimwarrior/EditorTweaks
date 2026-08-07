#pragma once

#include <AzFramework/Viewport/ViewportId.h>

namespace EditorTweaks
{
    //! Which viewport the user last interacted with.
    //!
    //! Menu actions and hotkeys arrive with no viewport attached, but anything camera-relative
    //! needs to know *which* camera. There is no engine-side "active viewport" query available to
    //! a gem, so this is remembered from the mouse events the selection decorator already sees -
    //! the viewport your cursor was last in is the one you mean.
    namespace ActiveViewport
    {
        //! Record the viewport an interaction came from. Called from the selection decorator.
        void Set(AzFramework::ViewportId viewportId);

        //! The last interacted viewport, or InvalidViewportId if there has not been one yet -
        //! which happens if the editor has only just started and the mouse has not entered a
        //! viewport.
        AzFramework::ViewportId Get();
    } // namespace ActiveViewport
} // namespace EditorTweaks
