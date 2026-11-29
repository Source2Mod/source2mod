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
 * Authors:
 *   - Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl
 *
 * Project: Source2Mod
 */
#pragma once
#include "core/appsystem/appsystem.h"

#include <source2mod/ISource2ModCookies.h>

#include <string>
#include <unordered_map>
#include <vector>

struct sqlite3;

namespace cookies
{
    /// ISource2ModCookies: SourceMod's clientprefs on a database of SourceMod's layout.
    class CookiesManager : public ISource2ModCookies, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::Cookies; }

        bool IsConnected() override { return m_db != nullptr; }

        Source2ModCookieId RegisterCookie(const char* pszName, const char* pszDescription, Source2ModCookieAccess eAccess) override;
        Source2ModCookieId FindCookie(const char* pszName) override;
        const char* GetCookieName(Source2ModCookieId iCookie) override;
        const char* GetCookieDescription(Source2ModCookieId iCookie) override;
        Source2ModCookieAccess GetCookieAccess(Source2ModCookieId iCookie) override;
        int GetCookieCount() override { return static_cast<int>(m_cookies.size()); }

        bool AreCookiesCached(CPlayerSlot slot) override;
        bool GetCookie(CPlayerSlot slot, Source2ModCookieId iCookie, char* pszOut, size_t uMaxlen) override;
        bool SetCookie(CPlayerSlot slot, Source2ModCookieId iCookie, const char* pszValue) override;
        int64_t GetCookieTime(CPlayerSlot slot, Source2ModCookieId iCookie) override;
        bool SetCookieBySteamID(uint64 uSteamId, Source2ModCookieId iCookie, const char* pszValue) override;

        Source2ModCookiesListenerId AddCookiesCachedListener(CookiesCachedCallback callback) override { return AddCookiesCachedListener(PluginId(0), std::move(callback)); }
        Source2ModCookiesListenerId AddCookiesCachedListener(PluginId iOwner, CookiesCachedCallback callback);
        bool RemoveCookiesCachedListener(Source2ModCookiesListenerId iId) override;

        /// Opens the database (and loads the players already authorized, for a late load).
        bool Init(char* pszError, size_t uMaxlen) override;
        void Shutdown() override;

        void OnClientAuthorized(CPlayerSlot slot, uint64 uSteamId);
        void OnClientDisconnectPost(CPlayerSlot slot) override;
        void RemoveAllForPlugin(PluginId iId) override;

        /// SteamID64 -> "STEAM_1:Y:Z", how SourceMod's tables key players.
        static std::string AuthId(uint64 uSteamId);
        /// "STEAM_1:Y:Z", "STEAM_0:Y:Z", "[U:1:N]" or a SteamID64 -> SteamID64; 0 when it is none.
        static uint64 ParseAuthId(const char* pszAuthId);

    private:
        struct Cookie
        {
            std::string name;
            std::string description;
            Source2ModCookieAccess access = SOURCE2MOD_COOKIE_PUBLIC;
            int64_t dbId = 0;
        };

        struct Value
        {
            std::string value;
            int64_t time = 0;
            /// Set before the player's values arrived: wins over the loaded one.
            bool early = false;
        };

        struct Player
        {
            uint64 steamId = 0;
            bool cached = false;
            /// By cookie name: a value loaded for a cookie no plugin registered
            /// yet is there once one does.
            std::unordered_map<std::string, Value> values;
        };

        struct Listener
        {
            Source2ModHookId id;
            PluginId owner;
            CookiesCachedCallback callback;
        };

        const Cookie* Get(Source2ModCookieId iCookie) const;
        Player* PlayerAt(CPlayerSlot slot);
        bool Exec(const char* pszSql);
        int64_t EnsureDbId(Cookie& cookie);
        void Save(uint64 uSteamId, Cookie& cookie, const Value& value);
        void Load(int iSlot);
        void Cached(int iSlot, uint64 uSteamId);

        sqlite3* m_db = nullptr;
        std::vector<Cookie> m_cookies;   // id = index + 1
        Player m_players[ABSOLUTE_PLAYER_LIMIT];
        std::vector<Listener> m_listeners;
    };

    extern CookiesManager cookiesManager;
}
