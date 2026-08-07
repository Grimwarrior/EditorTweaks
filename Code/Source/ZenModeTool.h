#pragma once

#include <AzCore/std/containers/vector.h>
#include <AzCore/std/string/string.h>

namespace EditorTweaks
{
    //! Flip between a normal working layout and a stripped-back "zen" one.
    //!
    //! The idea is that you keep two saved editor layouts - one with every panel you need to hand,
    //! and one with almost nothing but the viewport - and switch between them with a single key
    //! instead of dragging panels around.
    //!
    //! @note This drives the editor's own **View > Layouts** menu through Qt rather than calling a
    //! layout API, because there is not one available to a gem: layout management lives in the
    //! Editor executable (ViewPaneManager), which gems cannot link against. Finding a menu item by
    //! its text is admittedly fragile, so every failure path here logs what it could not find
    //! rather than failing silently.
    namespace ZenModeTool
    {
        //! Switch to the zen layout if not already in it, otherwise back to the work layout.
        void Toggle();

        //! True while the zen layout is the one that was last applied.
        bool InZenMode();

        //! Names of the editor's saved layouts, for the settings panel to offer. Empty if the
        //! Layouts menu could not be found or has no entries.
        AZStd::vector<AZStd::string> AvailableLayouts();
    } // namespace ZenModeTool
} // namespace EditorTweaks
