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
 * Files, directories, KeyValues trees and the streaming KeyValues reader
 * (ISource2ModFiles, ISource2ModKeyValues).
 */
#pragma once

#include <source2mod/ISource2ModFiles.h>

#include <memory>
#include <string>
#include <vector>

namespace files
{
    /// One key of a tree: a section (children) or a value.
    class KeyValues final : public ISource2ModKeyValues
    {
    public:
        const char* GetName() override { return m_name.c_str(); }
        void SetName(const char* pszName) override { m_name = pszName ? pszName : ""; }

        ISource2ModKeyValues* FindKey(const char* pszKey, bool bCreate = false) override;
        ISource2ModKeyValues* GetFirstSubKey() override;
        ISource2ModKeyValues* GetNextKey() override;
        ISource2ModKeyValues* GetFirstTrueSubKey() override;
        ISource2ModKeyValues* GetNextTrueSubKey() override;
        ISource2ModKeyValues* GetFirstValue() override;
        ISource2ModKeyValues* GetNextValue() override;

        ESource2ModKvType GetDataType(const char* pszKey = nullptr) override;
        const char* GetString(const char* pszKey = nullptr, const char* pszDef = "") override;
        int GetInt(const char* pszKey = nullptr, int iDef = 0) override;
        float GetFloat(const char* pszKey = nullptr, float flDef = 0.0f) override;
        uint64_t GetUint64(const char* pszKey = nullptr, uint64_t uDef = 0) override;
        uint32_t GetColor(const char* pszKey = nullptr, uint32_t uDef = 0) override;

        void SetString(const char* pszKey, const char* pszValue) override;
        void SetInt(const char* pszKey, int iValue) override;
        void SetFloat(const char* pszKey, float flValue) override;
        void SetUint64(const char* pszKey, uint64_t uValue) override;
        void SetColor(const char* pszKey, uint32_t uRgba) override;

        bool RemoveKey(const char* pszKey) override;
        void CopySubkeys(ISource2ModKeyValues* pFrom) override;
        void Merge(ISource2ModKeyValues* pFrom) override;
        ISource2ModKeyValues* Clone() override;

        bool LoadFromFile(const char* pszPath, bool bEscapes = false) override;
        bool LoadFromString(const char* pszText, bool bEscapes = false) override;
        bool SaveToFile(const char* pszPath, bool bEscapes = false) override;
        size_t SaveToString(char* pszBuffer, size_t uMaxlen, bool bEscapes = false) override;

        void Release() override;

        // ---- core side ----

        /// A key directly under this one (no paths); nullptr when missing.
        KeyValues* Child(const std::string& strName) const;
        KeyValues* AddChild(const std::string& strName);
        bool IsSection() const { return m_type == SOURCE2MOD_KV_NONE; }
        KeyValues* Parent() const { return m_parent; }
        const std::vector<std::unique_ptr<KeyValues>>& Children() const { return m_children; }
        /// Removes a direct child; false when it is not one.
        bool RemoveChild(KeyValues* pChild);
        /// The whole tree under this key as text.
        std::string ToText(bool bEscapes) const;
        void CopyFrom(const KeyValues& other);

    private:
        KeyValues* Next(bool bSections, bool bValues) const;
        KeyValues* First(bool bSections, bool bValues) const;
        void SetValue(ESource2ModKvType eType);
        void Write(std::string& strOut, int iDepth, bool bEscapes) const;

        std::string m_name;
        ESource2ModKvType m_type = SOURCE2MOD_KV_NONE;
        std::string m_string;
        int64_t m_int = 0;          // Int, Uint64, Color
        float m_float = 0.0f;
        mutable std::string m_text; // GetString's buffer for a non-string value
        std::vector<std::unique_ptr<KeyValues>> m_children;
        KeyValues* m_parent = nullptr;
    };

    class FilesManager final : public ISource2ModFiles
    {
    public:
        std::string ResolvePath(const char* pszPath) override;
        bool FileExists(const char* pszPath) override;
        bool DirExists(const char* pszPath) override;
        int64_t FileSize(const char* pszPath) override;
        int64_t FileTime(const char* pszPath) override;
        bool ReadFile(const char* pszPath, std::string& strContents) override;
        bool WriteFile(const char* pszPath, const void* pData, size_t uSize, bool bAppend = false) override;
        bool DeleteFile(const char* pszPath) override;
        bool RenameFile(const char* pszFrom, const char* pszTo) override;
        bool CreateDirectory(const char* pszPath) override;
        bool RemoveDirectory(const char* pszPath) override;
        bool ListDirectory(const char* pszPath, Source2ModDirCallback callback) override;
        ISource2ModKeyValues* CreateKeyValues(const char* pszName) override;
        ESource2ModKvError ParseKeyValues(const char* pszText, ISource2ModKvListener* pListener,
                                          int* pLine = nullptr, int* pCol = nullptr, bool bEscapes = true) override;
        ESource2ModKvError ParseKeyValuesFile(const char* pszPath, ISource2ModKvListener* pListener,
                                              int* pLine = nullptr, int* pCol = nullptr, bool bEscapes = true) override;
        const char* KvErrorString(ESource2ModKvError eError) override;
    };

    extern FilesManager filesManager;
}
