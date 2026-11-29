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
 * SourcePawn natives for source2mod/spawngroups.inc: Source2ModSpawnGroups
 * (core/game/spawngroups.cpp). The script's groups and callbacks are the
 * core's, owned by the script, so they go when it unloads.
 */
#include "natives.h"
#include "scriptplugin.h"

#include "core/game/spawngroups.h"

#include <sp_callable.h>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {
        PluginId CallerId(IPluginContext* pCtx)
        {
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            return plugin ? plugin->Id() : 0;
        }

        bool ReadVector(IPluginContext* pCtx, cell_t nAddr, float out[3])
        {
            cell_t* v;
            pCtx->LocalToPhysAddr(nAddr, &v);
            if (v == pCtx->GetNullRef(SP_NULL_VECTOR))
                return false;
            out[0] = sp_ctof(v[0]);
            out[1] = sp_ctof(v[1]);
            out[2] = sp_ctof(v[2]);
            return true;
        }

        // Load(worldName, origin, angles, flags, name, callback, data, localNameFixup)
        cell_t N_Load(IPluginContext* pCtx, const cell_t* pParams)
        {
            SpawnGroupLoadInfo info;
            info.worldName = LocalString(pCtx, pParams[1]);
            if (!info.worldName || !*info.worldName)
                return pCtx->ThrowNativeError("The world name is empty");

            // A script built against the first version: Load(world, name, blockUntilLoaded).
            if (pParams[0] == 3)
            {
                info.name = LocalString(pCtx, pParams[2]);
                info.flags = pParams[3] ? SPAWNGROUP_LOAD_BLOCK_UNTIL_LOADED : SPAWNGROUP_LOAD_NONE;
                return static_cast<cell_t>(spawngroups::spawnGroupsManager.Load(CallerId(pCtx), info));
            }

            float v[3];
            if (ReadVector(pCtx, pParams[2], v))
                info.origin = Vector(v[0], v[1], v[2]);
            if (ReadVector(pCtx, pParams[3], v))
                info.angles = QAngle(v[0], v[1], v[2]);
            info.flags = static_cast<uint32_t>(pParams[4]);
            info.name = LocalString(pCtx, pParams[5]);
            info.localNameFixup = LocalString(pCtx, pParams[8]);

            SpawnGroupCallback callback;
            if (pParams[6] != -1)
            {
                IPluginFunction* fn = pCtx->GetFunctionById(static_cast<funcid_t>(pParams[6]));
                if (!fn)
                    return pCtx->ThrowNativeError("Invalid function id (%X)", pParams[6]);
                const cell_t data = pParams[7];
                callback = SpawnGroupCallback([fn, data](Source2ModSpawnGroup nGroup, bool bLoaded)
                {
                    sp::CallArgs args;
                    args.PushCell(static_cast<cell_t>(nGroup));
                    args.PushCell(bLoaded);
                    args.PushCell(data);
                    Invoke(fn, args);
                });
            }

            return static_cast<cell_t>(spawngroups::spawnGroupsManager.Load(CallerId(pCtx), info, std::move(callback)));
        }

        cell_t N_Unload(IPluginContext*, const cell_t* pParams)
        {
            return spawngroups::spawnGroupsManager.Unload(static_cast<Source2ModSpawnGroup>(pParams[1]));
        }

        cell_t N_FindByName(IPluginContext* pCtx, const cell_t* pParams)
        {
            return static_cast<cell_t>(spawngroups::spawnGroupsManager.FindByName(LocalString(pCtx, pParams[1])));
        }

        cell_t N_IsLoaded(IPluginContext*, const cell_t* pParams)
        {
            return spawngroups::spawnGroupsManager.IsLoaded(static_cast<Source2ModSpawnGroup>(pParams[1]));
        }

        cell_t N_IsLoading(IPluginContext*, const cell_t* pParams)
        {
            return spawngroups::spawnGroupsManager.IsLoading(static_cast<Source2ModSpawnGroup>(pParams[1]));
        }

        cell_t N_MakeActive(IPluginContext*, const cell_t* pParams)
        {
            return spawngroups::spawnGroupsManager.MakeActive(static_cast<Source2ModSpawnGroup>(pParams[1]));
        }

        cell_t N_GetEntitySpawnGroup(IPluginContext* pCtx, const cell_t* pParams)
        {
            return static_cast<cell_t>(spawngroups::spawnGroupsManager.GetEntitySpawnGroup(EntityArg(pCtx, pParams[1])));
        }

        const sp_nativeinfo_t g_spawnGroupNatives[] = {
            { "Source2ModSpawnGroups.Load", N_Load },
            { "Source2ModSpawnGroups.Unload", N_Unload },
            { "Source2ModSpawnGroups.FindByName", N_FindByName },
            { "Source2ModSpawnGroups.IsLoaded", N_IsLoaded },
            { "Source2ModSpawnGroups.IsLoading", N_IsLoading },
            { "Source2ModSpawnGroups.MakeActive", N_MakeActive },
            { "Source2ModSpawnGroups.GetEntitySpawnGroup", N_GetEntitySpawnGroup },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetSpawnGroupNatives()
    {
        return g_spawnGroupNatives;
    }
}
