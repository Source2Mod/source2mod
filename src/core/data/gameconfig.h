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
#include <dynlibutils/module.hpp>
#include <keyvalues.h>
#include <nlohmann/json.hpp>
#include <source2mod/ISource2ModGameConfig.h>

#include <string>
#include <unordered_map>

#undef snprintf

namespace gameconfig
{
    class GameConfig : public ISource2ModGameConfig, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::GameConfig; }
        bool Init(char* pszError, size_t uMaxlen) override;

        using json = nlohmann::json;
        bool LoadSingle(const std::string& strPath, char* pszConf_error, int iConf_error_size);
        bool InitAll(const std::string& strFolder, char* pszConf_error, int iConf_error_size);
        const std::string GetPath();
        const char* GetLibrary(const char* pszName) override;
        const char* GetSignature(const char* pszName) override;
        const char* GetSymbol(const char* pszName) override;
        const char* GetPatch(const char* pszName) override;

    public:
        /// Whether the gamedata entry is a symbol (an "@"-prefixed name) rather
        /// than a byte pattern.
        bool IsSymbol(const char* pszName) override;

        /// The module named by the entry's "library" field, loaded on first use.
        /// Null when the entry names no library, or one that is not loaded.
        DynLibUtils::CModule* GetModule(const char* pszName);

        /// Resolves a gamedata entry to an address: by exported symbol when the
        /// entry is "@"-prefixed, by pattern scan otherwise.
        ISource2ModMemory ResolveSignature(const char* pszName) override;

        /// Keeps an address found by a scan of its own (addresses::FindSignature),
        /// so a later ResolveSignature of the name does not scan again.
        void RememberAddress(const char* pszName, void* pAddress);

        int GetOffset(const char* pszName) override;

        /// The entry's "function" object (ISource2ModFunctions.h), or null.
        const json* GetFunction(const char* pszName) const;

        /// Whether the entry has a pattern or symbol (as opposed to an offset).
        bool HasSignature(const char* pszName) const;

    private:
        std::string m_sPath;
        // use Valve KeyValues in the future.
        // since we'd better make '\' easier.
        json m_json;
        std::unordered_map<std::string, int> m_umOffsets;
        std::unordered_map<std::string, std::string> m_umSignatures;
        std::unordered_map<std::string, void*> m_umAddresses;
        std::unordered_map<std::string, std::string> m_umLibraries;
        std::unordered_map<std::string, std::string> m_umPatches;
        std::unordered_map<std::string, json> m_umFunctions;

        /// Modules loaded on demand by GetModule, keyed by library name.
    };

    extern GameConfig gameConfig;
}
