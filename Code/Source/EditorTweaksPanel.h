#pragma once

// moc is a shallow C++ parser and trips over some of AzCore's heavier template headers. This is
// the engine's convention for keeping them out of its way without hiding them from the compiler.
#if !defined(Q_MOC_RUN)
#include <QVector>
#include <QWidget>
#endif

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QShowEvent;
class QSpinBox;
class QVBoxLayout;

namespace EditorTweaks
{
    struct BoolSetting;
    struct FloatSetting;
    struct IntSetting;
    struct StringSetting;

    //! The Editor Tweaks settings pane.
    //!
    //! Registered as an editor view pane, so it docks like any other panel and the editor
    //! remembers where it was put. It is a thin front end over EditorTweaksSettings: every widget
    //! writes straight through on change, and there is no apply button - the tools read the
    //! settings when they run, so a change takes effect the next time you use one.
    //!
    //! @note The grey-out parameters are the exception. Changing one while isolation is *already*
    //! active pushes it to the render passes immediately, because otherwise tuning a tint or a
    //! blur would mean toggling isolation off and on after every nudge of a spin box.
    class EditorTweaksPanel : public QWidget
    {
        Q_OBJECT

    public:
        //! Name the pane is registered under. Also the key the editor stores its geometry against.
        static constexpr const char* PaneName = "Editor Tweaks";

        //! Register the pane with the editor. Call once, after the editor's UI exists.
        static void RegisterViewPane();

        //! Take it back out again, so a gem reload does not leave a dead entry in the Tools menu.
        static void UnregisterViewPane();

        explicit EditorTweaksPanel(QWidget* parent = nullptr);

    protected:
        void showEvent(QShowEvent* event) override;

    private:
        //! A bold, small-caps heading, matching the way the editor's own panels group things.
        void AddSectionLabel(const QString& text);
        void AddSeparator();

        //! Checkbox bound to @p setting.
        QCheckBox* AddBoolRow(const QString& label, const QString& tooltip, const BoolSetting& setting);

        //! Label + spin box bound to @p setting, with the setting's own range as the spin box's.
        //! @param step how much one click of the arrows moves it.
        //! @param onChanged extra work to do after storing, used to push live effect changes.
        QDoubleSpinBox* AddFloatRow(
            const QString& label,
            const QString& tooltip,
            const FloatSetting& setting,
            double step,
            bool applyEffectsLive = false);

        //! Label + integer spin box bound to @p setting, for pixel geometry.
        QSpinBox* AddIntRow(const QString& label, const IntSetting& setting);

        //! Layout picker populated from the editor's View > Layouts menu.
        QComboBox* AddLayoutRow(const QString& label, const QString& tooltip, const char* settingKey);

        //! Re-read the asset browser geometry fields from the settings, after a capture has
        //! replaced them.
        void RefreshAssetBrowserFields();

        //! Grey out the geometry fields when placement is switched off, rather than leaving
        //! live-looking controls that do nothing.
        void SyncAssetBrowserEnabled();

        //! Re-read the editor's saved layouts into both pickers, keeping the current choices if
        //! they still exist.
        void RefreshLayouts();

        //! Push the grey-out settings to the render passes, but only while isolation is running.
        static void ApplyEffectsIfIsolated();

        QVBoxLayout* m_layout = nullptr;

        QCheckBox* m_hideAllCheck = nullptr;
        QLabel* m_nearbyDistanceLabel = nullptr;
        QDoubleSpinBox* m_nearbyDistanceSpin = nullptr;

        QSpinBox* m_assetBrowserX = nullptr;
        QSpinBox* m_assetBrowserY = nullptr;
        QSpinBox* m_assetBrowserWidth = nullptr;
        QSpinBox* m_assetBrowserHeight = nullptr;
        QVector<QLabel*> m_assetBrowserLabels;

        QComboBox* m_workLayoutCombo = nullptr;
        QComboBox* m_zenLayoutCombo = nullptr;


        //! Grey out the nearby distance when hide-all makes it irrelevant, rather than leaving a
        //! live-looking control that does nothing.
        void SyncNearbyEnabled();
    };
} // namespace EditorTweaks
