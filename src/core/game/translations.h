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
 * Translations (ISource2ModTranslations): languages from configs/languages.cfg
 * and added at runtime, phrases per plugin from phrase files, JSON or calls.
 */
#pragma once
#include "core/appsystem/appsystem.h"

#include <source2mod/ISource2ModTranslations.h>

#include <array>
#include <string>
#include <unordered_map>
#include <vector>

namespace translations
{
    struct Phrase
    {
        /// The #format spec of each placeholder by number (1-based; [0] unused).
        std::vector<std::string> format;
        /// The text per language index.
        std::unordered_map<int, std::string> text;
    };

    class TranslationsManager final : public ISource2ModTranslations, public appsystem::ISource2ModAppSystem
    {
    public:
        appsystem::SystemId GetSystemId() const override { return appsystem::SystemId::Translations; }

        int GetLanguageCount() override;
        bool GetLanguageInfo(int nLanguage, const char** ppszCode, const char** ppszName) override;
        int FindLanguage(const char* pszCodeOrName) override;
        int AddLanguage(const char* pszCode, const char* pszName) override;
        int GetServerLanguage() override;
        int GetPlayerLanguage(CPlayerSlot slot) override;
        void SetPlayerLanguage(CPlayerSlot slot, int nLanguage) override;

        bool LoadPhraseFile(const char* pszFile, char* pszError, size_t nMaxlen) override { return LoadPhraseFile(PluginId(0), pszFile, pszError, nMaxlen); }
        bool LoadPhraseFile(PluginId nOwner, const char* pszFile, char* pszError, size_t nMaxlen);
        bool LoadPhrasesJson(const char* pszJson, char* pszError, size_t nMaxlen) override { return LoadPhrasesJson(PluginId(0), pszJson, pszError, nMaxlen); }
        bool LoadPhrasesJson(PluginId nOwner, const char* pszJson, char* pszError, size_t nMaxlen);
        void AddPhrase(const char* pszPhrase, const char* pszLanguage, const char* pszText, const char* pszFormat = nullptr) override { return AddPhrase(PluginId(0), pszPhrase, pszLanguage, pszText, pszFormat); }
        void AddPhrase(PluginId nOwner, const char* pszPhrase, const char* pszLanguage, const char* pszText, const char* pszFormat = nullptr);
        bool RemovePhrase(const char* pszPhrase, const char* pszLanguage = nullptr) override { return RemovePhrase(PluginId(0), pszPhrase, pszLanguage); }
        bool RemovePhrase(PluginId nOwner, const char* pszPhrase, const char* pszLanguage = nullptr);
        void ClearPhrases() override { return ClearPhrases(PluginId(0)); }
        void ClearPhrases(PluginId nOwner);
        bool PhraseExists(const char* pszPhrase) override { return PhraseExists(PluginId(0), pszPhrase); }
        bool PhraseExists(PluginId nOwner, const char* pszPhrase);
        bool IsTranslatedFor(const char* pszPhrase, int nLanguage) override { return IsTranslatedFor(PluginId(0), pszPhrase, nLanguage); }
        bool IsTranslatedFor(PluginId nOwner, const char* pszPhrase, int nLanguage);

        size_t Translate(const char* pszPhrase, CPlayerSlot target, char* pszBuffer, size_t nMaxlen) override { return Translate(PluginId(0), pszPhrase, target, pszBuffer, nMaxlen); }
        size_t Translate(PluginId nOwner, const char* pszPhrase, CPlayerSlot target, char* pszBuffer, size_t nMaxlen);
        size_t FormatPhrase(const char* pszPhrase, CPlayerSlot target, const char* const* ppszArgs, int nNumArgs, char* pszBuffer, size_t nMaxlen) override { return FormatPhrase(PluginId(0), pszPhrase, target, ppszArgs, nNumArgs, pszBuffer, nMaxlen); }
        size_t FormatPhrase(PluginId nOwner, const char* pszPhrase, CPlayerSlot target,
                            const char* const* ppszArgs, int nNumArgs, char* pszBuffer, size_t nMaxlen);
        size_t TranslateLanguage(const char* pszPhrase, int nLanguage, char* pszBuffer, size_t nMaxlen) override { return TranslateLanguage(PluginId(0), pszPhrase, nLanguage, pszBuffer, nMaxlen); }
        size_t TranslateLanguage(PluginId nOwner, const char* pszPhrase, int nLanguage, char* pszBuffer, size_t nMaxlen);

        // ---- core side ----

        /// A plugin's phrase; nullptr when it has none by that name.
        const Phrase* Find(PluginId nOwner, const char* pszPhrase);

        /// The text for a target: its language, the server's, English; nullptr when none.
        const std::string* TextFor(const Phrase& phrase, CPlayerSlot target);
        /// The same for a language index (-1 = the server's).
        const std::string* TextForLanguage(const Phrase& phrase, int nLanguage);

        /// Parses "{1:s},{2:d}" into a phrase's format.
        static void ParseFormat(Phrase& phrase, const char* pszFormat);

        void RemoveAllForPlugin(PluginId nOwner) override;

    private:
        struct Language
        {
            std::string code;
            std::string name;
        };

        struct PlayerLanguage
        {
            int userId = -1;    // whose override this is
            int language = -1;
        };

        void EnsureLanguages();
        int LanguageByCode(const char* pszCode) const;
        Phrase& Slot(PluginId nOwner, const char* pszPhrase);

        std::vector<Language> m_languages;
        bool m_languagesLoaded = false;
        int m_serverLanguage = 0;
        std::array<PlayerLanguage, ABSOLUTE_PLAYER_LIMIT> m_players{};
        std::unordered_map<PluginId, std::unordered_map<std::string, Phrase>> m_phrases;
    };

    extern TranslationsManager translationsManager;
}
