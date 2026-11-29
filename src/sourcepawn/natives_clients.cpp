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
 * SourcePawn natives for source2mod/clients.inc: Source2ModClients on
 * ISource2ModClients.
 */
#include "natives.h"
#include "core/runtime/shared.h"

#include "scriptplugin.h"

#include "core/game/clients.h"

#include <engine2/serversideclient.h>
#include <interfaces/interfaces.h>
#include <networksystem/inetchannel.h>
#include <sp_callable.h>

#include <string>
#include <vector>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {
        clients::ClientsManager& Clients()
        {
            return clients::clientsManager;
        }

        cell_t ToBuffer(IPluginContext* pCtx, cell_t iAddr, cell_t iMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(iAddr, iMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        ESource2ModAuthId Form(cell_t iForm)
        {
            return (iForm >= SOURCE2MOD_AUTHID_ENGINE && iForm <= SOURCE2MOD_AUTHID_STEAMID64) ? static_cast<ESource2ModAuthId>(iForm)
                                                                                            : SOURCE2MOD_AUTHID_ENGINE;
        }

        cell_t N_IsConnected(IPluginContext*, const cell_t* pParams)
        {
            return Clients().IsConnected(CPlayerSlot(pParams[1]));
        }

        cell_t N_IsInGame(IPluginContext*, const cell_t* pParams)
        {
            return Clients().IsInGame(CPlayerSlot(pParams[1]));
        }

        cell_t N_IsFakeClient(IPluginContext*, const cell_t* pParams)
        {
            return Clients().IsFakeClient(CPlayerSlot(pParams[1]));
        }

        cell_t N_IsAuthorized(IPluginContext*, const cell_t* pParams)
        {
            return Clients().IsAuthorized(CPlayerSlot(pParams[1]));
        }

        // GetAuthId(slot, form, buffer, maxlen, validated)
        cell_t N_GetAuthId(IPluginContext* pCtx, const cell_t* pParams)
        {
            const bool validated = pParams[0] < 5 || pParams[5];
            return ToBuffer(pCtx, pParams[3], pParams[4], Clients().GetAuthId(CPlayerSlot(pParams[1]), Form(pParams[2]), validated).c_str());
        }

        cell_t N_GetLatency(IPluginContext*, const cell_t* pParams)
        {
            return sp_ftoc(Clients().GetLatency(CPlayerSlot(pParams[1])));
        }

        cell_t N_GetConnectionTime(IPluginContext*, const cell_t* pParams)
        {
            return sp_ftoc(Clients().GetConnectionTime(CPlayerSlot(pParams[1])));
        }

        // GetClientConVar(slot, name, buffer, maxlen)
        cell_t N_GetClientConVar(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[3], pParams[4], Clients().GetClientConVar(CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2])).c_str());
        }

        // Kick(slot, format, ...)
        cell_t N_Kick(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::vector<char> message(1024);
            if (!FormatParams(pCtx, pParams, 2, message.data(), message.size()))
                return 0;
            Clients().Disconnect(CPlayerSlot(pParams[1]), NETWORK_DISCONNECT_KICKED, message.data());
            return 0;
        }

        cell_t N_GetClientCount(IPluginContext*, const cell_t* pParams)
        {
            return Clients().GetClientCount(pParams[0] < 1 || pParams[1]);
        }

        // ConvertSteamId(steamId, form, buffer, maxlen)
        cell_t N_ConvertSteamId(IPluginContext* pCtx, const cell_t* pParams)
        {
            const uint64_t id = clients::ClientsManager::ParseSteamId(LocalString(pCtx, pParams[1]));
            if (!id)
                return 0;
            ToBuffer(pCtx, pParams[3], pParams[4], clients::ClientsManager::FormatSteamId(id, Form(pParams[2])).c_str());
            return 1;
        }

        cell_t N_GetUserId(IPluginContext*, const cell_t* pParams)
        {
            if (!g_pEngineServer || !Clients().IsConnected(CPlayerSlot(pParams[1])))
                return -1;
            return g_pEngineServer->GetPlayerUserId(CPlayerSlot(pParams[1])).Get();
        }

        cell_t N_FromUserId(IPluginContext*, const cell_t* pParams)
        {
            if (!g_pEngineServer)
                return -1;
            for (int slot = 0, n = shared::MaxClients(); slot < n; slot++)
            {
                if (Clients().IsConnected(CPlayerSlot(slot)) && g_pEngineServer->GetPlayerUserId(CPlayerSlot(slot)).Get() == pParams[1])
                    return slot;
            }
            return -1;
        }

        cell_t N_FromSteamId(IPluginContext* pCtx, const cell_t* pParams)
        {
            const uint64_t id = clients::ClientsManager::ParseSteamId(LocalString(pCtx, pParams[1]));
            if (!id)
                return -1;
            const std::string want = clients::ClientsManager::FormatSteamId(id, SOURCE2MOD_AUTHID_STEAMID64);
            for (int slot = 0, n = shared::MaxClients(); slot < n; slot++)
            {
                if (Clients().GetAuthId(CPlayerSlot(slot), SOURCE2MOD_AUTHID_STEAMID64, false) == want)
                    return slot;
            }
            return -1;
        }

        // ---- CServerSideClient (a slot; the client is looked up on every call) ----

        CServerSideClient* ServerClient(const cell_t* pParams)
        {
            return Clients().GetServerSideClient(CPlayerSlot(pParams[1]));
        }

        cell_t N_SscIsValid(IPluginContext*, const cell_t* pParams)
        {
            return ServerClient(pParams) != nullptr;
        }

        cell_t N_SscSignonState(IPluginContext*, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return client ? static_cast<cell_t>(client->GetSignonState()) : 0;
        }

        cell_t N_SscIsFakePlayer(IPluginContext*, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return client && client->IsFakePlayer();
        }

        cell_t N_SscIsHLTV(IPluginContext*, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return client && client->IsHLTV();
        }

        cell_t N_SscHasNetChannel(IPluginContext*, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return client && client->GetNetChannel() != nullptr;
        }

        cell_t N_SscIsFullyAuthenticated(IPluginContext*, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return client && client->IsFullyAuthenticated();
        }

        cell_t N_SscUserId(IPluginContext*, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return client ? client->GetUserID().Get() : -1;
        }

        // GetName(buffer, maxlen)
        cell_t N_SscGetName(IPluginContext* pCtx, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return ToBuffer(pCtx, pParams[2], pParams[3], client ? client->GetClientName() : "");
        }

        // GetNetworkIDString(buffer, maxlen)
        cell_t N_SscGetNetworkIDString(IPluginContext* pCtx, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return ToBuffer(pCtx, pParams[2], pParams[3], client ? client->GetNetworkIDString() : "");
        }

        // GetSteamID(buffer, maxlen)
        cell_t N_SscGetSteamID(IPluginContext* pCtx, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            const uint64_t id = client ? client->GetClientSteamID().ConvertToUint64() : 0;
            return ToBuffer(pCtx, pParams[2], pParams[3], id ? std::to_string(id).c_str() : "");
        }

        // GetAddress(buffer, maxlen)
        cell_t N_SscGetAddress(IPluginContext* pCtx, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            char address[64] = "";
            if (client && client->GetNetChannel())
                client->GetRemoteAddress()->ToString(address, sizeof(address));
            return ToBuffer(pCtx, pParams[2], pParams[3], address);
        }

        // ---- the net channel (INetChannelInfo / INetChannel); none for a bot ----

        INetChannel* NetChannel(const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return client ? client->GetNetChannel() : nullptr;
        }

        bool ValidFlow(cell_t iFlow)
        {
            return iFlow == FLOW_OUTGOING || iFlow == FLOW_INCOMING;
        }

        // GetAvgLoss(flow) and the like
        template <float (INetChannelInfo::*Get)(int) const>
        cell_t N_SscFlowFloat(IPluginContext*, const cell_t* pParams)
        {
            INetChannel* channel = NetChannel(pParams);
            return sp_ftoc(channel && ValidFlow(pParams[2]) ? (channel->*Get)(pParams[2]) : 0.0f);
        }

        // GetTotalPackets(flow), GetSequenceNr(flow)
        template <int (INetChannelInfo::*Get)(int) const>
        cell_t N_SscFlowInt(IPluginContext*, const cell_t* pParams)
        {
            INetChannel* channel = NetChannel(pParams);
            return channel && ValidFlow(pParams[2]) ? (channel->*Get)(pParams[2]) : 0;
        }

        // GetTotalData(flow, int bytes[2]): low 32 bits first.
        cell_t N_SscGetTotalData(IPluginContext* pCtx, const cell_t* pParams)
        {
            cell_t* bytes = nullptr;
            if (pCtx->LocalToPhysAddr(pParams[3], &bytes) != SP_ERROR_NONE)
                return 0;
            INetChannel* channel = NetChannel(pParams);
            const uint64 total = channel && ValidFlow(pParams[2]) ? channel->GetTotalData(pParams[2]) : 0;
            bytes[0] = static_cast<cell_t>(total & 0xFFFFFFFFu);
            bytes[1] = static_cast<cell_t>(total >> 32);
            return 0;
        }

        template <float (INetChannelInfo::*Get)() const>
        cell_t N_SscChannelFloat(IPluginContext*, const cell_t* pParams)
        {
            INetChannel* channel = NetChannel(pParams);
            return sp_ftoc(channel ? (channel->*Get)() : 0.0f);
        }

        cell_t N_SscDataRate(IPluginContext*, const cell_t* pParams)
        {
            INetChannel* channel = NetChannel(pParams);
            return channel ? channel->GetDataRate() : 0;
        }

        cell_t N_SscIsTimingOut(IPluginContext*, const cell_t* pParams)
        {
            INetChannel* channel = NetChannel(pParams);
            return channel && channel->IsTimingOut();
        }

        cell_t N_SscIsOverflowed(IPluginContext*, const cell_t* pParams)
        {
            INetChannel* channel = NetChannel(pParams);
            return channel && channel->IsOverflowed();
        }

        cell_t N_SscHasPendingReliableData(IPluginContext*, const cell_t* pParams)
        {
            INetChannel* channel = NetChannel(pParams);
            return channel && channel->HasPendingReliableData();
        }

        // SetTimeout(seconds)
        cell_t N_SscSetTimeout(IPluginContext*, const cell_t* pParams)
        {
            if (INetChannel* channel = NetChannel(pParams))
                channel->SetTimeout(sp_ctof(pParams[2]));
            return 0;
        }

        // GetRemoteFramerate(&frameTime, &stdDev, &startTimeStdDev)
        cell_t N_SscGetRemoteFramerate(IPluginContext* pCtx, const cell_t* pParams)
        {
            cell_t* out[3] = {};
            for (int i = 0; i < 3; i++)
            {
                if (pCtx->LocalToPhysAddr(pParams[i + 2], &out[i]) != SP_ERROR_NONE)
                    return 0;
            }
            float values[3] = {};
            if (INetChannel* channel = NetChannel(pParams))
                channel->GetRemoteFramerate(&values[0], &values[1], &values[2]);
            for (int i = 0; i < 3; i++)
                *out[i] = sp_ftoc(values[i]);
            return 0;
        }

        cell_t N_SscRateGet(IPluginContext*, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return client ? client->GetRate() : 0;
        }

        cell_t N_SscRateSet(IPluginContext*, const cell_t* pParams)
        {
            if (CServerSideClient* client = ServerClient(pParams))
                client->SetRate(pParams[2]);
            return 0;
        }

        // SetUpdateRate(rate)
        cell_t N_SscSetUpdateRate(IPluginContext*, const cell_t* pParams)
        {
            if (CServerSideClient* client = ServerClient(pParams))
                client->SetUpdateRate(sp_ctof(pParams[2]));
            return 0;
        }

        // SetUserCVar(name, value)
        cell_t N_SscSetUserCVar(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CServerSideClient* client = ServerClient(pParams))
                client->SetUserCVar(LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]));
            return 0;
        }

        cell_t N_SscDeltaTick(IPluginContext*, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return client ? client->m_nDeltaTick : -1;
        }

        cell_t N_SscLoadingProgress(IPluginContext*, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return client ? client->m_nLoadingProgress : 0;
        }

        cell_t N_SscFailedCommands(IPluginContext*, const cell_t* pParams)
        {
            CServerSideClient* client = ServerClient(pParams);
            return client ? client->m_nFailedCommands : 0;
        }

        // The next snapshot goes out whole: not UpdateAcknowledgedFramecount, which is known to crash on Linux.
        cell_t N_SscForceFullUpdate(IPluginContext*, const cell_t* pParams)
        {
            if (CServerSideClient* client = ServerClient(pParams))
                client->m_nDeltaTick = -1;
            return 0;
        }

        // Ban(duration, kick): duration as the engine's banid has it, minutes, 0 for good.
        cell_t N_SscBan(IPluginContext*, const cell_t* pParams)
        {
            if (g_pEngineServer && ServerClient(pParams))
                g_pEngineServer->BanClient(CPlayerSlot(pParams[1]), sp_ctof(pParams[2]), pParams[0] < 3 || pParams[3]);
            return 0;
        }

        // BanSteamId(steamId, duration, kick)
        cell_t N_BanSteamId(IPluginContext* pCtx, const cell_t* pParams)
        {
            const uint64_t id = clients::ClientsManager::ParseSteamId(LocalString(pCtx, pParams[1]));
            if (!id || !g_pEngineServer)
                return 0;
            g_pEngineServer->BanClient(CSteamID(static_cast<uint64>(id)), sp_ctof(pParams[2]), pParams[0] < 3 || pParams[3]);
            return 1;
        }

        // CreateFakeClient(name)
        cell_t N_CreateFakeClient(IPluginContext* pCtx, const cell_t* pParams)
        {
            return g_pEngineServer ? g_pEngineServer->CreateFakeClient(LocalString(pCtx, pParams[1])).Get() : -1;
        }

        // SetFakeClientConVar(slot, name, value)
        cell_t N_SetFakeClientConVar(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (g_pEngineServer && Clients().IsFakeClient(CPlayerSlot(pParams[1])))
                g_pEngineServer->SetFakeClientConVarValue(CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]));
            return 0;
        }

        // QueryConVar(name, callback, value)
        cell_t N_SscQueryConVar(IPluginContext* pCtx, const cell_t* pParams)
        {
            IPluginFunction* fn = pCtx->GetFunctionById(static_cast<funcid_t>(pParams[3]));
            if (!fn)
                return pCtx->ThrowNativeError("Invalid function id (%X)", pParams[3]);

            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            const PluginId owner = plugin ? plugin->Id() : 0;
            const cell_t value = pParams[4];

            // Dropped with the script's other registrations when it unloads,
            // so fn never outlives it.
            ClientConVarQueryCallback callback([fn, value](CPlayerSlot slot, int iCookie, ESource2ModConVarQueryResult eResult,
                                                           const char* pszName, const char* pszCvarValue)
            {
                sp::CallArgs args;
                args.PushCell(iCookie);
                args.PushCell(slot.Get());
                args.PushCell(static_cast<cell_t>(eResult));
                args.PushString(pszName);
                args.PushString(pszCvarValue);
                args.PushCell(value);
                Invoke(fn, args);
            });
            return Clients().QueryClientConVar(owner, CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2]), std::move(callback));
        }

        // ReplicateConVar(name, value)
        cell_t N_SscReplicateConVar(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Clients().ReplicateConVar(CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]));
        }

        // GetIpAddress(buffer, maxlen)
        cell_t N_SscGetIpAddress(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[2], pParams[3], Clients().GetIpAddress(CPlayerSlot(pParams[1])).c_str());
        }

        // PrintTo*(message)
        template <void (clients::ClientsManager::*Print)(CPlayerSlot, const char*)>
        cell_t N_SscPrint(IPluginContext* pCtx, const cell_t* pParams)
        {
            (Clients().*Print)(CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2]));
            return 0;
        }

        // PrintToCenterHtml(message, duration, menu)
        cell_t N_SscPrintToCenterHtml(IPluginContext* pCtx, const cell_t* pParams)
        {
            Clients().PrintToCenterHtml(CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2]), pParams[3], pParams[4] != 0);
            return 0;
        }

        // ExecuteClientCommand(command)
        cell_t N_SscExecuteClientCommand(IPluginContext* pCtx, const cell_t* pParams)
        {
            Clients().ExecuteClientCommand(CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2]));
            return 0;
        }

        // ExecuteClientCommandFromServer(command)
        cell_t N_SscExecuteClientCommandFromServer(IPluginContext* pCtx, const cell_t* pParams)
        {
            Clients().ExecuteClientCommandFromServer(CPlayerSlot(pParams[1]), LocalString(pCtx, pParams[2]));
            return 0;
        }

        // FireEventToClient(event): the event stays the script's.
        cell_t N_SscFireEventToClient(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (IGameEvent* event = ScriptEvent(pCtx, pParams[2]))
                Clients().FireEventToClient(CPlayerSlot(pParams[1]), event);
            return 0;
        }

        // Disconnect(reason, internalReason): "" logs no reason, as the controller's does.
        cell_t N_SscDisconnect(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* internalReason = LocalString(pCtx, pParams[3]);
            Clients().Disconnect(CPlayerSlot(pParams[1]), static_cast<ENetworkDisconnectionReason>(pParams[2]),
                                 internalReason && *internalReason ? internalReason : nullptr);
            return 0;
        }

        const sp_nativeinfo_t g_clientNatives[] = {
            { "CServerSideClient.IsValid.get", N_SscIsValid },
            { "CServerSideClient.SignonState.get", N_SscSignonState },
            { "CServerSideClient.IsFakePlayer.get", N_SscIsFakePlayer },
            { "CServerSideClient.IsHLTV.get", N_SscIsHLTV },
            { "CServerSideClient.HasNetChannel.get", N_SscHasNetChannel },
            { "CServerSideClient.IsFullyAuthenticated.get", N_SscIsFullyAuthenticated },
            { "CServerSideClient.UserId.get", N_SscUserId },
            { "CServerSideClient.GetName", N_SscGetName },
            { "CServerSideClient.GetNetworkIDString", N_SscGetNetworkIDString },
            { "CServerSideClient.GetSteamID", N_SscGetSteamID },
            { "CServerSideClient.GetAddress", N_SscGetAddress },
            { "CServerSideClient.GetAvgLoss", N_SscFlowFloat<&INetChannelInfo::GetAvgLoss> },
            { "CServerSideClient.GetAvgChoke", N_SscFlowFloat<&INetChannelInfo::GetAvgChoke> },
            { "CServerSideClient.GetPeakJitter", N_SscFlowFloat<&INetChannelInfo::GetPeakJitter> },
            { "CServerSideClient.GetAvgData", N_SscFlowFloat<&INetChannelInfo::GetAvgData> },
            { "CServerSideClient.GetAvgPackets", N_SscFlowFloat<&INetChannelInfo::GetAvgPackets> },
            { "CServerSideClient.GetTotalData", N_SscGetTotalData },
            { "CServerSideClient.GetTotalPackets", N_SscFlowInt<&INetChannelInfo::GetTotalPackets> },
            { "CServerSideClient.GetSequenceNr", N_SscFlowInt<&INetChannelInfo::GetSequenceNr> },
            { "CServerSideClient.GetEngineLatency", N_SscChannelFloat<&INetChannelInfo::GetEngineLatency> },
            { "CServerSideClient.GetRemoteFramerate", N_SscGetRemoteFramerate },
            { "CServerSideClient.DataRate.get", N_SscDataRate },
            { "CServerSideClient.IsTimingOut.get", N_SscIsTimingOut },
            { "CServerSideClient.TimeSinceLastReceived.get", N_SscChannelFloat<&INetChannelInfo::GetTimeSinceLastReceived> },
            { "CServerSideClient.TimeoutSeconds.get", N_SscChannelFloat<&INetChannelInfo::GetTimeoutSeconds> },
            { "CServerSideClient.TimeUntilTimeout.get", N_SscChannelFloat<&INetChannelInfo::GetTimeUntilTimeout> },
            { "CServerSideClient.IsOverflowed.get", N_SscIsOverflowed },
            { "CServerSideClient.HasPendingReliableData.get", N_SscHasPendingReliableData },
            { "CServerSideClient.SetTimeout", N_SscSetTimeout },
            { "CServerSideClient.Rate.get", N_SscRateGet },
            { "CServerSideClient.Rate.set", N_SscRateSet },
            { "CServerSideClient.SetUpdateRate", N_SscSetUpdateRate },
            { "CServerSideClient.SetUserCVar", N_SscSetUserCVar },
            { "CServerSideClient.DeltaTick.get", N_SscDeltaTick },
            { "CServerSideClient.LoadingProgress.get", N_SscLoadingProgress },
            { "CServerSideClient.FailedCommands.get", N_SscFailedCommands },
            { "CServerSideClient.ForceFullUpdate", N_SscForceFullUpdate },
            { "CServerSideClient.Ban", N_SscBan },
            { "Source2ModClients.BanSteamId", N_BanSteamId },
            { "Source2ModClients.CreateFakeClient", N_CreateFakeClient },
            { "Source2ModClients.SetFakeClientConVar", N_SetFakeClientConVar },
            { "CServerSideClient.QueryConVar", N_SscQueryConVar },
            { "CServerSideClient.ReplicateConVar", N_SscReplicateConVar },
            { "CServerSideClient.GetIpAddress", N_SscGetIpAddress },
            { "CServerSideClient.PrintToConsole", N_SscPrint<&clients::ClientsManager::PrintToConsole> },
            { "CServerSideClient.PrintToChat", N_SscPrint<&clients::ClientsManager::PrintToChat> },
            { "CServerSideClient.PrintToCenter", N_SscPrint<&clients::ClientsManager::PrintToCenter> },
            { "CServerSideClient.PrintToCenterAlert", N_SscPrint<&clients::ClientsManager::PrintToCenterAlert> },
            { "CServerSideClient.PrintToCenterHtml", N_SscPrintToCenterHtml },
            { "CServerSideClient.ExecuteClientCommand", N_SscExecuteClientCommand },
            { "CServerSideClient.ExecuteClientCommandFromServer", N_SscExecuteClientCommandFromServer },
            { "CServerSideClient.FireEventToClient", N_SscFireEventToClient },
            { "CServerSideClient.Disconnect", N_SscDisconnect },
            // The same calls where ISource2ModEvents / ISource2ModConVars have them.
            { "Source2ModEvents.FireEventToClient", N_SscFireEventToClient },
            { "Source2ModConVars.QueryClientConVar", N_SscQueryConVar },
            { "Source2ModConVars.ReplicateConVar", N_SscReplicateConVar },
            { "Source2ModCommands.ExecuteClientCommand", N_SscExecuteClientCommand },
            { "Source2ModCommands.ExecuteClientCommandFromServer", N_SscExecuteClientCommandFromServer },
            { "Source2ModClients.IsConnected", N_IsConnected },
            { "Source2ModClients.IsInGame", N_IsInGame },
            { "Source2ModClients.IsFakeClient", N_IsFakeClient },
            { "Source2ModClients.IsAuthorized", N_IsAuthorized },
            { "Source2ModClients.GetAuthId", N_GetAuthId },
            { "Source2ModClients.GetLatency", N_GetLatency },
            { "Source2ModClients.GetConnectionTime", N_GetConnectionTime },
            { "Source2ModClients.GetClientConVar", N_GetClientConVar },
            { "Source2ModClients.Kick", N_Kick },
            { "Source2ModClients.GetClientCount", N_GetClientCount },
            { "Source2ModClients.ConvertSteamId", N_ConvertSteamId },
            { "Source2ModClients.GetUserId", N_GetUserId },
            { "Source2ModClients.FromUserId", N_FromUserId },
            { "Source2ModClients.FromSteamId", N_FromSteamId },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetClientNatives()
    {
        return g_clientNatives;
    }
}
