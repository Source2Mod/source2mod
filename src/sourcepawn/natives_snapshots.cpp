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
 * SourcePawn natives for source2mod/snapshots.inc: Source2ModSnapshots
 * (core/game/snapshots.cpp). The callbacks run inside the native, so nothing
 * outlives the call.
 */
#include "natives.h"
#include "scriptplugin.h"

#include "core/game/snapshots.h"

#include <sp_callable.h>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {
        cell_t ToBuffer(IPluginContext* pCtx, cell_t nAddr, cell_t nMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(nAddr, nMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        IPluginFunction* Function(IPluginContext* pCtx, cell_t nId)
        {
            IPluginFunction* fn = pCtx->GetFunctionById(static_cast<funcid_t>(nId));
            if (!fn)
                pCtx->ThrowNativeError("Invalid function id (%X)", nId);
            return fn;
        }

        cell_t N_IsAvailable(IPluginContext*, const cell_t*)
        {
            return snapshots::snapshotsManager.IsAvailable();
        }

        cell_t N_GetNetworkClassName(IPluginContext* pCtx, const cell_t* pParams)
        {
            CEntityInstance* entity = EntityArg(pCtx, pParams[1]);
            const char* name = entity ? snapshots::snapshotsManager.GetNetworkClassName(entity) : nullptr;
            ToBuffer(pCtx, pParams[2], pParams[3], name);
            return name != nullptr;
        }

        // GetFields(entity, callback, data)
        cell_t N_GetFields(IPluginContext* pCtx, const cell_t* pParams)
        {
            CEntityInstance* entity = EntityArg(pCtx, pParams[1]);
            IPluginFunction* fn = entity ? Function(pCtx, pParams[2]) : nullptr;
            if (!fn)
                return -1;
            const cell_t data = pParams[3];
            return snapshots::snapshotsManager.GetFields(entity, [fn, data](uint32_t nPath, const char* pszName, const char* pszType, const char* pszValue)
            {
                sp::CallArgs args;
                args.PushCell(static_cast<cell_t>(nPath));
                args.PushString(pszName);
                args.PushString(pszType);
                args.PushString(pszValue);
                args.PushCell(data);
                Invoke(fn, args);
            });
        }

        cell_t N_GetField(IPluginContext* pCtx, const cell_t* pParams)
        {
            CEntityInstance* entity = EntityArg(pCtx, pParams[1]);
            if (!entity)
                return 0;
            std::string value(static_cast<size_t>(pParams[4] > 0 ? pParams[4] : 1), '\0');
            const bool found = snapshots::snapshotsManager.GetField(entity, LocalString(pCtx, pParams[2]), value.data(), value.size());
            ToBuffer(pCtx, pParams[3], pParams[4], found ? value.c_str() : "");
            return found;
        }

        // Dump(entity, callback, data)
        cell_t N_Dump(IPluginContext* pCtx, const cell_t* pParams)
        {
            CEntityInstance* entity = EntityArg(pCtx, pParams[1]);
            IPluginFunction* fn = entity ? Function(pCtx, pParams[2]) : nullptr;
            if (!fn)
                return -1;
            const cell_t data = pParams[3];
            return snapshots::snapshotsManager.Dump(entity, [fn, data](const char* pszLine)
            {
                sp::CallArgs args;
                args.PushString(pszLine);
                args.PushCell(data);
                Invoke(fn, args);
            });
        }

        const sp_nativeinfo_t g_snapshotNatives[] = {
            { "Source2ModSnapshots.IsAvailable", N_IsAvailable },
            { "Source2ModSnapshots.GetNetworkClassName", N_GetNetworkClassName },
            { "Source2ModSnapshots.GetFields", N_GetFields },
            { "Source2ModSnapshots.GetField", N_GetField },
            { "Source2ModSnapshots.Dump", N_Dump },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetSnapshotNatives()
    {
        return g_snapshotNatives;
    }
}
