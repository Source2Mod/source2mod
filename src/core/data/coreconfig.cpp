/**
* vim: set ts=4 sw=4 tw=99 noet:
 * =============================================================================
 * Source2Mod
 * Copyright (C) 2025-2026 Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl.
 * All rights reserved.
 * =============================================================================
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License, version 3.0, as published by the
 * Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program. If not, see <http://www.gnu.org/licenses/>.
 *
 * As a special exception, Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl
 * gives you permission to link the code of this program
 * (as well as its derivative works) to "Counter-Strike 2," "Source 2,"
 * "Steam," and any Game MODs or server software running on software by
 * Valve Corporation. You must obey the GNU General Public License in all
 * respects for all other code used.
 *
 * Additionally, this exception applies to all derivative works unless
 * otherwise stated in LICENSE.txt.
 *
 * Authors:
 *   - Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl
 *
 * Project: Source2Mod
 */

#include "core/data/coreconfig.h"

#include "core/data/configs.h"
#include "utils/paths.h"
#include "core/game/permissions.h"
#include "core/runtime/slowguard.h"
#include "utils/log.h"

#include <tier0_strtools.h>

#include "config_defaults_gen.h"
#include "utils/format.h"

namespace coreconfig
{
    CoreConfig coreConfig;

    bool CoreConfig::Init(char* pszError, size_t uMaxlen)
    {
        const std::string path = paths::GetConfigsDirectory() + "/core";
        char confError[255] = "";

        if (!LoadFrom(path, confError, sizeof(confError)))
        {
            utils::Format(pszError, uMaxlen, "Failed to load the core config. Could not read '%s'. Error: %s", path.c_str(), confError);
            return false;
        }

        slow::g_flWarnMs = SlowCallbackWarnMs;
        return true;
    }

    bool CoreConfig::LoadFrom(const std::string& strPath, char* pszConf_error, int iConf_error_size)
    {
        m_sPath = strPath;

        std::string error;
        if (!configs::configsManager.RegisterCore("core", kCoreConfigDefaults, SOURCE2MOD_CONFIG_DEFAULT, this, error))
        {
            utils::Format(pszConf_error, iConf_error_size, "%s", error.c_str());
            return false;
        }

        return true;
    }

    namespace
    {
        using ojson = nlohmann::ordered_json;

        /*
         * core.json is grouped like the source: Plugins, Data, Game, Net and
         * Runtime are the folders of src/core, the objects in them its files
         * ("Game/Commands" is game/commands.cpp). Older files are flat
         * ("UnlockConCommands": true at the top) and still work: Source2Mod
         * never rewrites core.json (it is registered without WRITE_MISSING),
         * and the defaults it is merged with have no flat keys any more -- so
         * a flat key in the data is one the admin wrote, and it is the one
         * that counts. Each setting is read from its flat name if that is
         * there, else from its place in the new layout.
         */
        template <typename T>
        T Setting(const ojson& data, const char* pszLegacy, const char* pszPointer, const T& current, std::vector<std::string>& legacyUsed)
        {
            if (auto it = data.find(pszLegacy); it != data.end())
            {
                legacyUsed.emplace_back(pszLegacy);
                return it->get<T>();
            }

            const ojson::json_pointer at(pszPointer);
            return data.contains(at) ? data.at(at).get<T>() : current;
        }
    }

    void CoreConfig::Apply(const nlohmann::ordered_json& data)
    {
        std::vector<std::string> legacy;

        // Server-wide, so at the top in both layouts.
        FollowCS2ServerGuidelines = data.value("FollowCS2ServerGuidelines", FollowCS2ServerGuidelines);

        // core/plugins (pluginmanager.cpp). PluginHotReloadEnabled, the one
        // switch the oldest files have, still turns both hot reloads off.
        PluginAutoLoadEnabled = Setting(data, "PluginAutoLoadEnabled", "/Plugins/AutoLoad", PluginAutoLoadEnabled, legacy);
        SourcePawnHotReloadEnabled = Setting(data, "SourcePawnHotReloadEnabled", "/Plugins/HotReload/SourcePawn", SourcePawnHotReloadEnabled, legacy);
        NativeHotReloadEnabled = Setting(data, "NativeHotReloadEnabled", "/Plugins/HotReload/Native", NativeHotReloadEnabled, legacy);
        if (auto it = data.find("PluginHotReloadEnabled"); it != data.end())
        {
            legacy.emplace_back("PluginHotReloadEnabled");
            if (!it->get<bool>())
                SourcePawnHotReloadEnabled = NativeHotReloadEnabled = false;
        }

        // core/data (configs.cpp, cookies.cpp)
        ConfigHotReloadEnabled = Setting(data, "ConfigHotReloadEnabled", "/Data/Configs/HotReload", ConfigHotReloadEnabled, legacy);
        ClientPrefsDatabase = Setting(data, "ClientPrefsDatabase", "/Data/ClientPrefs/Database", ClientPrefsDatabase, legacy);

        // core/game (commands, convars, permissions, translations, geoip)
        PublicChatTrigger = Setting(data, "PublicChatTrigger", "/Game/Commands/PublicChatTriggers", PublicChatTrigger, legacy);
        SilentChatTrigger = Setting(data, "SilentChatTrigger", "/Game/Commands/SilentChatTriggers", SilentChatTrigger, legacy);
        UnlockConCommands = Setting(data, "UnlockConCommands", "/Game/Commands/Unlock", UnlockConCommands, legacy);
        UnlockConVars = Setting(data, "UnlockConVars", "/Game/ConVars/Unlock", UnlockConVars, legacy);
        SteamAuthMode = Setting(data, "SteamAuthMode", "/Game/Permissions/SteamAuthMode", SteamAuthMode, legacy);
        AccessDeniedMessage = Setting(data, "AccessDeniedMessage", "/Game/Permissions/AccessDeniedMessage", AccessDeniedMessage, legacy);
        ServerLang = Setting(data, "ServerLang", "/Game/Translations/ServerLang", ServerLang, legacy);
        GeoIPDatabase = Setting(data, "GeoIPDatabase", "/Game/GeoIP/Database", GeoIPDatabase, legacy);

        // core/net (http.cpp)
        HttpFallback = Setting(data, "HttpFallback", "/Net/HTTP/Fallback", HttpFallback, legacy);

        // core/runtime (crashhandler.cpp, slowguard.cpp)
        CrashHandlerEnabled = Setting(data, "CrashHandlerEnabled", "/Runtime/CrashHandler/Enabled", CrashHandlerEnabled, legacy);
        CrashDiscordWebhook = Setting(data, "CrashDiscordWebhook", "/Runtime/CrashHandler/DiscordWebhook", CrashDiscordWebhook, legacy);
        SlowCallbackWarnMs = Setting(data, "SlowCallbackWarnMs", "/Runtime/SlowGuard/WarnMs", SlowCallbackWarnMs, legacy);

        if (!legacy.empty())
        {
            std::string names;
            for (const auto& name : legacy)
                names += (names.empty() ? "" : ", ") + name;
            FP_INFO("core.json: {} setting(s) in the old flat layout ({}); they still work and win over the new place, "
                    "core.example.json shows where each one goes now", legacy.size(), names);
        }
    }

    void CoreConfig::OnConfigChanged(ISource2ModConfig* pConfig, ConfigChange eReason)
    {
        const auto& data = static_cast<configs::ConfigFile*>(pConfig)->Data();

        try
        {
            if (eReason == ConfigChange::Loaded)
            {
                Apply(data);
                return;
            }

            // Read once at startup: a change waits for the next start.
            const CoreConfig before = *this;
            Apply(data);

            if (SourcePawnHotReloadEnabled != before.SourcePawnHotReloadEnabled || NativeHotReloadEnabled != before.NativeHotReloadEnabled ||
                PluginAutoLoadEnabled != before.PluginAutoLoadEnabled ||
                ConfigHotReloadEnabled != before.ConfigHotReloadEnabled || UnlockConCommands != before.UnlockConCommands ||
                UnlockConVars != before.UnlockConVars || CrashHandlerEnabled != before.CrashHandlerEnabled ||
                CrashDiscordWebhook != before.CrashDiscordWebhook || GeoIPDatabase != before.GeoIPDatabase ||
                ClientPrefsDatabase != before.ClientPrefsDatabase || ServerLang != before.ServerLang)
                FP_WARN("core.json: some of the changed settings take effect after a restart");

            slow::g_flWarnMs = SlowCallbackWarnMs;
            permissions::permissionsManager.ApplyCoreConfig();
        }
        catch (const std::exception& ex)
        {
            FP_ERROR("core.json: {}", ex.what());
        }
    }

    const std::string CoreConfig::GetPath() const { return m_sPath; }

    bool CoreConfig::IsTriggerInternal(std::vector<std::string> triggers, const std::string& strMessage,
                                        std::string& strPrefix) const
    {
        for (std::string& trigger : triggers)
        {
            if (strMessage.rfind(trigger, 0) == 0)
            {
                strPrefix = trigger;
                return true;
            }
        }

        return false;
    }

    bool CoreConfig::IsSilentChatTrigger(const std::string& strMessage, std::string& strPrefix) const
    {
        return IsTriggerInternal(SilentChatTrigger, strMessage, strPrefix);
    }

    bool CoreConfig::IsPublicChatTrigger(const std::string& strMessage, std::string& strPrefix) const
    {
        return IsTriggerInternal(PublicChatTrigger, strMessage, strPrefix);
    }
}
