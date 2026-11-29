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

#pragma once
#include "core/appsystem/appsystem.h"

#include <source2mod/ISource2ModConfigs.h>

#include <nlohmann/json.hpp>

#include <string>

namespace coreconfig
{
    /// configs/core.json, on the configs manager like any plugin's config.
    class CoreConfig final : public ISource2ModConfigListener, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::CoreConfig; }
        bool Init(char* pszError, size_t nMaxlen) override;

        std::vector<std::string> PublicChatTrigger = { std::string("!") };
        std::vector<std::string> SilentChatTrigger = { std::string("/") };
        /// A changed .smx of a loaded plugin is reloaded: SourcePawn scripts,
        /// native (C++) plugins. The plugins folder is watched while either is on.
        bool SourcePawnHotReloadEnabled = true;
        bool NativeHotReloadEnabled = true;
        bool PluginAutoLoadEnabled = true;
        /// Configs (core.json, permissions.json, plugins' configs) reload
        /// when their file changes on disk.
        bool ConfigHotReloadEnabled = true;
        bool UnlockConCommands = true;
        bool UnlockConVars = true;

        /// Refuses what is known to get a server's GSLTs banned: setting the
        /// inventory, rank and Valve DS fields, giving knife skins. No guarantee
        /// against a ban. Off at your own risk.
        bool FollowCS2ServerGuidelines = true;

        /// Breakpad crash handler (Linux only): minidumps, local symbolization
        /// and, when the webhook is set, a report posted to Discord.
        bool CrashHandlerEnabled = true;
        std::string CrashDiscordWebhook;

        /// HTTP goes through Steam's client; with this on, Source2Mod's own
        /// client takes a request Steam cannot: before the Steam API is up
        /// (instead of queuing it), when Steam refuses it, and when Steam
        /// loses a GET, HEAD, PUT or DELETE (a POST or PATCH is never sent
        /// twice). Off: Steam only, queued until it is there.
        bool HttpFallback = true;

        /// Panorama layouts (panorama/layout/custom_game/<name>.vxml_c on the
        /// client) the core draws HUD menus and HUD texts with; the reference
        /// ones are in the repository's panorama/ folder.

        /// A plugin callback (command, event, timer, menu option, game hook,
        /// listener, HTTP callback) that takes longer than this many
        /// milliseconds is logged with its name and plugin. 0 turns it off.
        double SlowCallbackWarnMs = 100.0;

        /// Which SteamID a connected player's permissions are looked up under:
        /// "auto" (the claimed one when the server does not validate Steam
        /// tickets, else only once Steam validated it), "flexible" (always the
        /// claimed one right away) or "strict" (always the validated one).
        std::string SteamAuthMode = "auto";

        /// What a player refused a command is told, unless a plugin set its own
        /// handler (ISource2ModPermissions::SetAccessDeniedHandler).
        std::string AccessDeniedMessage = "You do not have access to this command.";
        /// The server's language code (configs/languages.cfg), SourceMod's ServerLang.
        std::string ServerLang = "en";

        /// The GeoLite2 database (.mmdb) GeoIP lookups read; relative paths are
        /// under addons/source2mod. GeoLite2-City and GeoLite2-Country ship in shared/.
        std::string GeoIPDatabase = "shared/GeoLite2-City.mmdb";

        /// The SQLite file client preferences (cookies) are kept in; relative
        /// paths are under addons/source2mod.
        std::string ClientPrefsDatabase = "data/clientprefs.sq3";

        /// Registers <path>.json (configs/core.json) with the shipped
        /// core.example.json as its defaults; reads it now and on every change.
        bool LoadFrom(const std::string& strPath, char* pszConf_error, int nConf_error_size);
        const std::string GetPath() const;

        void OnConfigChanged(ISource2ModConfig* pConfig, ConfigChange eReason) override;

        bool IsSilentChatTrigger(const std::string& strMessage, std::string& strPrefix) const;
        bool IsPublicChatTrigger(const std::string& strMessage, std::string& strPrefix) const;

    private:
        bool IsTriggerInternal(std::vector<std::string> triggers, const std::string& strMessage, std::string& strPrefix) const;

    private:
        void Apply(const nlohmann::ordered_json& data);

        std::string m_sPath;
    };

    extern CoreConfig coreConfig;
}
