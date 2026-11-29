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

/*
 * SourcePawn natives for client preferences: Source2ModCookies
 * (source2mod/cookies.inc) and SourceMod's clientprefs.inc (Cookie,
 * RegClientCookie, Get/SetClientCookie, ...), both on ISource2ModCookies.
 * The cookie menus (SetCookiePrefabMenu, SetCookieMenuItem, ShowCookieMenu)
 * and the cookie iterator are not there yet.
 */
#include "natives.h"
#include "core/runtime/shared.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/data/cookies.h"

#include <cstring>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {
        struct CookieObject : HandleObject
        {
            explicit CookieObject(Source2ModCookieId iId) : id(iId) {}
            Source2ModCookieId id;
        };

        HandleType CookieType()
        {
            static const HandleType s_type = Handles().CreateType("Cookie", [](void* p) { delete static_cast<HandleObject*>(p); });
            return s_type;
        }

        cookies::CookiesManager& Cookies()
        {
            return cookies::cookiesManager;
        }

        PluginId CallerId(IPluginContext* pCtx)
        {
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            return plugin ? plugin->Id() : 0;
        }

        bool SlotOf(IPluginContext* pCtx, cell_t iClient, CPlayerSlot& slot)
        {
            if (iClient < 1 || iClient > shared::MaxClients())
            {
                pCtx->ThrowNativeError("Client index %d is invalid", iClient);
                return false;
            }
            slot = CPlayerSlot(iClient - 1);
            return true;
        }

        /// A CPlayerSlot argument (source2mod/*.inc pass slots, 0-based).
        bool PlayerSlot(IPluginContext* pCtx, cell_t iValue, CPlayerSlot& slot)
        {
            if (iValue < 0 || iValue >= shared::MaxClients())
            {
                pCtx->ThrowNativeError("Player slot %d is invalid", iValue);
                return false;
            }
            slot = CPlayerSlot(iValue);
            return true;
        }

        /// The cookie behind a Cookie handle; 0 and a script error for a bad one.
        Source2ModCookieId CookieOf(IPluginContext* pCtx, cell_t iHandle)
        {
            auto* object = static_cast<CookieObject*>(ReadHandle(pCtx, iHandle, CookieType()));
            return object ? object->id : 0;
        }

        /// A new Cookie handle for the caller; 0 for no cookie.
        cell_t NewCookieHandle(IPluginContext* pCtx, Source2ModCookieId iId)
        {
            if (!iId)
                return 0;
            auto* object = new CookieObject(iId);
            const cell_t handle = Handles().Create(CookieType(), object, CallerId(pCtx));
            if (!handle)
            {
                delete object;
                return pCtx->ThrowNativeError("Handle limit reached");
            }
            return handle;
        }

        Source2ModCookieAccess AccessOf(cell_t iValue)
        {
            return iValue == SOURCE2MOD_COOKIE_PROTECTED ? SOURCE2MOD_COOKIE_PROTECTED
                 : iValue == SOURCE2MOD_COOKIE_PRIVATE   ? SOURCE2MOD_COOKIE_PRIVATE
                                                        : SOURCE2MOD_COOKIE_PUBLIC;
        }

        cell_t SetValue(IPluginContext* pCtx, CPlayerSlot slot, Source2ModCookieId iCookie, const char* pszValue)
        {
            if (!iCookie)
                return 0;
            if (strlen(pszValue) > SOURCE2MOD_COOKIE_MAX_VALUE_LENGTH)
                return pCtx->ThrowNativeError("Cookie value is longer than %d bytes", SOURCE2MOD_COOKIE_MAX_VALUE_LENGTH);
            return Cookies().SetCookie(slot, iCookie, pszValue);
        }

        cell_t GetValue(IPluginContext* pCtx, CPlayerSlot slot, Source2ModCookieId iCookie, cell_t iAddr, cell_t iMaxlen)
        {
            if (!iCookie)
                return 0;
            char value[SOURCE2MOD_COOKIE_MAX_VALUE_LENGTH + 1];
            const bool ok = Cookies().GetCookie(slot, iCookie, value, sizeof(value));
            pCtx->StringToLocalUTF8(iAddr, iMaxlen, ok ? value : "", nullptr);
            return ok;
        }

        cell_t SetByAuthId(IPluginContext* pCtx, const char* pszAuthId, Source2ModCookieId iCookie, const char* pszValue)
        {
            if (!iCookie)
                return 0;
            const uint64 steamId = cookies::CookiesManager::ParseAuthId(pszAuthId);
            if (!steamId)
                return pCtx->ThrowNativeError("Invalid auth id \"%s\"", pszAuthId);
            return Cookies().SetCookieBySteamID(steamId, iCookie, pszValue);
        }

        cell_t ClientTime(CPlayerSlot slot, Source2ModCookieId iCookie)
        {
            if (!iCookie)
                return 0;
            return static_cast<cell_t>(Cookies().GetCookieTime(slot, iCookie));
        }

        // ---- SourceMod clientprefs.inc --------------------------------------------

        // ---- Source2ModCookies ----------------------------------------------------

        cell_t N_S2MIsConnected(IPluginContext*, const cell_t*)
        {
            return Cookies().IsConnected();
        }

        // (const char[] name, const char[] description, CookieAccess access)
        cell_t N_S2MRegister(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Cookies().RegisterCookie(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]), AccessOf(pParams[3]));
        }

        cell_t N_S2MFind(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Cookies().FindCookie(LocalString(pCtx, pParams[1]));
        }

        cell_t N_S2MCount(IPluginContext*, const cell_t*)
        {
            return Cookies().GetCookieCount();
        }

        // (int cookie, char[] buffer, int maxlen)
        cell_t N_S2MGetName(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* name = Cookies().GetCookieName(pParams[1]);
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], name ? name : "", nullptr);
            return name != nullptr;
        }

        cell_t N_S2MGetDescription(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* description = Cookies().GetCookieDescription(pParams[1]);
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], description ? description : "", nullptr);
            return description != nullptr;
        }

        cell_t N_S2MGetAccess(IPluginContext*, const cell_t* pParams)
        {
            return Cookies().GetCookieAccess(pParams[1]);
        }

        // (CPlayerSlot slot)
        cell_t N_S2MAreCached(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayerSlot slot(0);
            return PlayerSlot(pCtx, pParams[1], slot) && Cookies().AreCookiesCached(slot);
        }

        // (CPlayerSlot slot, int cookie, char[] buffer, int maxlen)
        cell_t N_S2MGet(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayerSlot slot(0);
            return PlayerSlot(pCtx, pParams[1], slot) ? GetValue(pCtx, slot, pParams[2], pParams[3], pParams[4]) : 0;
        }

        // (CPlayerSlot slot, int cookie, const char[] value)
        cell_t N_S2MSet(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayerSlot slot(0);
            return PlayerSlot(pCtx, pParams[1], slot) ? SetValue(pCtx, slot, pParams[2], LocalString(pCtx, pParams[3])) : 0;
        }

        // (CPlayerSlot slot, int cookie)
        cell_t N_S2MGetTime(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayerSlot slot(0);
            return PlayerSlot(pCtx, pParams[1], slot) ? ClientTime(slot, pParams[2]) : 0;
        }

        // (const char[] steamId, int cookie, const char[] value)
        cell_t N_S2MSetBySteamID(IPluginContext* pCtx, const cell_t* pParams)
        {
            return SetByAuthId(pCtx, LocalString(pCtx, pParams[1]), pParams[2], LocalString(pCtx, pParams[3]));
        }

        const sp_nativeinfo_t g_cookieNatives[] = {

            { "Source2ModCookies.IsConnected", N_S2MIsConnected },
            { "Source2ModCookies.Register", N_S2MRegister },
            { "Source2ModCookies.Find", N_S2MFind },
            { "Source2ModCookies.Count", N_S2MCount },
            { "Source2ModCookies.GetName", N_S2MGetName },
            { "Source2ModCookies.GetDescription", N_S2MGetDescription },
            { "Source2ModCookies.GetAccess", N_S2MGetAccess },
            { "Source2ModCookies.AreCached", N_S2MAreCached },
            { "Source2ModCookies.Get", N_S2MGet },
            { "Source2ModCookies.Set", N_S2MSet },
            { "Source2ModCookies.GetTime", N_S2MGetTime },
            { "Source2ModCookies.SetBySteamID", N_S2MSetBySteamID },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetCookieNatives()
    {
        return g_cookieNatives;
    }
}
