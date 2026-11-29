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
 * Authors:
 *   - Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl
 *
 * Project: Source2Mod
 */
#include "core/plugins/features.h"

#include "core/data/cookies.h"
#include "core/game/gamesystems.h"
#include "core/game/geoip.h"
#include "core/plugins/pluginapi.h"
#include "sourcepawn/natives.h"

#include <cstring>
#include <string>
#include <unordered_set>

namespace features
{
    FeaturesManager featuresManager;

    Source2ModFeatureStatus FeaturesManager::NativeStatus(const char* pszName)
    {
        // The core's table never changes after it is built.
        static const std::unordered_set<std::string> s_core = []
        {
            std::unordered_set<std::string> names;
            for (const sp_nativeinfo_t* n = sourcepawn::GetCoreNatives(); n->name; ++n)
                names.insert(n->name);
            return names;
        }();

        if (s_core.count(pszName))
            return SOURCE2MOD_FEATURE_AVAILABLE;

        switch (sourcepawn::pluginsys::NativeStatus(pszName))
        {
        case 1:  return SOURCE2MOD_FEATURE_AVAILABLE;
        case 0:  return SOURCE2MOD_FEATURE_UNAVAILABLE;
        default: return SOURCE2MOD_FEATURE_UNKNOWN;
        }
    }

    Source2ModFeatureStatus FeaturesManager::CapabilityStatus(const char* pszName)
    {
        bool available;
        if (!strcmp(pszName, SOURCE2MOD_CAPABILITY_SOURCEPAWN))
            available = true;
        else if (!strcmp(pszName, SOURCE2MOD_CAPABILITY_GEOIP))
            available = geoip::geoIpManager.IsLoaded();
        else if (!strcmp(pszName, SOURCE2MOD_CAPABILITY_CLIENTPREFS))
            available = cookies::cookiesManager.IsConnected();
        else if (!strcmp(pszName, SOURCE2MOD_CAPABILITY_GAMESYSTEMS))
            available = gamesystems::gameSystemsManager.IsAvailable();
        else
            return SOURCE2MOD_FEATURE_UNKNOWN;

        return available ? SOURCE2MOD_FEATURE_AVAILABLE : SOURCE2MOD_FEATURE_UNAVAILABLE;
    }

    Source2ModFeatureStatus FeaturesManager::GetFeatureStatus(Source2ModFeatureType eType, const char* pszName)
    {
        if (!pszName || !*pszName)
            return SOURCE2MOD_FEATURE_UNKNOWN;

        switch (eType)
        {
        case SOURCE2MOD_FEATURE_NATIVE:
            return NativeStatus(pszName);
        case SOURCE2MOD_FEATURE_CAPABILITY:
            return CapabilityStatus(pszName);
        case SOURCE2MOD_FEATURE_INTERFACE:
            // A name the factory does not know is as unknown as one that
            // never existed; there is no telling the two apart from here.
            return PluginApi::IsInterfaceServed(pszName) ? SOURCE2MOD_FEATURE_AVAILABLE : SOURCE2MOD_FEATURE_UNKNOWN;
        case SOURCE2MOD_FEATURE_LIBRARY:
            return sourcepawn::pluginsys::LibraryAvailable(pszName) ? SOURCE2MOD_FEATURE_AVAILABLE : SOURCE2MOD_FEATURE_UNKNOWN;
        }
        return SOURCE2MOD_FEATURE_UNKNOWN;
    }

    bool FeaturesManager::IsNativeAvailable(const char* pszName)
    {
        return GetFeatureStatus(SOURCE2MOD_FEATURE_NATIVE, pszName) == SOURCE2MOD_FEATURE_AVAILABLE;
    }

    bool FeaturesManager::IsInterfaceAvailable(const char* pszIface)
    {
        return GetFeatureStatus(SOURCE2MOD_FEATURE_INTERFACE, pszIface) == SOURCE2MOD_FEATURE_AVAILABLE;
    }

    bool FeaturesManager::IsLibraryAvailable(const char* pszName)
    {
        return GetFeatureStatus(SOURCE2MOD_FEATURE_LIBRARY, pszName) == SOURCE2MOD_FEATURE_AVAILABLE;
    }

    bool FeaturesManager::HasCapability(const char* pszName)
    {
        return GetFeatureStatus(SOURCE2MOD_FEATURE_CAPABILITY, pszName) == SOURCE2MOD_FEATURE_AVAILABLE;
    }
}
