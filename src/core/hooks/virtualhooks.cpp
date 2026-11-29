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
#include "core/hooks/virtualhooks.h"
#include "core/game/voice.h"

#include "core/appsystem/appsystem.h"
#include "core/game/clients.h"
#include "core/game/commands.h"
#include "core/game/entities.h"
#include "core/ui/menus.h"
#include "core/runtime/scheduler.h"
#include "core/runtime/crashhandler.h"
#include "core/ui/customhud.h"
#include "core/game/events.h"
#include "core/hooks/dynamichooks.h"
#include "core/hooks/gamehooks.h"
#include "core/game/entities.h"
#include "core/hooks/hooks.h"
#include "core/net/http.h"
#include "core/data/mysql.h"
#include "core/net/net.h"
#include "core/game/networkmessages.h"
#include "core/data/cookies.h"
#include "core/game/permissions.h"
#include "core/plugin.h"
#include "core/plugins/pluginmanager.h"
#include "core/game/scripts.h"
#include "core/data/gameconfig.h"
#include "core/data/coreconfig.h"
#include "core/plugins/pluginapi.h"
#include "core/runtime/shared.h"
#include "core/ui/slotinput.h"
#include "core/game/sounds.h"
#include "core/runtime/fpvprof.h"
#include "core/game/transmit.h"
#include "utils/log.h"
#include "utils/format.h"

#include <dynlibutils/module.hpp>
#include <engine2/igameeventsystem.h>
#include <engine2/inetworkserverservice.h>
#include <engine2/networkgameserverbase.h>
#include <source2mod/sdk/schema/classes/CBaseEntity.h>
#include <source2mod/sdk/schema/classes/CCSCustomHudLayout.h>
#include <source2mod/sdk/schema/classes/CCSGameRulesProxy.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/game/shared/netmessages.h>
#include <source2mod/sdk/schema/enums/ECstrike15UserMessages.h>
#include <source2mod/sdk/schemasystem_helper.h>
#include <source2mod/utils/plat.h>
#include <steam/isteamgameserver.h>

#include <bit>
#include <string>
#include <unordered_set>

namespace virtualhooks
{
    Virtuals virtuals;
    CEntityListener entityListener;

    static std::vector<IGameEvent*> eventStack;

    // Blocked events Source2Mod frees on the next frame. Another framework
    // that blocks the same event frees it itself (CounterStrikeSharp does,
    // right after its own FireEvent hook): its FreeEvent takes the event off
    // this list, so the deferred free does not free it a second time.
    static std::unordered_set<IGameEvent*> pendingEventFrees;

    // The player_chat game event. The game defines it but never fires it;
    // CounterStrikeSharp fires it from its own Host_Say hook. Source2Mod fires
    // it too, once per say / say_team line that Host_Say printed, unless
    // somebody else already did: one frame per say command being dispatched,
    // filled by the PlayerChat point (Host_Say) and by FireEvent, closed when
    // the command's dispatch returns -- after CounterStrikeSharp's Host_Say
    // hook has fired its own.
    struct ChatLine
    {
        bool said = false;          // Host_Say ran for it and no Source2Mod handler blocked it
        bool eventFired = false;    // a player_chat went out meanwhile
        bool hidden = false;        // a silent trigger for no command of ours: Host_Say is skipped
        CEntityInstance* controller = nullptr;
        bool teamOnly = false;
        std::string text;
    };
    static std::vector<ChatLine> chatLines;

    static bool IsSayCommand(const CCommand& args)
    {
        return args.ArgC() > 0 && (V_strcmp(args.Arg(0), "say") == 0 || V_strcmp(args.Arg(0), "say_team") == 0);
    }

    bool IsChatLineHidden()
    {
        return !chatLines.empty() && chatLines.back().hidden;
    }

    void OnPlayerChatSaid(const PlayerChatContext& ctx, bool bBlocked)
    {
        if (chatLines.empty() || bBlocked || !ctx.controller)
            return;

        ChatLine& line = chatLines.back();
        line.said = true;
        line.controller = ctx.controller;
        line.teamOnly = ctx.teamOnly;
        line.text = ctx.message ? ctx.message : "";
    }

    namespace
    {
        // What a pre hook point's answer does to the engine call: Supersede
        // skips it, anything else lets it run.
        KHook::Action PreAction(Action eAction)
        {
            return eAction == Action::Supersede ? KHook::Action::Supersede : KHook::Action::Ignore;
        }

        // The engine dispatches Steam's callbacks every pass of its loop,
        // hibernating or not (Steam's HTTP results arrive there). Beast's
        // results are handed over right after, so they do not wait for a
        // player either.
        KHook::Function<void>* s_hSteamRunCallbacks = nullptr;

        KHook::Return<void> Hook_SteamGameServerRunCallbacks()
        {
            net::RunFrame();
            return { KHook::Action::Ignore };
        }
    }

    Virtuals::Virtuals() :
        KHOOK_NEW(m_hGameFrame, &ISource2Server::GameFrame, this, &Virtuals::Hook_GameFramePre, &Virtuals::Hook_GameFrame),
        KHOOK_NEW(m_hStartupServer, &INetworkServerService::StartupServer, this, &Virtuals::Hook_StartupServerPre, &Virtuals::Hook_StartupServer),
        KHOOK_NEW(m_hDispatchConCommand, &ICvar::DispatchConCommand, this, &Virtuals::Hook_DispatchConCommand, &Virtuals::Hook_DispatchConCommandPost),
        KHOOK_NEW(m_hClientCommand, &ISource2GameClients::ClientCommand, this, &Virtuals::Hook_ClientCommand, nullptr),
        KHOOK_NEW(m_hClientPutInServer, &ISource2GameClients::ClientPutInServer, this, &Virtuals::Hook_ClientPutInServerPre, &Virtuals::Hook_ClientPutInServer),
        KHOOK_NEW(m_hClientVoice, &ISource2GameClients::ClientVoice, this, &Virtuals::Hook_ClientVoicePre, &Virtuals::Hook_ClientVoice),
        KHOOK_NEW(m_hClientSettingsChanged, &ISource2GameClients::ClientSettingsChanged, this, &Virtuals::Hook_ClientSettingsChangedPre, &Virtuals::Hook_ClientSettingsChanged),
        KHOOK_NEW(m_hClientFullyConnect, &ISource2GameClients::ClientFullyConnect, this, &Virtuals::Hook_ClientFullyConnectPre, &Virtuals::Hook_ClientFullyConnect),
        KHOOK_NEW(m_hClientSvcUserMessage, &ISource2GameClients::ClientSvcUserMessage, this, &Virtuals::Hook_ClientSvcUserMessage, nullptr),
        KHOOK_NEW(m_hClientDisconnect, &ISource2GameClients::ClientDisconnect, this, &Virtuals::Hook_ClientDisconnect, &Virtuals::Hook_ClientDisconnectPost),
        KHOOK_NEW(m_hClientConnect, &ISource2GameClients::ClientConnect, this, &Virtuals::Hook_ClientConnect, &Virtuals::Hook_ClientConnectPost),
        KHOOK_NEW(m_hOnClientConnected, &ISource2GameClients::OnClientConnected, this, &Virtuals::Hook_OnClientConnectedPre, &Virtuals::Hook_OnClientConnected),
        KHOOK_NEW(m_hSteamAPIActivated, &ISource2Server::GameServerSteamAPIActivated, this, &Virtuals::Hook_GameServerSteamAPIActivatedPre, &Virtuals::Hook_GameServerSteamAPIActivated),
        KHOOK_NEW(m_hSteamAPIDeactivated, &ISource2Server::GameServerSteamAPIDeactivated, this, &Virtuals::Hook_GameServerSteamAPIDeactivated, &Virtuals::Hook_GameServerSteamAPIDeactivatedPost),
        KHOOK_NEW(m_hServerHibernationUpdate, &ISource2Server::ServerHibernationUpdate, this, &Virtuals::Hook_ServerHibernationUpdatePre, &Virtuals::Hook_ServerHibernationUpdate),
        // PostEventAbstract is overloaded, so the member function pointer has to be disambiguated explicitly.
        KHOOK_NEW(m_hPostEventAbstract, static_cast<void (IGameEventSystem::*)(CSplitScreenSlot, bool, int, const uint64*, NetMessageInfo_t*, const CNetMessage*, unsigned long, NetChannelBufType_t)>(&IGameEventSystem::PostEventAbstract), this, &Virtuals::Hook_PostEventAbstract, nullptr),
        KHOOK_NEW(m_hOnServerGamePostSimulate, &IGameSystem::OnServerGamePostSimulate, this, nullptr, &Virtuals::Hook_OnServerGamePostSimulate),
        KHOOK_NEW(m_hLoadEventsFromFile, &IGameEventManager2::LoadEventsFromFile, this, &Virtuals::Hook_LoadEventsFromFilePre, &Virtuals::Hook_LoadEventsFromFile),
        KHOOK_NEW(m_hFireEvent, &IGameEventManager2::FireEvent, this, &Virtuals::Hook_FireEvent, &Virtuals::Hook_FireEventPost),
        KHOOK_NEW(m_hFreeEvent, &IGameEventManager2::FreeEvent, this, &Virtuals::Hook_FreeEvent, nullptr),
        KHOOK_NEW(m_hSendNetMessage, &CServerSideClientBase::SendNetMessage, this, &Virtuals::Hook_SendNetMessage, nullptr),
        KHOOK_NEW(m_hFilterMessage, &INetworkMessageProcessingPreFilter::FilterMessage, this, &Virtuals::Hook_FilterMessage, nullptr),
        KHOOK_NEW(m_hCheckTransmit, &ISource2GameEntities::CheckTransmit, this, nullptr, &Virtuals::Hook_CheckTransmit)
    {
    }

    // The slot the member function pointer compiled in, checked against
    // gamedata: an entry for this platform wins (it can be fixed without a
    // rebuild), a difference is said out loud, no entry leaves the header's.
    template <typename HOOK>
    static void ResolveIndex(HOOK* pHook, const char* pszName)
    {
        const int index = gameconfig::gameConfig.GetOffset(pszName);

        if (index < 0)
        {
            FP_INFO("No gamedata offset '{}' for this platform; using the interface's index {}", pszName, pHook->GetIndex());
            return;
        }

        if (pHook->GetIndex() != index)
            FP_WARN("Gamedata offset '{}' is {} but the interface header compiled in {}; using gamedata", pszName, index, pHook->GetIndex());

        pHook->Configure(index);
    }

    void Virtuals::InitListeners()
    {
        DynLibUtils::CModule libserver(g_pSource2Server);
        DynLibUtils::CModule libengine(g_pEngineServer);

        ResolveIndex(m_hGameFrame, "ISource2Server::GameFrame");
        ResolveIndex(m_hStartupServer, "INetworkServerService::StartupServer");
        ResolveIndex(m_hDispatchConCommand, "ICvar::DispatchConCommand");
        ResolveIndex(m_hClientCommand, "ISource2GameClients::ClientCommand");
        ResolveIndex(m_hClientPutInServer, "ISource2GameClients::ClientPutInServer");
        ResolveIndex(m_hClientVoice, "ISource2GameClients::ClientVoice");
        ResolveIndex(m_hClientSettingsChanged, "ISource2GameClients::ClientSettingsChanged");
        ResolveIndex(m_hClientFullyConnect, "ISource2GameClients::ClientFullyConnect");
        ResolveIndex(m_hClientSvcUserMessage, "ISource2GameClients::ClientSvcUserMessage");
        ResolveIndex(m_hClientDisconnect, "ISource2GameClients::ClientDisconnect");
        ResolveIndex(m_hClientConnect, "ISource2GameClients::ClientConnect");
        ResolveIndex(m_hOnClientConnected, "ISource2GameClients::OnClientConnected");
        ResolveIndex(m_hSteamAPIActivated, "ISource2Server::GameServerSteamAPIActivated");
        ResolveIndex(m_hSteamAPIDeactivated, "ISource2Server::GameServerSteamAPIDeactivated");
        ResolveIndex(m_hServerHibernationUpdate, "ISource2Server::ServerHibernationUpdate");
        ResolveIndex(m_hPostEventAbstract, "IGameEventSystem::PostEventAbstract");
        ResolveIndex(m_hOnServerGamePostSimulate, "IGameSystem::OnServerGamePostSimulate");
        ResolveIndex(m_hLoadEventsFromFile, "IGameEventManager2::LoadEventsFromFile");
        ResolveIndex(m_hFireEvent, "IGameEventManager2::FireEvent");
        ResolveIndex(m_hFreeEvent, "IGameEventManager2::FreeEvent");
        ResolveIndex(m_hSendNetMessage, "CServerSideClientBase::SendNetMessage");
        ResolveIndex(m_hFilterMessage, "INetworkMessageProcessingPreFilter::FilterMessage");
        ResolveIndex(m_hCheckTransmit, "ISource2GameEntities::CheckTransmit");

        m_hGameFrame->Add(g_pSource2Server);
#ifdef _WIN32
        DynLibUtils::CModule libsteamapi("steam_api64");
#else
        DynLibUtils::CModule libsteamapi("libsteam_api");
#endif
        if (void* pRunCallbacks = libsteamapi.GetFunctionByName("SteamGameServer_RunCallbacks").GetPtr())
        {
            s_hSteamRunCallbacks = new KHook::Function<void>(nullptr, &Hook_SteamGameServerRunCallbacks);
            s_hSteamRunCallbacks->Configure(pRunCallbacks);
        }
        else
            FP_WARN("SteamGameServer_RunCallbacks not found: Beast HTTP results wait for the server to wake up.");
        m_hStartupServer->Add(g_pNetworkServerService);
        m_hDispatchConCommand->Add(g_pCVar);
        gamehooks::gameHooksManager.Install(HookPointId::PlayerChat);
        m_hClientCommand->Add(g_pSource2GameClients);
        m_hClientPutInServer->Add(g_pSource2GameClients);
        m_hClientVoice->Add(g_pSource2GameClients);
        m_hClientSettingsChanged->Add(g_pSource2GameClients);
        m_hClientFullyConnect->Add(g_pSource2GameClients);
        m_hClientSvcUserMessage->Add(g_pSource2GameClients);
        m_hClientDisconnect->Add(g_pSource2GameClients);
        m_hClientConnect->Add(g_pSource2GameClients);
        m_hOnClientConnected->Add(g_pSource2GameClients);
        m_hSteamAPIActivated->Add(g_pSource2Server);
        m_hSteamAPIDeactivated->Add(g_pSource2Server);
        m_hServerHibernationUpdate->Add(g_pSource2Server);
        m_hPostEventAbstract->Add(shared::g_pGameEventSystem);
        m_hCheckTransmit->Add(g_pSource2GameEntities);

        m_pCEntityDebugGameSystemVTable = libserver.GetVirtualTableByName("CEntityDebugGameSystem").GetPtr();
        if (m_pCEntityDebugGameSystemVTable)
            m_hOnServerGamePostSimulate->AddGlobal(reinterpret_cast<IGameSystem*>(&m_pCEntityDebugGameSystemVTable));

        m_pCGameEventManagerVTable = libserver.GetVirtualTableByName("CGameEventManager").GetPtr();
        if (m_pCGameEventManagerVTable)
        {
            m_hLoadEventsFromFile->AddGlobal(reinterpret_cast<IGameEventManager2*>(&m_pCGameEventManagerVTable));
            m_hFireEvent->AddGlobal(reinterpret_cast<IGameEventManager2*>(&m_pCGameEventManagerVTable));
            m_hFreeEvent->AddGlobal(reinterpret_cast<IGameEventManager2*>(&m_pCGameEventManagerVTable));
        }

        m_pCServerSideClientVTable = libengine.GetVirtualTableByName("CServerSideClient").GetPtr();
        if (m_bWantSendNetMessage)
            WantSendNetMessage();

        m_pCServerSideClientPreFilterVTable = libengine.GetVirtualTableByBase("CServerSideClient", "INetworkMessageProcessingPreFilter").GetPtr();
        if (m_pCServerSideClientPreFilterVTable)
            m_hFilterMessage->AddGlobal(reinterpret_cast<INetworkMessageProcessingPreFilter*>(&m_pCServerSideClientPreFilterVTable));
    }

    void Virtuals::WantSendNetMessage()
    {
        m_bWantSendNetMessage = true;
        if (m_bSendNetMessageHooked || !m_hSendNetMessage || !m_pCServerSideClientVTable)
            return;
        m_hSendNetMessage->AddGlobal(reinterpret_cast<CServerSideClientBase*>(&m_pCServerSideClientVTable));
        m_bSendNetMessageHooked = true;
    }

    void Virtuals::DestructListeners()
    {
        // Every pointer can be null: a second call, or an Init that stopped part way.
        if (m_hGameFrame)
            m_hGameFrame->Remove(g_pSource2Server);
        delete s_hSteamRunCallbacks;
        s_hSteamRunCallbacks = nullptr;
        if (m_hStartupServer)
            m_hStartupServer->Remove(g_pNetworkServerService);
        // Already gone when this is the second half of a console "meta unload".
        if (m_hDispatchConCommand)
            m_hDispatchConCommand->Remove(g_pCVar);
        if (m_hClientCommand)
            m_hClientCommand->Remove(g_pSource2GameClients);
        if (m_hClientPutInServer)
            m_hClientPutInServer->Remove(g_pSource2GameClients);
        if (m_hClientVoice)
            m_hClientVoice->Remove(g_pSource2GameClients);
        if (m_hClientSettingsChanged)
            m_hClientSettingsChanged->Remove(g_pSource2GameClients);
        if (m_hClientFullyConnect)
            m_hClientFullyConnect->Remove(g_pSource2GameClients);
        if (m_hClientSvcUserMessage)
            m_hClientSvcUserMessage->Remove(g_pSource2GameClients);
        if (m_hClientDisconnect)
            m_hClientDisconnect->Remove(g_pSource2GameClients);
        if (m_hClientConnect)
            m_hClientConnect->Remove(g_pSource2GameClients);
        if (m_hOnClientConnected)
            m_hOnClientConnected->Remove(g_pSource2GameClients);
        if (m_hSteamAPIActivated)
            m_hSteamAPIActivated->Remove(g_pSource2Server);
        if (m_hSteamAPIDeactivated)
            m_hSteamAPIDeactivated->Remove(g_pSource2Server);
        if (m_hServerHibernationUpdate)
            m_hServerHibernationUpdate->Remove(g_pSource2Server);
        if (m_hPostEventAbstract)
            m_hPostEventAbstract->Remove(shared::g_pGameEventSystem);
        if (m_hCheckTransmit)
            m_hCheckTransmit->Remove(g_pSource2GameEntities);

        if (m_pCEntityDebugGameSystemVTable && m_hOnServerGamePostSimulate)
            m_hOnServerGamePostSimulate->RemoveGlobal(reinterpret_cast<IGameSystem*>(&m_pCEntityDebugGameSystemVTable));

        if (m_pCGameEventManagerVTable)
        {
            if (m_hLoadEventsFromFile)
                m_hLoadEventsFromFile->RemoveGlobal(reinterpret_cast<IGameEventManager2*>(&m_pCGameEventManagerVTable));
            if (m_hFireEvent)
                m_hFireEvent->RemoveGlobal(reinterpret_cast<IGameEventManager2*>(&m_pCGameEventManagerVTable));
            if (m_hFreeEvent)
                m_hFreeEvent->RemoveGlobal(reinterpret_cast<IGameEventManager2*>(&m_pCGameEventManagerVTable));
        }

        if (m_bSendNetMessageHooked && m_hSendNetMessage)
            m_hSendNetMessage->RemoveGlobal(reinterpret_cast<CServerSideClientBase*>(&m_pCServerSideClientVTable));
        m_bSendNetMessageHooked = false;
        if (m_pCServerSideClientPreFilterVTable && m_hFilterMessage)
            m_hFilterMessage->RemoveGlobal(reinterpret_cast<INetworkMessageProcessingPreFilter*>(&m_pCServerSideClientPreFilterVTable));

        delete m_hGameFrame;
        delete m_hStartupServer;
        delete m_hDispatchConCommand;
        delete m_hClientCommand;
        delete m_hClientPutInServer;
        delete m_hClientVoice;
        delete m_hClientSettingsChanged;
        delete m_hClientFullyConnect;
        delete m_hClientSvcUserMessage;
        delete m_hClientDisconnect;
        delete m_hClientConnect;
        delete m_hOnClientConnected;
        delete m_hSteamAPIActivated;
        delete m_hSteamAPIDeactivated;
        delete m_hServerHibernationUpdate;
        delete m_hPostEventAbstract;
        delete m_hOnServerGamePostSimulate;
        delete m_hLoadEventsFromFile;
        delete m_hFireEvent;
        delete m_hFreeEvent;
        delete m_hSendNetMessage;
        delete m_hFilterMessage;
        delete m_hCheckTransmit;

        m_hGameFrame = nullptr;
        m_hStartupServer = nullptr;
        m_hDispatchConCommand = nullptr;
        m_hClientCommand = nullptr;
        m_hClientPutInServer = nullptr;
        m_hClientVoice = nullptr;
        m_hClientSettingsChanged = nullptr;
        m_hClientFullyConnect = nullptr;
        m_hClientSvcUserMessage = nullptr;
        m_hClientDisconnect = nullptr;
        m_hClientConnect = nullptr;
        m_hOnClientConnected = nullptr;
        m_hSteamAPIActivated = nullptr;
        m_hSteamAPIDeactivated = nullptr;
        m_hServerHibernationUpdate = nullptr;
        m_hPostEventAbstract = nullptr;
        m_hOnServerGamePostSimulate = nullptr;
        m_hLoadEventsFromFile = nullptr;
        m_hFireEvent = nullptr;
        m_hFreeEvent = nullptr;
        m_hSendNetMessage = nullptr;
        m_hFilterMessage = nullptr;
        m_hCheckTransmit = nullptr;

        m_pCEntityDebugGameSystemVTable = nullptr;
        m_pCGameEventManagerVTable = nullptr;
        m_pCServerSideClientVTable = nullptr;
        m_pCServerSideClientPreFilterVTable = nullptr;
    }

    // Before the game's frame: the menu-key fakes leave m_hMyWeapons, so no
    // game code ever sees them (slotinput.cpp).
    KHook::Return<void> Virtuals::Hook_GameFramePre(ISource2Server* pThis, bool bSimulating, bool bFirstTick, bool bLastTick)
    {
        slotinput::Eject();

        GameFrameContext ctx{ bSimulating, bFirstTick, bLastTick };
        return { PreAction(hooks::hooksManager.Dispatch(HookPointId::GameFrame, ctx, false)) };
    }

    KHook::Return<void> Virtuals::Hook_GameFrame(ISource2Server* pThis, bool bSimulating, bool bFirstTick, bool bLastTick)
    {
        FP_VPROF("Source2Mod::GameFrame");

        if (pluginApi.GetGlobalVars())
            g_bHasTicked = true;

        // The snapshots can be built inside the frame: the fakes would still be
        // in m_hMyWeapons for menu keys, timers and post handlers, and a weapon
        // given there found its slot taken by one (slotinput.cpp).
        slotinput::Eject();

        appsystem::GameFrame(bSimulating);

        {
            GameFrameContext ctx{ bSimulating, bFirstTick, bLastTick };
            hooks::hooksManager.Dispatch(HookPointId::GameFrame, ctx, true);
        }

        // Function-point detours that lost their last handler come out here,
        // outside their own dispatch. Plugin unloads never run from here: see
        // PluginManager::RequestUnload.
        appsystem::GameFramePost();

        if (m_bSelfUnloadPending)
        {
            m_bSelfUnloadPending = false;

            // The one hook the coming "meta unload" travels through: deleting
            // it from inside that call would wait for the call to return.
            // Here it is another function's dispatch, so this is a plain
            // synchronous removal, and the re-issued command then reaches
            // metamod with no hook of ours on the stack.
            if (m_hDispatchConCommand)
                m_hDispatchConCommand->Remove(g_pCVar);
            delete m_hDispatchConCommand;
            m_hDispatchConCommand = nullptr;

            char cmd[64];
            utils::Format(cmd, sizeof(cmd), "meta unload %d\n", g_PLID);
            g_pEngineServer->ServerCommand(cmd);
        }

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_StartupServer(INetworkServerService* pThis, const GameSessionConfiguration_t& config, ISource2WorldSession* pWorldSession, const char* pszMapName)
    {
        FP_VPROF("Source2Mod::StartupServer");

        crashhandler::OnStartupServer(pszMapName);

        // Re-read every time rather than once: the engine can hand out a new
        // entity system for the next map, and CS2Fixes refreshes it on every
        // StartupServer for the same reason. Keeping the first one would mean
        // a stale pointer and listeners attached to a system nothing uses.
        // The pointer itself is PluginApi::GetEntitySystem()'s; this only
        // remembers which system the listener went onto.
        static CGameEntitySystem* s_pListenedEntitySystem = nullptr;
        CGameEntitySystem* pEntitySystem = pluginApi.GetEntitySystem();

        if (pEntitySystem && pEntitySystem != s_pListenedEntitySystem)
        {
            s_pListenedEntitySystem = pEntitySystem;
            pEntitySystem->AddListenerEntity(&entityListener);
        }

        if (g_bHasTicked)
        {
            scheduler::RemoveMapChangeTimers();
        }

        g_bHasTicked = false;

        StartupServerContext ctx{ &config, pWorldSession, pszMapName };
        hooks::hooksManager.Dispatch(HookPointId::StartupServer, ctx, true);

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_StartupServerPre(INetworkServerService* pThis, const GameSessionConfiguration_t& config, ISource2WorldSession* pWorldSession, const char* pszMapName)
    {
        StartupServerContext ctx{ &config, pWorldSession, pszMapName };
        return { PreAction(hooks::hooksManager.Dispatch(HookPointId::StartupServer, ctx, false)) };
    }

    KHook::Return<void> Virtuals::Hook_ClientPutInServer(ISource2GameClients* pThis, CPlayerSlot slot, const char* pszName, ClientPutInServerType_t eType, uint64 uXuid)
    {
        FP_VPROF("Source2Mod::ClientPutInServer");

        // First: a plugin's OnClientPutInServer may already check permissions.
        appsystem::ClientPutInServer(slot, eType, uXuid);

        ClientPutInServerContext ctx{ slot, pszName, eType, uXuid };
        hooks::hooksManager.Dispatch(HookPointId::ClientPutInServer, ctx, true);

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_ClientPutInServerPre(ISource2GameClients* pThis, CPlayerSlot slot, const char* pszName, ClientPutInServerType_t eType, uint64 uXuid)
    {
        ClientPutInServerContext ctx{ slot, pszName, eType, uXuid };
        return { PreAction(hooks::hooksManager.Dispatch(HookPointId::ClientPutInServer, ctx, false)) };
    }

    KHook::Return<void> Virtuals::Hook_ClientVoice(ISource2GameClients* pThis, CPlayerSlot slot)
    {
        FP_VPROF("Source2Mod::ClientVoice");

        ClientSlotContext ctx{ slot };
        hooks::hooksManager.Dispatch(HookPointId::ClientVoice, ctx, true);

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_ClientVoicePre(ISource2GameClients* pThis, CPlayerSlot slot)
    {
        ClientSlotContext ctx{ slot };
        return { PreAction(hooks::hooksManager.Dispatch(HookPointId::ClientVoice, ctx, false)) };
    }

    KHook::Return<void> Virtuals::Hook_ClientSettingsChanged(ISource2GameClients* pThis, CPlayerSlot slot)
    {
        FP_VPROF("Source2Mod::ClientSettingsChanged");

        ClientSlotContext ctx{ slot };
        hooks::hooksManager.Dispatch(HookPointId::ClientSettingsChanged, ctx, true);

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_ClientSettingsChangedPre(ISource2GameClients* pThis, CPlayerSlot slot)
    {
        ClientSlotContext ctx{ slot };
        return { PreAction(hooks::hooksManager.Dispatch(HookPointId::ClientSettingsChanged, ctx, false)) };
    }

    KHook::Return<void> Virtuals::Hook_ClientFullyConnect(ISource2GameClients* pThis, CPlayerSlot slot)
    {
        FP_VPROF("Source2Mod::ClientFullyConnect");

        ClientSlotContext ctx{ slot };
        hooks::hooksManager.Dispatch(HookPointId::ClientFullyConnect, ctx, true);

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_ClientFullyConnectPre(ISource2GameClients* pThis, CPlayerSlot slot)
    {
        ClientSlotContext ctx{ slot };
        return { PreAction(hooks::hooksManager.Dispatch(HookPointId::ClientFullyConnect, ctx, false)) };
    }

    KHook::Return<void> Virtuals::Hook_DispatchConCommand(ICvar* pThis, ConCommandRef cmd, const CCommandContext& ctx, const CCommand& args)
    {
        slotinput::Eject();

        // Closed in Hook_DispatchConCommandPost, which runs whatever this returns.
        if (IsSayCommand(args))
            chatLines.emplace_back();

        // "meta unload <this plugin>": metamod would call Unload() from inside
        // this very dispatch, and Unload() deleting this hook would then wait
        // for the dispatch to return -- a deadlock the watchdog ends. So the
        // command stops here and is re-issued from the next GameFrame, once
        // this hook is gone (see Hook_GameFrame).
        if (args.ArgC() >= 3 && !V_stricmp(args.Arg(0), "meta") && !V_stricmp(args.Arg(1), "unload") && atoi(args.Arg(2)) == g_PLID)
        {
            if (!m_bSelfUnloadPending)
                FP_INFO("Unloading at the end of the frame (a console unload arrives through a hook of Source2Mod's own)");

            m_bSelfUnloadPending = true;
            return { KHook::Action::Supersede };
        }

        FP_VPROF("Source2Mod::DispatchConCommand");

        if (args.ArgC() >= 2)
        {
            const char* cmdName = args.Arg(0);
            const char* msg = args.Arg(1);

            if (V_strcmp(cmdName, "say") == 0 || V_strcmp(cmdName, "say_team") == 0)
            {
                std::string message = msg;

                if (message.size() >= 2 && message.front() == '"' && message.back() == '"')
                    message = message.substr(1, message.size() - 2);

                std::string prefix;

                bool isPublic =
                    coreconfig::coreConfig.IsPublicChatTrigger(message, prefix);

                bool isSilent =
                    coreconfig::coreConfig.IsSilentChatTrigger(message, prefix);

                std::string cleaned;
                CCommand parsed;
                if (isPublic || isSilent)
                {
                    cleaned = message.substr(prefix.size());
                    parsed.Tokenize(cleaned.c_str());
                }

                // A silent trigger for a command that is not ours goes on as an
                // ordinary say -- the say listeners and the game's say see it, and so
                // do other Host_Say hooks, where CounterStrikeSharp runs its "/x"
                // commands -- but Host_Say itself is skipped, so it never shows
                // (see IsChatLineHidden).
                if (isSilent && !isPublic && (parsed.ArgC() == 0 || !commands::HasChatCommand(parsed.Arg(0))))
                {
                    if (!chatLines.empty())
                        chatLines.back().hidden = true;

                    isSilent = false;
                }

                if (isPublic || isSilent)
                {
                    if (parsed.ArgC() > 0)
                    {
                        // Where a reply to it goes: back to chat.
                        const Source2ModCommandSource source = isSilent ? Source2ModCommandSource::SilentChat : Source2ModCommandSource::Chat;

                        Action r = commands::DispatchConsoleListener(ctx, parsed, false, source);

                        if (r != Action::Supersede)
                            commands::DispatchConsoleListener(ctx, parsed, true, source);

                        if (r == Action::Supersede)
                            return { KHook::Action::Supersede };
                    }

                    if (isSilent)
                        return { KHook::Action::Supersede };

                    // A public trigger shows in chat: it goes on as an ordinary say
                    // too, so the say listeners see it, as SourceMod's do.
                }
            }
        }

        Action result = commands::DispatchConsoleListener(ctx, args, false);

        // Override still runs the original, so post listeners fire for it too.
        if (result == Action::Supersede)
            return { result };

        commands::DispatchConsoleListener(ctx, args, true);

        return { result };
    }

    KHook::Return<void> Virtuals::Hook_DispatchConCommandPost(ICvar* pThis, ConCommandRef cmd, const CCommandContext& ctx, const CCommand& args)
    {
        if (!IsSayCommand(args) || chatLines.empty())
            return { KHook::Action::Ignore };

        const ChatLine line = std::move(chatLines.back());
        chatLines.pop_back();

        if (!line.said || line.eventFired || !shared::g_pGameEventManager)
            return { KHook::Action::Ignore };

        // The fields CounterStrikeSharp sets (the game's own definition).
        if (IGameEvent* event = shared::g_pGameEventManager->CreateEvent("player_chat", true))
        {
            event->SetBool("teamonly", line.teamOnly);
            event->SetInt("userid", line.controller->GetEntityIndex().Get() - 1);
            event->SetString("text", line.text.c_str());
            shared::g_pGameEventManager->FireEvent(event, false);
        }

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_ClientCommand(ISource2GameClients* pThis, CPlayerSlot slot, const CCommand& args)
    {
        FP_VPROF("Source2Mod::ClientCommand");

        voice::voiceManager.OnClientCommand(slot, args);
        slotinput::Eject();

        if (slot != -1 && !V_strncmp(args.Arg(0), "jointeam", 8))
        {
            CCommandContext ctx(CT_NO_TARGET, slot);
            Action result = commands::DispatchConsoleListener(ctx, args, false);
            if (result == Action::Supersede)
                return { result };

            commands::DispatchConsoleListener(ctx, args, true);
        }

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_ClientSvcUserMessage(ISource2GameClients* pThis, CPlayerSlot slot, int iType, uint32 uSize, const void* pBuffer)
    {
        FP_VPROF("Source2Mod::ClientSvcUserMessage");

        if (iType != static_cast<int>(ECstrike15UserMessages::CS_UM_CustomHudClicked))
            return { KHook::Action::Ignore };

        if (auto* pController = CCSPlayerController::FromSlot(slot))
            customhud::customHudManager.HandleClick(pController, pBuffer, uSize);

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_GameServerSteamAPIActivated(ISource2Server* pThis)
    {
        FP_VPROF("Source2Mod::GameServerSteamAPIActivated");

        appsystem::SteamAPIActivated();

        EmptyContext ctx;
        hooks::hooksManager.Dispatch(HookPointId::GameServerSteamAPIActivated, ctx, true);

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_GameServerSteamAPIActivatedPre(ISource2Server* pThis)
    {
        EmptyContext ctx;
        return { PreAction(hooks::hooksManager.Dispatch(HookPointId::GameServerSteamAPIActivated, ctx, false)) };
    }

    KHook::Return<void> Virtuals::Hook_GameServerSteamAPIDeactivated(ISource2Server* pThis)
    {
        FP_VPROF("Source2Mod::GameServerSteamAPIDeactivated");

        appsystem::SteamAPIDeactivated();

        EmptyContext ctx;
        return { PreAction(hooks::hooksManager.Dispatch(HookPointId::GameServerSteamAPIDeactivated, ctx, false)) };
    }

    KHook::Return<void> Virtuals::Hook_GameServerSteamAPIDeactivatedPost(ISource2Server* pThis)
    {
        EmptyContext ctx;
        hooks::hooksManager.Dispatch(HookPointId::GameServerSteamAPIDeactivated, ctx, true);
        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_ServerHibernationUpdatePre(ISource2Server* pThis, bool bHibernating)
    {
        ServerHibernationContext ctx{ bHibernating };
        return { PreAction(hooks::hooksManager.Dispatch(HookPointId::ServerHibernationUpdate, ctx, false)) };
    }

    KHook::Return<void> Virtuals::Hook_ServerHibernationUpdate(ISource2Server* pThis, bool bHibernating)
    {
        ServerHibernationContext ctx{ bHibernating };
        hooks::hooksManager.Dispatch(HookPointId::ServerHibernationUpdate, ctx, true);
        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_PostEventAbstract(IGameEventSystem* pThis, CSplitScreenSlot nSlot, bool bLocalOnly, int iClientCount, const uint64* clients, NetMessageInfo_t* pEvent, const CNetMessage* pData, unsigned long uSize, NetChannelBufType_t eBufType)
    {
        FP_VPROF("Source2Mod::PostEventAbstract");

        if (!pEvent || !pData)
            return { KHook::Action::Ignore };

        NetMessageInfo_t* pInfo = pEvent;
        if (!pInfo)
            return { KHook::Action::Ignore };

        uint64_t* pClients = const_cast<uint64_t*>(reinterpret_cast<const uint64_t*>(clients));

        // A sound the game is starting goes to the sound hooks first, decoded;
        // what they leave of it is what the net-message hooks then see.
        if (pInfo->m_MessageId == sounds::GE_SosStartSoundEvent)
        {
            Action soundResult = sounds::soundsManager.DispatchSoundHook(pClients, const_cast<CNetMessage*>(pData));
            if (soundResult == Action::Supersede)
                return { soundResult };
        }

        Action result = networkmessages::DispatchServerHook(pClients, pInfo->m_MessageId, const_cast<CNetMessage*>(pData));

        return { result };
    }

    KHook::Return<bool> Virtuals::Hook_ClientConnect(ISource2GameClients* pThis, CPlayerSlot slot, const char* pszName, uint64 uXuid, const char* pszNetworkID, bool bUnk1, CBufferString* pRejectReason)
    {
        FP_VPROF("Source2Mod::ClientConnect");

        // A handler that refuses (result false, Supersede) has written the
        // reason; the engine never sees the connection.
        ClientConnectContext ctx{ slot, pszName, uXuid, pszNetworkID, bUnk1, pRejectReason, true };
        const Action action = hooks::hooksManager.Dispatch(HookPointId::ClientConnect, ctx, false);
        if (action == Action::Ignore)
            return { KHook::Action::Ignore, true };
        return { action, ctx.result };
    }

    KHook::Return<bool> Virtuals::Hook_ClientConnectPost(ISource2GameClients* pThis, CPlayerSlot slot, const char* pszName, uint64 uXuid, const char* pszNetworkID, bool bUnk1, CBufferString* pRejectReason)
    {
        bool original = true;
        if (auto* value = static_cast<bool*>(KHook::GetOriginalValuePtr()))
            original = *value;
        ClientConnectContext ctx{ slot, pszName, uXuid, pszNetworkID, bUnk1, pRejectReason, original };
        const Action action = hooks::hooksManager.Dispatch(HookPointId::ClientConnect, ctx, true);
        if (action == Action::Ignore)
            return { KHook::Action::Ignore, original };
        return { KHook::Action::Override, ctx.result };
    }

    KHook::Return<void> Virtuals::Hook_OnClientConnected(ISource2GameClients* pThis, CPlayerSlot slot, const char* pszName, uint64 uXuid, const char* pszNetworkID, const char* pszAddress, bool bFakePlayer)
    {
        FP_VPROF("Source2Mod::OnClientConnected");

        ClientConnectedContext ctx{ slot, pszName, uXuid, pszNetworkID, pszAddress, bFakePlayer };
        hooks::hooksManager.Dispatch(HookPointId::ClientConnected, ctx, true);

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_OnClientConnectedPre(ISource2GameClients* pThis, CPlayerSlot slot, const char* pszName, uint64 uXuid, const char* pszNetworkID, const char* pszAddress, bool bFakePlayer)
    {
        ClientConnectedContext ctx{ slot, pszName, uXuid, pszNetworkID, pszAddress, bFakePlayer };
        return { PreAction(hooks::hooksManager.Dispatch(HookPointId::ClientConnected, ctx, false)) };
    }

    KHook::Return<void> Virtuals::Hook_ClientDisconnect(ISource2GameClients* pThis, CPlayerSlot slot, ENetworkDisconnectionReason eReason, const char* pszName, uint64 uXuid, const char* pszNetworkID)
    {
        FP_VPROF("Source2Mod::ClientDisconnect");

        // Pre: the plugins see the player while everything is still there.
        ClientDisconnectContext ctx{ slot, eReason, pszName, uXuid, pszNetworkID };
        return { PreAction(hooks::hooksManager.Dispatch(HookPointId::ClientDisconnect, ctx, false)) };
    }

    KHook::Return<void> Virtuals::Hook_ClientDisconnectPost(ISource2GameClients* pThis, CPlayerSlot slot, ENetworkDisconnectionReason eReason, const char* pszName, uint64 uXuid, const char* pszNetworkID)
    {
        FP_VPROF("Source2Mod::ClientDisconnectPost");

        appsystem::ClientDisconnect(slot);

        {
            ClientDisconnectContext ctx{ slot, eReason, pszName, uXuid, pszNetworkID };
            hooks::hooksManager.Dispatch(HookPointId::ClientDisconnect, ctx, true);
        }

        // After the plugins: theirs is the last look at who the player was.
        appsystem::ClientDisconnectPost(slot);

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_CheckTransmit(ISource2GameEntities* pThis, CCheckTransmitInfo** ppInfoList, int iInfoCount, CBitVec<16384>& unionTransmitEdicts, CBitVec<16384>& unionTransmitEdicts2, const Entity2Networkable_t** ppNetworkables, const uint16* pEntityIndicies, int iEntities)
    {
        FP_VPROF("Source2Mod::CheckTransmit");

        // The menu-key fakes go into m_hMyWeapons for this pack only, and stay
        // off every wire but their owner's. Blocked after the plugins' listeners:
        // one hiding a pawn with all it holds also marks the pawn's fakes dormant
        // for viewers whose client never had them, and only this undoes that.
        slotinput::Inject();

        transmit::transmitManager.OnCheckTransmit(ppInfoList, iInfoCount, pEntityIndicies, iEntities);

        for (int i = 0; i < iInfoCount; i++)
            slotinput::BlockForViewer(reinterpret_cast<CCheckTransmitInfo*>(ppInfoList[i]));

        const uint32* a = unionTransmitEdicts.Base();
        const uint32* b = unionTransmitEdicts2.Base();
        const int words = unionTransmitEdicts.GetNumDWords();

        // What can be in this tick's snapshot: in a union (the game ORs every
        // transmit set into the first, every out-of-PVS set into the second)
        // and among the networkables the engine handed in. The game's
        // CheckTransmit also marks entities by handle (a pawn's weapons and
        // children), which can be one the engine left out of the list -- one
        // being deleted, say -- and so never packed.
        static CBitVec<16384> s_listed;
        s_listed.ClearAll();
        for (int i = 0; i < iEntities; i++)
            s_listed.Set(pEntityIndicies[i]);
        const uint32* listed = s_listed.Base();

        // An entity the client does not have yet, in its transmit or out-of-PVS
        // set, is created from the snapshot (EnterPVS / OutOfPVSCreate in
        // WriteDeltaEntities / WriteOOPVSDeltaEntities, libengine2); one missing
        // from it is "WriteEnterPVS: GetEntServerClass failed" (FATAL ERROR).
        // The dont-transmit set holds the dormant entities, which are in no
        // union: the game fills it with the listed ones it does not transmit,
        // so only BlockTransmit() can put an unlisted one there. Silent: the
        // menu-key fakes (weapon_knife) hit this all the time, and dropping is
        // all there is to do.
        auto dropUnpacked = [&](CBitVec<MAX_EDICTS>* pSet, bool bInUnion) {
            if (!pSet || pSet->GetNumDWords() != words)
                return;

            uint32* bits = pSet->Base();
            for (int w = 0; w < words; w++)
                bits[w] &= bInUnion ? ((a[w] | b[w]) & listed[w]) : listed[w];
        };

        for (int i = 0; i < iInfoCount; i++)
        {
            auto* info = reinterpret_cast<CCheckTransmitInfo*>(ppInfoList[i]);
            if (!info)
                continue;

            dropUnpacked(info->m_pTransmitEntity, true);
            dropUnpacked(info->m_pTransmitOutOfPVS, true);
            dropUnpacked(info->m_pNonTransmitEntity, false);
        }

        return { KHook::Action::Ignore };
    }

    KHook::Return<void> Virtuals::Hook_OnServerGamePostSimulate(IGameSystem* pThis, const EventServerGamePostSimulate_t* const pMsg)
    {
        FP_VPROF("Source2Mod::OnServerGamePostSimulate");

        appsystem::PostSimulate();
        return { KHook::Action::Ignore };
    }

    KHook::Return<int> Virtuals::Hook_LoadEventsFromFile(IGameEventManager2* pThis, const char* pszFilename, bool bSearchAll)
    {
        FP_VPROF("Source2Mod::LoadEventsFromFile");

        if (!shared::g_pGameEventManager)
            shared::g_pGameEventManager = pThis;

        // After every file, not once: a file defines its events again, and an
        // event defined again starts with no listeners. core.gameevents,
        // game.gameevents and mod.gameevents load one after the other, so the
        // listener added after the first was gone from round_poststart and
        // most others -- and the game does not even create an event nobody
        // listens to (CreateEvent without bForce returns null).
        events::InitEvents();

        LoadEventsFromFileContext ctx{ pThis, pszFilename, bSearchAll };
        hooks::hooksManager.Dispatch(HookPointId::LoadEventsFromFile, ctx, true);

        return { KHook::Action::Ignore, 0 };
    }

    KHook::Return<int> Virtuals::Hook_LoadEventsFromFilePre(IGameEventManager2* pThis, const char* pszFilename, bool bSearchAll)
    {
        LoadEventsFromFileContext ctx{ pThis, pszFilename, bSearchAll };
        const Action action = hooks::hooksManager.Dispatch(HookPointId::LoadEventsFromFile, ctx, false);
        return { action == Action::Supersede ? KHook::Action::Supersede : KHook::Action::Ignore, 0 };
    }

    KHook::Return<bool> Virtuals::Hook_FireEvent(IGameEventManager2* pThis, IGameEvent* pEvent, bool bDontBroadcast)
    {
        FP_VPROF("Source2Mod::FireEvent");

        if (!pEvent)
            return { KHook::Action::Ignore, false };

        // LoadEventsFromFile is where the manager normally comes from, but it
        // has already run when Source2Mod is loaded after the game's event
        // files were read. The hooked instance is the same object.
        if (!shared::g_pGameEventManager)
        {
            shared::g_pGameEventManager = pThis;
            events::InitEvents();
        }

        // Somebody fired player_chat for the say line being dispatched (see chatLines).
        if (!chatLines.empty() && V_strcmp(pEvent->GetName(), "player_chat") == 0)
            chatLines.back().eventFired = true;

        // Around the round restart's map cleanup, before any plugin can block
        // the event: the menu-key fakes are owned, or the cleanup deletes them.
        if (V_strcmp(pEvent->GetName(), "round_prestart") == 0)
            slotinput::OnRoundPreStart();
        else if (V_strcmp(pEvent->GetName(), "round_poststart") == 0)
            slotinput::OnRoundPostStart();

        bool localDontBroadcast = bDontBroadcast;
        if (!events::DispatchGameEvent(pEvent, false, localDontBroadcast))
        {
            // FireEvent owns the event and frees it; skipping the original
            // means we have to -- but not here: KHook still runs every other
            // plugin's FireEvent hook with this pointer (MultiAddonManager's
            // pre hook crashed on the freed vtable). Free it next frame, once
            // the whole chain is done. KHook still runs the post callback, so
            // push an empty slot to keep eventStack paired with nested events.
            // Another hook that blocks it too may free it first (see
            // pendingEventFrees): then it is gone from the list and stays
            // alone here.
            pendingEventFrees.insert(pEvent);
            scheduler::schedulerManager.NextFrame(0, std::function<void()>([pEvent]() {
                if (pendingEventFrees.erase(pEvent) && shared::g_pGameEventManager)
                    shared::g_pGameEventManager->FreeEvent(pEvent);
            }));
            eventStack.push_back(nullptr);
            return { KHook::Action::Supersede, false };
        }

        eventStack.push_back(shared::g_pGameEventManager->DuplicateEvent(pEvent));

        if (localDontBroadcast != bDontBroadcast)
        {
            // A listener changed the broadcast flag: carry on down the chain
            // with the new one. Unlike CallOriginal this keeps the original
            // skipped when an earlier hook superseded it (and freed the event),
            // the hooks after this one see the new flag, and the post hooks --
            // ours included, which pops eventStack -- run inside the recall.
            return KHook::Recall(&IGameEventManager2::FireEvent, KHook::Return<bool>{ KHook::Action::Ignore, true }, pThis, pEvent, localDontBroadcast);
        }

        return { KHook::Action::Ignore, true };
    }

    KHook::Return<bool> Virtuals::Hook_FireEventPost(IGameEventManager2* pThis, IGameEvent* pEvent, bool bDontBroadcast)
    {
        FP_VPROF("Source2Mod::FireEventPost");

        if (!pEvent)
            return { KHook::Action::Ignore, false };

        if (!eventStack.empty())
        {
            IGameEvent* copy = eventStack.back();
            eventStack.pop_back();

            if (copy)
            {
                bool dummy = bDontBroadcast;
                events::DispatchGameEvent(copy, true, dummy);
                shared::g_pGameEventManager->FreeEvent(copy);
            }
        }

        return { KHook::Action::Ignore, true };
    }

    KHook::Return<void> Virtuals::Hook_FreeEvent(IGameEventManager2* pThis, IGameEvent* pEvent)
    {
        // Somebody else frees an event Source2Mod blocked: theirs is the one
        // free, the deferred one is dropped.
        if (!pendingEventFrees.empty())
            pendingEventFrees.erase(pEvent);

        return { KHook::Action::Ignore };
    }

    KHook::Return<bool> Virtuals::Hook_FilterMessage(INetworkMessageProcessingPreFilter* pThis, const CNetMessage* pData, INetChannel* pChannel)
    {
        FP_VPROF("Source2Mod::FilterMessage");

        // pThis is the client's pre-filter subobject, not the whole client;
        // static_cast steps back to the CServerSideClientBase around it.
        if (!pThis || !pData)
            return { KHook::Action::Ignore, true };

        NetMessageInfo_t* pNetMsg = pData->GetNetMessage();
        if (!pNetMsg)
            return { KHook::Action::Ignore, true };

        NetMessageInfo_t* pInfo = pNetMsg;
        if (!pInfo)
            return { KHook::Action::Ignore, true };

        const CPlayerSlot slot = static_cast<CServerSideClientBase*>(pThis)->m_nClientSlot;

        // Ahead of the plugins' hooks, so one that supersedes the message
        // cannot make QueryClientConVar's answer go missing.
        if (pInfo->m_MessageId == CCLCMsg_RespondCvarValue_t::kMsgId)
            clients::clientsManager.OnRespondCvarValue(slot, *pData->ToPB<CCLCMsg_RespondCvarValue>());

        const Action action = networkmessages::DispatchClientHook(slot, pInfo->m_MessageId, const_cast<CNetMessage*>(pData));

        return { action, true };
    }

    KHook::Return<bool> Virtuals::Hook_SendNetMessage(CServerSideClientBase* pThis, const CNetMessage* pData, NetChannelBufType_t eBufType)
    {
        FP_VPROF("Source2Mod::SendNetMessage");

        if (!pThis || !pData)
            return { KHook::Action::Ignore, true };

        NetMessageInfo_t* pNetMsg = pData->GetNetMessage();
        if (!pNetMsg)
            return { KHook::Action::Ignore, true };

        NetMessageInfo_t* pInfo = pNetMsg;
        if (!pInfo)
            return { KHook::Action::Ignore, true };

        Action result = networkmessages::DispatchServerInternalHook(pThis->m_nClientSlot, pInfo->m_MessageId, const_cast<CNetMessage*>(pData));

        return { result, true };
    }

    void CEntityListener::OnEntitySpawned(CEntityInstance* pEntity)
    {
        entities::entitiesManager.NotifySpawned(pEntity);
    }

    void CEntityListener::OnEntityCreated(CEntityInstance* pEntity)
    {
        FP_VPROF("Source2Mod::OnEntityCreated");

        if (!V_strcmp("cs_gamerules", pEntity->GetClassname()))
            shared::g_pGameRules = static_cast<CCSGameRulesProxy*>(pEntity)->m_pGameRules;

        entities::entitiesManager.NotifyCreated(pEntity);
    }

    void CEntityListener::OnEntityDeleted(CEntityInstance* pEntity)
    {
        FP_VPROF("Source2Mod::OnEntityDeleted");

        // The plugins first, while the entity is whole; then the core forgets it.
        entities::entitiesManager.NotifyDeleted(pEntity);
        hooks::ForgetInstance(pEntity);

        appsystem::EntityDeleted(pEntity);
    }

    void CEntityListener::OnEntityParentChanged(CEntityInstance* pEntity, CEntityInstance* pNewParent)
    {
        entities::entitiesManager.NotifyParentChanged(pEntity, pNewParent);
    }
}
