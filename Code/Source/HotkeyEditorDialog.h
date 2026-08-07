#pragma once

// See EditorTweaksPanel.h - the engine's convention for keeping AZ headers away from moc.
#if !defined(Q_MOC_RUN)
#include <QDialog>
#include <QKeySequenceEdit>
#endif

class QTableWidget;

namespace EditorTweaks
{
    //! A key-sequence field that keeps only the last chord typed.
    //!
    //! QKeySequenceEdit is built for multi-chord sequences ("Ctrl+K, Ctrl+C"), so left alone it
    //! accumulates up to four of them and a second keypress appends rather than replaces. Editor
    //! shortcuts are single chords, and the natural expectation when you press a key in a capture
    //! field is that it becomes *the* binding.
    class SingleChordKeySequenceEdit : public QKeySequenceEdit
    {
        Q_OBJECT

    public:
        using QKeySequenceEdit::QKeySequenceEdit;

    protected:
        void keyPressEvent(QKeyEvent* event) override;
    };

    //! Editor for user-assigned keyboard shortcuts.
    //!
    //! Edits a working copy; nothing is stored or applied until Save is pressed, so Cancel really
    //! does cancel. Rows whose identifier the Action Manager does not recognise are flagged rather
    //! than accepted quietly - a mistyped identifier would otherwise just never fire, with nothing
    //! to explain why.
    class HotkeyEditorDialog : public QDialog
    {
        Q_OBJECT

    public:
        explicit HotkeyEditorDialog(QWidget* parent = nullptr);

    private:
        enum Column
        {
            ColumnKey = 0,
            ColumnScope,      //!< Which window, or "Editor Actions" for Action Manager bindings.
            ColumnAction,
            ColumnIdentifier,
            ColumnCount
        };

        void PopulateFromSettings();
        void AddRow(const QString& keySequence, const QString& scope, const QString& actionIdentifier);

        //! Ask which action to bind: pick from the catalogue, or type an identifier.
        void OnAddClicked();

        //! Pick a command out of an open tool window - Script Canvas, the UI Editor and so on -
        //! which the Action Manager cannot reach.
        void OnAddFromWindowClicked();
        void OnRemoveClicked();
        void OnSaveClicked();

        //! Re-check every row's identifier and flag duplicates or unknown actions.
        void ValidateRows();

        QTableWidget* m_table = nullptr;
    };
} // namespace EditorTweaks
