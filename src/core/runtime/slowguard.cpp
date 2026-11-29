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
#include "core/runtime/slowguard.h"

#include "core/plugins/pluginmanager.h"
#include "utils/log.h"

namespace slow
{
    double g_flWarnMs = 100.0;

    void Report(const char* pszWhat, const char* pszName, int iOwner, double flMs)
    {
        const char* plugin = iOwner == 0 ? "the core" : pluginManager.NameOf(iOwner);

        if (pszName && *pszName)
            FP_WARN("slow callback: {} '{}' of {} took {:.0f} ms -- the whole server waited for it", pszWhat, pszName, plugin, flMs);
        else
            FP_WARN("slow callback: {} of {} took {:.0f} ms -- the whole server waited for it", pszWhat, plugin, flMs);
    }
}
