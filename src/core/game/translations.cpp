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
 * Translations (see translations.h).
 */
#include "core/game/translations.h"

#include "core/data/coreconfig.h"
#include "core/data/paths.h"
#include "core/runtime/shared.h"
#include "core/data/smc.h"
#include "utils/log.h"

#include <interfaces/interfaces.h>
#include <nlohmann/json.hpp>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>

#include <algorithm>
#include <cstring>
#include <filesystem>

#if defined(_WIN32)
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

namespace translations
{
    TranslationsManager translationsManager;

    namespace
    {
        size_t Copy(char* pszBuffer, size_t uMaxlen, const std::string& strText)
        {
            if (!pszBuffer || uMaxlen == 0)
                return 0;
            const size_t n = std::min(strText.size(), uMaxlen - 1);
            std::memcpy(pszBuffer, strText.data(), n);
            pszBuffer[n] = '\0';
            return n;
        }

        void SetError(char* pszError, size_t uMaxlen, const std::string& strText)
        {
            Copy(pszError, uMaxlen, strText);
        }

        /// cl_language values whose name is not the languages.cfg name.
        const char* ClientLanguageCode(const char* pszValue)
        {
            static const struct { const char* value; const char* code; } kMap[] = {
                { "koreana", "ko" }, { "korean", "ko" }, { "schinese", "chi" }, { "tchinese", "zho" },
                { "brazilian", "pt" }, { "portuguese", "pt_p" }, { "latam", "es" }, { "czech", "cze" },
                { "japanese", "jp" }, { "ukrainian", "ua" }, { "vietnamese", "vi" }, { "bulgarian", "bg" },
            };
            for (const auto& m : kMap)
                if (strcasecmp(m.value, pszValue) == 0)
                    return m.code;
            return nullptr;
        }

        class LanguageReader : public smc::Listener
        {
        public:
            explicit LanguageReader(std::vector<std::pair<std::string, std::string>>& out) : m_out(out) {}

            smc::Result EnterSection(const char* pszName, bool) override
            {
                ++m_depth;
                m_in = m_depth == 1 && strcasecmp(pszName, "Languages") == 0;
                return smc::Result::Continue;
            }
            smc::Result KeyValue(const char* pszKey, const char* pszValue, bool, bool) override
            {
                if (m_in)
                    m_out.emplace_back(pszKey, pszValue);
                return smc::Result::Continue;
            }
            smc::Result LeaveSection() override
            {
                --m_depth;
                return smc::Result::Continue;
            }

        private:
            std::vector<std::pair<std::string, std::string>>& m_out;
            int m_depth = 0;
            bool m_in = false;
        };

        /// "Phrases" { "<phrase>" { "#format" "{1:s}" "<code>" "<text>" } }
        class PhraseReader : public smc::Listener
        {
        public:
            PhraseReader(TranslationsManager& tr, PluginId iOwner) : m_tr(tr), m_owner(iOwner) {}

            smc::Result EnterSection(const char* pszName, bool) override
            {
                if (++m_depth == 2)
                    m_phrase = pszName;
                return smc::Result::Continue;
            }
            smc::Result KeyValue(const char* pszKey, const char* pszValue, bool, bool) override
            {
                if (m_depth != 2)
                    return smc::Result::Continue;
                if (std::strcmp(pszKey, "#format") == 0)
                    m_tr.AddPhrase(m_owner, m_phrase.c_str(), nullptr, nullptr, pszValue);
                else
                    m_tr.AddPhrase(m_owner, m_phrase.c_str(), pszKey, pszValue);
                return smc::Result::Continue;
            }
            smc::Result LeaveSection() override
            {
                --m_depth;
                return smc::Result::Continue;
            }

        private:
            TranslationsManager& m_tr;
            PluginId m_owner;
            std::string m_phrase;
            int m_depth = 0;
        };
    }

    // ---- languages ------------------------------------------------------------------

    void TranslationsManager::EnsureLanguages()
    {
        if (m_languagesLoaded)
            return;
        m_languagesLoaded = true;

        std::vector<std::pair<std::string, std::string>> entries;
        LanguageReader reader(entries);
        const std::string path = std::string(paths::pathsManager.RootDirectory()) + "/configs/languages.cfg";
        smc::States states;
        const smc::Error err = smc::ParseFile(path.c_str(), reader, &states);
        if (err != smc::Error::Okay)
            FP_WARN("languages.cfg: {} (line {}); only English is known", smc::ErrorString(err), states.line);

        if (std::none_of(entries.begin(), entries.end(), [](const auto& e) { return strcasecmp(e.first.c_str(), "en") == 0; }))
            m_languages.push_back({ "en", "English" });
        for (const auto& [code, name] : entries)
            if (LanguageByCode(code.c_str()) < 0)
                m_languages.push_back({ code, name });

        const std::string serverLang = coreconfig::coreConfig.ServerLang;
        m_serverLanguage = std::max(0, LanguageByCode(serverLang.c_str()));
    }

    int TranslationsManager::LanguageByCode(const char* pszCode) const
    {
        for (size_t i = 0; i < m_languages.size(); i++)
            if (strcasecmp(m_languages[i].code.c_str(), pszCode) == 0)
                return static_cast<int>(i);
        return -1;
    }

    int TranslationsManager::GetLanguageCount()
    {
        EnsureLanguages();
        return static_cast<int>(m_languages.size());
    }

    bool TranslationsManager::GetLanguageInfo(int iLanguage, const char** ppszCode, const char** ppszName)
    {
        EnsureLanguages();
        if (iLanguage < 0 || iLanguage >= static_cast<int>(m_languages.size()))
            return false;
        if (ppszCode)
            *ppszCode = m_languages[iLanguage].code.c_str();
        if (ppszName)
            *ppszName = m_languages[iLanguage].name.c_str();
        return true;
    }

    int TranslationsManager::FindLanguage(const char* pszCodeOrName)
    {
        EnsureLanguages();
        if (!pszCodeOrName)
            return -1;
        const int byCode = LanguageByCode(pszCodeOrName);
        if (byCode >= 0)
            return byCode;
        for (size_t i = 0; i < m_languages.size(); i++)
            if (strcasecmp(m_languages[i].name.c_str(), pszCodeOrName) == 0)
                return static_cast<int>(i);
        return -1;
    }

    int TranslationsManager::AddLanguage(const char* pszCode, const char* pszName)
    {
        EnsureLanguages();
        if (!pszCode || !*pszCode)
            return -1;
        const int known = LanguageByCode(pszCode);
        if (known >= 0)
            return known;
        m_languages.push_back({ pszCode, pszName && *pszName ? pszName : pszCode });
        return static_cast<int>(m_languages.size() - 1);
    }

    int TranslationsManager::GetServerLanguage()
    {
        EnsureLanguages();
        return m_serverLanguage;
    }

    int TranslationsManager::GetPlayerLanguage(CPlayerSlot slot)
    {
        EnsureLanguages();
        const int index = slot.Get();
        if (index < 0 || index >= static_cast<int>(m_players.size()))
            return m_serverLanguage;
        CCSPlayerController* player = CCSPlayerController::FromSlot(slot);
        if (!player)
            return m_serverLanguage;

        // An override lasts as long as the player it was set for.
        const PlayerLanguage& set = m_players[index];
        if (set.language >= 0 && set.userId == player->GetUserID())
            return set.language;

        if (g_pEngineServer && !player->IsBot())
        {
            const char* value = g_pEngineServer->GetClientConVarValue(slot, "cl_language");
            if (value && *value)
            {
                if (const char* code = ClientLanguageCode(value))
                {
                    const int lang = LanguageByCode(code);
                    if (lang >= 0)
                        return lang;
                }
                const int lang = FindLanguage(value);
                if (lang >= 0)
                    return lang;
            }
        }
        return m_serverLanguage;
    }

    void TranslationsManager::SetPlayerLanguage(CPlayerSlot slot, int iLanguage)
    {
        EnsureLanguages();
        const int index = slot.Get();
        if (index < 0 || index >= static_cast<int>(m_players.size()))
            return;
        CCSPlayerController* player = CCSPlayerController::FromSlot(slot);
        m_players[index] = { player ? player->GetUserID() : -1, iLanguage };
    }

    // ---- phrases --------------------------------------------------------------------

    void TranslationsManager::ParseFormat(Phrase& phrase, const char* pszFormat)
    {
        phrase.format.assign(1, std::string());
        for (const char* p = pszFormat; (p = std::strchr(p, '{')); )
        {
            const char* close = std::strchr(p, '}');
            const char* colon = std::strchr(p, ':');
            if (!close || !colon || colon > close)
                break;
            const int index = std::atoi(p + 1);
            if (index > 0 && index < 64)
            {
                if (static_cast<int>(phrase.format.size()) <= index)
                    phrase.format.resize(index + 1);
                phrase.format[index].assign(colon + 1, close);
            }
            p = close + 1;
        }
    }

    Phrase& TranslationsManager::Slot(PluginId iOwner, const char* pszPhrase)
    {
        return m_phrases[iOwner][pszPhrase];
    }

    void TranslationsManager::AddPhrase(PluginId iOwner, const char* pszPhrase, const char* pszLanguage, const char* pszText, const char* pszFormat)
    {
        EnsureLanguages();
        if (!pszPhrase || !*pszPhrase)
            return;
        Phrase& p = Slot(iOwner, pszPhrase);
        if (pszFormat)
            ParseFormat(p, pszFormat);
        if (pszLanguage && *pszLanguage && pszText)
            p.text[AddLanguage(pszLanguage, nullptr)] = pszText;
    }

    bool TranslationsManager::RemovePhrase(PluginId iOwner, const char* pszPhrase, const char* pszLanguage)
    {
        auto plugin = m_phrases.find(iOwner);
        if (plugin == m_phrases.end() || !pszPhrase)
            return false;
        auto it = plugin->second.find(pszPhrase);
        if (it == plugin->second.end())
            return false;
        if (!pszLanguage || !*pszLanguage)
        {
            plugin->second.erase(it);
            return true;
        }
        const int lang = LanguageByCode(pszLanguage);
        return lang >= 0 && it->second.text.erase(lang) > 0;
    }

    void TranslationsManager::ClearPhrases(PluginId iOwner)
    {
        m_phrases.erase(iOwner);
    }

    void TranslationsManager::RemoveAllForPlugin(PluginId iOwner)
    {
        m_phrases.erase(iOwner);
    }

    bool TranslationsManager::LoadPhraseFile(PluginId iOwner, const char* pszFile, char* pszError, size_t uMaxlen)
    {
        EnsureLanguages();
        std::string name = pszFile ? pszFile : "";
        if (name.size() < 4 || strcasecmp(name.c_str() + name.size() - 4, ".txt") != 0)
            name += ".txt";

        const std::string root = std::string(paths::pathsManager.RootDirectory()) + "/translations/";
        if (!std::filesystem::exists(root + name))
        {
            SetError(pszError, uMaxlen, "Could not find translation file \"" + name + "\"");
            return false;
        }

        PhraseReader reader(*this, iOwner);
        smc::States states;
        const smc::Error err = smc::ParseFile((root + name).c_str(), reader, &states);
        if (err != smc::Error::Okay)
        {
            SetError(pszError, uMaxlen, "\"" + name + "\" line " + std::to_string(states.line) + ": " + smc::ErrorString(err));
            return false;
        }

        // translations/<code>/<file>.txt for every other language.
        for (const Language& lang : std::vector<Language>(m_languages))
        {
            const std::string path = root + lang.code + "/" + name;
            if (!std::filesystem::exists(path))
                continue;
            PhraseReader extra(*this, iOwner);
            const smc::Error e = smc::ParseFile(path.c_str(), extra, &states);
            if (e != smc::Error::Okay)
                FP_WARN("Translation file \"{}/{}\": {} (line {})", lang.code, name, smc::ErrorString(e), states.line);
        }
        return true;
    }

    bool TranslationsManager::LoadPhrasesJson(PluginId iOwner, const char* pszJson, char* pszError, size_t uMaxlen)
    {
        EnsureLanguages();
        nlohmann::json doc = nlohmann::json::parse(pszJson ? pszJson : "", nullptr, false);
        if (doc.is_discarded() || !doc.is_object())
        {
            SetError(pszError, uMaxlen, "Phrases must be a JSON object of phrases");
            return false;
        }
        for (auto& [phrase, entry] : doc.items())
        {
            if (!entry.is_object())
                continue;
            if (auto f = entry.find("#format"); f != entry.end() && f->is_string())
                AddPhrase(iOwner, phrase.c_str(), nullptr, nullptr, f->get_ref<const std::string&>().c_str());
            for (auto& [code, text] : entry.items())
                if (code != "#format" && text.is_string())
                    AddPhrase(iOwner, phrase.c_str(), code.c_str(), text.get_ref<const std::string&>().c_str());
        }
        return true;
    }

    const Phrase* TranslationsManager::Find(PluginId iOwner, const char* pszPhrase)
    {
        auto plugin = m_phrases.find(iOwner);
        if (plugin == m_phrases.end() || !pszPhrase)
            return nullptr;
        auto it = plugin->second.find(pszPhrase);
        return it != plugin->second.end() ? &it->second : nullptr;
    }

    bool TranslationsManager::PhraseExists(PluginId iOwner, const char* pszPhrase)
    {
        return Find(iOwner, pszPhrase) != nullptr;
    }

    bool TranslationsManager::IsTranslatedFor(PluginId iOwner, const char* pszPhrase, int iLanguage)
    {
        const Phrase* p = Find(iOwner, pszPhrase);
        return p && p->text.count(iLanguage) != 0;
    }

    const std::string* TranslationsManager::TextFor(const Phrase& phrase, CPlayerSlot target)
    {
        EnsureLanguages();
        return TextForLanguage(phrase, target.Get() < 0 ? m_serverLanguage : GetPlayerLanguage(target));
    }

    const std::string* TranslationsManager::TextForLanguage(const Phrase& phrase, int iLanguage)
    {
        EnsureLanguages();
        const int langs[] = { iLanguage < 0 ? m_serverLanguage : iLanguage, m_serverLanguage,
                              std::max(0, LanguageByCode("en")) };
        for (int lang : langs)
        {
            auto it = phrase.text.find(lang);
            if (it != phrase.text.end())
                return &it->second;
        }
        return nullptr;
    }

    size_t TranslationsManager::Translate(PluginId iOwner, const char* pszPhrase, CPlayerSlot target, char* pszBuffer, size_t uMaxlen)
    {
        const Phrase* p = Find(iOwner, pszPhrase);
        const std::string* text = p ? TextFor(*p, target) : nullptr;
        return Copy(pszBuffer, uMaxlen, text ? *text : std::string(pszPhrase ? pszPhrase : ""));
    }

    size_t TranslationsManager::TranslateLanguage(PluginId iOwner, const char* pszPhrase, int iLanguage, char* pszBuffer, size_t uMaxlen)
    {
        const Phrase* p = Find(iOwner, pszPhrase);
        const std::string* text = p ? TextForLanguage(*p, iLanguage) : nullptr;
        return Copy(pszBuffer, uMaxlen, text ? *text : std::string(pszPhrase ? pszPhrase : ""));
    }

    size_t TranslationsManager::FormatPhrase(PluginId iOwner, const char* pszPhrase, CPlayerSlot target,
                                             const char* const* ppszArgs, int iNumArgs, char* pszBuffer, size_t uMaxlen)
    {
        const Phrase* p = Find(iOwner, pszPhrase);
        const std::string* text = p ? TextFor(*p, target) : nullptr;
        if (!text)
            return Copy(pszBuffer, uMaxlen, pszPhrase ? pszPhrase : "");

        std::string out;
        for (const char* c = text->c_str(); *c; ++c)
        {
            if (*c == '{' && c[1] >= '0' && c[1] <= '9')
            {
                char* end = nullptr;
                const long index = std::strtol(c + 1, &end, 10);
                if (*end == '}' && index >= 1)
                {
                    if (index <= iNumArgs && ppszArgs && ppszArgs[index - 1])
                        out += ppszArgs[index - 1];
                    c = end;
                    continue;
                }
            }
            out += *c;
        }
        return Copy(pszBuffer, uMaxlen, out);
    }
}
