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
 * SourcePawn natives for source2mod/targeting.inc: Source2ModTargeting on
 * ISource2ModTargeting. A script's target filters go when it unloads.
 */
#include "natives.h"
#include "core/runtime/shared.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/game/targeting.h"

#include <sp_callable.h>

#include <string>
#include <vector>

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

        targeting::TargetingManager& Targeting()
        {
            return targeting::targetingManager;
        }

        cell_t ToBuffer(IPluginContext* pCtx, cell_t nAddr, cell_t nMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(nAddr, nMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        // ProcessTargetString(pattern, caller, flags, targets, maxTargets, name, nameLen, &nameIsPhrase)
        cell_t N_ProcessTargetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::vector<CPlayerSlot> targets;
            Source2ModTargetName name;
            const int result = Targeting().ProcessTargetString(LocalString(pCtx, pParams[1]), CPlayerSlot(pParams[2]), pParams[3], targets, &name);

            cell_t* out;
            pCtx->LocalToPhysAddr(pParams[4], &out);
            const cell_t max = pParams[5];
            const cell_t count = std::min<cell_t>(static_cast<cell_t>(targets.size()), std::max<cell_t>(max, 0));
            for (cell_t i = 0; i < count; i++)
                out[i] = targets[i].Get();

            if (pParams[0] >= 7)
                ToBuffer(pCtx, pParams[6], pParams[7], name.text.c_str());
            cell_t* isPhrase;
            if (pParams[0] >= 8 && pCtx->LocalToPhysAddr(pParams[8], &isPhrase) == SP_ERROR_NONE)
                *isPhrase = name.isPhrase;
            return result > 0 ? count : result;
        }

        // FindTarget(pattern, caller, flags, &target)
        cell_t N_FindTarget(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayerSlot target(-1);
            const int result = Targeting().FindTarget(LocalString(pCtx, pParams[1]), CPlayerSlot(pParams[2]), pParams[3], target);
            cell_t* out;
            pCtx->LocalToPhysAddr(pParams[4], &out);
            *out = target.Get();
            return result;
        }

        cell_t N_GetTargetErrorPhrase(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[2], pParams[3], Targeting().GetTargetErrorPhrase(pParams[1]));
        }

        cell_t N_GetTargetErrorText(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[2], pParams[3], Targeting().GetTargetErrorText(pParams[1]));
        }

        // AddTargetFilter(name, filter, phrase, phraseIsTranslation)
        cell_t N_AddTargetFilter(IPluginContext* pCtx, const cell_t* pParams)
        {
            IPluginFunction* fn = pCtx->GetFunctionById(static_cast<funcid_t>(pParams[2]));
            if (!fn)
                return pCtx->ThrowNativeError("Invalid function id (%X)", pParams[2]);
            const PluginId owner = CallerId(pCtx);

            // The script fills an ArrayList of slots; it lives for the call only.
            Source2ModTargetFilter filter = [fn, owner](CPlayerSlot caller, std::vector<CPlayerSlot>& targets) -> bool
            {
                const cell_t list = NewCellList({}, owner);
                if (!list)
                    return false;
                sp::CallArgs args;
                args.PushCell(caller.Get());
                args.PushCell(list);
                cell_t result = 0;
                const bool ok = Invoke(fn, args, &result) && result;
                std::vector<cell_t> slots;
                if (ok)
                    ReadCellList(fn->GetParentRuntime()->GetDefaultContext(), list, slots);
                Handles().Free(list, 0, true);
                for (cell_t slot : slots)
                {
                    if (slot >= 0 && slot < shared::MaxClients())
                        targets.push_back(CPlayerSlot(slot));
                }
                return ok;
            };
            const bool translated = pParams[0] >= 4 && pParams[4];
            return Targeting().AddTargetFilterFor(owner, LocalString(pCtx, pParams[1]), std::move(filter), LocalString(pCtx, pParams[3]), translated);
        }

        cell_t N_RemoveTargetFilter(IPluginContext*, const cell_t* pParams)
        {
            return Targeting().RemoveTargetFilter(pParams[1]);
        }

        const sp_nativeinfo_t g_targetingNatives[] = {
            { "Source2ModTargeting.ProcessTargetString", N_ProcessTargetString },
            { "Source2ModTargeting.FindTarget", N_FindTarget },
            { "Source2ModTargeting.GetTargetErrorPhrase", N_GetTargetErrorPhrase },
            { "Source2ModTargeting.GetTargetErrorText", N_GetTargetErrorText },
            { "Source2ModTargeting.AddTargetFilter", N_AddTargetFilter },
            { "Source2ModTargeting.RemoveTargetFilter", N_RemoveTargetFilter },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetTargetingNatives()
    {
        return g_targetingNatives;
    }
}
