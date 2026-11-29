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
 * SourcePawn natives for GeoIP: Source2ModGeoIP (source2mod/geoip.inc) and
 * SourceMod's geoip.inc (GeoipCode2, GeoipCountry, GeoipCity, ...), both on
 * ISource2ModGeoIP. GeoipCode3 is not there: GeoLite2 has no three-letter codes.
 */
#include "natives.h"
#include "core/runtime/shared.h"

#include "core/game/geoip.h"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {
        geoip::GeoIPManager& Geo()
        {
            return geoip::geoIpManager;
        }

        bool FieldOf(IPluginContext* pCtx, cell_t nValue, Source2ModGeoIPField& eField)
        {
            if (nValue < SOURCE2MOD_GEOIP_COUNTRY_CODE || nValue > SOURCE2MOD_GEOIP_POSTAL_CODE)
            {
                pCtx->ThrowNativeError("Invalid GeoIP field %d", nValue);
                return false;
            }
            eField = static_cast<Source2ModGeoIPField>(nValue);
            return true;
        }

        /// A CPlayerSlot argument (source2mod/*.inc pass slots, 0-based).
        bool PlayerSlot(IPluginContext* pCtx, cell_t nValue, CPlayerSlot& slot)
        {
            if (nValue < 0 || nValue >= shared::MaxClients())
            {
                pCtx->ThrowNativeError("Player slot %d is invalid", nValue);
                return false;
            }
            slot = CPlayerSlot(nValue);
            return true;
        }

        /// A lookup into a script buffer.
        cell_t Field(IPluginContext* pCtx, const char* pszIp, Source2ModGeoIPField eField, cell_t nAddr, cell_t nMaxlen, const char* pszLanguage = nullptr)
        {
            char value[256];
            const bool ok = Geo().Lookup(pszIp, eField, value, sizeof(value), pszLanguage);
            pCtx->StringToLocalUTF8(nAddr, nMaxlen, ok ? value : "", nullptr);
            return ok;
        }

        // ---- Source2ModGeoIP -----------------------------------------------------

        cell_t N_GeoIsLoaded(IPluginContext*, const cell_t*)
        {
            return Geo().IsLoaded();
        }

        cell_t N_GeoGetDatabaseType(IPluginContext* pCtx, const cell_t* pParams)
        {
            pCtx->StringToLocalUTF8(pParams[1], pParams[2], Geo().GetDatabaseType(), nullptr);
            return 0;
        }

        // (const char[] ip, GeoIPField field, char[] buffer, int maxlen, const char[] language="en")
        cell_t N_GeoLookup(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModGeoIPField field;
            if (!FieldOf(pCtx, pParams[2], field))
                return 0;
            return Field(pCtx, LocalString(pCtx, pParams[1]), field, pParams[3], pParams[4], LocalString(pCtx, pParams[5]));
        }

        // (CPlayerSlot slot, GeoIPField field, char[] buffer, int maxlen, const char[] language="en")
        cell_t N_GeoLookupPlayer(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModGeoIPField field;
            CPlayerSlot slot(0);
            if (!FieldOf(pCtx, pParams[2], field) || !PlayerSlot(pCtx, pParams[1], slot))
                return 0;
            char value[256];
            const bool ok = Geo().LookupPlayer(slot, field, value, sizeof(value), LocalString(pCtx, pParams[5]));
            pCtx->StringToLocalUTF8(pParams[3], pParams[4], ok ? value : "", nullptr);
            return ok;
        }

        // (const char[] ip, float &latitude, float &longitude)
        cell_t N_GeoGetLocation(IPluginContext* pCtx, const cell_t* pParams)
        {
            double lat = 0.0, lon = 0.0;
            if (!Geo().GetLocation(LocalString(pCtx, pParams[1]), lat, lon))
                return 0;
            cell_t* out;
            pCtx->LocalToPhysAddr(pParams[2], &out);
            *out = sp_ftoc(static_cast<float>(lat));
            pCtx->LocalToPhysAddr(pParams[3], &out);
            *out = sp_ftoc(static_cast<float>(lon));
            return 1;
        }

        // (const char[] ip, const char[] path, char[] buffer, int maxlen)
        cell_t N_GeoLookupPath(IPluginContext* pCtx, const cell_t* pParams)
        {
            char value[256];
            const bool ok = Geo().LookupPath(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]), value, sizeof(value));
            pCtx->StringToLocalUTF8(pParams[3], pParams[4], ok ? value : "", nullptr);
            return ok;
        }

        // (CPlayerSlot slot, char[] buffer, int maxlen)
        cell_t N_GeoGetPlayerIP(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayerSlot slot(0);
            if (!PlayerSlot(pCtx, pParams[1], slot))
                return 0;
            char ip[64];
            const bool ok = Geo().GetPlayerIP(slot, ip, sizeof(ip));
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], ok ? ip : "", nullptr);
            return ok;
        }

        // ---- SourceMod geoip.inc -------------------------------------------------

        const sp_nativeinfo_t g_geoipNatives[] = {
            { "Source2ModGeoIP.IsLoaded", N_GeoIsLoaded },
            { "Source2ModGeoIP.GetDatabaseType", N_GeoGetDatabaseType },
            { "Source2ModGeoIP.Lookup", N_GeoLookup },
            { "Source2ModGeoIP.LookupPlayer", N_GeoLookupPlayer },
            { "Source2ModGeoIP.GetLocation", N_GeoGetLocation },
            { "Source2ModGeoIP.LookupPath", N_GeoLookupPath },
            { "Source2ModGeoIP.GetPlayerIP", N_GeoGetPlayerIP },

            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetGeoIPNatives()
    {
        return g_geoipNatives;
    }
}
