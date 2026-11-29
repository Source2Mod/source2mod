/**
 * vim: set ts=4 sw=4 tw=99 noet:
 * =============================================================================
 * Source2Mod
 * =============================================================================
 *
 * The core's SourcePawn natives. Names, parameters and behaviour are
 * SourceMod's (AlliedModders LLC) as its includes declare them; what is behind
 * them is Source2Mod's commands, events, scheduler and player access. Clients
 * are SourceMod's 1-based indices: client = player slot + 1, 0 = the server.
 *
 * Project: Source2Mod
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/game/commands.h"
#include "core/game/events.h"
#include "core/plugins/pluginmanager.h"
#include "core/runtime/scheduler.h"
#include "core/game/translations.h"
#include "core/runtime/shared.h"
#include "utils/log.h"
#include "utils/format.h"

#include <source2mod/sdk/schema/classes/CCSPlayerController.h>

#include <base-runtime.h>
#include <engine2/networkgameserverbase.h>
#include <interfaces/interfaces.h>
#include <networksystem/inetworksystem.h>
#include <sp_callable.h>
#include <localize/ilocalize.h>
#include <tier0/icommandline.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <tuple>
#include <vector>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {
        // ---- helpers ------------------------------------------------------------

        ScriptPlugin* Plugin(IPluginContext* pCtx)
        {
            return ScriptPlugin::FromContext(pCtx);
        }

        const char* Str(IPluginContext* pCtx, cell_t iAddr)
        {
            char* s = nullptr;
            if (pCtx->LocalToString(iAddr, &s) != SP_ERROR_NONE || !s)
                return "";
            return s;
        }

        CCSPlayerController* Controller(int iClient)
        {
            if (iClient < 1 || iClient > shared::MaxClients())
                return nullptr;
            return CCSPlayerController::FromSlot(iClient - 1);
        }

        bool IsConnected(CCSPlayerController* pPlayer)
        {
            if (!pPlayer)
                return false;
            const PlayerConnectedState state = pPlayer->m_iConnected();
            return state == PlayerConnectedState::Connected || state == PlayerConnectedState::Connecting
                || state == PlayerConnectedState::Reconnecting;
        }

        bool IsInGame(CCSPlayerController* pPlayer)
        {
            return pPlayer && pPlayer->m_iConnected() == PlayerConnectedState::Connected;
        }

        // Natives that take a client check it the way SourceMod does.
        CCSPlayerController* CheckClient(IPluginContext* pCtx, int iClient, bool bInGame)
        {
            CCSPlayerController* player = Controller(iClient);
            if (!player || !IsConnected(player))
            {
                pCtx->ReportError("Client index %d is invalid", iClient);
                return nullptr;
            }
            if (bInGame && !IsInGame(player))
            {
                pCtx->ReportError("Client %d is not in game", iClient);
                return nullptr;
            }
            return player;
        }

        int UserIdOf(int iClient)
        {
            if (!g_pEngineServer)
                return -1;
            return g_pEngineServer->GetPlayerUserId(CPlayerSlot(iClient - 1)).Get();
        }

        // name<userid><STEAM_1:Y:Z><>, SourceMod's %L.
        std::string LogName(int iClient)
        {
            if (iClient == 0)
                return "Console<0><Console><Console>";
            CCSPlayerController* player = Controller(iClient);
            if (!player)
                return "<unknown>";
            const uint32_t account = static_cast<uint32_t>(player->m_steamID() & 0xFFFFFFFFu);
            char buf[256];
            utils::Format(buf, sizeof(buf), "%s<%d><STEAM_1:%u:%u><>", player->m_iszPlayerName(), UserIdOf(iClient),
                     account & 1u, account >> 1);
            return buf;
        }

        // Format into a local buffer from the given parameter on.
        bool FormatTo(IPluginContext* pCtx, const cell_t* pParams, int iFmtParam, std::string& strOut)
        {
            char buf[2048];
            if (!FormatParams(pCtx, pParams, iFmtParam, buf, sizeof(buf)))
                return false;
            strOut = buf;
            return true;
        }

        // ---- the command being dispatched (GetCmdArg & co.) -------------------

        struct CommandFrame
        {
            const Source2ModCommandContext* ctx;
            const Source2ModCommandArgs* args;
            int client;
        };
        std::vector<CommandFrame> g_commandStack;

        // ---- the event being dispatched (Event handles) ------------------------

        // An Event handle points at one of these on the hook's stack; it is
        // freed when the callback returns.
        struct EventFrame
        {
            IGameEvent* event;
            bool* dontBroadcast;
        };

        IGameEvent* EventOf(IPluginContext* pCtx, cell_t iHandle, bool** ppDontBroadcast = nullptr)
        {
            auto* frame = static_cast<EventFrame*>(ReadHandle(pCtx, iHandle, Types().event));
            if (!frame)
                return nullptr;
            if (ppDontBroadcast)
                *ppDontBroadcast = frame->dontBroadcast;
            return frame->event;
        }

        // UnhookEvent finds the hook HookEvent made by what it was made with.
        std::map<std::tuple<PluginId, std::string, funcid_t, bool>, Source2ModHookId> g_eventHooks;

        const auto g_engineStart = std::chrono::steady_clock::now();
    }

    const char* LocalString(IPluginContext* pCtx, cell_t iAddr)
    {
        return Str(pCtx, iAddr);
    }

    void ForgetEventHooks(PluginId iId)
    {
        // The hooks themselves went with eventManager.RemoveAllForPlugin().
        std::erase_if(g_eventHooks, [iId](const auto& entry) { return std::get<0>(entry.first) == iId; });
    }

    // ---- format -------------------------------------------------------------------

    namespace
    {
        // Whom %t translates for: a player slot, -1 for the server.
        int g_formatTarget = -1;

        bool FormatInto(IPluginContext* pCtx, const char* pszFmt, const cell_t* pParams, int& iArg, std::string& strResult, int iDepth);
    }

    void SetFormatTarget(int iSlot)
    {
        g_formatTarget = iSlot;
    }

    bool TranslateInto(IPluginContext* pCtx, const cell_t* pParams, int& iArg, int iTarget, const char* pszName, std::string& strResult, int iDepth)
    {
        ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
        auto& tr = translations::translationsManager;
        const translations::Phrase* phrase = plugin ? tr.Find(plugin->Id(), pszName) : nullptr;
        const std::string* text = phrase ? tr.TextFor(*phrase, CPlayerSlot(iTarget)) : nullptr;
        // A phrase not there (yet: a script may push it later) shows as its name.
        if (!text)
        {
            strResult += pszName;
            return true;
        }

        const int count = phrase->format.empty() ? 0 : static_cast<int>(phrase->format.size()) - 1;
        const int first = iArg;
        if (first + count - 1 > pParams[0])
        {
            pCtx->ReportError("Translation \"%s\" needs %d more argument(s)", pszName, first + count - 1 - pParams[0]);
            return false;
        }
        iArg += count;

        for (const char* p = text->c_str(); *p; ++p)
        {
            if (*p == '{' && isdigit(static_cast<unsigned char>(p[1])))
            {
                char* end = nullptr;
                const long index = std::strtol(p + 1, &end, 10);
                if (*end == '}' && index >= 1 && index <= count)
                {
                    const std::string spec = "%" + (phrase->format[index].empty() ? std::string("s") : phrase->format[index]);
                    const cell_t one[2] = { 1, pParams[first + index - 1] };
                    int a = 1;
                    if (!FormatInto(pCtx, spec.c_str(), one, a, strResult, iDepth + 1))
                        return false;
                    p = end;
                    continue;
                }
            }
            strResult += *p;
        }
        return true;
    }

    bool FormatParams(IPluginContext* pCtx, const cell_t* pParams, int iFmtParam, char* pszOut, size_t uMaxlen, size_t* pWritten)
    {
        if (uMaxlen)
            pszOut[0] = '\0';

        char* fmt = nullptr;
        if (pCtx->LocalToString(pParams[iFmtParam], &fmt) != SP_ERROR_NONE || !fmt)
            return false;

        int arg = iFmtParam + 1;
        std::string result;
        if (!FormatInto(pCtx, fmt, pParams, arg, result, 0))
            return false;

        if (uMaxlen)
        {
            const size_t n = std::min(result.size(), uMaxlen - 1);
            memcpy(pszOut, result.data(), n);
            pszOut[n] = '\0';
            if (pWritten)
                *pWritten = n;
        }
        return true;
    }

    namespace
    {
    bool FormatInto(IPluginContext* pCtx, const char* pszFmt, const cell_t* pParams, int& iArg, std::string& strResult, int iDepth)
    {
        if (iDepth > 8)
        {
            pCtx->ReportError("Translations nest too deeply");
            return false;
        }
        const int numParams = pParams[0];

        for (const char* p = pszFmt; *p; ++p)
        {
            if (*p != '%')
            {
                strResult += *p;
                continue;
            }

            ++p;
            if (*p == '%')
            {
                strResult += '%';
                continue;
            }

            std::string spec = "%";
            while (*p == '-' || *p == '0' || *p == '+' || *p == ' ')
                spec += *p++;
            while (isdigit(static_cast<unsigned char>(*p)))
                spec += *p++;
            if (*p == '.')
            {
                spec += *p++;
                while (isdigit(static_cast<unsigned char>(*p)))
                    spec += *p++;
            }

            const char c = *p;
            if (!c)
                break;

            if (iArg > numParams)
            {
                pCtx->ReportError("String formatted incorrectly - parameter %d (total %d)", iArg, numParams);
                return false;
            }

            cell_t* value = nullptr;
            if (c != 's' && pCtx->LocalToPhysAddr(pParams[iArg], &value) != SP_ERROR_NONE)
                return false;

            char piece[1024];
            switch (c)
            {
                case 'd':
                case 'i':
                    utils::Format(piece, sizeof(piece), (spec + "d").c_str(), static_cast<int>(*value));
                    break;
                case 'u':
                    utils::Format(piece, sizeof(piece), (spec + "u").c_str(), static_cast<unsigned>(*value));
                    break;
                case 'x':
                case 'X':
                    utils::Format(piece, sizeof(piece), (spec + c).c_str(), static_cast<unsigned>(*value));
                    break;
                case 'f':
                    utils::Format(piece, sizeof(piece), (spec + "f").c_str(), static_cast<double>(sp_ctof(*value)));
                    break;
                case 'c':
                    utils::Format(piece, sizeof(piece), (spec + "c").c_str(), static_cast<int>(*value));
                    break;
                case 'b':
                {
                    std::string bits;
                    const auto v = static_cast<uint32_t>(*value);
                    for (int i = 31; i >= 0; --i)
                        if (!bits.empty() || (v >> i) & 1u || i == 0)
                            bits += ((v >> i) & 1u) ? '1' : '0';
                    utils::Format(piece, sizeof(piece), (spec + "s").c_str(), bits.c_str());
                    break;
                }
                case 's':
                    utils::Format(piece, sizeof(piece), (spec + "s").c_str(), Str(pCtx, pParams[iArg]));
                    break;
                case 'N':
                case 'L':
                {
                    const int client = *value;
                    std::string text;
                    if (c == 'L')
                        text = LogName(client);
                    else if (client == 0)
                        text = "Console";
                    else if (CCSPlayerController* player = Controller(client))
                        text = player->m_iszPlayerName();
                    else
                    {
                        pCtx->ReportError("Client index %d is invalid", client);
                        return false;
                    }
                    utils::Format(piece, sizeof(piece), (spec + "s").c_str(), text.c_str());
                    break;
                }
                case 't':
                case 'T':
                {
                    // %t: the phrase for the format target; %T: phrase, then the
                    // target's player slot (-1 = the server).
                    const char* name = Str(pCtx, pParams[iArg]);
                    int target = g_formatTarget;
                    ++iArg;
                    if (c == 'T')
                    {
                        if (iArg > numParams)
                        {
                            pCtx->ReportError("String formatted incorrectly - parameter %d (total %d)", iArg, numParams);
                            return false;
                        }
                        cell_t* t = nullptr;
                        if (pCtx->LocalToPhysAddr(pParams[iArg], &t) != SP_ERROR_NONE)
                            return false;
                        target = *t;
                        ++iArg;
                    }
                    if (!TranslateInto(pCtx, pParams, iArg, target, name, strResult, iDepth))
                        return false;
                    continue;
                }
                default:
                    pCtx->ReportError("Invalid format specifier '%c'", c);
                    return false;
            }

            strResult += piece;
            ++iArg;
        }
        return true;
    }
    }

    namespace
    {
        // ---- core ---------------------------------------------------------------

        cell_t N_MarkNativeAsOptional(IPluginContext* pCtx, const cell_t* pParams)
        {
            // The native table is the runtime's (sp::BaseRuntime), not part
            // of the public context interface.
            uint32_t idx;
            auto* runtime = static_cast<sp::BaseRuntime*>(pCtx->GetRuntime());
            if (runtime->FindNativeByName(Str(pCtx, pParams[1]), &idx) == SP_ERROR_NONE)
                const_cast<sp_native_t*>(runtime->GetNative(idx))->flags |= SP_NTVFLAG_OPTIONAL;
            return 0;
        }

        cell_t N_VerifyCoreVersion(IPluginContext*, const cell_t*)
        {
            return 7;    // SOURCE2MOD_PLUGINAPI_VERSION
        }

        cell_t N_IsNullString(IPluginContext* pCtx, const cell_t* pParams)
        {
            char* s = nullptr;
            pCtx->LocalToStringNULL(pParams[1], &s);
            return s == nullptr;
        }

        cell_t N_IsNullVector(IPluginContext* pCtx, const cell_t* pParams)
        {
            cell_t* addr = nullptr;
            pCtx->LocalToPhysAddr(pParams[1], &addr);
            return addr == pCtx->GetNullRef(SP_NULL_VECTOR);
        }

        cell_t N_ThrowError(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::string msg;
            if (FormatTo(pCtx, pParams, 1, msg))
                pCtx->ReportError("%s", msg.c_str());
            return 0;
        }

        // SourceMod pauses the plugin; here it is unloaded, between frames.
        cell_t N_SetFailState(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::string msg;
            if (!FormatTo(pCtx, pParams, 1, msg))
                return 0;

            if (ScriptPlugin* plugin = Plugin(pCtx))
            {
                FP_ERROR("Plugin {} failed: {}", plugin->FileName(), msg);
                pluginManager.RequestUnload(plugin->Id());
            }
            pCtx->ReportFatalError("%s", msg.c_str());
            return 0;
        }

        // ---- console / logging --------------------------------------------------

        cell_t N_PrintToServer(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::string msg;
            if (FormatTo(pCtx, pParams, 1, msg))
                ConMsg("%s\n", msg.c_str());
            return 0;
        }

        cell_t ToBuffer(IPluginContext* pCtx, cell_t iAddr, cell_t iMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(iAddr, iMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        // GetLaunchParam(name, buffer, maxlen)
        cell_t N_GetLaunchParam(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* name = Str(pCtx, pParams[1]);
            const bool has = CommandLine()->HasParm(name);
            ToBuffer(pCtx, pParams[2], pParams[3], has ? CommandLine()->ParmValue(name, "") : "");
            return has;
        }

        cell_t N_HasLaunchParam(IPluginContext* pCtx, const cell_t* pParams)
        {
            return CommandLine()->HasParm(Str(pCtx, pParams[1]));
        }

        cell_t N_GetCommandLine(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[1], pParams[2], CommandLine()->GetCmdLine());
        }

        // GetServerAddress(buffer, maxlen)
        cell_t N_GetServerAddress(IPluginContext* pCtx, const cell_t* pParams)
        {
            char address[64] = "";
            if (g_pNetworkSystem)
            {
                const netadr_t& publicAdr = g_pNetworkSystem->GetPublicAdr();
                const netadr_t& adr = (publicAdr.ip[0] | publicAdr.ip[1] | publicAdr.ip[2] | publicAdr.ip[3]) ? publicAdr : g_pNetworkSystem->GetLocalAdr();
                if (adr.ip[0] | adr.ip[1] | adr.ip[2] | adr.ip[3])
                    utils::Format(address, sizeof(address), "%hhu.%hhu.%hhu.%hhu:%hu", adr.ip[0], adr.ip[1], adr.ip[2], adr.ip[3], g_pNetworkSystem->GetUDPPort(1));
            }
            ToBuffer(pCtx, pParams[1], pParams[2], address);
            return address[0] != '\0';
        }

        cell_t N_GetBuildVersion(IPluginContext*, const cell_t*)
        {
            return g_pEngineServer ? g_pEngineServer->GetBuildVersion() : 0;
        }

        cell_t N_IsHibernating(IPluginContext*, const cell_t*)
        {
            CNetworkGameServerBase* server = g_pNetworkServerService ? g_pNetworkServerService->GetIGameServer() : nullptr;
            return server && server->m_bHibernating;
        }

        cell_t N_IsShuttingDown(IPluginContext*, const cell_t*)
        {
            return g_pEngineServer && g_pEngineServer->WasShutDownRequested();
        }

        // GetServerPerf(&cpu, &in, &out)
        cell_t N_GetServerPerf(IPluginContext* pCtx, const cell_t* pParams)
        {
            cell_t* out[3] = {};
            for (int i = 0; i < 3; i++)
            {
                if (pCtx->LocalToPhysAddr(pParams[i + 1], &out[i]) != SP_ERROR_NONE)
                    return 0;
            }
            float values[3] = {};
            if (CNetworkGameServerBase* server = g_pNetworkServerService ? g_pNetworkServerService->GetIGameServer() : nullptr)
            {
                values[0] = server->m_flCPUUsage;
                server->GetNetStats(values[1], values[2]);
            }
            for (int i = 0; i < 3; i++)
                *out[i] = sp_ftoc(values[i]);
            return 0;
        }

        // GetRecordingDemo(buffer, maxlen)
        cell_t N_GetRecordingDemo(IPluginContext* pCtx, const cell_t* pParams)
        {
            const bool recording = g_pEngineServer && g_pEngineServer->IsRecordingDemo();
            ToBuffer(pCtx, pParams[1], pParams[2], recording ? g_pEngineServer->GetTvRecordingDemoFilename() : "");
            return recording;
        }

        // Localize(token, buffer, maxlen): the server's own loaded tokens.
        cell_t N_Localize(IPluginContext* pCtx, const cell_t* pParams)
        {
            // The token itself comes back when the server does not have it.
            const char* token = Str(pCtx, pParams[1]);
            const char* text = g_pLocalize ? g_pLocalize->FindSafe(token) : nullptr;
            const bool found = text && *text && strcmp(text, token) != 0;
            ToBuffer(pCtx, pParams[2], pParams[3], found ? text : "");
            return found;
        }

        cell_t N_SetTimescale(IPluginContext*, const cell_t* pParams)
        {
            if (g_pEngineServer)
                g_pEngineServer->SetTimescale(sp_ctof(pParams[1]));
            return 0;
        }

        // Source2ModApi.ConPrint(const char[] message): as it is, no formatting.
        cell_t N_ConPrint(IPluginContext* pCtx, const cell_t* pParams)
        {
            ConMsg("%s", Str(pCtx, pParams[1]));
            return 0;
        }

        cell_t N_ServerCommand(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::string msg;
            if (FormatTo(pCtx, pParams, 1, msg) && g_pEngineServer)
                g_pEngineServer->ServerCommand((msg + "\n").c_str());
            return 0;
        }

        // The console line looks like a C++ plugin's SOURCE2MOD_LOG ("[Name]
        // text"); Source2Mod.log still gets it with the time and the file name.
        cell_t N_LogMessage(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::string msg;
            if (!FormatTo(pCtx, pParams, 1, msg))
                return 0;
            ScriptPlugin* plugin = Plugin(pCtx);
            ConMsg("[%s] %s\n", plugin ? plugin->GetName() : "?", msg.c_str());
            ::log::GetFileLogger()->info("[{}] {}", plugin ? plugin->FileName() : "?", msg);
            return 0;
        }

        cell_t N_LogError(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::string msg;
            if (FormatTo(pCtx, pParams, 1, msg))
                FP_ERROR("[{}] {}", Plugin(pCtx) ? Plugin(pCtx)->FileName() : "?", msg);
            return 0;
        }

        // ---- commands -----------------------------------------------------------

        // ConCmd: Action (int client, int args); SrvCmd: Action (int args).
        cell_t RegisterCommand(IPluginContext* pCtx, const cell_t* pParams, bool bServerOnly, const char* pszPermission)
        {
            ScriptPlugin* plugin = Plugin(pCtx);
            IPluginFunction* fn = pCtx->GetFunctionById(pParams[2]);
            if (!plugin || !fn)
                return pCtx->ThrowNativeError("Invalid function id (%X)", pParams[2]);

            const char* name = Str(pCtx, pParams[1]);

            ChatHandler handler([fn, bServerOnly](const Source2ModCommandContext& c, const Source2ModCommandArgs& a, bool bPost)
            {
                if (bPost)
                    return;

                const CPlayerSlot slot = c.GetPlayerSlot();
                const int client = slot.IsValid() ? slot.Get() + 1 : 0;
                if (bServerOnly && client != 0)
                    return;

                g_commandStack.push_back({ &c, &a, client });

                sp::CallArgs args;
                if (!bServerOnly)
                    args.PushCell(client);
                args.PushCell(a.ArgC() > 0 ? a.ArgC() - 1 : 0);
                Invoke(fn, args);

                g_commandStack.pop_back();
            });

            commands::commandsManager.RegisterConCommand(plugin->Id(), name, std::move(handler), pszPermission);
            return 0;
        }

        // ---- timers -------------------------------------------------------------

        // A timer is a scheduler timer plus its handle. Either side can end it:
        // closing the handle kills the timer, and when the scheduler drops the
        // timer -- fired once, stopped, gone at a map change, its plugin
        // unloading -- the handle is freed. The state is shared so whichever
        // goes second finds the other already gone.
        constexpr int kTimerDataHndlClose = 1 << 9;

        struct TimerState
        {
            Timer* timer = nullptr;
            cell_t handle = 0;
            PluginId owner = 0;
            cell_t data = 0;
            int flags = 0;
        };

        void CloseTimerData(TimerState& state)
        {
            if (state.flags & kTimerDataHndlClose)
            {
                state.flags &= ~kTimerDataHndlClose;
                if (state.data)
                    Handles().Free(state.data, state.owner);
            }
        }

        struct TimerObject : HandleObject
        {
            std::shared_ptr<TimerState> state;

            ~TimerObject() override
            {
                state->handle = 0;
                CloseTimerData(*state);
                if (Timer* timer = std::exchange(state->timer, nullptr))
                    scheduler::schedulerManager.KillTimer(timer);
            }
        };

        // Lives in the scheduler's callback, so it goes when the timer does.
        struct TimerGuard
        {
            explicit TimerGuard(std::shared_ptr<TimerState> s) : state(std::move(s)) {}
            TimerGuard(const TimerGuard&) = delete;
            TimerGuard& operator=(const TimerGuard&) = delete;

            std::shared_ptr<TimerState> state;

            ~TimerGuard()
            {
                state->timer = nullptr;
                CloseTimerData(*state);
                if (const cell_t handle = std::exchange(state->handle, 0))
                    Handles().Free(handle, state->owner, true);
            }
        };

        // Source2ModScheduler.AddTimer: the callback gets (any data); a repeating
        // timer repeats until it is killed.
        cell_t StartTimer(IPluginContext* pCtx, float flInterval, cell_t iFuncId, cell_t iData, int iFlags)
        {
            ScriptPlugin* plugin = Plugin(pCtx);
            IPluginFunction* fn = pCtx->GetFunctionById(iFuncId);
            if (!plugin || !fn)
                return pCtx->ThrowNativeError("Invalid function id (%X)", iFuncId);

            auto state = std::make_shared<TimerState>();
            state->owner = plugin->Id();
            state->data = iData;
            state->flags = iFlags;

            auto* object = new TimerObject();
            object->state = state;
            state->handle = Handles().Create(Types().timer, object, plugin->Id());
            if (!state->handle)
            {
                delete object;
                return pCtx->ThrowNativeError("Handle limit reached");
            }

            auto guard = std::make_shared<TimerGuard>(state);
            TimerCallback callback([guard, fn]()
            {
                const std::shared_ptr<TimerState>& s = guard->state;
                if (!s->handle)
                    return;

                sp::CallArgs args;
                args.PushCell(s->data);

                cell_t res = 0;
                Invoke(fn, args, &res);
            });

            // The script's timer flags are SourceMod's and match the scheduler's
            // bit for bit (TIMER_REPEAT, TIMER_FLAG_NO_MAPCHANGE).
            state->timer = scheduler::schedulerManager.AddTimer(plugin->Id(), flInterval, std::move(callback),
                                                                state->flags & (TIMER_FLAG_REPEAT | TIMER_FLAG_NO_MAPCHANGE));
            return state->handle;
        }

        // Source2ModScheduler.AddTimer(float interval, Source2ModTask callback, any data = 0, int flags = 0)
        cell_t N_S2MAddTimer(IPluginContext* pCtx, const cell_t* pParams)
        {
            return StartTimer(pCtx, sp_ctof(pParams[1]), pParams[2], pParams[3], pParams[4]);
        }

        // Source2ModScheduler.KillTimer(Source2ModTimer timer): one that has ended is fine.
        cell_t N_S2MKillTimer(IPluginContext*, const cell_t* pParams)
        {
            if (!Handles().Read(pParams[1], Types().timer))
                return 0;
            PluginId owner = 0;
            Handles().OwnerOf(pParams[1], &owner);
            Handles().Free(pParams[1], owner, true);
            return 0;
        }

        // ---- handles --------------------------------------------------------------

        cell_t N_CloseHandle(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (pParams[1] == kInvalidHandle)
                return 0;

            ScriptPlugin* plugin = Plugin(pCtx);
            const HandleError err = Handles().Free(pParams[1], plugin ? plugin->Id() : 0);
            if (err != HandleError::None)
                return ReportHandleError(pCtx, pParams[1], err);
            return 0;
        }

        // CloneHandle(Handle hndl, Handle plugin=INVALID_HANDLE)
        cell_t N_CloneHandle(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptPlugin* target = ScriptPlugin::FromHandle(pCtx, pParams[0] >= 2 ? pParams[2] : 0);
            if (!target)
                return 0;

            HandleError err;
            const cell_t clone = Handles().Clone(pParams[1], target->Id(), &err);
            if (!clone)
                return ReportHandleError(pCtx, pParams[1], err);
            return clone;
        }

        cell_t N_GetMyHandle(IPluginContext* pCtx, const cell_t*)
        {
            ScriptPlugin* plugin = Plugin(pCtx);
            return plugin ? plugin->Handle() : 0;
        }

        cell_t N_GetPluginFilename(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ScriptPlugin* plugin = ScriptPlugin::FromHandle(pCtx, pParams[1]))
                pCtx->StringToLocalUTF8(pParams[2], pParams[3], plugin->FileName().c_str(), nullptr);
            return 0;
        }

        // RequestFrame(RequestFrameCallback func, any data=0)
        cell_t N_RequestFrame(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptPlugin* plugin = Plugin(pCtx);
            IPluginFunction* fn = pCtx->GetFunctionById(pParams[1]);
            if (!plugin || !fn)
                return pCtx->ThrowNativeError("Invalid function id (%X)", pParams[1]);

            const cell_t data = pParams[2];
            scheduler::schedulerManager.NextFrame(plugin->Id(), [fn, data]()
            {
                sp::CallArgs args;
                args.PushCell(data);
                Invoke(fn, args);
            });
            return 0;
        }

        // ---- events -------------------------------------------------------------

        cell_t N_EventGetBool(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = EventOf(pCtx, pParams[1]);
            return ev ? ev->GetBool(Str(pCtx, pParams[2]), pParams[3] != 0) : 0;
        }

        cell_t N_EventGetInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = EventOf(pCtx, pParams[1]);
            return ev ? ev->GetInt(Str(pCtx, pParams[2]), pParams[3]) : 0;
        }

        cell_t N_EventGetFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = EventOf(pCtx, pParams[1]);
            return ev ? sp_ftoc(ev->GetFloat(Str(pCtx, pParams[2]), sp_ctof(pParams[3]))) : 0;
        }

        cell_t N_EventGetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = EventOf(pCtx, pParams[1]);
            if (ev)
                pCtx->StringToLocalUTF8(pParams[3], pParams[4], ev->GetString(Str(pCtx, pParams[2]), Str(pCtx, pParams[5])), nullptr);
            return 0;
        }

        cell_t N_EventSetBool(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (IGameEvent* ev = EventOf(pCtx, pParams[1]))
                ev->SetBool(Str(pCtx, pParams[2]), pParams[3] != 0);
            return 0;
        }

        cell_t N_EventSetInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (IGameEvent* ev = EventOf(pCtx, pParams[1]))
                ev->SetInt(Str(pCtx, pParams[2]), pParams[3]);
            return 0;
        }

        cell_t N_EventSetFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (IGameEvent* ev = EventOf(pCtx, pParams[1]))
                ev->SetFloat(Str(pCtx, pParams[2]), sp_ctof(pParams[3]));
            return 0;
        }

        cell_t N_EventSetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (IGameEvent* ev = EventOf(pCtx, pParams[1]))
                ev->SetString(Str(pCtx, pParams[2]), Str(pCtx, pParams[3]));
            return 0;
        }

        cell_t N_EventGetName(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (IGameEvent* ev = EventOf(pCtx, pParams[1]))
                pCtx->StringToLocalUTF8(pParams[2], pParams[3], ev->GetName(), nullptr);
            return 0;
        }

        // ---- Source2ModEvents / IGameEvent / IGameEventManager2 ---------------------

        // Events a script created: an Event handle the script owns, which
        // frees the event when it is closed without being fired.
        HandleType CreatedEventType()
        {
            static const HandleType t = Handles().CreateType("CreatedEvent", [](void* p)
            {
                auto* frame = static_cast<EventFrame*>(p);
                if (frame->event && shared::g_pGameEventManager)
                    shared::g_pGameEventManager->FreeEvent(frame->event);
                delete frame;
            }, Types().event, true);
            return t;
        }

        // HookGameEvent(name, handler(IGameEvent event, bool post, bool &dontBroadcast), bool post)
        cell_t N_S2MHookGameEvent(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptPlugin* plugin = Plugin(pCtx);
            IPluginFunction* fn = pCtx->GetFunctionById(pParams[2]);
            if (!plugin || !fn)
                return pCtx->ThrowNativeError("Invalid function id (%X)", pParams[2]);

            // 0 for an event the game does not have, as the include says (the
            // manager would keep a listener for a name that never fires).
            if (shared::g_pGameEventManager && !shared::g_pGameEventManager->HasEventDescriptor(Str(pCtx, pParams[1])))
                return 0;

            const PluginId owner = plugin->Id();
            GameEventHandler handler([fn, owner](IGameEvent* pEvent, bool bPost, bool& bDontBroadcast) -> Action
            {
                EventFrame frame{ pEvent, &bDontBroadcast };
                const cell_t handle = Handles().Create(Types().event, &frame, owner);
                cell_t broadcast = bDontBroadcast ? 1 : 0;

                sp::CallArgs args;
                args.PushCell(handle);
                args.PushCell(bPost ? 1 : 0);
                args.PushCellByRef(&broadcast);
                cell_t res = 0;
                Invoke(fn, args, &res);

                bDontBroadcast = broadcast != 0;
                Handles().Free(handle, owner, true);
                return static_cast<Action>(std::clamp<cell_t>(res, 0, 2));
            });
            return static_cast<cell_t>(events::eventManager.HookGameEvent(owner, Str(pCtx, pParams[1]), std::move(handler), pParams[3] != 0));
        }

        cell_t N_S2MUnhookGameEvent(IPluginContext*, const cell_t* pParams)
        {
            return static_cast<ISource2ModEvents&>(events::eventManager).UnhookGameEvent(static_cast<Source2ModEventHookId>(pParams[1]));
        }

        cell_t N_GameEventGetPlayerSlot(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = EventOf(pCtx, pParams[1]);
            return ev ? ev->GetPlayerSlot(Str(pCtx, pParams[2])).Get() : -1;
        }

        cell_t N_GameEventGetPlayerController(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = EventOf(pCtx, pParams[1]);
            return EntityCell(ev ? ev->GetPlayerController(Str(pCtx, pParams[2])) : nullptr);
        }

        cell_t N_GameEventGetPlayerPawn(IPluginContext* pCtx, const cell_t* pParams)
        {
            IGameEvent* ev = EventOf(pCtx, pParams[1]);
            return EntityCell(ev ? ev->GetPlayerPawn(Str(pCtx, pParams[2])) : nullptr);
        }

        cell_t N_GameEventSetPlayer(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (IGameEvent* ev = EventOf(pCtx, pParams[1]))
                ev->SetPlayer(Str(pCtx, pParams[2]), CPlayerSlot(pParams[3]));
            return 0;
        }

        // IGameEventManager2.CreateEvent(name, bool force = false)
        cell_t N_ManagerCreateEvent(IPluginContext* pCtx, const cell_t* pParams)
        {
            ScriptPlugin* plugin = Plugin(pCtx);
            IGameEvent* ev = shared::g_pGameEventManager ? shared::g_pGameEventManager->CreateEvent(Str(pCtx, pParams[1]), pParams[2] != 0) : nullptr;
            if (!ev)
                return 0;
            auto* frame = new EventFrame{ ev, nullptr };
            const cell_t handle = Handles().Create(CreatedEventType(), frame, plugin ? plugin->Id() : 0);
            if (!handle)
            {
                shared::g_pGameEventManager->FreeEvent(ev);
                delete frame;
            }
            return handle;
        }

        // FireEvent(event, bool dontBroadcast = false): the engine frees it.
        cell_t N_ManagerFireEvent(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto* frame = static_cast<EventFrame*>(ReadHandle(pCtx, pParams[1], CreatedEventType()));
            if (!frame)
                return 0;
            IGameEvent* ev = std::exchange(frame->event, nullptr);
            Handles().Free(pParams[1], 0, true);
            return shared::g_pGameEventManager->FireEvent(ev, pParams[2] != 0);
        }

        cell_t N_ManagerFreeEvent(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (ReadHandle(pCtx, pParams[1], CreatedEventType()))
                Handles().Free(pParams[1], 0, true);
            return 0;
        }

        // CBasePlayerController.FireEventToClient(IGameEvent event): the event stays the script's.
        cell_t N_ControllerFireEventToClient(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto* controller = static_cast<CBasePlayerController*>(EntityArg(pCtx, pParams[1]));
            if (!controller)
                return 0;
            if (IGameEvent* ev = EventOf(pCtx, pParams[2]))
                controller->FireEventToClient(ev);
            return 0;
        }

        // Source2ModScheduler.NextFrame(Source2ModTask task, any data = 0)
        cell_t N_S2MNextFrame(IPluginContext* pCtx, const cell_t* pParams)
        {
            return N_RequestFrame(pCtx, pParams);
        }

        // ---- clients ------------------------------------------------------------

        cell_t N_GetEngineTime(IPluginContext*, const cell_t*)
        {
            const std::chrono::duration<float> elapsed = std::chrono::steady_clock::now() - g_engineStart;
            return sp_ftoc(elapsed.count());
        }

        // ---- strings ------------------------------------------------------------

        cell_t N_Format(IPluginContext* pCtx, const cell_t* pParams)
        {
            char* buffer = nullptr;
            if (pCtx->LocalToString(pParams[1], &buffer) != SP_ERROR_NONE)
                return 0;

            // Formatting into a buffer that is also an argument: work on a copy.
            std::string tmp(static_cast<size_t>(std::max(pParams[2], 1)), '\0');
            size_t written = 0;
            if (!FormatParams(pCtx, pParams, 3, tmp.data(), tmp.size(), &written))
                return 0;
            pCtx->StringToLocalUTF8(pParams[1], pParams[2], tmp.c_str(), &written);
            return static_cast<cell_t>(written);
        }

        // VFormat(char[] buffer, int maxlength, const char[] format, int varpos):
        // the arguments are those of the script function that called it,
        // from its parameter varpos on (SourceMod's sm_vformat).
        cell_t N_VFormat(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto* runtime = static_cast<sp::BaseRuntime*>(pCtx->GetRuntime());
            // SourcePawn 2 boxes a function's variadic arguments; a native
            // cannot reach the caller's parameters any more. They are passed
            // on instead: Source2ModApi.Format(buffer, maxlen, format, ...).
            if (runtime->AsV2())
                return pCtx->ThrowNativeError("FormatArgs needs a SourcePawn 1 plugin; pass the arguments on instead: "
                                             "Source2ModApi.Format(buffer, maxlen, format, ...)");
            const cell_t* local = runtime->GetLocalParams();
            const cell_t varpos = pParams[4];
            if (!local || varpos < 1 || varpos > local[0] + 1)
                return pCtx->ThrowNativeError("Argument index is invalid: %d", varpos);

            // A parameter list FormatParams reads: the format, then the arguments.
            std::vector<cell_t> list;
            list.push_back(0);
            list.push_back(pParams[3]);
            for (cell_t i = varpos; i <= local[0]; i++)
                list.push_back(local[i]);
            list[0] = static_cast<cell_t>(list.size() - 1);

            std::string out(static_cast<size_t>(std::max(pParams[2], 1)), '\0');
            size_t written = 0;
            if (!FormatParams(pCtx, list.data(), 1, out.data(), out.size(), &written))
                return 0;
            pCtx->StringToLocalUTF8(pParams[1], pParams[2], out.c_str(), &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_strlen(IPluginContext* pCtx, const cell_t* pParams)
        {
            return static_cast<cell_t>(strlen(Str(pCtx, pParams[1])));
        }

        cell_t N_strcopy(IPluginContext* pCtx, const cell_t* pParams)
        {
            size_t written = 0;
            const std::string src = Str(pCtx, pParams[3]);
            pCtx->StringToLocalUTF8(pParams[1], pParams[2], src.c_str(), &written);
            return static_cast<cell_t>(written);
        }

        int Compare(const char* a, const char* b, size_t n, bool bCaseSensitive)
        {
            if (bCaseSensitive)
                return n ? strncmp(a, b, n) : strcmp(a, b);
#ifdef _WIN32
            return n ? _strnicmp(a, b, n) : _stricmp(a, b);
#else
            return n ? strncasecmp(a, b, n) : strcasecmp(a, b);
#endif
        }

        cell_t N_strcmp(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Compare(Str(pCtx, pParams[1]), Str(pCtx, pParams[2]), 0, pParams[3] != 0);
        }

        cell_t N_strncmp(IPluginContext* pCtx, const cell_t* pParams)
        {
            return Compare(Str(pCtx, pParams[1]), Str(pCtx, pParams[2]), static_cast<size_t>(std::max(pParams[3], 0)), pParams[4] != 0);
        }

        cell_t N_IntToString(IPluginContext* pCtx, const cell_t* pParams)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], std::to_string(pParams[1]).c_str(), &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_StringToInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            return static_cast<cell_t>(strtol(Str(pCtx, pParams[1]), nullptr, pParams[2]));
        }

        cell_t N_FloatToString(IPluginContext* pCtx, const cell_t* pParams)
        {
            char buf[64];
            utils::Format(buf, sizeof(buf), "%f", static_cast<double>(sp_ctof(pParams[1])));
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], buf, &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_StringToFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            return sp_ftoc(strtof(Str(pCtx, pParams[1]), nullptr));
        }

        const sp_nativeinfo_t g_natives[] = {
            // core.inc
            { "MarkNativeAsOptional", N_MarkNativeAsOptional },
            { "VerifyCoreVersion", N_VerifyCoreVersion },
            { "IsNullString", N_IsNullString },
            { "IsNullVector", N_IsNullVector },
            // functions.inc / halflife.inc
            { "Source2ModPlugins.ThrowError", N_ThrowError },
            { "Source2ModPlugins.SetFailState", N_SetFailState },
            { "Source2ModEngine.GetEngineTime", N_GetEngineTime },
            // console.inc / logging.inc
            { "Source2ModApi.ConPrintf", N_PrintToServer },
            { "Source2ModEngine.ServerCommand", N_ServerCommand },
            { "Source2ModEngine.GetLaunchParam", N_GetLaunchParam },
            { "Source2ModEngine.HasLaunchParam", N_HasLaunchParam },
            { "Source2ModEngine.GetCommandLine", N_GetCommandLine },
            { "Source2ModEngine.GetServerAddress", N_GetServerAddress },
            { "Source2ModEngine.GetBuildVersion", N_GetBuildVersion },
            { "Source2ModEngine.IsHibernating", N_IsHibernating },
            { "Source2ModEngine.IsShuttingDown", N_IsShuttingDown },
            { "Source2ModEngine.GetServerPerf", N_GetServerPerf },
            { "Source2ModEngine.GetRecordingDemo", N_GetRecordingDemo },
            { "Source2ModEngine.SetTimescale", N_SetTimescale },
            { "Source2ModEngine.Localize", N_Localize },
            { "Source2ModApi.ConPrint", N_ConPrint },
            { "Source2ModApi.Log", N_LogMessage },
            { "Source2ModApi.LogError", N_LogError },
            // timers.inc / handles.inc
            { "Handle.~Handle", N_CloseHandle },
            { "Handle.Close", N_CloseHandle },
            { "Handle.Clone", N_CloneHandle },
            { "Source2ModPlugins.GetMyHandle", N_GetMyHandle },
            { "Source2ModPlugins.GetFilename", N_GetPluginFilename },
            // source2mod/scheduler.inc
            { "Source2ModScheduler.NextFrame", N_S2MNextFrame },
            { "Source2ModScheduler.AddTimer", N_S2MAddTimer },
            { "Source2ModScheduler.KillTimer", N_S2MKillTimer },
            // source2mod/events.inc
            { "Source2ModEvents.HookGameEvent", N_S2MHookGameEvent },
            { "Source2ModEvents.UnhookGameEvent", N_S2MUnhookGameEvent },
            { "IGameEvent.GetPlayerSlot", N_GameEventGetPlayerSlot },
            { "IGameEvent.GetPlayerController", N_GameEventGetPlayerController },
            { "IGameEvent.GetPlayerPawn", N_GameEventGetPlayerPawn },
            { "IGameEvent.SetPlayer", N_GameEventSetPlayer },
            { "IGameEventManager2.CreateEvent", N_ManagerCreateEvent },
            { "IGameEventManager2.FireEvent", N_ManagerFireEvent },
            { "IGameEventManager2.FreeEvent", N_ManagerFreeEvent },
            { "CBasePlayerController.FireEventToClient", N_ControllerFireEventToClient },
            // events.inc
            { "IGameEvent.GetBool", N_EventGetBool },
            { "IGameEvent.GetInt", N_EventGetInt },
            { "IGameEvent.GetFloat", N_EventGetFloat },
            { "IGameEvent.GetString", N_EventGetString },
            { "IGameEvent.SetBool", N_EventSetBool },
            { "IGameEvent.SetInt", N_EventSetInt },
            { "IGameEvent.SetFloat", N_EventSetFloat },
            { "IGameEvent.SetString", N_EventSetString },
            { "IGameEvent.GetName", N_EventGetName },
            // clients.inc / halflife.inc
            // string.inc
            { "Source2ModApi.Format", N_Format },
            { "Source2ModApi.FormatArgs", N_VFormat },
            { "Source2ModUtils.Length", N_strlen },
            { "Source2ModUtils.Copy", N_strcopy },
            { "Source2ModUtils.Compare", N_strcmp },
            { "Source2ModUtils.CompareN", N_strncmp },
            { "Source2ModUtils.IntToString", N_IntToString },
            { "Source2ModUtils.StringToInt", N_StringToInt },
            { "Source2ModUtils.FloatToString", N_FloatToString },
            { "Source2ModUtils.StringToFloat", N_StringToFloat },
            { nullptr, nullptr },
        };
    }

    Timer* ScriptTimer(IPluginContext* pCtx, cell_t iHandle)
    {
        auto* object = static_cast<TimerObject*>(ReadHandle(pCtx, iHandle, Types().timer));
        return object ? object->state->timer : nullptr;
    }

    IGameEvent* ScriptEvent(IPluginContext* pCtx, cell_t iHandle)
    {
        return EventOf(pCtx, iHandle);
    }

    cell_t NewScriptEvent(IGameEvent* pEvent, PluginId iOwner)
    {
        auto* frame = new EventFrame{ pEvent, nullptr };
        const cell_t handle = Handles().Create(CreatedEventType(), frame, iOwner);
        if (!handle)
        {
            shared::g_pGameEventManager->FreeEvent(pEvent);
            delete frame;
        }
        return handle;
    }

    IGameEvent* TakeScriptEvent(IPluginContext* pCtx, cell_t iHandle)
    {
        auto* frame = static_cast<EventFrame*>(ReadHandle(pCtx, iHandle, CreatedEventType()));
        if (!frame)
            return nullptr;
        IGameEvent* ev = std::exchange(frame->event, nullptr);
        Handles().Free(iHandle, 0, true);
        return ev;
    }

    const sp_nativeinfo_t* GetCoreNatives()
    {
        static const std::vector<sp_nativeinfo_t> s_all = []
        {
            std::vector<sp_nativeinfo_t> all;
            for (const sp_nativeinfo_t* table : { g_natives, GetAdtNatives(), GetApiNatives(), GetClientNatives(), GetConsoleNatives(), GetPatchNatives(), GetCustomMenuNatives(), GetStringTableNatives(), GetCommandNatives(), GetConfigNatives(), GetConVarNatives(), GetCookieNatives(), GetCustomHudNatives(), GetDynamicHookNatives(), GetEntityNatives(), GetEventNatives(), GetFeatureNatives(), GetFileNatives(), GetFunctionNatives(), GetGameConfigNatives(), GetGameHookNatives(), GetGameSystemNatives(), GetGeoIPNatives(), GetHttpNatives(), GetJsonNatives(), GetVoiceNatives(), GetMapNatives(), GetMathNatives(), GetMenuNatives(), GetNetworkMessageNatives(), GetPathNatives(), GetPermissionNatives(), GetPluginSysNatives(), GetRaytraceNatives(), GetSchedulerNatives(), GetScriptNatives(), GetSoundNatives(), GetSpawnGroupNatives(), GetSnapshotNatives(), GetSqlNatives(), GetTargetingNatives(), GetTranslationNatives(), GetTransmitNatives(), GetUtilNatives(), GetWebSocketNatives() })
                for (const sp_nativeinfo_t* n = table; n->name; ++n)
                    all.push_back(*n);
            all.push_back({ nullptr, nullptr });
            return all;
        }();
        return s_all.data();
    }
}
