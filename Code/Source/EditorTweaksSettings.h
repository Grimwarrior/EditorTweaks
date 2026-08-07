#pragma once

#include <AzCore/std/string/string.h>

namespace EditorTweaks
{
    //! Persistent, user-facing settings for the EditorTweaks tools.
    //!
    //! These deliberately are *not* CVARs. A CVAR is a good fit for a developer knob that gets
    //! twiddled in a session and forgotten; these are preferences a user sets once in the
    //! EditorTweaks panel and expects to still be there next week. CVARs do not survive a restart,
    //! and there is nothing sensible to bind a spin box to.
    //!
    //! Storage is QSettings, which is where the editor keeps its own per-user preferences, so the
    //! values land in the same place as everything else the user has configured and need no file
    //! path plumbing of their own.
    //!
    //! Each setting is a small value type carrying its key and its default, so the default lives
    //! exactly once - next to the declaration - rather than being repeated at every call site.

    struct BoolSetting
    {
        const char* m_key;
        bool m_default;

        bool Get() const;
        void Set(bool value) const;
    };

    struct FloatSetting
    {
        const char* m_key;
        float m_default;
        //! Range enforced on read as well as in the UI, so a hand-edited settings file cannot put
        //! the tools into a state the panel could never have produced.
        float m_min;
        float m_max;

        float Get() const;
        void Set(float value) const;
    };

    struct IntSetting
    {
        const char* m_key;
        int m_default;
        int m_min;
        int m_max;

        int Get() const;
        void Set(int value) const;
    };

    struct StringSetting
    {
        const char* m_key;
        const char* m_default;

        AZStd::string Get() const;
        void Set(AZStd::string_view value) const;
    };

    namespace Settings
    {
        // ── Entity Inspector ──────────────────────────────────────────────────────────────

        inline constexpr BoolSetting InspectorCollapseButtons{ "Inspector/CollapseButtons", true };

        // ── Asset Browser ─────────────────────────────────────────────────────────────────

        //! When off, opening the browser from the status bar button leaves placement entirely to
        //! the editor, which is the stock behaviour.
        inline constexpr BoolSetting AssetBrowserPlaceOnOpen{ "AssetBrowser/PlaceOnOpen", false };

        //! Screen rectangle to open it at, in desktop coordinates. The bounds are wide enough for
        //! a multi-monitor desktop that extends left of or above the primary screen.
        inline constexpr IntSetting AssetBrowserX{ "AssetBrowser/X", 200, -32000, 32000 };
        inline constexpr IntSetting AssetBrowserY{ "AssetBrowser/Y", 200, -32000, 32000 };
        inline constexpr IntSetting AssetBrowserWidth{ "AssetBrowser/Width", 900, 200, 32000 };
        inline constexpr IntSetting AssetBrowserHeight{ "AssetBrowser/Height", 600, 150, 32000 };

        // ── Isolation ─────────────────────────────────────────────────────────────────────

        inline constexpr BoolSetting IsolationHideAll{ "Isolation/HideAll", false };
        inline constexpr FloatSetting IsolationNearbyDistance{ "Isolation/NearbyDistance", 3.0f, 0.5f, 100.0f };
        inline constexpr BoolSetting IsolationSky{ "Isolation/Sky", true };
        inline constexpr BoolSetting IsolationFrameSelection{ "Isolation/FrameSelection", true };

        // ── Isolation grey-out ────────────────────────────────────────────────────────────

        inline constexpr FloatSetting IsolationTintAmount{ "Isolation/TintAmount", 1.0f, 0.0f, 1.0f };
        inline constexpr FloatSetting IsolationTintFinalBlend{ "Isolation/TintFinalBlend", 1.0f, 0.0f, 1.0f };
        inline constexpr FloatSetting IsolationTintDepthTransition{ "Isolation/TintDepthTransition", 0.0f, 0.0f, 50.0f };
        inline constexpr FloatSetting IsolationDesaturationAmount{ "Isolation/DesaturationAmount", 1.0f, 0.0f, 1.0f };
        inline constexpr FloatSetting IsolationDesaturationDepthTransition{
            "Isolation/DesaturationDepthTransition", 0.0f, 0.0f, 50.0f
        };
        inline constexpr FloatSetting IsolationBlurKernel{ "Isolation/BlurKernel", 0.0f, 0.0f, 200.0f };

        // ── Move To Viewport ──────────────────────────────────────────────────────────────

        inline constexpr FloatSetting MoveToViewportDistance{ "MoveToViewport/Distance", 10.0f, 0.1f, 100000.0f };

        // ── Zen mode ──────────────────────────────────────────────────────────────────────

        inline constexpr StringSetting ZenWorkLayout{ "ZenMode/WorkLayout", "" };
        inline constexpr StringSetting ZenZenLayout{ "ZenMode/ZenLayout", "zen" };
    } // namespace Settings
} // namespace EditorTweaks
