/**
* vim: set ts=4 sw=4 tw=99 noet:
 * =============================================================================
 * Source2Mod
 * Copyright (C) 2025-2026 Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl.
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
 * As a special exception, Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl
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
 *   - Michal "Slynx (˙·٠● S l y n x ●٠·˙)" Přikryl
 *
 * Project: Source2Mod
 */
#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdio>

/*
 * The core's one way to printf into a buffer -- what plugins get as
 * g_pSource2ModAPI->Format, which forwards here. The result always ends in a
 * zero, and the return value is what was written (capped at nMaxlength - 1),
 * not what would have been: no snprintf / V_snprintf / std::snprintf in the
 * core next to it. To measure a string first (vsnprintf(nullptr, 0, ...)),
 * vsnprintf stays the tool.
 */
namespace utils
{
    inline size_t FormatArgs(char* pszBuffer, size_t nMaxlength, const char* pszFormat, va_list ap)
    {
        if (!pszBuffer || !nMaxlength)
            return 0;

        const int nWritten = std::vsnprintf(pszBuffer, nMaxlength, pszFormat, ap);
        if (nWritten < 0)
        {
            pszBuffer[0] = '\0';
            return 0;
        }
        if (static_cast<size_t>(nWritten) >= nMaxlength)
        {
            pszBuffer[nMaxlength - 1] = '\0';
            return nMaxlength - 1;
        }
        return static_cast<size_t>(nWritten);
    }

#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 3, 4)))
#endif
    inline size_t Format(char* pszBuffer, size_t nMaxlength, const char* pszFormat, ...)
    {
        va_list ap;
        va_start(ap, pszFormat);
        const size_t nWritten = FormatArgs(pszBuffer, nMaxlength, pszFormat, ap);
        va_end(ap);
        return nWritten;
    }
}
