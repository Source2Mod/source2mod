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
 * As a special exception, Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl gives
 * you permission to link the code of this program (as well as its derivative
 * works) to "Counter-Strike 2," "Source 2," "Steam," and any Game MODs or
 * server software running on software by Valve Corporation. You must obey the
 * GNU General Public License in all respects for all other code used.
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

#include <source2mod/ISource2ModFunctions.h>

#include <memory>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace functions
{
    /// One game function: gamedata-described (Find) or plugin-described (Create).
    class CFunction final : public ISource2ModFunction
    {
    public:
        const char* GetName() const override { return name.c_str(); }
        Source2ModType GetReturnType() const override { return returnType; }
        int GetParamCount() const override { return static_cast<int>(params.size()); }
        Source2ModType GetParamType(int iIndex) const override;
        bool IsVirtual() const override { return vtableIndex >= 0; }
        bool IsMember() const override { return member; }
        void* GetAddress(void* pThis = nullptr, bool bBypassHooks = false) const override;
        bool CheckCall(Source2ModType eRet, const Source2ModType* pTypes, int iCount) const override;

        std::string name;
        PluginId owner = 0;             // 0: the core's (Find)
        void* address = nullptr;        // null for a virtual
        void** vtable = nullptr;        // a virtual through one class's vtable
        int vtableIndex = -1;
        bool member = false;
        Source2ModType returnType = Source2ModType::Void;
        std::vector<Source2ModType> params;

    private:
        // Call shapes already reported as not matching, so a call in a loop
        // does not flood the console.
        mutable std::unordered_set<std::string> reported_;
    };

    class FunctionsManager final : public ISource2ModFunctions, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::Functions; }

        ISource2ModFunction* Find(const char* pszName) override;
        ISource2ModFunction* Create(void* pAddress, void** ppVtable, int iVtableIndex, bool bIsMember, Source2ModType eReturnType, const Source2ModType* pParams, int iCount) override { return Create(PluginId(0), pAddress, ppVtable, iVtableIndex, bIsMember, eReturnType, pParams, iCount); }
        ISource2ModFunction* Create(PluginId iOwner, void* pAddress, void** ppVtable, int iVtableIndex, bool bIsMember,
                                    Source2ModType eReturnType, const Source2ModType* pParams, int iCount);
        void Destroy(ISource2ModFunction* pFunction) override;

        ISource2ModFunction* FromGameConfig(const char* pszName, const FunctionTypes& types) override { return FromGameConfig(PluginId(0), pszName, types); }
        ISource2ModFunction* FromGameConfig(PluginId iOwner, const char* pszName, const FunctionTypes& types);
        ISource2ModFunction* FromSignature(ISource2ModModule* pModule, const char* pszSignature, const FunctionTypes& types, const char* pszSection = "") override { return FromSignature(PluginId(0), pModule, pszSignature, types, pszSection); }
        ISource2ModFunction* FromSignature(PluginId iOwner, ISource2ModModule* pModule, const char* pszSignature,
                                           const FunctionTypes& types, const char* pszSection = "");
        ISource2ModFunction* FromSignatureRelative(ISource2ModModule* pModule, const char* pszSignature, int iOffset, int iNextInstructionOffset, const FunctionTypes& types, const char* pszSection = "") override { return FromSignatureRelative(PluginId(0), pModule, pszSignature, iOffset, iNextInstructionOffset, types, pszSection); }
        ISource2ModFunction* FromSignatureRelative(PluginId iOwner, ISource2ModModule* pModule, const char* pszSignature, int iOffset,
                                                   int iNextInstructionOffset, const FunctionTypes& types, const char* pszSection = "");
        ISource2ModFunction* FromSymbol(ISource2ModModule* pModule, const char* pszSymbol, const FunctionTypes& types) override { return FromSymbol(PluginId(0), pModule, pszSymbol, types); }
        ISource2ModFunction* FromSymbol(PluginId iOwner, ISource2ModModule* pModule, const char* pszSymbol, const FunctionTypes& types);
        ISource2ModFunction* FromVirtualTable(ISource2ModModule* pModule, const char* pszClassName, int iIndex, const FunctionTypes& types, const char* pszBaseName = "") override { return FromVirtualTable(PluginId(0), pModule, pszClassName, iIndex, types, pszBaseName); }
        ISource2ModFunction* FromVirtualTable(PluginId iOwner, ISource2ModModule* pModule, const char* pszClassName, int iIndex,
                                              const FunctionTypes& types, const char* pszBaseName = "");
        ISource2ModFunction* FromVirtual(int iIndex, const FunctionTypes& types) override { return FromVirtual(PluginId(0), iIndex, types); }
        ISource2ModFunction* FromDatamap(const char* pszClassName, const char* pszFunctionName, const FunctionTypes& types) override { return FromDatamap(PluginId(0), pszClassName, pszFunctionName, types); }
        ISource2ModFunction* FromDatamap(PluginId iOwner, const char* pszClassName, const char* pszFunctionName, const FunctionTypes& types);
        /// The address of a think, touch or use function by name; null when the class or the name is unknown.
        static void* FindDatamapFunction(const char* pszClassName, const char* pszFunctionName);
        ISource2ModFunction* FromVirtual(PluginId iOwner, int iIndex, const FunctionTypes& types);

        /// A signature in a module, optionally only in one section; 0 when it does not match.
        static uintptr_t FindSignature(ISource2ModModule* pModule, const char* pszSignature, const char* pszSection);

        /// What a gamedata "function" names a type, false for an unknown one.
        static bool ParseType(const std::string& strText, Source2ModType& eOut);
        static const char* TypeName(Source2ModType eType);

        void RemoveAllForPlugin(PluginId iId) override;

    private:
        // Find() results, misses included (null), so a missing entry is
        // reported once.
        std::unordered_map<std::string, std::unique_ptr<CFunction>> byName_;
        std::vector<std::unique_ptr<CFunction>> created_;
    };

    extern FunctionsManager functionsManager;
}
