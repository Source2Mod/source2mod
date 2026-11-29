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
#include "core/data/gameconfig.h"

#include "core/game/module.h"
#include "utils/paths.h"
#include "core/plugin.h"
#include "utils/log.h"
#include "utils/format.h"

#include <cstring>
#include <fstream>

namespace gameconfig
{
    GameConfig gameConfig;

    bool GameConfig::LoadSingle(const std::string& strPath, char* pszConf_error, int iConf_error_size)
    {
        std::ifstream ifs(strPath);
        if (!ifs)
        {
            utils::Format(pszConf_error, iConf_error_size, "Failed to open: %s", strPath.c_str());
            return false;
        }

#if _WIN32
        constexpr auto platform = "windows";
#else
        constexpr auto platform = "linux";
#endif

        try
        {
            // Inside the try: a malformed file is a load error, not an exception
            // escaping into startup.
            json j = json::parse(ifs);

            for (auto& [k, v] : j.items())
            {
                if (v.contains("signatures"))
                {
                    if (auto library = v["signatures"]["library"]; library.is_string())
                    {
                        m_umLibraries.try_emplace(k, library.get<std::string>());
                    }

                    if (auto signature = v["signatures"][platform]; signature.is_string())
                    {
                        m_umSignatures.try_emplace(k, signature.get<std::string>());
                    }
                }

                if (v.contains("offsets"))
                {
                    if (auto offset = v["offsets"][platform]; offset.is_number_integer())
                    {
                        m_umOffsets.try_emplace(k, offset.get<std::int64_t>());
                    }
                }

                if (v.contains("function") && v["function"].is_object())
                {
                    m_umFunctions.try_emplace(k, v["function"]);
                }

                if (v.contains("patches"))
                {
                    if (auto patch = v["patches"][platform]; patch.is_string())
                    {
                        m_umPatches.try_emplace(k, patch.get<std::string>());
                    }
                }
            }
        }
        catch (const std::exception& ex)
        {
            utils::Format(pszConf_error, iConf_error_size, "Parse error in %s: %s", strPath.c_str(), ex.what());
            return false;
        }

        return true;
    }

    bool GameConfig::Init(char* pszError, size_t uMaxlen)
    {
        char confError[255] = {};
        if (InitAll(paths::GetGamedataDirectory(), confError, sizeof(confError)))
            return true;

        utils::Format(pszError, uMaxlen, "Failed to load the gamedata. Error: %s", confError);
        return false;
    }

    bool GameConfig::InitAll(const std::string& strFolder, char* pszConf_error, int iConf_error_size)
    {
        m_sPath = strFolder;

        namespace fs = std::filesystem;

        std::vector<fs::path> files;

        // directory_iterator throws on a folder that is not there, and a source2mod
        // with no gamedata is a source2mod that resolves nothing rather than one that
        // fails to start.
        std::error_code ec;
        if (!fs::exists(strFolder, ec) || !fs::is_directory(strFolder, ec))
        {
            FP_WARN("No gamedata folder at '{}'; nothing to resolve.", strFolder);
            return true;
        }

        for (const auto& entry : fs::directory_iterator(strFolder, ec))
        {
            if (entry.path().extension() == ".json")
            {
                files.push_back(entry.path());
            }
        }

        std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b)
        {
            if (a.filename() == "gamedata.json") return true;
            if (b.filename() == "gamedata.json") return false;
            return a.filename() < b.filename();
        });

        for (const auto& file : files)
        {
            if (!LoadSingle(file.string(), pszConf_error, iConf_error_size))
            {
                return false;
            }
        }

        return true;
    }

    const std::string GameConfig::GetPath() { return m_sPath; }

    const char* GameConfig::GetLibrary(const char* pszName)
    {
        auto it = m_umLibraries.find(pszName);
        if (it == m_umLibraries.end())
        {
            return nullptr;
        }
        return it->second.c_str();
    }

    const char* GameConfig::GetSignature(const char* pszName)
    {
        auto it = m_umSignatures.find(pszName);
        if (it == m_umSignatures.end())
        {
            return nullptr;
        }
        return it->second.c_str();
    }

    const char* GameConfig::GetSymbol(const char* pszName)
    {
        // A symbol entry is stored in the signature field, marked with a leading
        // "@"; the symbol itself is everything after it.
        const char* pszSymbol = GetSignature(pszName);

        if (!pszSymbol || std::strlen(pszSymbol) <= 1)
        {
            FP_ERROR("Missing symbol: {}", pszName ? pszName : "(null)");
            return nullptr;
        }

        return pszSymbol + 1;
    }

    bool GameConfig::IsSymbol(const char* pszName)
    {
        const char* pszSigOrSymbol = GetSignature(pszName);

        if (!pszSigOrSymbol || pszSigOrSymbol[0] == '\0')
        {
            FP_ERROR("Missing signature or symbol: {}", pszName ? pszName : "(null)");
            return false;
        }

        return pszSigOrSymbol[0] == '@';
    }

    DynLibUtils::CModule* GameConfig::GetModule(const char* pszName)
    {
        const char* pszLibrary = GetLibrary(pszName);
        if (!pszLibrary)
            return nullptr;

        Source2ModModule* module = modules::modulesManager.Get(pszLibrary);
        if (!module)
        {
            FP_ERROR("Failed to load module '{}' for {}", pszLibrary, pszName ? pszName : "(null)");
            return nullptr;
        }
        return &module->Raw();
    }

    ISource2ModMemory GameConfig::ResolveSignature(const char* pszName)
    {
        DynLibUtils::CModule* pModule = GetModule(pszName);
        if (!pModule)
        {
            FP_ERROR("Invalid module for {}", pszName ? pszName : "(null)");
            return ISource2ModMemory();
        }

        // Scanning a module takes milliseconds: the core resolves most entries at
        // load, and an SDK helper's first call (ISource2ModFunctions::Find) asks
        // for the same names again. Found addresses are kept; the gamedata is
        // only read once.
        if (auto it = m_umAddresses.find(pszName); it != m_umAddresses.end())
            return ISource2ModMemory(it->second);

        void* pAddress = nullptr;

        if (IsSymbol(pszName))
        {
            const char* pszSymbol = GetSymbol(pszName);
            if (!pszSymbol)
            {
                FP_ERROR("Invalid symbol for {}", pszName ? pszName : "(null)");
                return ISource2ModMemory();
            }

            pAddress = pModule->GetFunctionByName(pszSymbol).GetPtr();
        }
        else
        {
            const char* pszSignature = GetSignature(pszName);
            if (!pszSignature)
            {
                FP_ERROR("Failed to find signature for {}", pszName ? pszName : "(null)");
                return ISource2ModMemory();
            }

            pAddress = pModule->FindPattern(DynLibUtils::ParsePattern(pszSignature)).GetPtr();
        }

        if (!pAddress)
        {
            FP_ERROR("Failed to find address for {}", pszName ? pszName : "(null)");
            return ISource2ModMemory();
        }

        m_umAddresses.emplace(pszName, pAddress);
        return ISource2ModMemory(pAddress);
    }

    void GameConfig::RememberAddress(const char* pszName, void* pAddress)
    {
        if (pszName && pAddress)
            m_umAddresses.emplace(pszName, pAddress);
    }

    const char* GameConfig::GetPatch(const char* pszName)
    {
        auto it = m_umPatches.find(pszName);
        if (it == m_umPatches.end())
        {
            return nullptr;
        }
        return it->second.c_str();
    }

    int GameConfig::GetOffset(const char* pszName)
    {
        auto it = m_umOffsets.find(pszName);
        if (it == m_umOffsets.end())
        {
            return -1;
        }
        return it->second;
    }

    const GameConfig::json* GameConfig::GetFunction(const char* pszName) const
    {
        auto it = m_umFunctions.find(pszName);
        return it == m_umFunctions.end() ? nullptr : &it->second;
    }

    bool GameConfig::HasSignature(const char* pszName) const
    {
        return m_umSignatures.find(pszName) != m_umSignatures.end();
    }
}
