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
 * SourcePawn natives for source2mod/commands.inc: Source2ModCommands,
 * Source2ModCommandContext and Source2ModCommandArgs on the core's commands
 * manager (core/commands.cpp). Everything is registered under the calling
 * script's id, so the manager drops it when the script unloads.
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/game/commands.h"

#include <source2mod/ISource2ModScheduler.h>

#include <tier0/convar.h>

#include <sp_callable.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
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

        // ---- commands -------------------------------------------------------------

        // The context and the arguments of the command being run, as handles
        // the handler gets; freed when it returns.
        HandleType ContextType()
        {
            static const HandleType t = Handles().CreateType("Source2ModCommandContext", nullptr, 0, false);
            return t;
        }

        HandleType ArgsType()
        {
            static const HandleType t = Handles().CreateType("Source2ModCommandArgs", nullptr, 0, false);
            return t;
        }

        struct CommandCall
        {
            cell_t context;
            cell_t args;

            CommandCall(const Source2ModCommandContext& c, const Source2ModCommandArgs& a, PluginId iOwner)
            {
                context = Handles().Create(ContextType(), const_cast<Source2ModCommandContext*>(&c), iOwner);
                args = Handles().Create(ArgsType(), const_cast<Source2ModCommandArgs*>(&a), iOwner);
            }

            ~CommandCall()
            {
                Handles().Free(context, 0, true);
                Handles().Free(args, 0, true);
            }
        };

        const Source2ModCommandContext* ContextOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<const Source2ModCommandContext*>(ReadHandle(pCtx, iHandle, ContextType()));
        }

        const Source2ModCommandArgs* ArgsOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<const Source2ModCommandArgs*>(ReadHandle(pCtx, iHandle, ArgsType()));
        }

        ChatHandler MakeChatHandler(IPluginFunction* pFn, PluginId iOwner)
        {
            return ChatHandler([pFn, iOwner](const Source2ModCommandContext& c, const Source2ModCommandArgs& a, bool bPost)
            {
                CommandCall call(c, a, iOwner);
                sp::CallArgs args;
                args.PushCell(call.context);
                args.PushCell(call.args);
                args.PushCell(bPost ? 1 : 0);
                Invoke(pFn, args);
            });
        }

        const char* Permission(IPluginContext* pCtx, cell_t iAddr)
        {
            const char* p = LocalString(pCtx, iAddr);
            return *p ? p : nullptr;
        }

        IPluginFunction* Function(IPluginContext* pCtx, cell_t iId)
        {
            IPluginFunction* fn = pCtx->GetFunctionById(static_cast<funcid_t>(iId));
            if (!fn)
                pCtx->ThrowNativeError("Invalid function id (%X)", iId);
            return fn;
        }

        // RegisterConCommand(name, Source2ModChatHandler handler, permission = "")
        cell_t N_RegisterConCommand(IPluginContext* pCtx, const cell_t* pParams)
        {
            IPluginFunction* fn = Function(pCtx, pParams[2]);
            if (!fn)
                return 0;
            const PluginId owner = CallerId(pCtx);
            return static_cast<cell_t>(commands::commandsManager.RegisterConCommand(owner, LocalString(pCtx, pParams[1]),
                                                                                    MakeChatHandler(fn, owner), Permission(pCtx, pParams[3])));
        }

        cell_t N_RegisterChatListener(IPluginContext* pCtx, const cell_t* pParams)
        {
            IPluginFunction* fn = Function(pCtx, pParams[2]);
            if (!fn)
                return 0;
            const PluginId owner = CallerId(pCtx);
            return static_cast<cell_t>(commands::commandsManager.RegisterChatListener(owner, LocalString(pCtx, pParams[1]),
                                                                                      MakeChatHandler(fn, owner), Permission(pCtx, pParams[3])));
        }

        // HookConCommand(name, Source2ModCommandHandler handler, bool post)
        cell_t N_HookConCommand(IPluginContext* pCtx, const cell_t* pParams)
        {
            IPluginFunction* fn = Function(pCtx, pParams[2]);
            if (!fn)
                return 0;
            const PluginId owner = CallerId(pCtx);
            CommandHandler handler([fn, owner](const Source2ModCommandContext& c, const Source2ModCommandArgs& a, bool bPost) -> Action
            {
                CommandCall call(c, a, owner);
                sp::CallArgs args;
                args.PushCell(call.context);
                args.PushCell(call.args);
                args.PushCell(bPost ? 1 : 0);
                cell_t res = 0;
                Invoke(fn, args, &res);
                return static_cast<Action>(std::clamp<cell_t>(res, 0, 2));
            });
            return static_cast<cell_t>(commands::commandsManager.HookConCommand(owner, LocalString(pCtx, pParams[1]), std::move(handler), pParams[3] != 0));
        }

        cell_t N_Unregister(IPluginContext*, const cell_t* pParams)
        {
            return static_cast<ISource2ModCommands&>(commands::commandsManager).UnregisterConCommand(static_cast<Source2ModCommandId>(pParams[1]));
        }

        // ReplyToCommand(context, format, ...)
        cell_t N_ReplyToCommand(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Source2ModCommandContext* c = ContextOf(pCtx, pParams[1]);
            char msg[1024];
            if (c && FormatParams(pCtx, pParams, 2, msg, sizeof(msg)))
                commands::commandsManager.ReplyToCommand(*c, msg);
            return 0;
        }

        cell_t N_CtxGetPlayerSlot(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Source2ModCommandContext* c = ContextOf(pCtx, pParams[1]);
            return c ? c->GetPlayerSlot().Get() : -1;
        }

        cell_t N_CtxGetCommandTarget(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Source2ModCommandContext* c = ContextOf(pCtx, pParams[1]);
            return c ? c->GetCommandTarget() : 0;
        }

        cell_t N_CtxGetSource(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Source2ModCommandContext* c = ContextOf(pCtx, pParams[1]);
            return c ? static_cast<cell_t>(c->GetSource()) : 0;
        }

        cell_t N_CtxIsFromChat(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Source2ModCommandContext* c = ContextOf(pCtx, pParams[1]);
            return c && c->IsFromChat();
        }

        cell_t N_ArgsArgC(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Source2ModCommandArgs* a = ArgsOf(pCtx, pParams[1]);
            return a ? a->ArgC() : 0;
        }

        cell_t ToBuffer(IPluginContext* pCtx, cell_t iAddr, cell_t iMaxlen, const char* pszValue)
        {
            size_t written = 0;
            pCtx->StringToLocalUTF8(iAddr, iMaxlen, pszValue ? pszValue : "", &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_ArgsArg(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Source2ModCommandArgs* a = ArgsOf(pCtx, pParams[1]);
            return a ? ToBuffer(pCtx, pParams[3], pParams[4], a->Arg(pParams[2])) : 0;
        }

        cell_t N_ArgsArgS(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Source2ModCommandArgs* a = ArgsOf(pCtx, pParams[1]);
            return a ? ToBuffer(pCtx, pParams[2], pParams[3], a->ArgS()) : 0;
        }

        cell_t N_ArgsGetCommandString(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Source2ModCommandArgs* a = ArgsOf(pCtx, pParams[1]);
            return a ? ToBuffer(pCtx, pParams[2], pParams[3], a->GetCommandString()) : 0;
        }

        // ---- Source2ModCommandLine: text through the engine's tokenizer -----------

        // The engine's own CCommand, so a script splits a line exactly as the
        // engine does before it looks a ConCommand up -- it also breaks on
        // { } ( ) ' : ("say:x" is say), which a split on spaces would miss.
        HandleType CommandLineType()
        {
            static const HandleType t = Handles().CreateType("Source2ModCommandLine", [](void* p) { delete static_cast<CCommand*>(p); });
            return t;
        }

        const CCommand* CommandLineOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<const CCommand*>(ReadHandle(pCtx, iHandle, CommandLineType()));
        }

        // Source2ModCommandLine(text)
        cell_t N_LineCreate(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto* command = new CCommand();
            command->Tokenize(LocalString(pCtx, pParams[1]));
            const cell_t handle = Handles().Create(CommandLineType(), command, CallerId(pCtx));
            if (!handle)
                delete command;
            return handle;
        }

        cell_t N_LineArgC(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCommand* c = CommandLineOf(pCtx, pParams[1]);
            return c ? c->ArgC() : 0;
        }

        cell_t N_LineArg(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCommand* c = CommandLineOf(pCtx, pParams[1]);
            return c ? ToBuffer(pCtx, pParams[3], pParams[4], c->Arg(pParams[2])) : 0;
        }

        cell_t N_LineArgS(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCommand* c = CommandLineOf(pCtx, pParams[1]);
            return c ? ToBuffer(pCtx, pParams[2], pParams[3], c->ArgS()) : 0;
        }

        cell_t N_LineGetCommandString(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCommand* c = CommandLineOf(pCtx, pParams[1]);
            return c ? ToBuffer(pCtx, pParams[2], pParams[3], c->GetCommandString()) : 0;
        }

        // IsCommand(name): Arg(0) is `name`, case-insensitively, as the engine
        // matches a ConCommand ("SAY" runs say).
        cell_t N_LineIsCommand(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CCommand* c = CommandLineOf(pCtx, pParams[1]);
            return c && c->ArgC() > 0 && !V_stricmp(c->Arg(0), LocalString(pCtx, pParams[2]));
        }

        // ---- what the engine knows of ConCommands (ICvar) --------------------------

        // ListNames(prefix, hidden) -> ArrayList of strings; the script closes it.
        cell_t N_ListNames(IPluginContext* pCtx, const cell_t* pParams)
        {
            const std::string prefix = LocalString(pCtx, pParams[1]);
            const bool hidden = pParams[0] >= 2 && pParams[2];
            std::vector<std::string> names;
            if (g_pCVar)
            {
                for (ConCommandRef ref = g_pCVar->FindFirstConCommand(); ref.IsValidRef(); ref = g_pCVar->FindNextConCommand(ref))
                {
                    const ConCommandData* data = g_pCVar->GetConCommandData(ref);
                    if (!data || !data->GetName() || (!hidden && data->IsFlagSet(FCVAR_HIDDEN | FCVAR_DEVELOPMENTONLY)))
                        continue;
                    if (std::strncmp(data->GetName(), prefix.c_str(), prefix.size()) == 0)
                        names.emplace_back(data->GetName());
                }
            }
            return FillStringList(pCtx, 0, names, false, 64, CallerId(pCtx));
        }

        // Exists(name, hidden)
        cell_t N_Exists(IPluginContext* pCtx, const cell_t* pParams)
        {
            const bool hidden = pParams[0] >= 2 && pParams[2];
            return g_pCVar && g_pCVar->FindConCommand(LocalString(pCtx, pParams[1]), hidden).IsValidRef();
        }

        // GetInfo(name, help, maxlen, int flags[2])
        cell_t N_GetInfo(IPluginContext* pCtx, const cell_t* pParams)
        {
            cell_t* flags = nullptr;
            if (pCtx->LocalToPhysAddr(pParams[4], &flags) != SP_ERROR_NONE)
                return 0;
            flags[0] = flags[1] = 0;
            ToBuffer(pCtx, pParams[2], pParams[3], "");
            if (!g_pCVar)
                return 0;
            const ConCommandRef ref = g_pCVar->FindConCommand(LocalString(pCtx, pParams[1]), true);
            const ConCommandData* data = ref.IsValidRef() ? g_pCVar->GetConCommandData(ref) : nullptr;
            if (!data)
                return 0;
            ToBuffer(pCtx, pParams[2], pParams[3], data->GetHelpText());
            flags[0] = static_cast<cell_t>(data->GetFlags() & 0xFFFFFFFFu);
            flags[1] = static_cast<cell_t>(data->GetFlags() >> 32);
            return 1;
        }

        const sp_nativeinfo_t g_commandNatives[] = {
            { "Source2ModCommands.ListNames", N_ListNames },
            { "Source2ModCommands.Exists", N_Exists },
            { "Source2ModCommands.GetInfo", N_GetInfo },
            { "Source2ModCommandLine.Source2ModCommandLine", N_LineCreate },
            { "Source2ModCommandLine.ArgC", N_LineArgC },
            { "Source2ModCommandLine.Arg", N_LineArg },
            { "Source2ModCommandLine.ArgS", N_LineArgS },
            { "Source2ModCommandLine.GetCommandString", N_LineGetCommandString },
            { "Source2ModCommandLine.IsCommand", N_LineIsCommand },
            { "Source2ModCommands.RegisterConCommand", N_RegisterConCommand },
            { "Source2ModCommands.UnregisterConCommand", N_Unregister },
            { "Source2ModCommands.RegisterChatListener", N_RegisterChatListener },
            { "Source2ModCommands.UnregisterChatListener", N_Unregister },
            { "Source2ModCommands.HookConCommand", N_HookConCommand },
            { "Source2ModCommands.UnhookConCommand", N_Unregister },
            { "Source2ModCommands.ReplyToCommand", N_ReplyToCommand },
            { "Source2ModCommandContext.GetPlayerSlot", N_CtxGetPlayerSlot },
            { "Source2ModCommandContext.GetCommandTarget", N_CtxGetCommandTarget },
            { "Source2ModCommandContext.GetSource", N_CtxGetSource },
            { "Source2ModCommandContext.IsFromChat", N_CtxIsFromChat },
            { "Source2ModCommandArgs.ArgC", N_ArgsArgC },
            { "Source2ModCommandArgs.Arg", N_ArgsArg },
            { "Source2ModCommandArgs.ArgS", N_ArgsArgS },
            { "Source2ModCommandArgs.GetCommandString", N_ArgsGetCommandString },
            { nullptr, nullptr },
        };
    }

    cell_t LendCommandArgs(const Source2ModCommandArgs* pArgs, PluginId iOwner)
    {
        return Handles().Create(ArgsType(), const_cast<Source2ModCommandArgs*>(pArgs), iOwner);
    }

    cell_t LendCommandContext(const Source2ModCommandContext* pContext, PluginId iOwner)
    {
        return Handles().Create(ContextType(), const_cast<Source2ModCommandContext*>(pContext), iOwner);
    }

    const sp_nativeinfo_t* GetCommandNatives()
    {
        return g_commandNatives;
    }
}
