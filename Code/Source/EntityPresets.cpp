#include "EntityPresets.h"
#include "MoveToViewportTool.h"
#include "QtStringUtil.h"

#include <AzCore/Asset/AssetCommon.h>
#include <AzCore/Asset/AssetManagerBus.h>
#include <AzCore/Casting/numeric_cast.h>
#include <AzCore/Component/ComponentBus.h>
#include <AzCore/Component/EntityId.h>
#include <AzCore/std/any.h>
#include <AzCore/std/containers/unordered_map.h>
#include <AzCore/Settings/SettingsRegistry.h>
#include <AzCore/Settings/SettingsRegistryMergeUtils.h>
#include <AzCore/Utils/Utils.h>

#include <AzToolsFramework/API/ToolsApplicationAPI.h>
#include <AzToolsFramework/Component/EditorComponentAPIBus.h>
#include <AzToolsFramework/Entity/EditorEntityAPIBus.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace EditorTweaks
{
    namespace EntityPresets
    {
        namespace
        {
            constexpr const char* PresetsFileName = "EditorTweaksPresets.json";
            //! Registry/ is a standard project folder that is normally committed, which is the
            //! point - presets should travel with the project.
            constexpr const char* PresetsFolder = "Registry";

            //! Where a gem keeps the presets it ships. Its own folder rather than Registry/,
            //! because these are content the gem author authored, not machine-written settings.
            constexpr const char* GemPresetsFolder = "Presets";



            //! Cached so menus and the panel are looking at the same list, and so the file is not
            //! re-read every time the context menu opens.
            AZStd::vector<Preset>& UserStorage()
            {
                static AZStd::vector<Preset> presets;
                return presets;
            }

            AZStd::vector<Preset>& GemStorage()
            {
                static AZStd::vector<Preset> presets;
                return presets;
            }

            AZStd::vector<Preset>& AllStorage()
            {
                static AZStd::vector<Preset> presets;
                return presets;
            }

            bool& LoadedFlag()
            {
                static bool loaded = false;
                return loaded;
            }

            void RebuildAll()
            {
                AZStd::vector<Preset>& all = AllStorage();
                all.clear();
                all.reserve(BuiltIn().size() + GemStorage().size() + UserStorage().size());

                for (const Preset& preset : BuiltIn())
                {
                    all.push_back(preset);
                }
                for (const Preset& preset : GemStorage())
                {
                    all.push_back(preset);
                }
                for (const Preset& preset : UserStorage())
                {
                    all.push_back(preset);
                }
            }

            // ── JSON ──────────────────────────────────────────────────────────────────

            PropertyValue::Type TypeFromString(const QString& text)
            {
                if (text == QLatin1String("bool"))
                {
                    return PropertyValue::Type::Bool;
                }
                if (text == QLatin1String("double"))
                {
                    return PropertyValue::Type::Double;
                }
                if (text == QLatin1String("string"))
                {
                    return PropertyValue::Type::String;
                }
                if (text == QLatin1String("asset"))
                {
                    return PropertyValue::Type::AssetPath;
                }
                return PropertyValue::Type::Int;
            }

            QString TypeToString(const PropertyValue::Type type)
            {
                switch (type)
                {
                case PropertyValue::Type::Bool:
                    return QStringLiteral("bool");
                case PropertyValue::Type::Double:
                    return QStringLiteral("double");
                case PropertyValue::Type::String:
                    return QStringLiteral("string");
                case PropertyValue::Type::AssetPath:
                    return QStringLiteral("asset");
                case PropertyValue::Type::Int:
                default:
                    return QStringLiteral("int");
                }
            }

            PropertyValue ValueFromJson(const QJsonObject& object)
            {
                PropertyValue value;
                value.m_type = TypeFromString(object.value(QStringLiteral("type")).toString());

                const QJsonValue raw = object.value(QStringLiteral("value"));
                switch (value.m_type)
                {
                case PropertyValue::Type::Bool:
                    value.m_bool = raw.toBool();
                    break;
                case PropertyValue::Type::Double:
                    value.m_double = raw.toDouble();
                    break;
                case PropertyValue::Type::String:
                case PropertyValue::Type::AssetPath:
                    value.m_string = ToAZString(raw.toString());
                    break;
                case PropertyValue::Type::Int:
                default:
                    // Through a double: QJsonValue has no integer type, and toInt() would
                    // silently return 0 for the large layer-category constants.
                    value.m_int = aznumeric_cast<AZ::s64>(raw.toDouble());
                    break;
                }

                return value;
            }

            QJsonObject ValueToJson(const PropertyValue& value)
            {
                QJsonObject object;
                object.insert(QStringLiteral("type"), TypeToString(value.m_type));

                switch (value.m_type)
                {
                case PropertyValue::Type::Bool:
                    object.insert(QStringLiteral("value"), value.m_bool);
                    break;
                case PropertyValue::Type::Double:
                    object.insert(QStringLiteral("value"), value.m_double);
                    break;
                case PropertyValue::Type::String:
                case PropertyValue::Type::AssetPath:
                    object.insert(QStringLiteral("value"), ToQString(value.m_string));
                    break;
                case PropertyValue::Type::Int:
                default:
                    object.insert(QStringLiteral("value"), aznumeric_cast<double>(value.m_int));
                    break;
                }

                return object;
            }

            Preset PresetFromJson(const QJsonObject& object)
            {
                Preset preset;
                preset.m_name = ToAZString(object.value(QStringLiteral("name")).toString());
                preset.m_category = ToAZString(object.value(QStringLiteral("category")).toString());
                preset.m_builtIn = false;

                for (const QJsonValue& componentValue : object.value(QStringLiteral("components")).toArray())
                {
                    const QJsonObject componentObject = componentValue.toObject();

                    ComponentSpec component;
                    component.m_componentName = ToAZString(componentObject.value(QStringLiteral("component")).toString());

                    for (const QJsonValue& propertyValue : componentObject.value(QStringLiteral("properties")).toArray())
                    {
                        const QJsonObject propertyObject = propertyValue.toObject();

                        PropertyAssignment assignment;
                        assignment.m_path = ToAZString(propertyObject.value(QStringLiteral("path")).toString());
                        assignment.m_value = ValueFromJson(propertyObject);

                        if (!assignment.m_path.empty())
                        {
                            component.m_properties.push_back(AZStd::move(assignment));
                        }
                    }

                    if (!component.m_componentName.empty())
                    {
                        preset.m_components.push_back(AZStd::move(component));
                    }
                }

                return preset;
            }

            QJsonObject PresetToJson(const Preset& preset)
            {
                QJsonObject object;
                object.insert(QStringLiteral("name"), ToQString(preset.m_name));
                object.insert(QStringLiteral("category"), ToQString(preset.m_category));

                QJsonArray components;
                for (const ComponentSpec& component : preset.m_components)
                {
                    QJsonObject componentObject;
                    componentObject.insert(QStringLiteral("component"), ToQString(component.m_componentName));

                    QJsonArray properties;
                    for (const PropertyAssignment& assignment : component.m_properties)
                    {
                        QJsonObject propertyObject = ValueToJson(assignment.m_value);
                        propertyObject.insert(QStringLiteral("path"), ToQString(assignment.m_path));
                        properties.append(propertyObject);
                    }

                    componentObject.insert(QStringLiteral("properties"), properties);
                    components.append(componentObject);
                }

                object.insert(QStringLiteral("components"), components);
                return object;
            }

            // ── Creation helpers ──────────────────────────────────────────────────────

            //! Component display name to type id. Worth caching: the lookup walks every registered
            //! component, and building a rig clicks through several presets in a row.
            AZ::Uuid FindComponentTypeId(const AZStd::string& componentName)
            {
                static AZStd::unordered_map<AZStd::string, AZ::Uuid> cache;

                const auto found = cache.find(componentName);
                if (found != cache.end())
                {
                    return found->second;
                }

                AZStd::vector<AZ::Uuid> typeIds;
                AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                    typeIds, &AzToolsFramework::EditorComponentAPIRequests::FindComponentTypeIdsByEntityType,
                    AZStd::vector<AZStd::string>{ componentName },
                    AzToolsFramework::EditorComponentAPIRequests::EntityType::Game);

                const AZ::Uuid typeId = (typeIds.empty() || typeIds.front().IsNull()) ? AZ::Uuid::CreateNull() : typeIds.front();
                cache[componentName] = typeId;
                return typeId;
            }

            //! Set one property, and if that fails say what the component actually offers.
            //!
            //! Property paths are spelled by the Edit Context and do drift between engine
            //! versions, so a silent failure here is the difference between "my preset is broken"
            //! and "the path is now Controller|Configuration|Mesh Asset".
            void ApplyProperty(
                const AZ::EntityComponentIdPair& component, const PropertyAssignment& assignment)
            {
                bool resolved = true;
                const AZStd::any value = assignment.m_value.ToAny(resolved);

                if (!resolved)
                {
                    // Asset not in the catalogue. Leaving the property at its default is better
                    // than writing a null asset over it.
                    return;
                }

                AzToolsFramework::EditorComponentAPIRequests::PropertyOutcome outcome =
                    AZ::Failure(AZStd::string());
                AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                    outcome, &AzToolsFramework::EditorComponentAPIRequests::SetComponentProperty, component,
                    assignment.m_path, value);

                if (outcome.IsSuccess())
                {
                    return;
                }

                AZ_Warning(
                    "EditorTweaks", false, "Preset could not set '%s'. Properties this component offers:",
                    assignment.m_path.c_str());

                AZStd::vector<AZStd::string> available;
                AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                    available, &AzToolsFramework::EditorComponentAPIRequests::BuildComponentPropertyList, component);

                for (const AZStd::string& path : available)
                {
                    AZ_Warning("EditorTweaks", false, "    %s", path.c_str());
                }
            }
        } // namespace

        AZStd::any PropertyValue::ToAny(bool& resolved) const
        {
            resolved = true;

            switch (m_type)
            {
            case Type::Bool:
                return AZStd::any(m_bool);
            case Type::Double:
                return AZStd::any(m_double);
            case Type::String:
                return AZStd::any(m_string);
            case Type::AssetPath:
                {
                    // Several spellings are tried because the product path convention changed:
                    // models used to be "name.azmodel" and are now "name.fbx.azmodel", and a
                    // preset written against either should keep working.
                    const AZStd::string candidates[] = {
                        m_string,
                        [this]()
                        {
                            AZStd::string legacy = m_string;
                            const size_t suffix = legacy.find(".fbx.azmodel");
                            if (suffix != AZStd::string::npos)
                            {
                                legacy.replace(suffix, AZStd::string(".fbx.azmodel").size(), ".azmodel");
                            }
                            return legacy;
                        }(),
                    };

                    for (const AZStd::string& candidate : candidates)
                    {
                        AZ::Data::AssetId assetId;
                        AZ::Data::AssetCatalogRequestBus::BroadcastResult(
                            assetId, &AZ::Data::AssetCatalogRequests::GetAssetIdByPath, candidate.c_str(),
                            AZ::Data::s_invalidAssetType, false);

                        if (assetId.IsValid())
                        {
                            return AZStd::any(assetId);
                        }
                    }

                    AZ_Warning(
                        "EditorTweaks", false,
                        "Preset asset not found in the catalogue: '%s'. Leaving the property at its "
                        "default - the model may not have been processed yet.",
                        m_string.c_str());

                    resolved = false;
                    return AZStd::any();
                }
            case Type::Int:
            default:
                // Through int32: the properties presets touch (light type, layer category) are
                // reflected as int, and an any holding s64 would not match.
                return AZStd::any(aznumeric_cast<AZ::s32>(m_int));
            }
        }

        //! Read every *.json under a gem's Presets folder.
        //!
        //! One file may hold many presets, in the same shape as the project's own file, so a gem
        //! can either group them or keep one per file - whichever suits it.
        static void LoadPresetsFromFolder(
            const AZStd::string& folderPath, const AZStd::string& gemName, AZStd::vector<Preset>& out)
        {
            QDir folder(ToQString(folderPath));
            if (!folder.exists())
            {
                return;
            }

            const QStringList files = folder.entryList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name);
            for (const QString& fileName : files)
            {
                QFile file(folder.absoluteFilePath(fileName));
                if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
                {
                    continue;
                }

                QJsonParseError parseError;
                const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);

                if (parseError.error != QJsonParseError::NoError)
                {
                    AZ_Warning(
                        "EditorTweaks", false, "Could not parse presets from '%s' in gem '%s': %s",
                        fileName.toUtf8().constData(), gemName.c_str(),
                        parseError.errorString().toUtf8().constData());
                    continue;
                }

                for (const QJsonValue& value : document.object().value(QStringLiteral("presets")).toArray())
                {
                    Preset preset = PresetFromJson(value.toObject());
                    if (preset.m_name.empty())
                    {
                        continue;
                    }

                    // Marked as not-editable and tagged with its origin. Both matter in the
                    // manager: one greys out Edit, the other explains why.
                    preset.m_builtIn = true;
                    preset.m_sourceGem = gemName;
                    out.push_back(AZStd::move(preset));
                }
            }
        }

        const AZStd::vector<Preset>& FromGems()
        {
            if (!LoadedFlag())
            {
                Reload();
            }
            return GemStorage();
        }

        const AZStd::vector<Preset>& User()
        {
            if (!LoadedFlag())
            {
                Reload();
            }
            return UserStorage();
        }

        const AZStd::vector<Preset>& All()
        {
            if (!LoadedFlag())
            {
                Reload();
            }
            return AllStorage();
        }

        AZStd::string UserPresetsPath()
        {
            const AZ::IO::FixedMaxPathString projectPath = AZ::Utils::GetProjectPath();
            if (projectPath.empty())
            {
                return {};
            }

            return AZStd::string(projectPath.c_str()) + "/" + PresetsFolder + "/" + PresetsFileName;
        }

        void Reload()
        {
            LoadedFlag() = true;
            UserStorage().clear();
            GemStorage().clear();

            // VisitActiveGems hands back name and path for each *enabled* gem, so a gem that is
            // registered but switched off contributes nothing - which is what you would expect,
            // since its components would not be there to build with either.
            if (auto* registry = AZ::SettingsRegistry::Get())
            {
                AZ::SettingsRegistryMergeUtils::VisitActiveGems(
                    *registry,
                    [](AZStd::string_view gemName, AZStd::string_view gemPath)
                    {
                        if (gemPath.empty())
                        {
                            return;
                        }

                        LoadPresetsFromFolder(
                            AZStd::string(gemPath) + "/" + GemPresetsFolder, AZStd::string(gemName),
                            GemStorage());
                    });
            }

            const AZStd::string path = UserPresetsPath();
            if (!path.empty())
            {
                QFile file(ToQString(path));
                if (file.open(QIODevice::ReadOnly | QIODevice::Text))
                {
                    QJsonParseError parseError;
                    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);

                    if (parseError.error != QJsonParseError::NoError)
                    {
                        AZ_Warning(
                            "EditorTweaks", false, "Could not parse '%s': %s", path.c_str(),
                            parseError.errorString().toUtf8().constData());
                    }
                    else
                    {
                        for (const QJsonValue& value : document.object().value(QStringLiteral("presets")).toArray())
                        {
                            Preset preset = PresetFromJson(value.toObject());
                            if (!preset.m_name.empty())
                            {
                                UserStorage().push_back(AZStd::move(preset));
                            }
                        }
                    }
                }
            }

            RebuildAll();
        }

        bool SaveUser(const AZStd::vector<Preset>& presets)
        {
            const AZStd::string path = UserPresetsPath();
            if (path.empty())
            {
                AZ_Warning("EditorTweaks", false, "No project path, so presets cannot be saved.");
                return false;
            }

            QJsonArray array;
            for (const Preset& preset : presets)
            {
                array.append(PresetToJson(preset));
            }

            QJsonObject root;
            root.insert(QStringLiteral("presets"), array);

            const QString qtPath = ToQString(path);
            QDir().mkpath(QFileInfo(qtPath).absolutePath());

            QFile file(qtPath);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
            {
                AZ_Warning(
                    "EditorTweaks", false, "Could not write '%s': %s", path.c_str(),
                    file.errorString().toUtf8().constData());
                return false;
            }

            // Indented rather than compact: this file is meant to be read, diffed and hand-edited.
            file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
            file.close();

            UserStorage() = presets;
            LoadedFlag() = true;
            RebuildAll();

            return true;
        }

        AZ::EntityId Create(const Preset& preset)
        {
            AzToolsFramework::EntityIdList selected;
            AzToolsFramework::ToolsApplicationRequestBus::BroadcastResult(
                selected, &AzToolsFramework::ToolsApplicationRequests::GetSelectedEntities);

            // Exactly one selected entity becomes the parent. With none, or several, there is no
            // unambiguous parent to pick, so it goes to the root.
            const AZ::EntityId parentId = selected.size() == 1 ? selected.front() : AZ::EntityId();

            AzToolsFramework::ToolsApplicationRequestBus::Broadcast(
                &AzToolsFramework::ToolsApplicationRequests::BeginUndoBatch,
                (AZStd::string("Create Preset: ") + preset.m_name).c_str());

            AZ::EntityId entityId;
            AzToolsFramework::ToolsApplicationRequestBus::BroadcastResult(
                entityId, &AzToolsFramework::ToolsApplicationRequests::CreateNewEntity, parentId);

            if (entityId.IsValid())
            {
                AzToolsFramework::EditorEntityAPIBus::Event(
                    entityId, &AzToolsFramework::EditorEntityAPIRequests::SetName, preset.m_name);

                AzToolsFramework::ToolsApplicationRequestBus::Broadcast(
                    &AzToolsFramework::ToolsApplicationRequests::SetSelectedEntities,
                    AzToolsFramework::EntityIdList{ entityId });

                for (const ComponentSpec& component : preset.m_components)
                {
                    const AZ::Uuid typeId = FindComponentTypeId(component.m_componentName);
                    if (typeId.IsNull())
                    {
                        AZ_Warning(
                            "EditorTweaks", false,
                            "Preset '%s' wants a '%s' component, which is not registered - is the gem "
                            "that provides it enabled?",
                            preset.m_name.c_str(), component.m_componentName.c_str());
                        continue;
                    }

                    AzToolsFramework::EditorComponentAPIRequests::AddComponentsOutcome outcome =
                        AZ::Failure(AZStd::string());
                    AzToolsFramework::EditorComponentAPIBus::BroadcastResult(
                        outcome, &AzToolsFramework::EditorComponentAPIRequests::AddComponentOfType, entityId, typeId);

                    if (!outcome.IsSuccess() || outcome.GetValue().empty())
                    {
                        AZ_Warning(
                            "EditorTweaks", false, "Preset '%s' could not add '%s': %s", preset.m_name.c_str(),
                            component.m_componentName.c_str(),
                            outcome.IsSuccess() ? "no component returned" : outcome.GetError().c_str());
                        continue;
                    }

                    const AZ::EntityComponentIdPair added = outcome.GetValue().front();
                    for (const PropertyAssignment& assignment : component.m_properties)
                    {
                        ApplyProperty(added, assignment);
                    }
                }
            }
            else
            {
                AZ_Warning("EditorTweaks", false, "Preset '%s' could not create an entity.", preset.m_name.c_str());
            }

            AzToolsFramework::ToolsApplicationRequestBus::Broadcast(
                &AzToolsFramework::ToolsApplicationRequests::EndUndoBatch);

            // Put it where you are looking, rather than at the origin where you would then have to
            // go and find it. Outside the undo batch: the move is its own undo step, so a stray
            // Ctrl+Z after creating puts it back rather than deleting the entity.
            if (entityId.IsValid())
            {
                MoveToViewportTool::MoveSelectionToCamera();
            }

            return entityId;
        }
    } // namespace EntityPresets
} // namespace EditorTweaks
