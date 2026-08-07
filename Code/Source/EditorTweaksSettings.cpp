#include "EditorTweaksSettings.h"

#include <AzCore/Casting/numeric_cast.h>
#include <AzCore/Math/MathUtils.h>

#include <QSettings>
#include <QString>
#include <QVariant>

namespace EditorTweaks
{
    namespace
    {
        //! One QSettings group for everything this gem stores, so nothing collides with the
        //! editor's own keys and the whole lot can be found (or cleared) in one place.
        constexpr const char* SettingsOrganization = "O3DE";
        constexpr const char* SettingsApplication = "EditorTweaks";

        QSettings OpenSettings()
        {
            return QSettings(QString::fromLatin1(SettingsOrganization), QString::fromLatin1(SettingsApplication));
        }
    } // namespace

    bool BoolSetting::Get() const
    {
        QSettings settings = OpenSettings();
        return settings.value(QString::fromLatin1(m_key), m_default).toBool();
    }

    void BoolSetting::Set(const bool value) const
    {
        QSettings settings = OpenSettings();
        settings.setValue(QString::fromLatin1(m_key), value);
    }

    float FloatSetting::Get() const
    {
        QSettings settings = OpenSettings();

        bool parsed = false;
        const float stored = settings.value(QString::fromLatin1(m_key), m_default).toFloat(&parsed);

        // A key that is missing, or holds something that is not a number at all, falls back to the
        // default rather than to zero - which for a distance or a blend factor would silently look
        // like the feature had been switched off.
        return parsed ? AZ::GetClamp(stored, m_min, m_max) : m_default;
    }

    void FloatSetting::Set(const float value) const
    {
        QSettings settings = OpenSettings();
        settings.setValue(QString::fromLatin1(m_key), AZ::GetClamp(value, m_min, m_max));
    }

    int IntSetting::Get() const
    {
        QSettings settings = OpenSettings();

        bool parsed = false;
        const int stored = settings.value(QString::fromLatin1(m_key), m_default).toInt(&parsed);

        return parsed ? AZ::GetClamp(stored, m_min, m_max) : m_default;
    }

    void IntSetting::Set(const int value) const
    {
        QSettings settings = OpenSettings();
        settings.setValue(QString::fromLatin1(m_key), AZ::GetClamp(value, m_min, m_max));
    }

    AZStd::string StringSetting::Get() const
    {
        QSettings settings = OpenSettings();

        const QString stored =
            settings.value(QString::fromLatin1(m_key), QString::fromUtf8(m_default)).toString();

        const QByteArray utf8 = stored.toUtf8();
        return AZStd::string(utf8.constData(), aznumeric_cast<size_t>(utf8.size()));
    }

    void StringSetting::Set(const AZStd::string_view value) const
    {
        QSettings settings = OpenSettings();
        settings.setValue(
            QString::fromLatin1(m_key), QString::fromUtf8(value.data(), aznumeric_cast<int>(value.size())));
    }
} // namespace EditorTweaks
