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
#pragma once
#include "core/appsystem/appsystem.h"
#include "core/hooks/hookid.h"
#include "core/runtime/shared.h"
#include "core/hooks/virtualhooks.h"

#include <source2mod/ISource2ModCommands.h>

#include <functional>

class CCommand;
class CCommandContext;

namespace commands {
    struct CommandEntry
    {
        PluginId owner;
        Source2ModHookId id;           // what the Register* call returned; the three aliases share it
        CommandHandler handler;
        bool post;
        ChatHandler chatSource;     // a chat command / ConCommand: what it was registered with, for UnregisterX(handler)
        std::string command;        // a chat command / ConCommand: its bare name, what "Overrides" is keyed by
        std::string permission;     // what a player needs to run it; "" for everybody
        bool chatOnly = false;      // a chat listener: only from a chat trigger, never the console
    };

    inline CommandHandler WrapVoidHandler(const ChatHandler& fn)
    {
        return [fn](const Source2ModCommandContext& ctx, const Source2ModCommandArgs& args, bool post) -> Action
        {
            fn(ctx, args, post);
            return Action::Ignore;
        };
    }

    void InitCommands();
    void DestructCommands();

    void ConCommandRouter(const CCommandContext &ctx, const CCommand &args);
    /// `source` is where it was typed: the console, or chat through one of
    /// the triggers (the chat path in virtualhooks.cpp says which).
    Action DispatchConsoleListener(const CCommandContext &ctx, const CCommand &args, bool post,
                                   Source2ModCommandSource source = Source2ModCommandSource::Console);
    /// Whether a chat command / ConCommand / chat listener of a Source2Mod
    /// plugin has this name -- what a silent chat trigger hides the line for.
    bool HasChatCommand(const char* name);

    /// Takes a command out of CCvar (callbacks, name table, list), so the name
    /// is free again; false when the table does not look as expected, or when
    /// @p expectedIndex is given and the name now belongs to another command.
    bool ReleaseConCommandName(const char* name, uint16 expectedIndex = 0xFFFF);

    class CommandsManager : public ISource2ModCommands, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::Commands; }
        bool Init(char*, size_t) override { InitCommands(); return true; }
        void Shutdown() override { DestructCommands(); }


        Source2ModChatListenerId RegisterChatListener(const char* pchName, ChatHandler handler, const char* pchPermission) override { const PluginId owner = PluginId(0); return RegisterChatListener(owner, pchName, std::move(handler), pchPermission); }
        bool UnregisterChatListener(const char* pchName, const ChatHandler& handler) override { return UnregisterChatListener(PluginId(0), pchName, handler); }
        bool UnregisterChatListener(Source2ModChatListenerId id) override { return Unregister(id); }
        Source2ModCommandId RegisterConCommand(const char* pchName, ChatHandler handler, const char* pchPermission) override { const PluginId owner = PluginId(0); return RegisterConCommand(owner, pchName, std::move(handler), pchPermission); }
        bool UnregisterConCommand(const char* pchName, const ChatHandler& handler) override { return UnregisterConCommand(PluginId(0), pchName, handler); }
        bool UnregisterConCommand(Source2ModCommandId id) override { return Unregister(id); }
        Source2ModCommandHookId HookConCommand(const char* pchName, CommandHandler handler, bool post) override { const PluginId owner = PluginId(0); return HookConCommand(owner, pchName, std::move(handler), post); }
        bool UnhookConCommand(const char* pchName, const CommandHandler& handler, bool post) override { return UnhookConCommand(PluginId(0), pchName, handler, post); }
        bool UnhookConCommand(Source2ModCommandHookId id) override { return Unregister(id); }
        void ReplyToCommand(const Source2ModCommandContext& ctx, const char* pszMessage) override;
        void ExecuteClientCommand(CPlayerSlot slot, const char* command) override;
        void ExecuteClientCommandFromServer(CPlayerSlot slot, const char* command) override;

        // The same with the owner spelled out: what the calls above resolve
        // to, and what the core itself calls.
        Source2ModChatListenerId RegisterChatListener(PluginId owner, const char* pchName, ChatHandler handler, const char* pchPermission = nullptr);
        bool UnregisterChatListener(PluginId owner, const char* pchName, const ChatHandler& handler);
        Source2ModCommandId RegisterConCommand(PluginId owner, const char* pchName, ChatHandler handler, const char* pchPermission = nullptr);
        bool UnregisterConCommand(PluginId owner, const char* pchName, const ChatHandler& handler);
        Source2ModCommandHookId HookConCommand(PluginId owner, const char* pchName, CommandHandler handler, bool post);
        bool UnhookConCommand(PluginId owner, const char* pchName, const CommandHandler& handler, bool post);
        bool Unregister(Source2ModHookId id);
    public:
        void RemoveAllForPlugin(PluginId id) override;
        void UnlockConCommands();

    private:
        // The three names a chat command / ConCommand listens on.
        static void AddAliases(PluginId owner, Source2ModHookId id, const char* pchName, const ChatHandler& handler, const char* pchPermission, bool chatOnly,
                               const std::vector<std::string>& consoleAliases = {});
        // A console alias (sm_<name>, s2m_<name>) on a free name; false when it is taken.
        static bool ClaimConsoleAlias(PluginId owner, const std::string& alias);
        static bool RemoveAliases(PluginId owner, const char* pchName, const ChatHandler& handler);
    };

    extern CommandsManager commandsManager;
}
