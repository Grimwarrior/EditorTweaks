#include "HotkeyManager.h"
#include "QtStringUtil.h"

#include <AzCore/Casting/numeric_cast.h>
#include <AzCore/Interface/Interface.h>

#include <AzToolsFramework/ActionManager/Action/ActionManagerInterface.h>
#include <AzToolsFramework/ActionManager/HotKey/HotKeyManagerInterface.h>

#include <QSettings>
#include <QString>
#include <QStringList>

namespace EditorTweaks
{
    namespace HotkeyManager
    {
        namespace
        {
            constexpr const char* SettingsOrganization = "O3DE";
            constexpr const char* SettingsApplication = "EditorTweaks";
            //! Stored as an array so the order the user arranged them in survives a round trip.
            constexpr const char* BindingsArrayKey = "Hotkeys/Bindings";
            constexpr const char* ActionKey = "Action";
            constexpr const char* KeyKey = "Key";
            constexpr const char* ScopeKey = "Scope";

            QSettings OpenSettings()
            {
                return QSettings(
                    QString::fromLatin1(SettingsOrganization), QString::fromLatin1(SettingsApplication));
            }


        } // namespace

        AZStd::vector<CatalogueEntry> Catalogue()
        {
            // Curated rather than discovered: ActionManagerInterface can confirm an identifier but
            // cannot list what is registered, so there is nothing to enumerate. These are the ones
            // worth rebinding often enough to be worth naming.
            return {
                // EditorTweaks' own.
                { "Command Palette", "o3de.action.editorTweaks.commandPalette" },
                { "Isolate Selection", "o3de.action.editorTweaks.isolateSelection" },
                { "Move To Viewport", "o3de.action.editorTweaks.moveToViewport" },
                { "Zen Mode", "o3de.action.editorTweaks.zenMode" },
                { "Pin Entity", "o3de.action.editorTweaks.pinSelection" },
                { "Unpin Entity", "o3de.action.editorTweaks.unpinSelection" },
                { "Select Children", "o3de.action.editorTweaks.selectChildren" },
                { "Snap To Vertex", "o3de.action.editorTweaks.snapMode.vertex" },
                { "Snap To Edge", "o3de.action.editorTweaks.snapMode.edge" },
                { "Snap To Edge Midpoint", "o3de.action.editorTweaks.snapMode.edgeMidpoint" },
                { "Snap To Face", "o3de.action.editorTweaks.snapMode.face" },
                { "Snap To Face Centre", "o3de.action.editorTweaks.snapMode.faceCenter" },

                // Stock editor actions.
                { "New Level", "o3de.action.file.new" },
                { "Open Level", "o3de.action.file.open" },
                { "Save", "o3de.action.file.save" },
                { "Save As", "o3de.action.file.saveAs" },
                { "Undo", "o3de.action.edit.undo" },
                { "Redo", "o3de.action.edit.redo" },
                { "Play Game", "o3de.action.game.play" },
                { "Simulate", "o3de.action.game.simulate" },
                { "Center on Selection", "o3de.action.view.centerOnSelection" },
                { "Show Icons", "o3de.action.view.toggleIcons" },
                { "Show Helpers", "o3de.action.view.showHelpers" },
                { "Refresh Style", "o3de.action.view.refreshEditorStyle" },
                { "Go to Position", "o3de.action.view.goToPosition" },
                { "Grid Snapping", "o3de.action.edit.snap.toggleGridSnapping" },
                { "Angle Snapping", "o3de.action.edit.snap.toggleAngleSnapping" },
            };
        }

        AZStd::vector<Binding> LoadBindings()
        {
            AZStd::vector<Binding> bindings;

            QSettings settings = OpenSettings();
            const int count = settings.beginReadArray(QString::fromLatin1(BindingsArrayKey));

            bindings.reserve(aznumeric_cast<size_t>(count));
            for (int index = 0; index < count; ++index)
            {
                settings.setArrayIndex(index);

                Binding binding;
                binding.m_actionIdentifier = ToAZString(settings.value(QString::fromLatin1(ActionKey)).toString());
                binding.m_keySequence = ToAZString(settings.value(QString::fromLatin1(KeyKey)).toString());
                binding.m_scope = ToAZString(settings.value(QString::fromLatin1(ScopeKey)).toString());

                if (!binding.m_actionIdentifier.empty())
                {
                    bindings.push_back(AZStd::move(binding));
                }
            }

            settings.endArray();
            return bindings;
        }

        void SaveBindings(const AZStd::vector<Binding>& bindings)
        {
            QSettings settings = OpenSettings();

            // remove() before writing: QSettings arrays do not shrink on their own, so without
            // this a shorter list would leave the tail of the previous one behind.
            settings.remove(QString::fromLatin1(BindingsArrayKey));

            settings.beginWriteArray(QString::fromLatin1(BindingsArrayKey), aznumeric_cast<int>(bindings.size()));
            for (size_t index = 0; index < bindings.size(); ++index)
            {
                settings.setArrayIndex(aznumeric_cast<int>(index));
                settings.setValue(QString::fromLatin1(ActionKey), ToQString(bindings[index].m_actionIdentifier));
                settings.setValue(QString::fromLatin1(KeyKey), ToQString(bindings[index].m_keySequence));
                settings.setValue(QString::fromLatin1(ScopeKey), ToQString(bindings[index].m_scope));
            }
            settings.endArray();
        }

        void ApplyBindings()
        {
            auto* hotKeyManager = AZ::Interface<AzToolsFramework::HotKeyManagerInterface>::Get();
            if (hotKeyManager == nullptr)
            {
                return;
            }

            for (const Binding& binding : LoadBindings())
            {
                if (!binding.m_scope.empty())
                {
                    // Belongs to a tool window rather than the Action Manager. Applied by
                    // HotkeyScopes when that window appears, since its actions do not exist yet.
                    continue;
                }

                const auto outcome = hotKeyManager->SetActionHotKey(binding.m_actionIdentifier, binding.m_keySequence);

                AZ_Warning(
                    "EditorTweaks", outcome.IsSuccess(), "Could not bind '%s' to '%s': %s",
                    binding.m_keySequence.c_str(), binding.m_actionIdentifier.c_str(),
                    outcome.IsSuccess() ? "" : outcome.GetError().c_str());
            }
        }

        bool IsActionRegistered(const AZStd::string& actionIdentifier)
        {
            const auto* actionManager = AZ::Interface<AzToolsFramework::ActionManagerInterface>::Get();
            return actionManager != nullptr && actionManager->IsActionRegistered(actionIdentifier);
        }

        AZStd::string GetActionName(const AZStd::string& actionIdentifier)
        {
            auto* actionManager = AZ::Interface<AzToolsFramework::ActionManagerInterface>::Get();
            if (actionManager == nullptr)
            {
                return {};
            }

            const auto outcome = actionManager->GetActionName(actionIdentifier);
            return outcome.IsSuccess() ? outcome.GetValue() : AZStd::string();
        }
    } // namespace HotkeyManager
} // namespace EditorTweaks
