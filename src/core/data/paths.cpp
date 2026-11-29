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
#include "core/data/paths.h"
#include "utils/paths.h"

#include "core/plugins/pluginmanager.h"
#include "utils/log.h"

#include <filesystem>

namespace paths
{
    PathsManager pathsManager;

    void EnsureLayout()
    {
        namespace fs = std::filesystem;

        for (const auto& dir : { GetRootDirectory(), GetConfigsDirectory(), GetGamedataDirectory(), GetLogsDirectory(),
                                 GetPluginsDirectory(), GetSharedDirectory(), GetDumpsDirectory() })
        {
            std::error_code ec;

            if (fs::exists(dir, ec))
                continue;

            if (fs::create_directories(dir, ec); ec)
                FP_WARN("Could not create '{}': {}", dir, ec.message());
            else
                FP_DEBUG("Created '{}'", dir);
        }
    }

    namespace
    {
        // Built on first use: the game directory is not known until the engine
        // is up, so none of these can be initialised statically.
        const char* Cached(std::string& strSlot, std::string (*pfnBuild)())
        {
            if (strSlot.empty())
                strSlot = pfnBuild();

            return strSlot.c_str();
        }
    }

    const char* PathsManager::GameDirectory()     { return Cached(m_sGame,     &paths::GameDirectory); }
    const char* PathsManager::RootDirectory()     { return Cached(m_sRoot,     &paths::GetRootDirectory); }
    const char* PathsManager::ConfigsDirectory()  { return Cached(m_sConfigs,  &paths::GetConfigsDirectory); }
    const char* PathsManager::GamedataDirectory() { return Cached(m_sGamedata, &paths::GetGamedataDirectory); }
    const char* PathsManager::LogsDirectory()     { return Cached(m_sLogs,     &paths::GetLogsDirectory); }
    const char* PathsManager::PluginsDirectory()  { return Cached(m_sPlugins,  &paths::GetPluginsDirectory); }
    const char* PathsManager::SharedDirectory()   { return Cached(m_sShared,   &paths::GetSharedDirectory); }

    const char* PathsManager::PluginConfigDirectory(PluginId iOwner)
    {
        if (auto it = m_PluginConfigs.find(iOwner); it != m_PluginConfigs.end())
            return it->second.c_str();

        for (auto& plugin : pluginManager.m_plugins)
        {
            if (!plugin || plugin->id != iOwner || !plugin->api)
                continue;

            namespace fs = std::filesystem;

            // The plugin's name: its file without .smx ("redirect_manager"),
            // which is the "name" of its plugin-metadata.json -- not GetName(),
            // the display name ("Redirect Manager"), which may change and has
            // spaces.
            const std::string name = fs::path(plugin->path).stem().string();
            if (name.empty())
                return nullptr;

            std::string directory = GetPluginConfigDirectory(name);

            // Before, the folder was named after GetName(): such a folder is
            // moved over once, so a server keeps its configs.
            const char* pszDisplayName = plugin->api->GetName();
            if (pszDisplayName && *pszDisplayName && name != pszDisplayName)
            {
                const std::string legacy = GetPluginConfigDirectory(pszDisplayName);

                std::error_code ec;
                if (fs::is_directory(legacy, ec) && !fs::exists(directory, ec))
                {
                    fs::rename(legacy, directory, ec);
                    if (ec)
                        FP_WARN("Could not move the configs of {} from '{}' to '{}': {}", name, legacy, directory, ec.message());
                    else
                        FP_INFO("Moved the configs of {} from '{}' to '{}'", name, legacy, directory);
                }
                else if (fs::is_directory(legacy, ec))
                {
                    FP_WARN("Both '{}' and '{}' exist: {} reads '{}', the old folder is left alone", legacy, directory, name, directory);
                }
            }

            auto [iter, _] = m_PluginConfigs.emplace(iOwner, std::move(directory));
            return iter->second.c_str();
        }

        return nullptr;
    }
}
