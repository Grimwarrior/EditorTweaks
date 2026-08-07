#include "ActiveViewport.h"

namespace EditorTweaks
{
    namespace ActiveViewport
    {
        namespace
        {
            // Single-threaded by construction: only ever written from the viewport mouse handler
            // and read from menu actions, both of which run on the main thread.
            AzFramework::ViewportId g_activeViewportId = AzFramework::InvalidViewportId;
        } // namespace

        void Set(const AzFramework::ViewportId viewportId)
        {
            if (viewportId != AzFramework::InvalidViewportId)
            {
                g_activeViewportId = viewportId;
            }
        }

        AzFramework::ViewportId Get()
        {
            return g_activeViewportId;
        }
    } // namespace ActiveViewport
} // namespace EditorTweaks
