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
 * The rest of IGameEvent and IGameEventManager2 for SourcePawn
 * (source2mod/events.inc), and the SourceMod events.inc natives that create
 * and fire events. The Event handles themselves, the hooks and the getters
 * and setters both include sets share live in natives.cpp.
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/game/events.h"
#include "core/runtime/shared.h"
#include "utils/format.h"

#include <source2mod/sdk/schema/classes/CBasePlayerController.h>
#include <source2mod/sdk/schema/classes/CBasePlayerPawn.h>

#include <gameevents.pb.h>
#include <google/protobuf/message.h>
#include <igameevents.h>
#include <networksystem/inetworkmessages.h>

#include <cstdio>
#include <cstdlib>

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

        IGameEventManager2* Manager(IPluginContext* pCtx)
        {
            if (!shared::g_pGameEventManager)
                pCtx->ThrowNativeError("The game event manager is not available yet");
            return shared::g_pGameEventManager;
        }

        // An entity argument: NULL_ENTITY (-1) is null; anything else must exist.
        bool EntityArg(IPluginContext* pCtx, cell_t iEntity, CEntityInstance** ppOut)
        {
            bool ok;
            *ppOut = OptionalEntityArg(pCtx, iEntity, &ok);
            return ok;
        }

        cell_t WriteString(IPluginContext* pCtx, cell_t iAddr, cell_t iMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(iAddr, iMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        // ---- IGameEvent ------------------------------------------------------------

        cell_t N_GetID(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            return ev ? ev->GetID() : -1;
        }

        cell_t N_IsReliable(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            return ev && ev->IsReliable();
        }

        cell_t N_IsLocal(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            return ev && ev->IsLocal();
        }

        cell_t N_IsEmpty(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            return !ev || ev->IsEmpty(LocalString(pCtx, pParams[2]));
        }

        cell_t N_HasKey(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            return ev && ev->HasKey(LocalString(pCtx, pParams[2]));
        }

        // GetUint64(key, char[] buffer, int maxlen, const char[] defValue = "0")
        cell_t N_GetUint64(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            if (!ev)
                return 0;
            const uint64 def = std::strtoull(LocalString(pCtx, pParams[5]), nullptr, 10);
            char text[24];
            utils::Format(text, sizeof(text), "%llu", static_cast<unsigned long long>(ev->GetUint64(LocalString(pCtx, pParams[2]), def)));
            WriteString(pCtx, pParams[3], pParams[4], text);
            return 0;
        }

        cell_t N_SetUint64(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (IGameEvent* ev = ScriptEvent(pCtx, pParams[1]))
                ev->SetUint64(LocalString(pCtx, pParams[2]), std::strtoull(LocalString(pCtx, pParams[3]), nullptr, 10));
            return 0;
        }

        cell_t N_GetEHandle(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            return ev ? EntityCell(ev->GetEHandle(LocalString(pCtx, pParams[2]), HandleFromCell(pParams[3]))) : -1;
        }

        cell_t N_GetEntity(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            CEntityInstance* fallback;
            if (!ev || !EntityArg(pCtx, pParams[3], &fallback))
                return -1;
            return EntityCell(ev->GetEntity(LocalString(pCtx, pParams[2]), fallback));
        }

        cell_t N_GetEntityIndex(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            return ev ? ev->GetEntityIndex(LocalString(pCtx, pParams[2]), CEntityIndex(pParams[3])).Get() : pParams[3];
        }

        cell_t N_GetPawnEHandle(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            return ev ? EntityCell(ev->GetPawnEHandle(LocalString(pCtx, pParams[2]))) : -1;
        }

        cell_t N_GetPawnEntityIndex(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            return ev ? ev->GetPawnEntityIndex(LocalString(pCtx, pParams[2])).Get() : -1;
        }

        cell_t N_SetEntity(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            CEntityInstance* entity;
            if (ev && EntityArg(pCtx, pParams[3], &entity))
                ev->SetEntity(LocalString(pCtx, pParams[2]), entity);
            return 0;
        }

        cell_t N_SetEntityHandle(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (IGameEvent* ev = ScriptEvent(pCtx, pParams[1]))
                ev->SetEntity(LocalString(pCtx, pParams[2]), HandleFromCell(pParams[3]));
            return 0;
        }

        cell_t N_SetPlayerPawn(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            CEntityInstance* pawn;
            if (ev && EntityArg(pCtx, pParams[3], &pawn))
                ev->SetPlayer(LocalString(pCtx, pParams[2]), pawn);
            return 0;
        }

        cell_t N_SetPlayerRaw(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            CEntityInstance* pawn;
            if (ev && EntityArg(pCtx, pParams[4], &pawn))
                ev->SetPlayerRaw(LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]), pawn);
            return 0;
        }

        cell_t N_GetDataKeyCount(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            const KeyValues3* keys = ev ? ev->GetDataKeys() : nullptr;
            return keys ? keys->GetMemberCount() : 0;
        }

        cell_t N_GetDataKeyName(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = ScriptEvent(pCtx, pParams[1]);
            const KeyValues3* keys = ev ? ev->GetDataKeys() : nullptr;
            if (!keys)
                return WriteString(pCtx, pParams[3], pParams[4], "");
            if (pParams[2] < 0 || pParams[2] >= keys->GetMemberCount())
                return pCtx->ThrowNativeError("Key %d is out of range (%d keys)", pParams[2], keys->GetMemberCount());
            return WriteString(pCtx, pParams[3], pParams[4], keys->GetMemberName(pParams[2]));
        }

        // ---- IGameEventManager2 ----------------------------------------------------

        cell_t N_FireEventClientSide(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEventManager2* manager = Manager(pCtx);
            IGameEvent* ev = manager ? TakeScriptEvent(pCtx, pParams[1]) : nullptr;
            return ev && manager->FireEventClientSide(ev);
        }

        cell_t N_DuplicateEvent(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEventManager2* manager = Manager(pCtx);
            IGameEvent* ev = manager ? ScriptEvent(pCtx, pParams[1]) : nullptr;
            IGameEvent* copy = ev ? manager->DuplicateEvent(ev) : nullptr;
            return copy ? NewScriptEvent(copy, CallerId(pCtx)) : 0;
        }

        cell_t N_LoadEventsFromFile(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEventManager2* manager = Manager(pCtx);
            return manager ? manager->LoadEventsFromFile(LocalString(pCtx, pParams[1]), pParams[2] != 0) : 0;
        }

        cell_t N_LookupEventId(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEventManager2* manager = Manager(pCtx);
            return manager ? manager->LookupEventId(LocalString(pCtx, pParams[1])) : -1;
        }

        cell_t N_HasEventDescriptor(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEventManager2* manager = Manager(pCtx);
            return manager && manager->HasEventDescriptor(LocalString(pCtx, pParams[1]));
        }

        cell_t N_PrintEventToString(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEventManager2* manager = Manager(pCtx);
            IGameEvent* ev = manager ? ScriptEvent(pCtx, pParams[1]) : nullptr;
            if (!ev)
                return 0;
            CUtlString out;
            manager->PrintEventToString(ev, out);
            WriteString(pCtx, pParams[2], pParams[3], out.Get());
            return 0;
        }

        // The message behind a NetMessage handle, when it is a CMsgSource1LegacyGameEvent.
        CNetMessagePB<CMsgSource1LegacyGameEvent>* LegacyEventMessage(IPluginContext* pCtx, cell_t iHandle)
        {
            auto* pb = static_cast<google::protobuf::Message*>(NetMessagePointer(pCtx, iHandle));
            if (!pb)
                return nullptr;
            if (pb->GetTypeName() != "CMsgSource1LegacyGameEvent")
            {
                pCtx->ThrowNativeError("NetMessage %x is a %s, not a CMsgSource1LegacyGameEvent", iHandle, pb->GetTypeName().c_str());
                return nullptr;
            }
            // A NetMessage handle holds the protobuf part of a CNetMessagePB<T>
            // (as the core's network messages hand them out); the wrapper sits
            // at the same place whatever T is.
            return reinterpret_cast<CNetMessagePB<CMsgSource1LegacyGameEvent>*>(
                static_cast<CNetMessagePB<google::protobuf::Message>*>(pb));
        }

        cell_t N_SerializeEvent(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEventManager2* manager = Manager(pCtx);
            IGameEvent* ev = manager ? ScriptEvent(pCtx, pParams[1]) : nullptr;
            auto* msg = ev ? LegacyEventMessage(pCtx, pParams[2]) : nullptr;
            return msg && manager->SerializeEvent(ev, msg);
        }

        cell_t N_UnserializeEvent(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEventManager2* manager = Manager(pCtx);
            auto* msg = manager ? LegacyEventMessage(pCtx, pParams[1]) : nullptr;
            IGameEvent* ev = msg ? manager->UnserializeEvent(*msg) : nullptr;
            return ev ? NewScriptEvent(ev, CallerId(pCtx)) : 0;
        }

        // ---- Source2ModEvents: the event table (ISource2ModEvents004) --------------

        ISource2ModEvents& Events()
        {
            return events::eventManager;
        }

        cell_t N_S2MGetEventCount(IPluginContext*, const cell_t*)
        {
            return Events().GetEventCount();
        }

        // GetEventName(int eventId, char[] buffer, int maxlen): false for an id the game does not have
        cell_t N_S2MGetEventName(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* name = Events().GetEventName(pParams[1]);
            WriteString(pCtx, pParams[2], pParams[3], name);
            return name != nullptr;
        }

        // GetEventID(const char[] name): -1 for an event the game does not have
        cell_t N_S2MGetEventID(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Events().GetEventID(LocalString(pCtx, pParams[1]));
        }

        // GetEventListenerCount(const char[] name, Source2ModEventListenerType type = Listener_Any)
        cell_t N_S2MGetEventListenerCount(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Events().GetEventListenerCount(LocalString(pCtx, pParams[1]), static_cast<Source2ModEventListenerType>(pParams[2]));
        }

        // IsClientListening(CPlayerSlot slot, const char[] name)
        cell_t N_S2MIsClientListening(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Events().IsClientListening(CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2]));
        }

        // GetEventFile(const char[] name, char[] buffer, int maxlen): false for an event the game does not have
        cell_t N_S2MGetEventFile(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* file = Events().GetEventFile(LocalString(pCtx, pParams[1]));
            WriteString(pCtx, pParams[2], pParams[3], file);
            return file != nullptr;
        }

        cell_t N_S2MIsEventLocal(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Events().IsEventLocal(LocalString(pCtx, pParams[1]));
        }

        cell_t N_S2MIsEventReliable(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Events().IsEventReliable(LocalString(pCtx, pParams[1]));
        }

        // ---- SourceMod events.inc --------------------------------------------------

        const sp_nativeinfo_t g_eventNatives[] = {
            // source2mod/events.inc
            { "IGameEvent.GetID", N_GetID },
            { "IGameEvent.IsReliable", N_IsReliable },
            { "IGameEvent.IsLocal", N_IsLocal },
            { "IGameEvent.IsEmpty", N_IsEmpty },
            { "IGameEvent.HasKey", N_HasKey },
            { "IGameEvent.GetUint64", N_GetUint64 },
            { "IGameEvent.SetUint64", N_SetUint64 },
            { "IGameEvent.GetEHandle", N_GetEHandle },
            { "IGameEvent.GetEntity", N_GetEntity },
            { "IGameEvent.GetEntityIndex", N_GetEntityIndex },
            { "IGameEvent.GetPawnEHandle", N_GetPawnEHandle },
            { "IGameEvent.GetPawnEntityIndex", N_GetPawnEntityIndex },
            { "IGameEvent.SetEntity", N_SetEntity },
            { "IGameEvent.SetEntityHandle", N_SetEntityHandle },
            { "IGameEvent.SetPlayerPawn", N_SetPlayerPawn },
            { "IGameEvent.SetPlayerRaw", N_SetPlayerRaw },
            { "IGameEvent.GetDataKeyCount", N_GetDataKeyCount },
            { "IGameEvent.GetDataKeyName", N_GetDataKeyName },
            { "IGameEventManager2.FireEventClientSide", N_FireEventClientSide },
            { "IGameEventManager2.DuplicateEvent", N_DuplicateEvent },
            { "IGameEventManager2.LoadEventsFromFile", N_LoadEventsFromFile },
            { "IGameEventManager2.LookupEventId", N_LookupEventId },
            { "IGameEventManager2.HasEventDescriptor", N_HasEventDescriptor },
            { "IGameEventManager2.PrintEventToString", N_PrintEventToString },
            { "IGameEventManager2.SerializeEvent", N_SerializeEvent },
            { "IGameEventManager2.UnserializeEvent", N_UnserializeEvent },
            { "Source2ModEvents.GetEventCount", N_S2MGetEventCount },
            { "Source2ModEvents.GetEventName", N_S2MGetEventName },
            { "Source2ModEvents.GetEventID", N_S2MGetEventID },
            { "Source2ModEvents.GetEventListenerCount", N_S2MGetEventListenerCount },
            { "Source2ModEvents.IsClientListening", N_S2MIsClientListening },
            { "Source2ModEvents.GetEventFile", N_S2MGetEventFile },
            { "Source2ModEvents.IsEventLocal", N_S2MIsEventLocal },
            { "Source2ModEvents.IsEventReliable", N_S2MIsEventReliable },
            // events.inc
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetEventNatives()
    {
        return g_eventNatives;
    }
}
