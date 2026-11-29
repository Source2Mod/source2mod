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
#include "core/game/sounds.h"

#include "core/plugin.h"
#include "core/data/gameconfig.h"
#include "core/plugins/pluginapi.h"
#include "core/runtime/shared.h"
#include "utils/log.h"

#include <engine2/igameeventsystem.h>
#include <entity2/entityinstance.h>
#include <google/protobuf/descriptor.h>
#include <google/protobuf/message.h>
#include <networksystem/inetworkmessages.h>
#include <source2mod/sdk/game/shared/netmessages.h>
#include <recipientfilter.h>
#include "source2mod/utils/playermask.h"
#include <source2mod/utils/virtual.h>
#include <tier0/generichash.h>

#include <algorithm>
#include <cstring>
#include <map>

#ifdef GetMessage
#undef GetMessage
#endif

namespace sounds
{
    SoundsManager soundsManager;

    namespace
    {
        constexpr const char* PARAM_VOLUME   = "public.volume";
        constexpr const char* PARAM_PITCH    = "public.pitch";
        constexpr const char* PARAM_POSITION = "public.position";

        /// How many sent sounds stay addressable by guid.
        constexpr size_t MAX_ACTIVE_SOUNDS = 256;

        /// Wire layout of one packed parameter: name hash, type, little-endian
        /// 16-bit payload size, payload.
        constexpr size_t PARAM_HEADER_SIZE = 7;

        uint32_t HashParamName(const char* pszName)
        {
            return pszName ? MurmurHash2LowerCase(pszName, SOUNDEVENT_PARAM_NAME_HASH_SEED) : 0;
        }

        size_t ParamTypeSize(SoundParamType eType)
        {
            switch (eType)
            {
            case SoundParamType::Bool:   return 1;
            case SoundParamType::Int32:  return 4;
            case SoundParamType::UInt32: return 4;
            case SoundParamType::UInt64: return 8;
            case SoundParamType::Float:  return 4;
            case SoundParamType::Float3: return 12;
            default:                     return 0;
            }
        }

        void AppendParam(std::string& strOut, uint32_t nHash, uint8_t nType, const uint8_t* pData, size_t nSize)
        {
            const uint16_t size16 = static_cast<uint16_t>(nSize);

            strOut.append(reinterpret_cast<const char*>(&nHash), sizeof(nHash));
            strOut.push_back(static_cast<char>(nType));
            strOut.append(reinterpret_cast<const char*>(&size16), sizeof(size16));
            strOut.append(reinterpret_cast<const char*>(pData), nSize);
        }

        /// A sound message as the engine allocates it. The protobuf half is a
        /// second base of CNetMessagePB, so the conversion has to go through
        /// the type rather than through a void*.
        struct SoundMessage
        {
            NetMessageInfo_t* info = nullptr;
            CNetMessagePB<google::protobuf::Message>* net = nullptr;
            google::protobuf::Message* pb = nullptr;

            explicit SoundMessage(int nId)
            {
                info = g_pNetworkMessages->FindNetworkMessageById(nId);
                if (!info)
                    return;

                net = info->AllocateMessage()->ToPB<google::protobuf::Message>();
                pb = net;
            }

            ~SoundMessage()
            {
                delete net;
            }

            SoundMessage(const SoundMessage&) = delete;
            SoundMessage& operator=(const SoundMessage&) = delete;

            explicit operator bool() const { return pb != nullptr; }
        };

        const google::protobuf::FieldDescriptor* Field(const google::protobuf::Message* pPb, const char* pszName)
        {
            return pPb->GetDescriptor()->FindFieldByName(pszName);
        }

        void SetInt32(google::protobuf::Message* pPb, const char* pszName, int32_t nValue)
        {
            if (const auto* field = Field(pPb, pszName))
                pPb->GetReflection()->SetInt32(pPb, field, nValue);
        }

        void SetUInt32(google::protobuf::Message* pPb, const char* pszName, uint32_t nValue)
        {
            if (const auto* field = Field(pPb, pszName))
                pPb->GetReflection()->SetUInt32(pPb, field, nValue);
        }

        void SetBytes(google::protobuf::Message* pPb, const char* pszName, const std::string& strValue)
        {
            if (const auto* field = Field(pPb, pszName))
                pPb->GetReflection()->SetString(pPb, field, strValue);
        }

        int32_t GetInt32(const google::protobuf::Message* pPb, const char* pszName, int32_t nDef)
        {
            const auto* field = Field(pPb, pszName);
            return field ? pPb->GetReflection()->GetInt32(*pPb, field) : nDef;
        }

        uint32_t GetUInt32(const google::protobuf::Message* pPb, const char* pszName)
        {
            const auto* field = Field(pPb, pszName);
            return field ? pPb->GetReflection()->GetUInt32(*pPb, field) : 0;
        }

        std::string GetBytes(const google::protobuf::Message* pPb, const char* pszName)
        {
            const auto* field = Field(pPb, pszName);
            return field ? pPb->GetReflection()->GetString(*pPb, field) : std::string();
        }
    }

    /* =========================
    Source2ModSound: identity and source
    ========================= */

    void Source2ModSound::SetName(const char* pszName)
    {
        m_name = pszName ? pszName : "";
        m_nameHash = soundsManager.HashSoundName(m_name.c_str());
        m_bIdentityDirty = true;
    }

    const char* Source2ModSound::GetName() const
    {
        return m_name.c_str();
    }

    void Source2ModSound::SetNameHash(uint32_t nHash)
    {
        m_nameHash = nHash;

        const char* name = soundsManager.LookupSoundName(nHash);
        m_name = name ? name : "";
        m_bIdentityDirty = true;
    }

    void Source2ModSound::SetSourceEntityIndex(int nIndex)
    {
        m_sourceEntityIndex = nIndex;
        m_bIdentityDirty = true;
    }

    void Source2ModSound::SetSourceEntity(CEntityInstance* pEntity)
    {
        SetSourceEntityIndex(pEntity ? pEntity->GetEntityIndex().Get() : SOUND_SOURCE_LISTENER);
    }

    void Source2ModSound::SetPosition(const Vector& vecPosition)
    {
        SetSourceEntityIndex(SOUND_SOURCE_WORLD);
        SetFloat3(PARAM_POSITION, vecPosition);
    }

    void Source2ModSound::SetVolume(float flVolume)
    {
        SetFloat(PARAM_VOLUME, flVolume);
    }

    float Source2ModSound::GetVolume() const
    {
        return GetFloat(PARAM_VOLUME, 1.0f);
    }

    void Source2ModSound::SetPitch(float flPitch)
    {
        SetFloat(PARAM_PITCH, flPitch);
    }

    float Source2ModSound::GetPitch() const
    {
        return GetFloat(PARAM_PITCH, 1.0f);
    }

    void Source2ModSound::SetChannel(const char* pszChannel)
    {
        m_channel = pszChannel ? pszChannel : "";
    }

    /* =========================
    Source2ModSound: parameters
    ========================= */

    const SoundParam* Source2ModSound::FindParam(const char* pszName, SoundParamType eType) const
    {
        const uint32_t hash = HashParamName(pszName);

        for (const SoundParam& param : m_params)
        {
            if (param.hash != hash)
                continue;

            if (eType != SoundParamType::Invalid && (param.type != static_cast<uint8_t>(eType) || param.data.size() != ParamTypeSize(eType)))
                return nullptr;

            return &param;
        }

        return nullptr;
    }

    void Source2ModSound::SetParam(const char* pszName, SoundParamType eType, const void* pData, size_t nSize)
    {
        if (!pszName || !pszName[0])
            return;

        // The first write gives up on a blob that could not be parsed: from
        // here on the parameters are whatever this list says.
        m_bRawParams = false;
        m_bParamsDirty = true;

        const uint32_t hash = HashParamName(pszName);
        const auto* bytes = static_cast<const uint8_t*>(pData);

        for (SoundParam& param : m_params)
        {
            if (param.hash == hash)
            {
                param.type = static_cast<uint8_t>(eType);
                param.data.assign(bytes, bytes + nSize);
                return;
            }
        }

        m_params.push_back({ hash, static_cast<uint8_t>(eType), std::vector<uint8_t>(bytes, bytes + nSize) });
    }

    bool Source2ModSound::HasParam(const char* pszName) const
    {
        return FindParam(pszName, SoundParamType::Invalid) != nullptr;
    }

    SoundParamType Source2ModSound::GetParamType(const char* pszName) const
    {
        const SoundParam* param = FindParam(pszName, SoundParamType::Invalid);
        if (!param)
            return SoundParamType::Invalid;

        const auto type = static_cast<SoundParamType>(param->type);
        return ParamTypeSize(type) == param->data.size() ? type : SoundParamType::Invalid;
    }

    void Source2ModSound::RemoveParam(const char* pszName)
    {
        const uint32_t hash = HashParamName(pszName);

        if (std::erase_if(m_params, [hash](const SoundParam& param) { return param.hash == hash; }))
            m_bParamsDirty = true;
    }

    void Source2ModSound::ClearParams()
    {
        m_params.clear();
        m_bRawParams = false;
        m_bParamsDirty = true;
    }

    void Source2ModSound::SetBool(const char* pszName, bool bValue)             { SetParam(pszName, SoundParamType::Bool, &bValue, sizeof(bValue)); }
    void Source2ModSound::SetInt32(const char* pszName, int32_t nValue)         { SetParam(pszName, SoundParamType::Int32, &nValue, sizeof(nValue)); }
    void Source2ModSound::SetUInt32(const char* pszName, uint32_t nValue)       { SetParam(pszName, SoundParamType::UInt32, &nValue, sizeof(nValue)); }
    void Source2ModSound::SetUInt64(const char* pszName, uint64_t nValue)       { SetParam(pszName, SoundParamType::UInt64, &nValue, sizeof(nValue)); }
    void Source2ModSound::SetFloat(const char* pszName, float flValue)           { SetParam(pszName, SoundParamType::Float, &flValue, sizeof(flValue)); }

    void Source2ModSound::SetFloat3(const char* pszName, const Vector& vecValue)
    {
        const float xyz[3] = { vecValue.x, vecValue.y, vecValue.z };
        SetParam(pszName, SoundParamType::Float3, xyz, sizeof(xyz));
    }

    template <typename T>
    static T ReadParam(const SoundParam* pParam, T def)
    {
        if (!pParam)
            return def;

        T value;
        std::memcpy(&value, pParam->data.data(), sizeof(T));
        return value;
    }

    bool Source2ModSound::GetBool(const char* pszName, bool bDef) const             { return ReadParam<bool>(FindParam(pszName, SoundParamType::Bool), bDef); }
    int32_t Source2ModSound::GetInt32(const char* pszName, int32_t nDef) const      { return ReadParam<int32_t>(FindParam(pszName, SoundParamType::Int32), nDef); }
    uint32_t Source2ModSound::GetUInt32(const char* pszName, uint32_t nDef) const   { return ReadParam<uint32_t>(FindParam(pszName, SoundParamType::UInt32), nDef); }
    uint64_t Source2ModSound::GetUInt64(const char* pszName, uint64_t nDef) const   { return ReadParam<uint64_t>(FindParam(pszName, SoundParamType::UInt64), nDef); }
    float Source2ModSound::GetFloat(const char* pszName, float flDef) const          { return ReadParam<float>(FindParam(pszName, SoundParamType::Float), flDef); }

    Vector Source2ModSound::GetFloat3(const char* pszName, const Vector& vecDef) const
    {
        const SoundParam* param = FindParam(pszName, SoundParamType::Float3);
        if (!param)
            return vecDef;

        float xyz[3];
        std::memcpy(xyz, param->data.data(), sizeof(xyz));
        return Vector(xyz[0], xyz[1], xyz[2]);
    }

    bool Source2ModSound::ParseParams(const std::string& strPacked)
    {
        m_params.clear();
        m_rawParams.clear();
        m_bRawParams = false;

        const auto* bytes = reinterpret_cast<const uint8_t*>(strPacked.data());
        const size_t length = strPacked.size();
        size_t pos = 0;

        while (pos < length)
        {
            uint16_t size = 0;

            if (length - pos >= PARAM_HEADER_SIZE)
                std::memcpy(&size, bytes + pos + 5, sizeof(size));

            if (length - pos < PARAM_HEADER_SIZE || length - pos - PARAM_HEADER_SIZE < size)
            {
                m_params.clear();
                m_rawParams = strPacked;
                m_bRawParams = true;
                return false;
            }

            SoundParam param;
            std::memcpy(&param.hash, bytes + pos, sizeof(param.hash));
            param.type = bytes[pos + 4];
            param.data.assign(bytes + pos + PARAM_HEADER_SIZE, bytes + pos + PARAM_HEADER_SIZE + size);
            m_params.push_back(std::move(param));

            pos += PARAM_HEADER_SIZE + size;
        }

        return true;
    }

    std::string Source2ModSound::PackParams() const
    {
        if (m_bRawParams)
            return m_rawParams;

        std::string out;
        for (const SoundParam& param : m_params)
            AppendParam(out, param.hash, param.type, param.data.data(), param.data.size());

        return out;
    }

    std::string Source2ModSound::PackParamsWithVolume(float flVolume) const
    {
        const uint32_t volumeHash = HashParamName(PARAM_VOLUME);

        std::string out;
        for (const SoundParam& param : m_params)
        {
            if (param.hash != volumeHash)
                AppendParam(out, param.hash, param.type, param.data.data(), param.data.size());
        }

        AppendParam(out, volumeHash, static_cast<uint8_t>(SoundParamType::Float), reinterpret_cast<const uint8_t*>(&flVolume), sizeof(flVolume));
        return out;
    }

    /* =========================
    Source2ModSound: recipients
    ========================= */

    void Source2ModSound::AddRecipient(CPlayerSlot slot)
    {
        m_recipients |= SoundRecipientOf(slot);
        m_bRecipientsDirty = true;
    }

    void Source2ModSound::RemoveRecipient(CPlayerSlot slot)
    {
        m_recipients &= ~SoundRecipientOf(slot);
        m_bRecipientsDirty = true;
    }

    bool Source2ModSound::HasRecipient(CPlayerSlot slot) const
    {
        return (m_recipients & SoundRecipientOf(slot)) != 0;
    }

    void Source2ModSound::AddAllRecipients()
    {
        m_recipients |= SoundsManager::AllPlayers();
        m_bRecipientsDirty = true;
    }

    void Source2ModSound::ClearRecipients()
    {
        m_recipients = SOUND_RECIPIENTS_NONE;
        m_bRecipientsDirty = true;
    }

    void Source2ModSound::SetRecipients(SoundRecipients nMask)
    {
        m_recipients = nMask;
        m_bRecipientsDirty = true;
    }

    SoundGuid Source2ModSound::Emit()
    {
        // The hooked view is of a message the engine is in the middle of
        // sending; it goes out when the handler returns.
        if (m_bHooked)
            return 0;

        return soundsManager.Emit(*this);
    }

    /* =========================
    Setup
    ========================= */

    bool SoundsManager::Init(char*, size_t)
    {
        m_nTakeGuidOffset = gameconfig::gameConfig.GetOffset("CSoundSystem::TakeGuid");

        if (!g_pSoundSystem || m_nTakeGuidOffset < 0)
            FP_WARN("Sounds: {} not available, sound guids come from a private counter", !g_pSoundSystem ? SOUNDSYSTEM_INTERFACE_VERSION : "CSoundSystem::TakeGuid");

        return true;
    }

    SoundGuid SoundsManager::TakeGuid()
    {
        if (!g_pSoundSystem || m_nTakeGuidOffset < 0)
        {
            // High enough that the engine's counter, which starts at 1 every
            // map, does not get there within one.
            if (++m_nFallbackGuid >= 0x7FFFFFFF)
                m_nFallbackGuid = 0x40000001;

            return m_nFallbackGuid;
        }

#ifdef _WIN32
        // Returned in a struct, which MSVC passes back through a hidden pointer.
        uint32_t guid = 0;
        CALL_VIRTUAL(void, m_nTakeGuidOffset, g_pSoundSystem, &guid);
        return guid;
#else
        return CALL_VIRTUAL(uint32_t, m_nTakeGuidOffset, g_pSoundSystem);
#endif
    }

    SoundRecipients SoundsManager::AllPlayers()
    {
        SoundRecipients mask = SOUND_RECIPIENTS_NONE;

        CGlobalVars* globals = pluginApi.GetGlobalVars();
        const int maxClients = globals ? std::min(globals->maxClients, ABSOLUTE_PLAYER_LIMIT) : 0;

        // A net channel is what tells a player from a bot: a sound message has
        // nowhere to go without one.
        for (int i = 0; i < maxClients; i++)
        {
            if (g_pEngineServer->GetPlayerNetInfo(CPlayerSlot(i)))
                mask |= SoundRecipients(1) << i;
        }

        return mask;
    }

    /* =========================
    Sound objects
    ========================= */

    ISource2ModSound* SoundsManager::CreateSound(PluginId nOwner, const char* pszName)
    {
        auto* sound = new Source2ModSound(nOwner);
        if (pszName && pszName[0])
            sound->SetName(pszName);

        m_sounds.push_back(sound);
        return sound;
    }

    void SoundsManager::DestroySound(ISource2ModSound* pSound)
    {
        // Same thing a plugin's own `delete sound` does; the destructor unlists it.
        delete static_cast<Source2ModSound*>(pSound);
    }

    void SoundsManager::Forget(Source2ModSound* pSound)
    {
        std::erase(m_sounds, pSound);
    }

    Source2ModSound::~Source2ModSound()
    {
        soundsManager.Forget(this);
    }

    /* =========================
    Sending
    ========================= */

    void SoundsManager::SendStart(const Source2ModSound& sound, SoundGuid nGuid, const std::string& strPackedParams, SoundRecipients nRecipients)
    {
        SoundMessage msg(GE_SosStartSoundEvent);
        if (!msg || !nRecipients)
            return;

        SetUInt32(msg.pb, "soundevent_hash", sound.GetNameHash());
        SetInt32(msg.pb, "source_entity_index", sound.GetSourceEntityIndex());
        SetInt32(msg.pb, "soundevent_guid", static_cast<int32_t>(nGuid));
        SetInt32(msg.pb, "seed", static_cast<int32_t>(nGuid));
        SetBytes(msg.pb, "packed_params", strPackedParams);

        CRecipientFilter filter;
        filter.MakeReliable();
        filter.AddPlayersFromBitMask(PlayerBitVecFromMask(nRecipients));

        m_bSending = true;
        shared::g_pGameEventSystem->PostEventAbstract(-1, false, &filter, msg.info, msg.net, 0);
        m_bSending = false;
    }

    void SoundsManager::SendStop(SoundGuid nGuid, SoundRecipients nRecipients)
    {
        SoundMessage msg(GE_SosStopSoundEvent);
        if (!msg || !nRecipients)
            return;

        SetInt32(msg.pb, "soundevent_guid", static_cast<int32_t>(nGuid));

        CRecipientFilter filter;
        filter.MakeReliable();
        filter.AddPlayersFromBitMask(PlayerBitVecFromMask(nRecipients));

        m_bSending = true;
        shared::g_pGameEventSystem->PostEventAbstract(-1, false, &filter, msg.info, msg.net, 0);
        m_bSending = false;
    }

    void SoundsManager::SendParams(SoundGuid nGuid, const std::string& strPackedParams, SoundRecipients nRecipients)
    {
        SoundMessage msg(GE_SosSetSoundEventParams);
        if (!msg || !nRecipients || strPackedParams.empty())
            return;

        SetInt32(msg.pb, "soundevent_guid", static_cast<int32_t>(nGuid));
        SetBytes(msg.pb, "packed_params", strPackedParams);

        CRecipientFilter filter;
        filter.MakeReliable();
        filter.AddPlayersFromBitMask(PlayerBitVecFromMask(nRecipients));

        m_bSending = true;
        shared::g_pGameEventSystem->PostEventAbstract(-1, false, &filter, msg.info, msg.net, 0);
        m_bSending = false;
    }

    void SoundsManager::SendVolume(SoundGuid nGuid, float flVolume, SoundRecipients nRecipients)
    {
        std::string packed;
        AppendParam(packed, HashParamName(PARAM_VOLUME), static_cast<uint8_t>(SoundParamType::Float), reinterpret_cast<const uint8_t*>(&flVolume), sizeof(flVolume));

        SendParams(nGuid, packed, nRecipients);
    }

    float SoundsManager::ChannelVolume(int nSlot, const std::string& strChannel) const
    {
        if (nSlot < 0 || nSlot >= shared::MaxClients() || strChannel.empty())
            return 1.0f;

        const auto it = m_volumes[nSlot].find(strChannel);
        return it != m_volumes[nSlot].end() ? it->second : 1.0f;
    }

    ActiveSound* SoundsManager::FindActive(SoundGuid nGuid)
    {
        for (ActiveSound& sound : m_active)
        {
            if (sound.guid == nGuid)
                return &sound;
        }

        return nullptr;
    }

    SoundGuid SoundsManager::Emit(Source2ModSound& sound)
    {
        if (!sound.GetNameHash() || !sound.GetRecipients() || !shared::g_pGameEventSystem)
            return 0;

        const std::string channel = sound.GetChannel();
        const float volume = sound.GetVolume();

        // No channel: one message for everybody. On a channel every recipient
        // has a volume of their own, so the sound goes out once per distinct
        // volume -- same guid, since no client ever sees more than one copy.
        std::map<float, SoundRecipients> groups;
        SoundRecipients sent = SOUND_RECIPIENTS_NONE;

        if (!channel.empty())
        {
            for (int i = 0, n = shared::MaxClients(); i < n; i++)
            {
                const SoundRecipients bit = SoundRecipients(1) << i;
                if (!(sound.GetRecipients() & bit))
                    continue;

                const float playerVolume = ChannelVolume(i, channel);
                if (playerVolume <= 0.0f)
                    continue;

                groups[volume * playerVolume] |= bit;
                sent |= bit;
            }

            if (!sent)
                return 0;
        }
        else
        {
            sent = sound.GetRecipients();
        }

        const SoundGuid guid = TakeGuid();

        if (channel.empty())
        {
            SendStart(sound, guid, sound.PackParams(), sent);
        }
        else
        {
            for (const auto& [groupVolume, recipients] : groups)
                SendStart(sound, guid, sound.PackParamsWithVolume(groupVolume), recipients);
        }

        m_active.push_back({ guid, channel, volume, sent });
        if (m_active.size() > MAX_ACTIVE_SOUNDS)
            m_active.pop_front();

        sound.m_guid = guid;
        return guid;
    }

    /* =========================
    One-call emit
    ========================= */

    SoundGuid SoundsManager::EmitSoundToPlayer(CPlayerSlot slot, const char* pszName, float flVolume, float flPitch, const char* pszChannel)
    {
        return EmitSoundToPlayers(SoundRecipientOf(slot), pszName, flVolume, flPitch, pszChannel);
    }

    SoundGuid SoundsManager::EmitSoundToPlayers(SoundRecipients nRecipients, const char* pszName, float flVolume, float flPitch, const char* pszChannel)
    {
        Source2ModSound sound(0);
        sound.SetName(pszName);
        sound.SetVolume(flVolume);
        sound.SetPitch(flPitch);
        sound.SetChannel(pszChannel);
        sound.SetRecipients(nRecipients);

        return Emit(sound);
    }

    SoundGuid SoundsManager::EmitSoundToAll(const char* pszName, float flVolume, float flPitch, const char* pszChannel)
    {
        return EmitSoundToPlayers(AllPlayers(), pszName, flVolume, flPitch, pszChannel);
    }

    SoundGuid SoundsManager::EmitSoundFromEntity(CEntityInstance* pEntity, const char* pszName, float flVolume, float flPitch, SoundRecipients nRecipients, const char* pszChannel)
    {
        if (!pEntity)
            return 0;

        Source2ModSound sound(0);
        sound.SetName(pszName);
        sound.SetSourceEntity(pEntity);
        sound.SetVolume(flVolume);
        sound.SetPitch(flPitch);
        sound.SetChannel(pszChannel);
        sound.SetRecipients(nRecipients & AllPlayers());

        return Emit(sound);
    }

    /* =========================
    Stopping and changing a playing sound
    ========================= */

    void SoundsManager::StopSound(SoundGuid nGuid)
    {
        if (!nGuid)
            return;

        // A guid that has dropped out of the list is stopped for everybody;
        // a client that never had it ignores the message.
        const ActiveSound* active = FindActive(nGuid);
        SendStop(nGuid, active ? active->recipients : AllPlayers());

        std::erase_if(m_active, [nGuid](const ActiveSound& sound) { return sound.guid == nGuid; });
    }

    void SoundsManager::StopSoundForPlayers(SoundGuid nGuid, SoundRecipients nRecipients)
    {
        if (!nGuid || !nRecipients)
            return;

        SendStop(nGuid, nRecipients);

        if (ActiveSound* active = FindActive(nGuid))
        {
            active->recipients &= ~nRecipients;

            if (!active->recipients)
                std::erase_if(m_active, [nGuid](const ActiveSound& sound) { return sound.guid == nGuid; });
        }
    }

    void SoundsManager::StopSoundByName(const char* pszName, int nSourceEntityIndex, SoundRecipients nRecipients)
    {
        if (!pszName || !pszName[0])
            return;

        SoundMessage msg(GE_SosStopSoundEventHash);
        nRecipients &= AllPlayers();

        if (!msg || !nRecipients)
            return;

        SetUInt32(msg.pb, "soundevent_hash", HashSoundName(pszName));
        SetInt32(msg.pb, "source_entity_index", nSourceEntityIndex);

        CRecipientFilter filter;
        filter.MakeReliable();
        filter.AddPlayersFromBitMask(PlayerBitVecFromMask(nRecipients));

        m_bSending = true;
        shared::g_pGameEventSystem->PostEventAbstract(-1, false, &filter, msg.info, msg.net, 0);
        m_bSending = false;
    }

    void SoundsManager::SetSoundVolume(SoundGuid nGuid, float flVolume)
    {
        if (!nGuid)
            return;

        ActiveSound* active = FindActive(nGuid);
        if (!active)
        {
            SendVolume(nGuid, flVolume, AllPlayers());
            return;
        }

        active->volume = flVolume;

        if (active->channel.empty())
        {
            SendVolume(nGuid, flVolume, active->recipients);
            return;
        }

        std::map<float, SoundRecipients> groups;
        for (int i = 0, n = shared::MaxClients(); i < n; i++)
        {
            const SoundRecipients bit = SoundRecipients(1) << i;
            if (active->recipients & bit)
                groups[flVolume * ChannelVolume(i, active->channel)] |= bit;
        }

        for (const auto& [groupVolume, recipients] : groups)
            SendVolume(nGuid, groupVolume, recipients);
    }

    void SoundsManager::UpdateSoundParams(SoundGuid nGuid, const ISource2ModSound* pParams, SoundRecipients nRecipients)
    {
        if (!nGuid || !pParams)
            return;

        if (!nRecipients)
        {
            const ActiveSound* active = FindActive(nGuid);
            nRecipients = active ? active->recipients : AllPlayers();
        }

        SendParams(nGuid, static_cast<const Source2ModSound*>(pParams)->PackParams(), nRecipients);
    }

    /* =========================
    Volume channels
    ========================= */

    void SoundsManager::SetPlayerVolume(CPlayerSlot slot, const char* pszChannel, float flVolume)
    {
        const int i = slot.Get();
        if (i < 0 || i >= shared::MaxClients() || !pszChannel || !pszChannel[0])
            return;

        flVolume = std::max(flVolume, 0.0f);
        m_volumes[i][pszChannel] = flVolume;

        // Whatever this player is hearing on the channel right now follows.
        const SoundRecipients bit = SoundRecipients(1) << i;

        for (ActiveSound& active : m_active)
        {
            if (!(active.recipients & bit) || active.channel != pszChannel)
                continue;

            if (flVolume <= 0.0f)
            {
                SendStop(active.guid, bit);
                active.recipients &= ~bit;
            }
            else
            {
                SendVolume(active.guid, active.volume * flVolume, bit);
            }
        }

        std::erase_if(m_active, [](const ActiveSound& sound) { return !sound.recipients; });
    }

    float SoundsManager::GetPlayerVolume(CPlayerSlot slot, const char* pszChannel)
    {
        return ChannelVolume(slot.Get(), pszChannel ? pszChannel : "");
    }

    void SoundsManager::ResetPlayerVolumes(CPlayerSlot slot)
    {
        const int i = slot.Get();
        if (i < 0 || i >= shared::MaxClients())
            return;

        // Through SetPlayerVolume() so the sounds still playing come back up too.
        const auto volumes = m_volumes[i];
        for (const auto& [channel, volume] : volumes)
        {
            if (volume != 1.0f)
                SetPlayerVolume(slot, channel.c_str(), 1.0f);
        }

        m_volumes[i].clear();
    }

    /* =========================
    Names and hashes
    ========================= */

    uint32_t SoundsManager::HashSoundName(const char* pszName)
    {
        if (!pszName || !pszName[0])
            return 0;

        // Remembered, because this is the only direction the hash works in: a
        // hooked sound can only be named if somebody has asked for it by name.
        const uint32_t hash = MurmurHash2LowerCase(pszName, SOUNDEVENT_NAME_HASH_SEED);
        m_names.try_emplace(hash, pszName);

        return hash;
    }

    const char* SoundsManager::LookupSoundName(uint32_t nHash)
    {
        const auto it = m_names.find(nHash);
        return it != m_names.end() ? it->second.c_str() : nullptr;
    }

    /* =========================
    Hooks
    ========================= */

    Source2ModSoundHookId SoundsManager::HookSound(PluginId nOwner, SoundHook handler)
    {
        return m_hooks.Add(nOwner, std::move(handler));
    }

    bool SoundsManager::UnhookSound(PluginId nOwner, const SoundHook& handler)
    {
        return m_hooks.RemoveHandler(nOwner, handler);
    }

    bool SoundsManager::UnhookSoundId(Source2ModHookId nId)
    {
        return m_hooks.RemoveId(nId);
    }

    Action SoundsManager::DispatchSoundHook(uint64_t* pClients, void* pMsg)
    {
        if (m_bSending || m_hooks.empty() || !pMsg)
            return Action::Ignore;

        google::protobuf::Message* pb = static_cast<CNetMessage*>(pMsg)->ToPB<google::protobuf::Message>();

        Source2ModSound sound(0);
        sound.SetNameHash(GetUInt32(pb, "soundevent_hash"));
        sound.SetSourceEntityIndex(GetInt32(pb, "source_entity_index", SOUND_SOURCE_LISTENER));
        sound.ParseParams(GetBytes(pb, "packed_params"));
        sound.SetRecipients(pClients ? *pClients : SOUND_RECIPIENTS_NONE);
        sound.m_guid = static_cast<SoundGuid>(GetInt32(pb, "soundevent_guid", 0));

        sound.m_bHooked = true;
        sound.m_bIdentityDirty = false;
        sound.m_bParamsDirty = false;
        sound.m_bRecipientsDirty = false;

        // Copied first: a handler is free to unhook itself, or to load a
        // plugin that hooks.
        std::vector<SoundHook> handlers = m_hooks.Snapshot();

        Action result = Action::Ignore;
        for (SoundHook& handler : handlers)
        {
            const Action action = handler(&sound);
            if (action > result)
                result = action;
        }

        if (result == Action::Supersede)
            return result;

        if (result == Action::Override)
        {
            if (sound.m_bIdentityDirty)
            {
                SetUInt32(pb, "soundevent_hash", sound.GetNameHash());
                SetInt32(pb, "source_entity_index", sound.GetSourceEntityIndex());
            }

            if (sound.m_bParamsDirty)
                SetBytes(pb, "packed_params", sound.PackParams());

            if (sound.m_bRecipientsDirty && pClients)
                *pClients = sound.GetRecipients();

            // Nobody left to send it to is the same as blocking it.
            if (pClients && !*pClients)
                return Action::Supersede;
        }

        return result;
    }

    /* =========================
    Housekeeping
    ========================= */

    void SoundsManager::OnClientDisconnect(CPlayerSlot slot)
    {
        // The array's bound, not maxClients: a disconnect at shutdown, with
        // the globals gone, still has to clear the slot.
        const int i = slot.Get();
        if (i < 0 || i >= ABSOLUTE_PLAYER_LIMIT)
            return;

        // The next player in this slot starts from their own settings, and
        // must not be sent a stop or a volume for a sound they never had.
        m_volumes[i].clear();

        const SoundRecipients bit = SoundRecipients(1) << i;
        for (ActiveSound& active : m_active)
            active.recipients &= ~bit;

        std::erase_if(m_active, [](const ActiveSound& sound) { return !sound.recipients; });
    }

    void SoundsManager::RemoveAllForPlugin(PluginId nId)
    {
        // The handler is a std::function holding code inside the plugin's
        // library, so it has to go before that library is closed.
        m_hooks.RemoveOwner(nId);

        // Copied first: each delete takes the sound off m_sounds.
        std::vector<Source2ModSound*> owned;
        for (Source2ModSound* sound : m_sounds)
        {
            if (sound->m_owner == nId)
                owned.push_back(sound);
        }

        for (Source2ModSound* sound : owned)
            delete sound;
    }

    void SoundsManager::Clear()
    {
        m_active.clear();
    }
}
