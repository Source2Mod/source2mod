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
 * SourcePawn natives for source2mod/gameconfig.inc: Source2ModGameConfig on
 * the core's gamedata (core/gameconfig.cpp).
 */
#include "natives.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/data/gameconfig.h"
#include "core/game/module.h"
#include "core/runtime/shared.h"
#include "utils/format.h"

#include <source2mod/sdk/schema/classes/CBaseEntity.h>

#include <tier0/buffer_string.h>

#include <khook.hpp>
#include <sp_callable.h>

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {

        // enum Source2ModPlatform (gameconfig.inc)
        constexpr cell_t kPlatformLinux = 0;
        constexpr cell_t kPlatformWindows = 1;

        PluginId CallerId(IPluginContext* pCtx)
        {
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            return plugin ? plugin->Id() : 0;
        }

        // An optional string argument at params[n]: "" when the script was
        // compiled against an include without it.
        const char* OptionalString(IPluginContext* pCtx, const cell_t* pParams, int n)
        {
            return pParams[0] >= n ? LocalString(pCtx, pParams[n]) : "";
        }

        // A signature in a module, optionally only in one section (".text").
        uintptr_t FindSignature(const char* pszModuleName, const char* pszSignature, const char* pszSection)
        {
            Source2ModModule module(pszModuleName);
            if (!pszSection || !*pszSection)
                return module.FindPattern(pszSignature).GetAddr();
            if (!module.GetSectionByName(pszSection).IsValid())
                return 0;
            return module.FindPatternInSection(pszSignature, pszSection).GetAddr();
        }

        // ---- Source2ModGameConfig ------------------------------------------------------

        cell_t ToBuffer(IPluginContext* pCtx, cell_t iAddr, cell_t iMaxlen, const char* pszValue)
        {
            if (!pszValue)
                return 0;
            pCtx->StringToLocalUTF8(iAddr, iMaxlen, pszValue, nullptr);
            return 1;
        }

        cell_t N_GCGetLibrary(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[2], pParams[3], gameconfig::gameConfig.GetLibrary(LocalString(pCtx, pParams[1])));
        }

        cell_t N_GCGetSignature(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[2], pParams[3], gameconfig::gameConfig.GetSignature(LocalString(pCtx, pParams[1])));
        }

        cell_t N_GCGetSymbol(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[2], pParams[3], gameconfig::gameConfig.GetSymbol(LocalString(pCtx, pParams[1])));
        }

        cell_t N_GCGetPatch(IPluginContext* pCtx, const cell_t* pParams)
        {
            return ToBuffer(pCtx, pParams[2], pParams[3], gameconfig::gameConfig.GetPatch(LocalString(pCtx, pParams[1])));
        }

        cell_t N_GCGetOffset(IPluginContext* pCtx, const cell_t* pParams)
        {
            return gameconfig::gameConfig.GetOffset(LocalString(pCtx, pParams[1]));
        }

        cell_t N_GCIsSymbol(IPluginContext* pCtx, const cell_t* pParams)
        {
            return gameconfig::gameConfig.IsSymbol(LocalString(pCtx, pParams[1]));
        }

        cell_t N_GCGetPlatform(IPluginContext*, const cell_t*)
        {
#if defined(_WIN32)
            return kPlatformWindows;
#else
            return kPlatformLinux;
#endif
        }

        // Resolves(const char[] name): the entry's signature or symbol is found.
        cell_t N_GCResolves(IPluginContext* pCtx, const cell_t* pParams)
        {
            return gameconfig::gameConfig.ResolveSignature(LocalString(pCtx, pParams[1])).GetAddr() != 0;
        }

        // SignatureMatches(const char[] module, const char[] signature, const char[] section = "")
        cell_t N_GCSignatureMatches(IPluginContext* pCtx, const cell_t* pParams)
        {
            return FindSignature(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]), OptionalString(pCtx, pParams, 3)) != 0;
        }

        // ResolveSignature(const char[] name): the entry's address, as a SchemaObject; 0 when it does not resolve.
        cell_t N_GCResolveSignature(IPluginContext* pCtx, const cell_t* pParams)
        {
            return SchemaObjectForPointer(gameconfig::gameConfig.ResolveSignature(LocalString(pCtx, pParams[1])).GetPtr());
        }

        // ---- Source2ModModule: a module of the game (ISource2ModModule) ---------------
        // Addresses come back as SchemaObjects, so Source2ModSchema's *At
        // natives read and write at them and Source2ModMemory steps from them.

        HandleType ModuleType()
        {
            static const HandleType t = Handles().CreateType("Source2ModModule", [](void* p) { delete static_cast<Source2ModModule*>(p); });
            return t;
        }

        Source2ModModule* ModuleOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<Source2ModModule*>(ReadHandle(pCtx, iHandle, ModuleType()));
        }

        cell_t Address(const ISource2ModMemory& memory)
        {
            return SchemaObjectForPointer(memory.GetPtr());
        }

        // Source2ModModule(name): null when no such module is loaded.
        cell_t N_ModCreate(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto* module = new Source2ModModule(LocalString(pCtx, pParams[1]));
            if (!module->GetModuleBase())
            {
                delete module;
                return 0;
            }
            const cell_t handle = Handles().Create(ModuleType(), module, CallerId(pCtx));
            if (!handle)
                delete module;
            return handle;
        }

        // FindPattern(pattern, section = "")
        cell_t N_ModFindPattern(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModModule* module = ModuleOf(pCtx, pParams[1]);
            if (!module)
                return 0;
            const char* pattern = LocalString(pCtx, pParams[2]);
            const char* section = OptionalString(pCtx, pParams, 3);
            if (!*section)
                return Address(module->FindPattern(pattern));
            if (!module->GetSectionByName(section).IsValid())
                return 0;
            return Address(module->FindPatternInSection(pattern, section));
        }

        // GetFunctionByName(symbol)
        cell_t N_ModGetFunctionByName(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModModule* module = ModuleOf(pCtx, pParams[1]);
            return module ? Address(module->GetFunctionByName(LocalString(pCtx, pParams[2]))) : 0;
        }

        // GetVirtualTable(className, decorated = false)
        cell_t N_ModGetVirtualTable(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModModule* module = ModuleOf(pCtx, pParams[1]);
            return module ? Address(module->GetVirtualTableByName(LocalString(pCtx, pParams[2]), pParams[3] != 0)) : 0;
        }

        // GetVirtualTableByBase(className, baseName, decorated = false)
        cell_t N_ModGetVirtualTableByBase(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModModule* module = ModuleOf(pCtx, pParams[1]);
            return module ? Address(module->GetVirtualTableByBase(LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]), pParams[4] != 0)) : 0;
        }

        // GetVirtualTableByOffset(className, offset, decorated = false)
        cell_t N_ModGetVirtualTableByOffset(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModModule* module = ModuleOf(pCtx, pParams[1]);
            return module ? Address(module->GetVirtualTableByOffset(LocalString(pCtx, pParams[2]), pParams[3], pParams[4] != 0)) : 0;
        }

        cell_t N_ModGetBase(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModModule* module = ModuleOf(pCtx, pParams[1]);
            return module ? Address(module->GetModuleBase()) : 0;
        }

        // GetName(buffer, maxlen) / GetPath(buffer, maxlen)
        template <const char* (Source2ModModule::*Get)() const>
        cell_t N_ModText(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModModule* module = ModuleOf(pCtx, pParams[1]);
            const char* text = module ? (module->*Get)() : nullptr;
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], text ? text : "", &written);
            return static_cast<cell_t>(written);
        }

        // GetSection(name, &start, &size): false when the module has no such section.
        cell_t N_ModGetSection(IPluginContext* pCtx, const cell_t* pParams)
        {
            Source2ModModule* module = ModuleOf(pCtx, pParams[1]);
            if (!module)
                return 0;
            const auto section = module->GetSectionByName(LocalString(pCtx, pParams[2]));
            if (!section.IsValid())
                return 0;
            cell_t* start = nullptr;
            cell_t* size = nullptr;
            if (pCtx->LocalToPhysAddr(pParams[3], &start) == SP_ERROR_NONE && start)
                *start = SchemaObjectForPointer(reinterpret_cast<void*>(section.base));
            if (pCtx->LocalToPhysAddr(pParams[4], &size) == SP_ERROR_NONE && size)
                *size = static_cast<cell_t>(section.size);
            return 1;
        }

        // ---- Source2ModMemory: stepping from an address (ISource2ModMemory) ----------

        ISource2ModMemory MemoryOf(IPluginContext* pCtx, cell_t iObject)
        {
            if (iObject == 0)
            {
                pCtx->ThrowNativeError("Null address");
                return ISource2ModMemory();
            }
            return ISource2ModMemory(SchemaObjectPointer(pCtx, iObject));
        }

        // Offset(object, offset)
        cell_t N_MemOffset(IPluginContext* pCtx, const cell_t* pParams)
        {
            const ISource2ModMemory memory = MemoryOf(pCtx, pParams[1]);
            return memory ? Address(memory.Offset(pParams[2])) : 0;
        }

        // Deref(object, times = 1): the pointer stored there; 0 when it is null.
        cell_t N_MemDeref(IPluginContext* pCtx, const cell_t* pParams)
        {
            const ISource2ModMemory memory = MemoryOf(pCtx, pParams[1]);
            return memory ? Address(memory.Deref(pParams[2])) : 0;
        }

        // FollowNearCall(object, opcodeOffset = 1, nextInstructionOffset = 5)
        cell_t N_MemFollowNearCall(IPluginContext* pCtx, const cell_t* pParams)
        {
            const ISource2ModMemory memory = MemoryOf(pCtx, pParams[1]);
            return memory ? Address(memory.FollowNearCall(pParams[2], pParams[3])) : 0;
        }

        // ResolveRelativeAddress(object, registerOffset = 0, nextInstructionOffset = 4)
        cell_t N_MemResolveRelativeAddress(IPluginContext* pCtx, const cell_t* pParams)
        {
            const ISource2ModMemory memory = MemoryOf(pCtx, pParams[1]);
            return memory ? Address(memory.ResolveRelativeAddress(pParams[2], pParams[3])) : 0;
        }

        // Format(object, buffer, maxlen): "0x7f1234..." for a log line; "0x0" for null.
        cell_t N_MemFormat(IPluginContext* pCtx, const cell_t* pParams)
        {
            const uintptr_t address = pParams[1] ? reinterpret_cast<uintptr_t>(SchemaObjectPointer(pCtx, pParams[1])) : 0;
            char text[32];
            utils::Format(text, sizeof(text), "0x%" PRIxPTR, address);
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], text, &written);
            return static_cast<cell_t>(written);
        }

        // Distance(from, to): to - from in bytes, for offsets inside a module.
        cell_t N_MemDistance(IPluginContext* pCtx, const cell_t* pParams)
        {
            const ISource2ModMemory from = MemoryOf(pCtx, pParams[1]);
            const ISource2ModMemory to = MemoryOf(pCtx, pParams[2]);
            return (from && to) ? static_cast<cell_t>(static_cast<intptr_t>(to.GetAddr() - from.GetAddr())) : 0;
        }

        const sp_nativeinfo_t g_gameConfigNatives[] = {
            { "Source2ModGameConfig.ResolveSignature", N_GCResolveSignature },
            { "Source2ModModule.Source2ModModule", N_ModCreate },
            { "Source2ModModule.FindPattern", N_ModFindPattern },
            { "Source2ModModule.GetFunctionByName", N_ModGetFunctionByName },
            { "Source2ModModule.GetVirtualTable", N_ModGetVirtualTable },
            { "Source2ModModule.GetVirtualTableByBase", N_ModGetVirtualTableByBase },
            { "Source2ModModule.GetVirtualTableByOffset", N_ModGetVirtualTableByOffset },
            { "Source2ModModule.Base.get", N_ModGetBase },
            { "Source2ModModule.GetName", N_ModText<&Source2ModModule::GetModuleName> },
            { "Source2ModModule.GetPath", N_ModText<&Source2ModModule::GetModulePath> },
            { "Source2ModModule.GetSection", N_ModGetSection },
            { "Source2ModMemory.Offset", N_MemOffset },
            { "Source2ModMemory.Deref", N_MemDeref },
            { "Source2ModMemory.FollowNearCall", N_MemFollowNearCall },
            { "Source2ModMemory.ResolveRelativeAddress", N_MemResolveRelativeAddress },
            { "Source2ModMemory.Format", N_MemFormat },
            { "Source2ModMemory.Distance", N_MemDistance },
            { "Source2ModGameConfig.GetLibrary", N_GCGetLibrary },
            { "Source2ModGameConfig.GetSignature", N_GCGetSignature },
            { "Source2ModGameConfig.GetSymbol", N_GCGetSymbol },
            { "Source2ModGameConfig.GetPatch", N_GCGetPatch },
            { "Source2ModGameConfig.GetOffset", N_GCGetOffset },
            { "Source2ModGameConfig.IsSymbol", N_GCIsSymbol },
            { "Source2ModGameConfig.GetPlatform", N_GCGetPlatform },
            { "Source2ModGameConfig.Resolves", N_GCResolves },
            { "Source2ModGameConfig.SignatureMatches", N_GCSignatureMatches },
            { nullptr, nullptr },
        };
    }

    const sp_nativeinfo_t* GetGameConfigNatives()
    {
        return g_gameConfigNatives;
    }
}
