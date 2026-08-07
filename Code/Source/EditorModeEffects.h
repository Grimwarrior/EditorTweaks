#pragma once

namespace EditorTweaks
{
    //! The isolation grey-out: how the editor dims everything outside the focused set.
    //!
    //! None of this is our own rendering. O3DE's EditorModeFeedback gem already runs a chain of
    //! full-screen passes over the non-focused parts of the scene (tint, desaturation, blur), and
    //! - until GHI 3455 lands - exposes every one of their parameters as an ordinary CVAR, declared
    //! by the AZ_EDITOR_MODE_PASS_CVAR macros in EditorModeFeedbackChildPassBase.h.
    //!
    //! So this drives the engine's own CVARs rather than calling the passes' setters directly.
    //! That matters for two reasons: the passes re-read those CVARs as they render, so anything
    //! set through the C++ setters would be overwritten again on the next frame; and going through
    //! the console means EditorTweaks needs no Atom or EditorModeFeedback link dependency at all
    //! for the effects.
    namespace EditorModeEffects
    {
        //! Everything the grey-out exposes.
        struct Params
        {
            //! How strongly the tint colour is mixed in. 0 leaves colour untouched.
            float m_tintAmount = 1.0f;
            //! Scales every computed blend value for the tint pass - the master opacity of the
            //! effect, separate from how much colour it would apply at full strength.
            float m_tintFinalBlend = 1.0f;
            //! Depth (in metres from the camera) over which the tint fades in. 0 disables the
            //! fade, so the effect is uniform regardless of distance.
            float m_tintDepthTransition = 0.0f;

            float m_desaturationAmount = 1.0f;
            float m_desaturationDepthTransition = 0.0f;

            //! Box blur kernel half width in pixels. 0 leaves the image sharp.
            float m_blurKernelHalfWidth = 0.0f;
        };

        //! Push every parameter to its CVAR, and set the tint colour to opaque black.
        void ApplyAll(const Params& params);

        //! Turn the focus-mode editor state on or off. This is the switch that decides whether the
        //! passes run at all; the parameters above only matter while it is on.
        void SetFocusModeEffectEnabled(bool enabled);
    } // namespace EditorModeEffects
} // namespace EditorTweaks
