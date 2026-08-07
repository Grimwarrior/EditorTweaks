#pragma once

namespace EditorTweaks
{
    //! Bring the selection to the camera.
    //!
    //! Rather than flying the camera to an entity (which the editor already does), this does the
    //! opposite: it picks up whatever is selected and puts it down in front of you, at a fixed
    //! distance along the view direction. Useful when something has been placed far from where you
    //! are working, or has ended up at the origin.
    namespace MoveToViewportTool
    {
        //! Move the selected entities so the centre of the selection sits the configured distance
        //! in front of the active viewport camera.
        //!
        //! The selection moves as a rigid group - relative offsets between entities are preserved,
        //! and only the topmost entity of each branch is moved so children are not displaced twice
        //! by their parent's move.
        void MoveSelectionToCamera();
    } // namespace MoveToViewportTool
} // namespace EditorTweaks
