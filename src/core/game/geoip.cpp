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
// First: on Windows it brings WinSock2.h, which has to come before windows.h.
#include <maxminddb.h>

#include "core/game/geoip.h"

#include "core/data/coreconfig.h"
#include "core/runtime/shared.h"
#include "utils/log.h"
#include "utils/paths.h"
#include "utils/format.h"

#include <source2mod/sdk/schema/classes/CCSPlayerController.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace geoip
{
    GeoIPManager geoIpManager;

    namespace
    {
        /// "1.2.3.4:27005" -> "1.2.3.4", "[::1]:27005" -> "::1".
        std::string StripPort(const char* pszAddress)
        {
            std::string ip = pszAddress ? pszAddress : "";
            if (!ip.empty() && ip[0] == '[')
            {
                const size_t close = ip.find(']');
                return close == std::string::npos ? ip.substr(1) : ip.substr(1, close - 1);
            }
            // One colon is IPv4 with a port; more is a bare IPv6 address.
            const size_t colon = ip.find(':');
            if (colon != std::string::npos && ip.find(':', colon + 1) == std::string::npos)
                ip.resize(colon);
            return ip;
        }

        bool Copy(const std::string& strValue, char* pszOut, size_t nMaxlen)
        {
            if (pszOut && nMaxlen)
                utils::Format(pszOut, nMaxlen, "%s", strValue.c_str());
            return !strValue.empty();
        }

        void Clear(char* pszOut, size_t nMaxlen)
        {
            if (pszOut && nMaxlen)
                pszOut[0] = '\0';
        }

        /// The value at `path` as a string: strings as they are, numbers and bools printed.
        bool ValueAt(MMDB_entry_s& entry, const std::vector<std::string>& path, std::string& strOut)
        {
            std::vector<const char*> keys;
            for (const std::string& key : path)
                keys.push_back(key.c_str());
            keys.push_back(nullptr);

            MMDB_entry_data_s data{};
            if (MMDB_aget_value(&entry, &data, keys.data()) != MMDB_SUCCESS || !data.has_data)
                return false;

            char buf[64];
            switch (data.type)
            {
            case MMDB_DATA_TYPE_UTF8_STRING: strOut.assign(data.utf8_string, data.data_size); return true;
            case MMDB_DATA_TYPE_DOUBLE:      utils::Format(buf, sizeof(buf), "%.6f", data.double_value); break;
            case MMDB_DATA_TYPE_FLOAT:       utils::Format(buf, sizeof(buf), "%.6f", data.float_value); break;
            case MMDB_DATA_TYPE_UINT16:      utils::Format(buf, sizeof(buf), "%u", data.uint16); break;
            case MMDB_DATA_TYPE_UINT32:      utils::Format(buf, sizeof(buf), "%u", data.uint32); break;
            case MMDB_DATA_TYPE_INT32:       utils::Format(buf, sizeof(buf), "%d", data.int32); break;
            case MMDB_DATA_TYPE_UINT64:      utils::Format(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(data.uint64)); break;
            case MMDB_DATA_TYPE_BOOLEAN:     utils::Format(buf, sizeof(buf), "%s", data.boolean ? "true" : "false"); break;
            default:                         return false;
            }
            strOut = buf;
            return true;
        }

        bool Find(MMDB_s* pDb, const char* pszAddress, MMDB_entry_s& entry)
        {
            if (!pDb)
                return false;
            const std::string ip = StripPort(pszAddress);
            if (ip.empty())
                return false;

            int gaiError = 0, mmdbError = MMDB_SUCCESS;
            MMDB_lookup_result_s result = MMDB_lookup_string(pDb, ip.c_str(), &gaiError, &mmdbError);
            if (gaiError != 0 || mmdbError != MMDB_SUCCESS || !result.found_entry)
                return false;
            entry = result.entry;
            return true;
        }

        std::vector<std::string> Split(const char* pszPath)
        {
            std::vector<std::string> keys;
            std::string key;
            for (const char* c = pszPath; c && *c; c++)
            {
                if (*c == '/')
                {
                    if (!key.empty())
                        keys.push_back(std::move(key));
                    key.clear();
                }
                else
                    key += *c;
            }
            if (!key.empty())
                keys.push_back(std::move(key));
            return keys;
        }
    }

    bool GeoIPManager::Init(char*, size_t)
    {
        std::string configured = coreconfig::coreConfig.GeoIPDatabase;
        if (configured.empty())
            configured = "shared/GeoLite2-City.mmdb";

        std::filesystem::path path(configured);
        if (!path.is_absolute())
            path = std::filesystem::path(paths::GetRootDirectory()) / path;

        // The City database is the default; the Country one next to it does too.
        std::vector<std::filesystem::path> tries{ path };
        if (path.filename() == "GeoLite2-City.mmdb")
            tries.push_back(path.parent_path() / "GeoLite2-Country.mmdb");

        for (const auto& candidate : tries)
        {
            std::error_code ec;
            if (!std::filesystem::exists(candidate, ec))
                continue;

            auto* db = new MMDB_s{};
            const int status = MMDB_open(candidate.string().c_str(), MMDB_MODE_MMAP, db);
            if (status != MMDB_SUCCESS)
            {
                FP_ERROR("GeoIP: could not open '{}': {}", candidate.string(), MMDB_strerror(status));
                delete db;
                continue;
            }
            m_db = db;
            m_path = candidate.string();
            FP_DEBUG("GeoIP: {} loaded from '{}'", GetDatabaseType(), m_path);
            return true;
        }

        FP_WARN("GeoIP: no database at '{}' -- GeoIP lookups are off. Download GeoLite2-City.mmdb (or GeoLite2-Country.mmdb) "
                "from MaxMind and put it there, or point core.json's \"GeoIPDatabase\" at it.", path.string());

        return true;
    }

    void GeoIPManager::Shutdown()
    {
        if (m_db)
        {
            MMDB_close(m_db);
            delete m_db;
            m_db = nullptr;
        }
    }

    const char* GeoIPManager::GetDatabaseType()
    {
        return m_db && m_db->metadata.database_type ? m_db->metadata.database_type : "";
    }

    bool GeoIPManager::Lookup(const char* pszIp, Source2ModGeoIPField eField, char* pszOut, size_t nMaxlen, const char* pszLanguage)
    {
        Clear(pszOut, nMaxlen);
        MMDB_entry_s entry{};
        if (!Find(m_db, pszIp, entry))
            return false;

        const std::string lang = pszLanguage && *pszLanguage ? pszLanguage : "en";
        std::string value;

        // A name in the language asked for, else in English.
        auto name = [&](std::vector<std::string> path)
        {
            path.push_back("names");
            path.push_back(lang);
            if (ValueAt(entry, path, value))
                return true;
            path.back() = "en";
            return lang != "en" && ValueAt(entry, path, value);
        };

        bool ok = false;
        switch (eField)
        {
        case SOURCE2MOD_GEOIP_COUNTRY_CODE:   ok = ValueAt(entry, { "country", "iso_code" }, value); break;
        case SOURCE2MOD_GEOIP_COUNTRY:        ok = name({ "country" }); break;
        case SOURCE2MOD_GEOIP_CONTINENT_CODE: ok = ValueAt(entry, { "continent", "code" }, value); break;
        case SOURCE2MOD_GEOIP_CONTINENT:      ok = name({ "continent" }); break;
        case SOURCE2MOD_GEOIP_REGION_CODE:    ok = ValueAt(entry, { "subdivisions", "0", "iso_code" }, value); break;
        case SOURCE2MOD_GEOIP_REGION:         ok = name({ "subdivisions", "0" }); break;
        case SOURCE2MOD_GEOIP_CITY:           ok = name({ "city" }); break;
        case SOURCE2MOD_GEOIP_TIMEZONE:       ok = ValueAt(entry, { "location", "time_zone" }, value); break;
        case SOURCE2MOD_GEOIP_POSTAL_CODE:    ok = ValueAt(entry, { "postal", "code" }, value); break;
        }
        return ok && Copy(value, pszOut, nMaxlen);
    }

    bool GeoIPManager::LookupPlayer(CPlayerSlot slot, Source2ModGeoIPField eField, char* pszOut, size_t nMaxlen, const char* pszLanguage)
    {
        char ip[64];
        if (!GetPlayerIP(slot, ip, sizeof(ip)))
        {
            Clear(pszOut, nMaxlen);
            return false;
        }
        return Lookup(ip, eField, pszOut, nMaxlen, pszLanguage);
    }

    bool GeoIPManager::GetLocation(const char* pszIp, double& flLatitude, double& flLongitude)
    {
        MMDB_entry_s entry{};
        if (!Find(m_db, pszIp, entry))
            return false;

        MMDB_entry_data_s lat{}, lon{};
        if (MMDB_get_value(&entry, &lat, "location", "latitude", nullptr) != MMDB_SUCCESS || !lat.has_data || lat.type != MMDB_DATA_TYPE_DOUBLE)
            return false;
        if (MMDB_get_value(&entry, &lon, "location", "longitude", nullptr) != MMDB_SUCCESS || !lon.has_data || lon.type != MMDB_DATA_TYPE_DOUBLE)
            return false;
        flLatitude = lat.double_value;
        flLongitude = lon.double_value;
        return true;
    }

    bool GeoIPManager::LookupPath(const char* pszIp, const char* pszPath, char* pszOut, size_t nMaxlen)
    {
        Clear(pszOut, nMaxlen);
        MMDB_entry_s entry{};
        const std::vector<std::string> keys = Split(pszPath);
        std::string value;
        if (keys.empty() || !Find(m_db, pszIp, entry) || !ValueAt(entry, keys, value))
            return false;
        return Copy(value, pszOut, nMaxlen);
    }

    bool GeoIPManager::GetPlayerIP(CPlayerSlot slot, char* pszOut, size_t nMaxlen)
    {
        Clear(pszOut, nMaxlen);
        CCSPlayerController* controller = CCSPlayerController::FromSlot(slot);
        if (!controller)
            return false;
        const std::string ip = StripPort(controller->GetIpAddress().Get());
        // Bots have no address (or "loopback").
        if (ip.empty() || ip == "loopback")
            return false;
        return Copy(ip, pszOut, nMaxlen);
    }
}
