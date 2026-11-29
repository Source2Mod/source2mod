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
#include <dynlibutils/memaddr.hpp>
#include <dynlibutils/module.hpp>
#include "core/appsystem/appsystem.h"

#include <source2mod/ISource2ModModules.h>

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <string>
#include <string_view>

/// CModule::InitFromName, except that the game's server module is found
/// through its CreateInterface. Metamod's loader is a server.dll /
/// libserver.so of its own and is loaded first; on Windows GetModuleHandle
/// returns that one. Every by-name module lookup in the core goes through here.
bool InitModuleFromName(DynLibUtils::CModule& module, std::string_view strName, bool bExtension = false);

// windows.h can land after the SDK header dropped this macro, which would rename the method below.
#ifdef GetModuleHandle
#undef GetModuleHandle
#endif

class Source2ModModule : public ISource2ModModule
{
public:
    Source2ModModule() = default;
    explicit Source2ModModule(const char* pszName);
    explicit Source2ModModule(uintptr_t uPtr);

    bool InitFromName(const char* pszName, bool bExtension = false);
    bool InitFromMemory(uintptr_t uPtr);

    DynLibUtils::CModule& Raw() { return m_module; }

    ISource2ModMemory FindPattern(const char* pszPattern, ISource2ModMemory startAddress = ISource2ModMemory()) const override;
    ISource2ModMemory FindPatternInSection(const char* pszPattern, const char* pszSection, ISource2ModMemory startAddress = ISource2ModMemory()) const override;

    ISource2ModMemory GetVirtualTableByName(const char* pszName, bool bDecorated = false) const override;
    ISource2ModMemory GetFunctionByName(const char* pszName) const override;

    SectionInfo GetSectionByName(const char* pszName) const override;
    void* GetModuleHandle() const override;
    ISource2ModMemory GetModuleBase() const override;
    const char* GetModulePath() const override;
    const char* GetModuleName() const override;

    ISource2ModMemory GetVirtualTableByOffset(const char* pszName, std::ptrdiff_t iOffset, bool bDecorated = false) const override;
    ISource2ModMemory GetVirtualTableByBase(const char* pszName, const char* pszBaseName, bool bDecorated = false) const override;

private:
    DynLibUtils::CModule m_module;
    mutable std::string  m_cachedName;
};

namespace modules
{
    /// The one object per library everything else reads: the game's modules
    /// stay mapped, so the objects stay until the core goes.
    class ModulesManager final : public ISource2ModModules, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::Modules; }
        bool Init(char*, size_t) override { return true; }
        void Shutdown() override;

        Source2ModModule* Get(Source2ModModuleId eId) override;
        Source2ModModule* Get(const char* pszName) override;
        Source2ModModule* GetFromAddress(const void* pAddress) override;

        /// A class's vtable in the common modules, the first that has it; with
        /// the module it was found in. Says so when a later one has it too.
        void** FindVirtualTable(const char* pszClassName, const char* pszBaseName = nullptr, ISource2ModModule** ppFound = nullptr);

    private:
        Source2ModModule* Keep(std::unique_ptr<Source2ModModule> module);

        std::recursive_mutex m_lock;
        std::vector<std::unique_ptr<Source2ModModule>> m_modules;
        std::unordered_map<std::string, Source2ModModule*> m_byName;
    };

    extern ModulesManager modulesManager;
}

