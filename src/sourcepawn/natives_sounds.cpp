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
 * SourcePawn natives for source2mod/sounds.inc on the core's sounds manager
 * (core/sounds.cpp).
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/game/sounds.h"

#include <source2mod/sdk/schema/classes/CBaseEntity.h>

#include <sp_callable.h>

#include <algorithm>
#include <map>
#include <cstring>
#include <string>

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

        IPluginFunction* Function(IPluginContext* pCtx, cell_t iId)
        {
            IPluginFunction* fn = pCtx->GetFunctionById(static_cast<funcid_t>(iId));
            if (!fn)
                pCtx->ThrowNativeError("Invalid function id (%X)", iId);
            return fn;
        }

        uint64_t ReadMask(IPluginContext* pCtx, cell_t iAddr)
        {
            cell_t* m;
            pCtx->LocalToPhysAddr(iAddr, &m);
            return static_cast<uint64_t>(static_cast<uint32_t>(m[0])) | (static_cast<uint64_t>(static_cast<uint32_t>(m[1])) << 32);
        }

        void WriteMask(cell_t* m, uint64_t uMask)
        {
            m[0] = static_cast<cell_t>(static_cast<uint32_t>(uMask));
            m[1] = static_cast<cell_t>(static_cast<uint32_t>(uMask >> 32));
        }

        void ToFloats(IPluginContext* pCtx, cell_t iAddr, const float* v, int n)
        {
            cell_t* out;
            pCtx->LocalToPhysAddr(iAddr, &out);
            for (int i = 0; i < n; i++)
                out[i] = sp_ftoc(v[i]);
        }

        void FromFloats(IPluginContext* pCtx, cell_t iAddr, float* v, int n)
        {
            cell_t* in;
            pCtx->LocalToPhysAddr(iAddr, &in);
            for (int i = 0; i < n; i++)
                v[i] = sp_ctof(in[i]);
        }

        Action ToAction(cell_t iRes)
        {
            return static_cast<Action>(std::clamp<cell_t>(iRes, 0, 2));
        }

        // The scripts' hook ids by kind: an Unhook* takes only an id of its own
        // kind that the calling script made.
        enum class HookKind
        {
            Sound,
        };

        struct ScriptHook
        {
            PluginId owner;
            HookKind kind;
        };

        std::map<Source2ModHookId, ScriptHook> g_hooks;

        cell_t Remember(Source2ModHookId iId, PluginId iOwner, HookKind eKind)
        {
            if (iId)
                g_hooks[iId] = { iOwner, eKind };
            return static_cast<cell_t>(iId);
        }

        /// Takes the id out of the script's hooks; false when it is not the caller's of that kind.
        bool Forget(IPluginContext* pCtx, cell_t iId, HookKind eKind)
        {
            auto it = g_hooks.find(static_cast<Source2ModHookId>(iId));
            if (it == g_hooks.end() || it->second.kind != eKind || it->second.owner != CallerId(pCtx))
                return false;
            g_hooks.erase(it);
            return true;
        }

        // ---- sounds -----------------------------------------------------------------

        ISource2ModSounds& SM()
        {
            return sounds::soundsManager;
        }

        HandleType SoundType()
        {
            static const HandleType t = Handles().CreateType("ISource2ModSound", [](void* p)
            {
                sounds::soundsManager.DestroySound(static_cast<ISource2ModSound*>(p));
            });
            return t;
        }

        // The one a sound hook is handed: not the script's to destroy.
        HandleType LentSoundType()
        {
            static const HandleType t = Handles().CreateType("ISource2ModSoundLent", nullptr, SoundType(), false);
            return t;
        }

        ISource2ModSound* SoundOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<ISource2ModSound*>(ReadHandle(pCtx, iHandle, SoundType()));
        }

        cell_t N_SoundNew(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* name = LocalString(pCtx, pParams[1]);
            ISource2ModSound* sound = SM().CreateSound(*name ? name : nullptr);
            if (!sound)
                return 0;
            const cell_t h = Handles().Create(SoundType(), sound, CallerId(pCtx));
            if (!h)
                SM().DestroySound(sound);
            return h;
        }

        cell_t N_SoundSetName(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetName(LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_SoundGetName(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            size_t written = 0;
            if (s)
                pCtx->StringToLocalUTF8(pParams[2], pParams[3], s->GetName() ? s->GetName() : "", &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_SoundSetNameHash(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetNameHash(static_cast<uint32_t>(pParams[2]));
            return 0;
        }

        cell_t N_SoundGetNameHash(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s ? static_cast<cell_t>(s->GetNameHash()) : 0;
        }

        cell_t N_SoundGetGuid(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s ? static_cast<cell_t>(s->GetGuid()) : 0;
        }

        cell_t N_SoundSetSourceEntityIndex(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetSourceEntityIndex(pParams[2]);
            return 0;
        }

        cell_t N_SoundGetSourceEntityIndex(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s ? s->GetSourceEntityIndex() : 0;
        }

        cell_t N_SoundSetSourceEntity(IPluginContext* pCtx, const cell_t* pParams)
        {
            // An entity is its index; SetSourceEntityIndex says the same.
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetSourceEntityIndex(pParams[2]);
            return 0;
        }

        cell_t N_SoundSetPosition(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
            {
                float f[3];
                FromFloats(pCtx, pParams[2], f, 3);
                s->SetPosition(Vector(f[0], f[1], f[2]));
            }
            return 0;
        }

        cell_t N_SoundSetVolume(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetVolume(sp_ctof(pParams[2]));
            return 0;
        }

        cell_t N_SoundGetVolume(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s ? sp_ftoc(s->GetVolume()) : 0;
        }

        cell_t N_SoundSetPitch(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetPitch(sp_ctof(pParams[2]));
            return 0;
        }

        cell_t N_SoundGetPitch(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s ? sp_ftoc(s->GetPitch()) : 0;
        }

        cell_t N_SoundSetChannel(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetChannel(LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_SoundGetChannel(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            size_t written = 0;
            if (s)
                pCtx->StringToLocalUTF8(pParams[2], pParams[3], s->GetChannel() ? s->GetChannel() : "", &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_SoundHasParam(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s && s->HasParam(LocalString(pCtx, pParams[2]));
        }

        cell_t N_SoundGetParamType(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s ? static_cast<cell_t>(s->GetParamType(LocalString(pCtx, pParams[2]))) : 0;
        }

        cell_t N_SoundRemoveParam(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->RemoveParam(LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_SoundClearParams(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->ClearParams();
            return 0;
        }

        cell_t N_SoundSetBool(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetBool(LocalString(pCtx, pParams[2]), pParams[3] != 0);
            return 0;
        }

        cell_t N_SoundSetInt32(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetInt32(LocalString(pCtx, pParams[2]), pParams[3]);
            return 0;
        }

        cell_t N_SoundSetUInt32(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetUInt32(LocalString(pCtx, pParams[2]), static_cast<uint32_t>(pParams[3]));
            return 0;
        }

        // SetUInt64(name, const int value[2]): two cells, [0] low bits.
        cell_t N_SoundSetUInt64(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetUInt64(LocalString(pCtx, pParams[2]), ReadMask(pCtx, pParams[3]));
            return 0;
        }

        cell_t N_SoundSetFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetFloat(LocalString(pCtx, pParams[2]), sp_ctof(pParams[3]));
            return 0;
        }

        cell_t N_SoundSetFloat3(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
            {
                float f[3];
                FromFloats(pCtx, pParams[3], f, 3);
                s->SetFloat3(LocalString(pCtx, pParams[2]), Vector(f[0], f[1], f[2]));
            }
            return 0;
        }

        cell_t N_SoundGetBool(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s && s->GetBool(LocalString(pCtx, pParams[2]), pParams[3] != 0);
        }

        cell_t N_SoundGetInt32(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s ? s->GetInt32(LocalString(pCtx, pParams[2]), pParams[3]) : 0;
        }

        cell_t N_SoundGetUInt32(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s ? static_cast<cell_t>(s->GetUInt32(LocalString(pCtx, pParams[2]), static_cast<uint32_t>(pParams[3]))) : 0;
        }

        cell_t N_SoundGetFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s ? sp_ftoc(s->GetFloat(LocalString(pCtx, pParams[2]), sp_ctof(pParams[3]))) : 0;
        }

        // GetUInt64(name, int value[2], const int def[2])
        cell_t N_SoundGetUInt64(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
            {
                cell_t* out;
                pCtx->LocalToPhysAddr(pParams[3], &out);
                WriteMask(out, s->GetUInt64(LocalString(pCtx, pParams[2]), ReadMask(pCtx, pParams[4])));
            }
            return 0;
        }

        // GetFloat3(name, float value[3], const float def[3]); scripts built before def pass none.
        cell_t N_SoundGetFloat3(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
            {
                float d[3] = { 0.0f, 0.0f, 0.0f };
                if (pParams[0] >= 4)
                    FromFloats(pCtx, pParams[4], d, 3);
                const Vector v = s->GetFloat3(LocalString(pCtx, pParams[2]), Vector(d[0], d[1], d[2]));
                const float f[3] = { v.x, v.y, v.z };
                ToFloats(pCtx, pParams[3], f, 3);
            }
            return 0;
        }

        cell_t N_SoundAddRecipient(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->AddRecipient(CPlayerSlot(pParams[2]));
            return 0;
        }

        cell_t N_SoundRemoveRecipient(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->RemoveRecipient(CPlayerSlot(pParams[2]));
            return 0;
        }

        cell_t N_SoundHasRecipient(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s && s->HasRecipient(CPlayerSlot(pParams[2]));
        }

        cell_t N_SoundAddAllRecipients(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->AddAllRecipients();
            return 0;
        }

        cell_t N_SoundClearRecipients(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->ClearRecipients();
            return 0;
        }

        cell_t N_SoundSetRecipients(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
                s->SetRecipients(ReadMask(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_SoundGetRecipients(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[1]))
            {
                cell_t* m;
                pCtx->LocalToPhysAddr(pParams[2], &m);
                WriteMask(m, s->GetRecipients());
            }
            return 0;
        }

        cell_t N_SoundEmit(IPluginContext* pCtx, const cell_t* pParams)
        {
            ISource2ModSound* s = SoundOf(pCtx, pParams[1]);
            return s ? static_cast<cell_t>(s->Emit()) : 0;
        }

        const char* Channel(IPluginContext* pCtx, cell_t iAddr)
        {
            const char* c = LocalString(pCtx, iAddr);
            return *c ? c : nullptr;
        }

        // EmitSoundToPlayer(slot, name, volume = 1.0, pitch = 1.0, channel = "")
        cell_t N_EmitToPlayer(IPluginContext* pCtx, const cell_t* pParams)
        {
            return static_cast<cell_t>(SM().EmitSoundToPlayer(CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2]), sp_ctof(pParams[3]),
                                                             sp_ctof(pParams[4]), Channel(pCtx, pParams[5])));
        }

        cell_t N_EmitToPlayers(IPluginContext* pCtx, const cell_t* pParams)
        {
            return static_cast<cell_t>(SM().EmitSoundToPlayers(ReadMask(pCtx, pParams[1]), LocalString(pCtx, pParams[2]), sp_ctof(pParams[3]),
                                                              sp_ctof(pParams[4]), Channel(pCtx, pParams[5])));
        }

        cell_t N_EmitToAll(IPluginContext* pCtx, const cell_t* pParams)
        {
            return static_cast<cell_t>(SM().EmitSoundToAll(LocalString(pCtx, pParams[1]), sp_ctof(pParams[2]), sp_ctof(pParams[3]), Channel(pCtx, pParams[4])));
        }

        // EmitSoundFromEntity(entity, name, volume = 1.0, pitch = 1.0, players = {-1, -1}, channel = "")
        cell_t N_EmitFromEntity(IPluginContext* pCtx, const cell_t* pParams)
        {
            CEntityInstance* ent = EntityArg(pCtx, pParams[1]);
            if (!ent)
                return 0;
            return static_cast<cell_t>(SM().EmitSoundFromEntity(ent, LocalString(pCtx, pParams[2]), sp_ctof(pParams[3]), sp_ctof(pParams[4]),
                                                               ReadMask(pCtx, pParams[5]), Channel(pCtx, pParams[6])));
        }

        cell_t N_StopSound(IPluginContext*, const cell_t* pParams)
        {
            SM().StopSound(static_cast<SoundGuid>(pParams[1]));
            return 0;
        }

        cell_t N_StopSoundForPlayers(IPluginContext* pCtx, const cell_t* pParams)
        {
            SM().StopSoundForPlayers(static_cast<SoundGuid>(pParams[1]), ReadMask(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_StopSoundByName(IPluginContext* pCtx, const cell_t* pParams)
        {
            // players: appended later, scripts built before it pass none (= everyone).
            SM().StopSoundByName(LocalString(pCtx, pParams[1]), pParams[2], pParams[0] >= 3 ? ReadMask(pCtx, pParams[3]) : ~SoundRecipients(0));
            return 0;
        }

        cell_t N_SetSoundVolume(IPluginContext*, const cell_t* pParams)
        {
            SM().SetSoundVolume(static_cast<SoundGuid>(pParams[1]), sp_ctof(pParams[2]));
            return 0;
        }

        cell_t N_UpdateSoundParams(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ISource2ModSound* s = SoundOf(pCtx, pParams[2]))
                SM().UpdateSoundParams(static_cast<SoundGuid>(pParams[1]), s, pParams[0] >= 3 ? ReadMask(pCtx, pParams[3]) : SOUND_RECIPIENTS_NONE);
            return 0;
        }

        cell_t N_HookSound(IPluginContext* pCtx, const cell_t* pParams)
        {
            IPluginFunction* fn = Function(pCtx, pParams[1]);
            if (!fn)
                return 0;
            const PluginId owner = CallerId(pCtx);
            SoundHook handler([fn, owner](ISource2ModSound* pSound) -> Action
            {
                const cell_t h = Handles().Create(LentSoundType(), pSound, owner);
                sp::CallArgs args;
                args.PushCell(h);
                cell_t res = 0;
                Invoke(fn, args, &res);
                Handles().Free(h, 0, true);
                return ToAction(res);
            });
            return Remember(sounds::soundsManager.HookSound(owner, std::move(handler)), owner, HookKind::Sound);
        }

        cell_t N_UnhookSound(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (!Forget(pCtx, pParams[1], HookKind::Sound))
                return 0;
            return sounds::soundsManager.UnhookSoundId(static_cast<Source2ModHookId>(pParams[1]));
        }

        cell_t N_HashSoundName(IPluginContext* pCtx, const cell_t* pParams)
        {
            return static_cast<cell_t>(SM().HashSoundName(LocalString(pCtx, pParams[1])));
        }

        // LookupSoundName(hash, buffer, maxlen): false when the hash was never seen.
        cell_t N_LookupSoundName(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* name = SM().LookupSoundName(static_cast<uint32_t>(pParams[1]));
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], name ? name : "", nullptr);
            return name != nullptr;
        }

        cell_t N_SetPlayerVolume(IPluginContext* pCtx, const cell_t* pParams)
        {
            SM().SetPlayerVolume(CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2]), sp_ctof(pParams[3]));
            return 0;
        }

        cell_t N_GetPlayerVolume(IPluginContext* pCtx, const cell_t* pParams)
        {
            return sp_ftoc(SM().GetPlayerVolume(CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2])));
        }

        cell_t N_ResetPlayerVolumes(IPluginContext*, const cell_t* pParams)
        {
            SM().ResetPlayerVolumes(CPlayerSlot(pParams[1]));
            return 0;
        }

        const sp_nativeinfo_t g_soundNatives[] = {
            { "ISource2ModSound.New", N_SoundNew },
            { "ISource2ModSound.SetName", N_SoundSetName },
            { "ISource2ModSound.GetName", N_SoundGetName },
            { "ISource2ModSound.SetNameHash", N_SoundSetNameHash },
            { "ISource2ModSound.GetNameHash", N_SoundGetNameHash },
            { "ISource2ModSound.GetGuid", N_SoundGetGuid },
            { "ISource2ModSound.SetSourceEntityIndex", N_SoundSetSourceEntityIndex },
            { "ISource2ModSound.GetSourceEntityIndex", N_SoundGetSourceEntityIndex },
            { "ISource2ModSound.SetSourceEntity", N_SoundSetSourceEntity },
            { "ISource2ModSound.SetPosition", N_SoundSetPosition },
            { "ISource2ModSound.SetVolume", N_SoundSetVolume },
            { "ISource2ModSound.GetVolume", N_SoundGetVolume },
            { "ISource2ModSound.SetPitch", N_SoundSetPitch },
            { "ISource2ModSound.GetPitch", N_SoundGetPitch },
            { "ISource2ModSound.SetChannel", N_SoundSetChannel },
            { "ISource2ModSound.GetChannel", N_SoundGetChannel },
            { "ISource2ModSound.HasParam", N_SoundHasParam },
            { "ISource2ModSound.GetParamType", N_SoundGetParamType },
            { "ISource2ModSound.RemoveParam", N_SoundRemoveParam },
            { "ISource2ModSound.ClearParams", N_SoundClearParams },
            { "ISource2ModSound.SetBool", N_SoundSetBool },
            { "ISource2ModSound.SetInt32", N_SoundSetInt32 },
            { "ISource2ModSound.SetUInt32", N_SoundSetUInt32 },
            { "ISource2ModSound.SetUInt64", N_SoundSetUInt64 },
            { "ISource2ModSound.SetFloat", N_SoundSetFloat },
            { "ISource2ModSound.SetFloat3", N_SoundSetFloat3 },
            { "ISource2ModSound.GetBool", N_SoundGetBool },
            { "ISource2ModSound.GetInt32", N_SoundGetInt32 },
            { "ISource2ModSound.GetUInt32", N_SoundGetUInt32 },
            { "ISource2ModSound.GetUInt64", N_SoundGetUInt64 },
            { "ISource2ModSound.GetFloat", N_SoundGetFloat },
            { "ISource2ModSound.GetFloat3", N_SoundGetFloat3 },
            { "ISource2ModSound.AddRecipient", N_SoundAddRecipient },
            { "ISource2ModSound.RemoveRecipient", N_SoundRemoveRecipient },
            { "ISource2ModSound.HasRecipient", N_SoundHasRecipient },
            { "ISource2ModSound.AddAllRecipients", N_SoundAddAllRecipients },
            { "ISource2ModSound.ClearRecipients", N_SoundClearRecipients },
            { "ISource2ModSound.SetRecipients", N_SoundSetRecipients },
            { "ISource2ModSound.GetRecipients", N_SoundGetRecipients },
            { "ISource2ModSound.Emit", N_SoundEmit },
            { "Source2ModSounds.EmitSoundToPlayer", N_EmitToPlayer },
            { "Source2ModSounds.EmitSoundToPlayers", N_EmitToPlayers },
            { "Source2ModSounds.EmitSoundToAll", N_EmitToAll },
            { "Source2ModSounds.EmitSoundFromEntity", N_EmitFromEntity },
            { "Source2ModSounds.StopSound", N_StopSound },
            { "Source2ModSounds.StopSoundForPlayers", N_StopSoundForPlayers },
            { "Source2ModSounds.StopSoundByName", N_StopSoundByName },
            { "Source2ModSounds.SetSoundVolume", N_SetSoundVolume },
            { "Source2ModSounds.UpdateSoundParams", N_UpdateSoundParams },
            { "Source2ModSounds.HookSound", N_HookSound },
            { "Source2ModSounds.UnhookSound", N_UnhookSound },
            { "Source2ModSounds.HashSoundName", N_HashSoundName },
            { "Source2ModSounds.LookupSoundName", N_LookupSoundName },
            { "Source2ModSounds.SetPlayerVolume", N_SetPlayerVolume },
            { "Source2ModSounds.GetPlayerVolume", N_GetPlayerVolume },
            { "Source2ModSounds.ResetPlayerVolumes", N_ResetPlayerVolumes },
            { nullptr, nullptr },
        };
    }

    void ForgetSoundHooks(PluginId iId)
    {
        // The core has taken these down already (it unhooks by owner); only the
        // bookkeeping is left.
        for (auto it = g_hooks.begin(); it != g_hooks.end();)
            it = it->second.owner == iId ? g_hooks.erase(it) : std::next(it);
    }

    const sp_nativeinfo_t* GetSoundNatives()
    {
        return g_soundNatives;
    }
}
