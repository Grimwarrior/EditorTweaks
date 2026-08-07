#include "EditorTweaksPanel.h"
#include "AssetBrowserTweaks.h"
#include "EditorTweaksSettings.h"
#include "EditorTweaksSystemComponent.h"
#include "HotkeyEditorDialog.h"
#include "QtStringUtil.h"
#include "IsolationTool.h"
#include "PresetEditorDialog.h"
#include "ZenModeTool.h"

#include <AzCore/std/string/string.h>

#include <AzToolsFramework/API/ToolsApplicationAPI.h>
#include <AzToolsFramework/API/ViewPaneOptions.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRect>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSpinBox>
#include <QString>
#include <QVBoxLayout>

namespace EditorTweaks
{
    namespace
    {
        //! Wide enough that the longest label ("Desaturation Depth Transition") does not push its
        //! spin box out of line with the others.
        constexpr int LabelMinimumWidth = 190;

    } // namespace

    void EditorTweaksPanel::RegisterViewPane()
    {
        AzToolsFramework::ViewPaneOptions options;
        options.paneRect = QRect(100, 100, 400, 660);
        options.preferedDockingArea = Qt::RightDockWidgetArea;
        options.showInMenu = true;
        // Nothing here is unsafe to change while a component mode is active - these are all view
        // settings, and isolation is exactly the sort of thing you want reachable mid-edit.
        options.isDisabledInComponentMode = false;

        AzToolsFramework::RegisterViewPane<EditorTweaksPanel>(PaneName, "Tools", options);
    }

    void EditorTweaksPanel::UnregisterViewPane()
    {
        AzToolsFramework::UnregisterViewPane(PaneName);
    }

    EditorTweaksPanel::EditorTweaksPanel(QWidget* parent)
        : QWidget(parent)
    {
        // The pane has grown past the height of a docked panel, so the sections live inside a
        // scroll area rather than being squeezed. widgetResizable is what makes the content follow
        // the pane's width instead of keeping its own; without it the controls stay at their
        // sizeHint and leave a horizontal scrollbar.
        auto* outerLayout = new QVBoxLayout(this);
        outerLayout->setContentsMargins(0, 0, 0, 0);

        auto* scrollArea = new QScrollArea(this);
        scrollArea->setWidgetResizable(true);
        scrollArea->setFrameShape(QFrame::NoFrame);
        scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        outerLayout->addWidget(scrollArea);

        auto* content = new QWidget(scrollArea);
        scrollArea->setWidget(content);

        m_layout = new QVBoxLayout(content);
        m_layout->setSpacing(6);
        m_layout->setContentsMargins(12, 12, 12, 12);

        // ── Entity Inspector ─────────────────────────────────────────────────────────

        AddSectionLabel(QStringLiteral("Entity Inspector"));

        {
            auto* check = AddBoolRow(
                QStringLiteral("Collapse / Expand All buttons"),
                QStringLiteral("Show the Collapse All and Expand All buttons above the component list "
                               "in the Entity Inspector."),
                Settings::InspectorCollapseButtons);

            // AddBoolRow already stores the value; this only applies it to the live inspector.
            connect(
                check, &QCheckBox::toggled, this,
                [](bool) { EditorTweaksSystemComponent::RefreshInspectorButtons(); });
        }

        AddSeparator();

        // ── Asset Browser ─────────────────────────────────────────────────────────────
        AddSectionLabel(QStringLiteral("Asset Browser"));

        {
            auto* check = AddBoolRow(
                QStringLiteral("Open at a fixed position"),
                QStringLiteral("Float the Asset Browser at the position below whenever it is opened "
                               "from the status bar button. When off, the editor decides where it "
                               "goes, as normal."),
                Settings::AssetBrowserPlaceOnOpen);

            m_assetBrowserX = AddIntRow(QStringLiteral("X"), Settings::AssetBrowserX);
            m_assetBrowserY = AddIntRow(QStringLiteral("Y"), Settings::AssetBrowserY);
            m_assetBrowserWidth = AddIntRow(QStringLiteral("Width"), Settings::AssetBrowserWidth);
            m_assetBrowserHeight = AddIntRow(QStringLiteral("Height"), Settings::AssetBrowserHeight);

            auto* captureButton = new QPushButton(QStringLiteral("Capture Current Position"), this);
            captureButton->setToolTip(QStringLiteral(
                "Drag the Asset Browser out into its own window, put it where you want it, then "
                "press this. Easier than typing coordinates."));
            connect(
                captureButton, &QPushButton::clicked, this,
                [this]()
                {
                    QWidget* mainWindow = nullptr;
                    AzToolsFramework::EditorRequestBus::BroadcastResult(
                        mainWindow, &AzToolsFramework::EditorRequests::GetMainWindow);

                    if (CaptureAssetBrowserPlacement(mainWindow))
                    {
                        // Show what was captured rather than leaving stale numbers on screen.
                        RefreshAssetBrowserFields();
                    }
                });
            m_layout->addWidget(captureButton);

            connect(check, &QCheckBox::toggled, this, [this](bool) { SyncAssetBrowserEnabled(); });
            SyncAssetBrowserEnabled();
        }

        AddSeparator();

        // ── Isolation ─────────────────────────────────────────────────────────────────
        AddSectionLabel(QStringLiteral("Isolation"));

        m_hideAllCheck = AddBoolRow(
            QStringLiteral("Hide all non-selected entities"),
            QStringLiteral("When checked, isolating hides everything outside the selection.\n"
                           "When unchecked, a single selected entity only hides what is near it.\n"
                           "Selecting more than one entity always hides everything, because focus "
                           "mode can only take one root."),
            Settings::IsolationHideAll);

        {
            auto* row = new QHBoxLayout();
            m_nearbyDistanceLabel = new QLabel(QStringLiteral("Nearby Distance Multiplier"), this);
            m_nearbyDistanceLabel->setMinimumWidth(LabelMinimumWidth);
            row->addWidget(m_nearbyDistanceLabel);

            m_nearbyDistanceSpin = new QDoubleSpinBox(this);
            m_nearbyDistanceSpin->setDecimals(1);
            m_nearbyDistanceSpin->setSingleStep(0.5);
            m_nearbyDistanceSpin->setRange(
                Settings::IsolationNearbyDistance.m_min, Settings::IsolationNearbyDistance.m_max);
            m_nearbyDistanceSpin->setValue(Settings::IsolationNearbyDistance.Get());
            m_nearbyDistanceSpin->setToolTip(QStringLiteral(
                "How far isolation reaches, as a multiple of the selection's own size.\n"
                "3 means 'hide things within three selection-widths'."));

            connect(
                m_nearbyDistanceSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
                [](double value) { Settings::IsolationNearbyDistance.Set(static_cast<float>(value)); });

            row->addWidget(m_nearbyDistanceSpin);
            m_layout->addLayout(row);
        }

        connect(m_hideAllCheck, &QCheckBox::toggled, this, [this](bool) { SyncNearbyEnabled(); });
        SyncNearbyEnabled();

        AddBoolRow(
            QStringLiteral("Show a sky while isolated"),
            QStringLiteral("Hiding the level leaves the isolated object against an empty background.\n"
                           "This adds a plain sky instead. Creates one hidden, editor-only entity "
                           "in the level the first time it is used."),
            Settings::IsolationSky);

        AddBoolRow(
            QStringLiteral("Frame the selection"),
            QStringLiteral("Move the camera to look at the selection when isolation starts, and put "
                           "it back where it was on exit."),
            Settings::IsolationFrameSelection);

        AddSeparator();

        // ── Grey-out ──────────────────────────────────────────────────────────────────
        AddSectionLabel(QStringLiteral("Isolation — Grey-out Effect"));

        AddFloatRow(
            QStringLiteral("Tint Amount"),
            QStringLiteral("How strongly the tint colour is mixed into everything outside the selection."),
            Settings::IsolationTintAmount, 0.05, true);

        AddFloatRow(
            QStringLiteral("Tint Final Blend"),
            QStringLiteral("Master opacity of the tint, applied on top of the amount above."),
            Settings::IsolationTintFinalBlend, 0.05, true);

        AddFloatRow(
            QStringLiteral("Tint Depth Transition"),
            QStringLiteral("Metres over which the tint fades in with distance. 0 applies it evenly."),
            Settings::IsolationTintDepthTransition, 1.0, true);

        AddFloatRow(
            QStringLiteral("Desaturation Amount"),
            QStringLiteral("How far towards greyscale everything outside the selection is pushed."),
            Settings::IsolationDesaturationAmount, 0.05, true);

        AddFloatRow(
            QStringLiteral("Desaturation Depth Transition"),
            QStringLiteral("Metres over which desaturation fades in with distance. 0 applies it evenly."),
            Settings::IsolationDesaturationDepthTransition, 1.0, true);

        AddFloatRow(
            QStringLiteral("Blur Kernel Half Width"),
            QStringLiteral("Box blur radius in pixels, applied outside the selection. 0 leaves it sharp."),
            Settings::IsolationBlurKernel, 5.0, true);

        AddSeparator();

        // ── Move To Viewport ──────────────────────────────────────────────────────────
        AddSectionLabel(QStringLiteral("Move To Viewport"));

        AddFloatRow(
            QStringLiteral("Distance"),
            QStringLiteral("How far in front of the camera the selection is placed, in metres."),
            Settings::MoveToViewportDistance, 1.0);

        AddSeparator();

        // ── Zen mode ──────────────────────────────────────────────────────────────────
        AddSectionLabel(QStringLiteral("Zen Mode"));

        m_workLayoutCombo = AddLayoutRow(
            QStringLiteral("Work Layout"),
            QStringLiteral("The saved layout to return to when leaving zen mode."),
            Settings::ZenWorkLayout.m_key);

        m_zenLayoutCombo = AddLayoutRow(
            QStringLiteral("Zen Layout"),
            QStringLiteral("The saved layout to switch to when entering zen mode."),
            Settings::ZenZenLayout.m_key);

        {
            auto* refreshButton = new QPushButton(QStringLiteral("Refresh Layout List"), this);
            refreshButton->setToolTip(
                QStringLiteral("Re-read the editor's saved layouts. Use this after saving a new one."));
            connect(refreshButton, &QPushButton::clicked, this, [this]() { RefreshLayouts(); });
            m_layout->addWidget(refreshButton);
        }

        AddSeparator();

        // ── Presets ───────────────────────────────────────────────────────────────────
        AddSectionLabel(QStringLiteral("Entity Presets"));

        {
            auto* manageButton = new QPushButton(QStringLiteral("Manage Presets"), this);
            manageButton->setToolTip(
                QStringLiteral("Add, edit and delete the presets that appear under Create Preset in "
                               "the right-click menus."));
            connect(
                manageButton, &QPushButton::clicked, this,
                [this]()
                {
                    PresetManagerDialog dialog(this);
                    dialog.exec();
                });
            m_layout->addWidget(manageButton);
        }

        AddSeparator();

        // ── Hotkeys ───────────────────────────────────────────────────────────────────
        AddSectionLabel(QStringLiteral("Hotkeys"));

        {
            auto* hotkeyButton = new QPushButton(QStringLiteral("Open Hotkey Editor"), this);
            hotkeyButton->setToolTip(
                QStringLiteral("Assign keys to editor actions. Overrides whatever an action was given "
                               "by default."));
            connect(
                hotkeyButton, &QPushButton::clicked, this,
                [this]()
                {
                    HotkeyEditorDialog dialog(this);
                    dialog.exec();
                });
            m_layout->addWidget(hotkeyButton);
        }

        // Seed the pickers from what is stored, without touching the editor's menus. Reading the
        // real layout list is deferred to showEvent - see there for why.
        {
            const QSignalBlocker workBlocker(m_workLayoutCombo);
            m_workLayoutCombo->setCurrentText(ToQString(Settings::ZenWorkLayout.Get()));
        }
        {
            const QSignalBlocker zenBlocker(m_zenLayoutCombo);
            m_zenLayoutCombo->setCurrentText(ToQString(Settings::ZenZenLayout.Get()));
        }

        m_layout->addStretch();
    }

    void EditorTweaksPanel::showEvent(QShowEvent* event)
    {
        QWidget::showEvent(event);

        // Deliberately does *not* read the layout list.
        //
        // Doing so means reaching into the editor's own View > Layouts menu and forcing it to
        // build itself out of turn, which is not a read this gem should be performing on its own
        // initiative - especially not during startup, when the editor may be part way through
        // restoring a layout. The pickers show the stored names, which is all they need to do;
        // the real list is fetched only when the user asks for it with Refresh Layout List.
    }

    void EditorTweaksPanel::AddSectionLabel(const QString& text)
    {
        auto* label = new QLabel(text.toUpper(), this);
        label->setStyleSheet(
            QStringLiteral("color: #8a8a9e; font-size: 10px; font-weight: bold; letter-spacing: 1px;"));
        m_layout->addWidget(label);
    }

    void EditorTweaksPanel::AddSeparator()
    {
        auto* line = new QFrame(this);
        line->setFrameShape(QFrame::HLine);
        line->setFrameShadow(QFrame::Sunken);
        line->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_layout->addWidget(line);
        m_layout->addSpacing(4);
    }

    QCheckBox* EditorTweaksPanel::AddBoolRow(
        const QString& label, const QString& tooltip, const BoolSetting& setting)
    {
        auto* check = new QCheckBox(label, this);
        check->setToolTip(tooltip);
        check->setChecked(setting.Get());

        // Captured by value: the settings are constexpr value types, so there is nothing here
        // whose lifetime the connection could outlive.
        connect(check, &QCheckBox::toggled, this, [setting](bool checked) { setting.Set(checked); });

        m_layout->addWidget(check);
        return check;
    }

    QDoubleSpinBox* EditorTweaksPanel::AddFloatRow(
        const QString& label,
        const QString& tooltip,
        const FloatSetting& setting,
        const double step,
        const bool applyEffectsLive)
    {
        auto* row = new QHBoxLayout();

        auto* labelWidget = new QLabel(label, this);
        labelWidget->setMinimumWidth(LabelMinimumWidth);
        labelWidget->setToolTip(tooltip);
        row->addWidget(labelWidget);

        auto* spin = new QDoubleSpinBox(this);
        spin->setDecimals(2);
        spin->setSingleStep(step);
        spin->setRange(setting.m_min, setting.m_max);
        spin->setValue(setting.Get());
        spin->setToolTip(tooltip);

        connect(
            spin, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
            [setting, applyEffectsLive](double value)
            {
                setting.Set(static_cast<float>(value));

                if (applyEffectsLive)
                {
                    ApplyEffectsIfIsolated();
                }
            });

        row->addWidget(spin);
        m_layout->addLayout(row);

        return spin;
    }

    QSpinBox* EditorTweaksPanel::AddIntRow(const QString& label, const IntSetting& setting)
    {
        auto* row = new QHBoxLayout();

        auto* labelWidget = new QLabel(label, this);
        labelWidget->setMinimumWidth(LabelMinimumWidth);
        row->addWidget(labelWidget);

        auto* spin = new QSpinBox(this);
        spin->setRange(setting.m_min, setting.m_max);
        spin->setValue(setting.Get());
        spin->setSuffix(QStringLiteral(" px"));

        connect(spin, qOverload<int>(&QSpinBox::valueChanged), this, [setting](int value) { setting.Set(value); });

        row->addWidget(spin);
        m_layout->addLayout(row);

        // Held so the label can be greyed out alongside the box, which setEnabled on the box alone
        // would not do.
        m_assetBrowserLabels.push_back(labelWidget);

        return spin;
    }

    void EditorTweaksPanel::RefreshAssetBrowserFields()
    {
        // Signals blocked: these setValue calls would otherwise write straight back to the
        // settings they were just read from - harmless, but it makes the data flow a loop.
        const auto apply = [](QSpinBox* spin, const IntSetting& setting)
        {
            if (spin != nullptr)
            {
                const QSignalBlocker blocker(spin);
                spin->setValue(setting.Get());
            }
        };

        apply(m_assetBrowserX, Settings::AssetBrowserX);
        apply(m_assetBrowserY, Settings::AssetBrowserY);
        apply(m_assetBrowserWidth, Settings::AssetBrowserWidth);
        apply(m_assetBrowserHeight, Settings::AssetBrowserHeight);
    }

    void EditorTweaksPanel::SyncAssetBrowserEnabled()
    {
        const bool enabled = Settings::AssetBrowserPlaceOnOpen.Get();

        for (QSpinBox* spin : { m_assetBrowserX, m_assetBrowserY, m_assetBrowserWidth, m_assetBrowserHeight })
        {
            if (spin != nullptr)
            {
                spin->setEnabled(enabled);
            }
        }

        for (QLabel* label : m_assetBrowserLabels)
        {
            if (label != nullptr)
            {
                label->setEnabled(enabled);
            }
        }
    }

    QComboBox* EditorTweaksPanel::AddLayoutRow(
        const QString& label, const QString& tooltip, const char* settingKey)
    {
        auto* row = new QHBoxLayout();

        auto* labelWidget = new QLabel(label, this);
        labelWidget->setMinimumWidth(LabelMinimumWidth);
        labelWidget->setToolTip(tooltip);
        row->addWidget(labelWidget);

        auto* combo = new QComboBox(this);
        combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        combo->setToolTip(tooltip);

        // Editable so a layout can be named before it exists - handy when setting this up before
        // saving the layout itself, which is the order most people will do it in.
        combo->setEditable(true);

        const StringSetting setting{ settingKey, "" };
        connect(
            combo, &QComboBox::currentTextChanged, this,
            [setting](const QString& text)
            {
                const QByteArray utf8 = text.toUtf8();
                setting.Set(AZStd::string_view(utf8.constData(), static_cast<size_t>(utf8.size())));
            });

        row->addWidget(combo);
        m_layout->addLayout(row);

        return combo;
    }

    void EditorTweaksPanel::RefreshLayouts()
    {
        if (m_workLayoutCombo == nullptr || m_zenLayoutCombo == nullptr)
        {
            return;
        }

        const AZStd::vector<AZStd::string> layouts = ZenModeTool::AvailableLayouts();

        const auto repopulate = [&layouts](QComboBox* combo, const AZStd::string& current)
        {
            // Block signals while rebuilding, or clear() would fire currentTextChanged with an
            // empty string and wipe the stored setting before it could be restored.
            const QSignalBlocker blocker(combo);

            combo->clear();
            for (const AZStd::string& name : layouts)
            {
                combo->addItem(ToQString(name));
            }

            combo->setCurrentText(ToQString(current));
        };

        repopulate(m_workLayoutCombo, Settings::ZenWorkLayout.Get());
        repopulate(m_zenLayoutCombo, Settings::ZenZenLayout.Get());
    }

    void EditorTweaksPanel::SyncNearbyEnabled()
    {
        const bool hideAll = m_hideAllCheck != nullptr && m_hideAllCheck->isChecked();

        if (m_nearbyDistanceSpin != nullptr)
        {
            m_nearbyDistanceSpin->setEnabled(!hideAll);
        }
        if (m_nearbyDistanceLabel != nullptr)
        {
            m_nearbyDistanceLabel->setEnabled(!hideAll);
        }
    }

    void EditorTweaksPanel::ApplyEffectsIfIsolated()
    {
        // Cheap and harmless when nothing is isolated: it sets a handful of CVARs that the passes
        // only consult while the focus-mode effect is running.
        IsolationTool::ApplyEffectSettings();
    }
} // namespace EditorTweaks
