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
 * Text, time, regex and file logging helpers (see utils.h).
 */
#include "core/runtime/utils.h"

#include "core/data/files.h"
#include "core/plugins/pluginmanager.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <type_traits>

#if defined(_WIN32)
#define strncasecmp _strnicmp
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

namespace utils
{
    UtilsManager utilsManager;

    namespace
    {
        std::tm LocalTime(std::time_t t)
        {
            std::tm tm{};
#if defined(_WIN32)
            localtime_s(&tm, &t);
#else
            localtime_r(&t, &tm);
#endif
            return tm;
        }

        size_t FindIn(const std::string& strText, const std::string& strSearch, size_t uFrom, bool bCaseSensitive)
        {
            if (bCaseSensitive)
                return strText.find(strSearch, uFrom);
            for (size_t i = uFrom; i + strSearch.size() <= strText.size(); i++)
                if (strncasecmp(strText.c_str() + i, strSearch.c_str(), strSearch.size()) == 0)
                    return i;
            return std::string::npos;
        }

        bool IsSpace(char c)
        {
            return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
        }

        // std::regex::multiline is C++17 but missing from older libstdc++.
        template <typename R, typename = void>
        struct HasMultiline : std::false_type {};
        template <typename R>
        struct HasMultiline<R, std::void_t<decltype(R::multiline)>> : std::true_type {};

        template <typename R>
        void AddMultiline(typename R::flag_type& syntax)
        {
            if constexpr (HasMultiline<R>::value)
                syntax |= R::multiline;
        }

        /// MULTILINE without std::regex::multiline: an unescaped $ outside a
        /// class becomes "before a line break or at the end" (a lookahead).
        /// ^ is handled by Regex::Search, which starts a search at each line.
        std::string LineEnds(const std::string& strPattern)
        {
            std::string out;
            bool inClass = false;
            for (size_t i = 0; i < strPattern.size(); i++)
            {
                const char c = strPattern[i];
                if (c == '\\' && i + 1 < strPattern.size())
                {
                    out += c;
                    out += strPattern[++i];
                    continue;
                }
                if (c == '[')
                    inClass = true;
                else if (c == ']')
                    inClass = false;
                out += (c == '$' && !inClass) ? std::string("(?=\\n|$)") : std::string(1, c);
            }
            return out;
        }

        /// DOTALL: an unescaped . outside a class matches newlines too.
        std::string DotAll(const std::string& strPattern)
        {
            std::string out;
            bool inClass = false;
            for (size_t i = 0; i < strPattern.size(); i++)
            {
                const char c = strPattern[i];
                if (c == '\\' && i + 1 < strPattern.size())
                {
                    out += c;
                    out += strPattern[++i];
                    continue;
                }
                if (c == '[')
                    inClass = true;
                else if (c == ']')
                    inClass = false;
                out += (c == '.' && !inClass) ? std::string("[\\s\\S]") : std::string(1, c);
            }
            return out;
        }

        /// The usual pattern mistakes, found without compiling: std::regex
        /// reports them by throwing, and in the game process that exception
        /// comes out of the game's own (newer) libstdc++, whose regex_error a
        /// catch built against ours does not always match -- so a bad pattern
        /// from a plugin aborted the server. Empty when nothing is wrong.
        std::string CheckPattern(const std::string& p)
        {
            int parens = 0;
            bool inClass = false;
            bool canRepeat = false;   // something before a quantifier
            for (size_t i = 0; i < p.size(); i++)
            {
                const char c = p[i];
                if (c == '\\')
                {
                    if (i + 1 >= p.size())
                        return "Pattern ends with a lone backslash";
                    i++;
                    canRepeat = true;
                    continue;
                }
                if (inClass)
                {
                    if (c == ']')
                        inClass = false;
                    continue;
                }
                switch (c)
                {
                case '[':
                    inClass = true;
                    if (i + 1 < p.size() && p[i + 1] == '^')
                        i++;
                    if (i + 1 < p.size() && p[i + 1] == ']')
                        i++;
                    canRepeat = true;
                    break;
                case '(':
                    parens++;
                    if (i + 2 < p.size() && p[i + 1] == '?')
                    {
                        const char k = p[i + 2];
                        if (k != ':' && k != '=' && k != '!')
                            return "Unknown group kind \"(?" + std::string(1, k) + "\"";
                        i += 2;
                    }
                    canRepeat = false;
                    break;
                case ')':
                    if (--parens < 0)
                        return "Unmatched ')'";
                    canRepeat = true;
                    break;
                case '|':
                    canRepeat = false;
                    break;
                case '*':
                case '+':
                case '?':
                    if (!canRepeat)
                        return std::string("Nothing to repeat before '") + c + "'";
                    if (i + 1 < p.size() && p[i + 1] == '?')
                        i++;
                    canRepeat = false;
                    break;
                case '{':
                {
                    const size_t close = p.find('}', i);
                    if (close == std::string::npos)
                        return "Unmatched '{'";
                    const std::string body = p.substr(i + 1, close - i - 1);
                    if (body.empty() || body.find_first_not_of("0123456789,") != std::string::npos || body[0] == ',')
                        return "Bad repetition {" + body + "}";
                    if (!canRepeat)
                        return "Nothing to repeat before '{'";
                    i = close;
                    canRepeat = false;
                    break;
                }
                case '}':
                case ']':
                    // A lone } or ] is a literal in ECMAScript.
                    canRepeat = true;
                    break;
                default:
                    canRepeat = true;
                    break;
                }
            }
            if (inClass)
                return "Unmatched '['";
            if (parens > 0)
                return "Unmatched '('";
            return {};
        }
    }

    // ---- regex ----------------------------------------------------------------------

    bool Regex::Search(const std::string& strSubject, size_t uFrom, std::smatch& m, size_t& uBase) const
    {
        const auto flagsAt = [](size_t uPos)
        {
            // ^ and \b see the character before the range unless it is the start.
            return uPos > 0 ? std::regex_constants::match_prev_avail : std::regex_constants::match_default;
        };

        if (!m_lineAnchors)
        {
            uBase = uFrom;
            return std::regex_search(strSubject.begin() + uFrom, strSubject.end(), m, m_re, flagsAt(uFrom));
        }

        // A search started at a line's start lets ^ match there (no prev_avail),
        // and a match that begins on that line is the leftmost one there is.
        // One that begins on a later line is found again, correctly anchored,
        // by the search started at that line.
        size_t pos = uFrom;
        while (true)
        {
            const bool lineStart = pos == 0 || strSubject[pos - 1] == '\n';
            const auto flags = lineStart ? std::regex_constants::match_default : std::regex_constants::match_prev_avail;
            const bool found = std::regex_search(strSubject.begin() + pos, strSubject.end(), m, m_re, flags);
            const size_t newline = strSubject.find('\n', pos);
            if (found && (newline == std::string::npos || pos + m.position(0) <= newline))
            {
                uBase = pos;
                return true;
            }
            // Nothing that begins on this line: a ^ match may still begin on the next.
            if (newline == std::string::npos)
                return false;
            pos = newline + 1;
        }
    }

    void Regex::Keep(const std::smatch& m, size_t uBase)
    {
        Found f;
        for (const auto& sub : m)
            f.groups.push_back(sub.str());
        f.end = uBase + m.position(0) + m.length(0);
        m_matches.push_back(std::move(f));
    }

    int Regex::Match(const char* pszText, size_t uOffset)
    {
        m_matches.clear();
        const std::string subject = pszText ? pszText : "";
        if (uOffset > subject.size())
            return 0;
        std::smatch m;
        size_t base = 0;
        try
        {
            if (!Search(subject, uOffset, m, base))
                return 0;
        }
        catch (...)   // error_complexity / error_stack on a pathological text
        {
            return 0;
        }
        Keep(m, base);
        return static_cast<int>(m.size());
    }

    int Regex::MatchAll(const char* pszText)
    {
        m_matches.clear();
        const std::string subject = pszText ? pszText : "";
        try
        {
            size_t pos = 0;
            std::smatch m;
            size_t base = 0;
            while (pos <= subject.size() && Search(subject, pos, m, base))
            {
                Keep(m, base);
                const size_t start = base + m.position(0);
                const size_t end = start + m.length(0);
                // An empty match moves on by one, or it is found forever.
                pos = end > start ? end : end + 1;
            }
        }
        catch (...)
        {
            m_matches.clear();
        }
        return static_cast<int>(m_matches.size());
    }

    int Regex::CaptureCount(int iMatch)
    {
        return iMatch >= 0 && iMatch < static_cast<int>(m_matches.size()) ? static_cast<int>(m_matches[iMatch].groups.size()) : 0;
    }

    const char* Regex::GetSubString(int iIndex, int iMatch)
    {
        if (iMatch < 0 || iMatch >= static_cast<int>(m_matches.size()))
            return nullptr;
        const auto& g = m_matches[iMatch].groups;
        return iIndex >= 0 && iIndex < static_cast<int>(g.size()) ? g[iIndex].c_str() : nullptr;
    }

    size_t Regex::MatchEnd(int iMatch)
    {
        return iMatch >= 0 && iMatch < static_cast<int>(m_matches.size()) ? m_matches[iMatch].end : 0;
    }

    // ---- text -----------------------------------------------------------------------

    std::vector<std::string> UtilsManager::Explode(const char* pszText, const char* pszSeparator, int iMaxParts)
    {
        std::vector<std::string> parts;
        const std::string s = pszText ? pszText : "";
        const std::string sep = pszSeparator ? pszSeparator : "";
        if (sep.empty())
        {
            parts.push_back(s);
            return parts;
        }
        size_t from = 0;
        while (true)
        {
            if (iMaxParts > 0 && static_cast<int>(parts.size()) == iMaxParts - 1)
                break;
            const size_t at = s.find(sep, from);
            if (at == std::string::npos)
                break;
            parts.push_back(s.substr(from, at - from));
            from = at + sep.size();
        }
        parts.push_back(s.substr(from));
        return parts;
    }

    std::string UtilsManager::Implode(const std::vector<std::string>& parts, const char* pszSeparator)
    {
        std::string out;
        for (size_t i = 0; i < parts.size(); i++)
        {
            if (i)
                out += pszSeparator ? pszSeparator : "";
            out += parts[i];
        }
        return out;
    }

    int UtilsManager::Replace(std::string& strText, const char* pszSearch, const char* pszReplace, bool bCaseSensitive)
    {
        const std::string what = pszSearch ? pszSearch : "";
        const std::string with = pszReplace ? pszReplace : "";
        if (what.empty())
            return 0;
        int count = 0;
        size_t pos = 0;
        while ((pos = FindIn(strText, what, pos, bCaseSensitive)) != std::string::npos)
        {
            strText.replace(pos, what.size(), with);
            pos += with.size();
            ++count;
        }
        return count;
    }

    std::string UtilsManager::Trim(const char* pszText)
    {
        std::string s = pszText ? pszText : "";
        size_t start = 0, end = s.size();
        while (start < end && IsSpace(s[start]))
            ++start;
        while (end > start && IsSpace(s[end - 1]))
            --end;
        return s.substr(start, end - start);
    }

    int UtilsManager::Find(const char* pszText, const char* pszSearch, bool bCaseSensitive)
    {
        const size_t at = FindIn(pszText ? pszText : "", pszSearch ? pszSearch : "", 0, bCaseSensitive);
        return at == std::string::npos ? -1 : static_cast<int>(at);
    }

    bool UtilsManager::StrEqual(const char* a, const char* b, bool bCaseSensitive)
    {
        a = a ? a : "";
        b = b ? b : "";
        return bCaseSensitive ? std::strcmp(a, b) == 0 : strcasecmp(a, b) == 0;
    }

    // ---- time -----------------------------------------------------------------------

    int64_t UtilsManager::GetTime()
    {
        return static_cast<int64_t>(std::time(nullptr));
    }

    std::string UtilsManager::FormatTime(const char* pszFormat, int64_t iStamp)
    {
        const std::tm tm = LocalTime(iStamp < 0 ? std::time(nullptr) : static_cast<std::time_t>(iStamp));
        char buf[512];
        const size_t n = std::strftime(buf, sizeof(buf), pszFormat ? pszFormat : "", &tm);
        return std::string(buf, n);
    }

    int64_t UtilsManager::ParseTime(const char* pszText, const char* pszFormat)
    {
        std::tm tm{};
        std::istringstream in(pszText ? pszText : "");
        in >> std::get_time(&tm, pszFormat ? pszFormat : "");
        if (in.fail() || in.peek() != EOF)
            return -1;
        tm.tm_isdst = -1;
        return static_cast<int64_t>(std::mktime(&tm));
    }

    int64_t UtilsManager::GetTickCount()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    // ---- regex ----------------------------------------------------------------------

    ISource2ModRegex* UtilsManager::CompileRegex(const char* pszPattern, int iFlags, std::string* pError)
    {
        std::string p = pszPattern ? pszPattern : "";
        auto syntax = std::regex::ECMAScript;
        if (iFlags & SOURCE2MOD_REGEX_CASELESS)
            syntax |= std::regex::icase;
        if (iFlags & SOURCE2MOD_REGEX_MULTILINE)
            AddMultiline<std::regex>(syntax);
        const bool lineAnchors = (iFlags & SOURCE2MOD_REGEX_MULTILINE) && !HasMultiline<std::regex>::value;
        if (const std::string problem = CheckPattern(p); !problem.empty())
        {
            if (pError)
                *pError = problem;
            return nullptr;
        }
        if (iFlags & SOURCE2MOD_REGEX_DOTALL)
            p = DotAll(p);
        if (lineAnchors)
            p = LineEnds(p);
        try
        {
            return new Regex(std::regex(p, syntax), lineAnchors);
        }
        catch (const std::regex_error& e)
        {
            if (pError)
                *pError = e.what();
            return nullptr;
        }
        catch (...)   // see CheckPattern: the typed catch may not match in the game
        {
            if (pError)
                *pError = "Invalid regular expression";
            return nullptr;
        }
    }

    // ---- logging --------------------------------------------------------------------

    bool UtilsManager::LogToFile(PluginId iOwner, const char* pszPath, const char* pszMessage)
    {
        std::string line = FormatTime("L %m/%d/%Y - %H:%M:%S") + ": ";
        if (iOwner)
        {
            if (const char* file = pluginManager.NameOf(iOwner))
                line += std::string("[") + file + "] ";
        }
        line += pszMessage ? pszMessage : "";
        line += "\n";
        return files::filesManager.WriteFile(pszPath, line.data(), line.size(), true);
    }
}
