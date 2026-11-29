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
#include "core/game/networkmessages.h"
#include "core/game/clients.h"
#include "core/hooks/virtualhooks.h"

#include <engine2/igameeventsystem.h>
#include <engine2/serversideclient.h>
#include <google/protobuf/descriptor.h>
#include <google/protobuf/message.h>
#include <networksystem/inetworkmessages.h>
#include <source2mod/sdk/game/shared/netmessages.h>
#include <recipientfilter.h>
#include "source2mod/utils/playermask.h"

#include <cstring>
#include <string>
#include <unordered_set>

#ifdef GetMessage
#undef GetMessage
#endif

/* =========================
Internal helpers / macros
========================= */

#define GETCHECK_FIELD(return_value)                                                                          \
    if (!msg)                                                                                                  \
        return return_value;                                                                                   \
    const google::protobuf::FieldDescriptor* field = msg->GetDescriptor()->FindFieldByName(fieldName);        \
    if (!field)                                                                                                \
        return return_value;

#define GETCHECK_FIELD_VOID()                                                                                 \
    if (!msg)                                                                                                  \
        return;                                                                                                \
    const google::protobuf::FieldDescriptor* field = msg->GetDescriptor()->FindFieldByName(fieldName);        \
    if (!field)                                                                                                \
        return;

#define CHECK_FIELD_NOT_REPEATED_VOID()                                                                       \
    if (field->label() == google::protobuf::FieldDescriptor::LABEL_REPEATED)                                  \
        return;

#define CHECK_FIELD_NOT_REPEATED(return_value)                                                                \
    if (field->label() == google::protobuf::FieldDescriptor::LABEL_REPEATED)                                  \
        return return_value;

#define CHECK_FIELD_REPEATED_VOID()                                                                           \
    if (field->label() != google::protobuf::FieldDescriptor::LABEL_REPEATED)                                  \
        return;

#define CHECK_FIELD_REPEATED(return_value)                                                                    \
    if (field->label() != google::protobuf::FieldDescriptor::LABEL_REPEATED)                                  \
        return return_value;

#define CHECK_REPEATED_ELEMENT_VOID(idx)                                                                      \
    int elemCount = msg->GetReflection()->FieldSize(*msg, field);                                             \
    if (elemCount == 0 || idx >= elemCount || idx < 0)                                                        \
        return;

#define CHECK_REPEATED_ELEMENT(idx, return_value)                                                             \
    int elemCount = msg->GetReflection()->FieldSize(*msg, field);                                             \
    if (elemCount == 0 || idx >= elemCount || idx < 0)                                                        \
        return return_value;

// Reflection treats a getter or setter of the wrong type as fatal: one wrong
// call from a plugin would take the server down. Says so once per field.
#define CHECK_FIELD_TYPE(cppType, return_value)                                                               \
    if (!FieldHasType(field, google::protobuf::FieldDescriptor::cppType, nullptr))                             \
        return return_value;

#define CHECK_FIELD_TYPE_VOID(cppType)                                                                        \
    if (!FieldHasType(field, google::protobuf::FieldDescriptor::cppType, nullptr))                             \
        return;

#define CHECK_FIELD_MESSAGE(messageType, return_value)                                                        \
    if (!FieldHasType(field, google::protobuf::FieldDescriptor::CPPTYPE_MESSAGE, messageType))                 \
        return return_value;

#define CHECK_FIELD_MESSAGE_VOID(messageType)                                                                 \
    if (!FieldHasType(field, google::protobuf::FieldDescriptor::CPPTYPE_MESSAGE, messageType))                 \
        return;

namespace networkmessages
{
    NetworkMessagesManager networkMessagesManager;

    static bool FieldHasType(const google::protobuf::FieldDescriptor* pField, google::protobuf::FieldDescriptor::CppType eType, const char* pszMessageType)
    {
        const bool enumAsInt = eType == google::protobuf::FieldDescriptor::CPPTYPE_INT32 && pField->cpp_type() == google::protobuf::FieldDescriptor::CPPTYPE_ENUM;
        if ((pField->cpp_type() == eType || enumAsInt)
            && (!pszMessageType || pField->message_type()->name() == pszMessageType))
            return true;

        static std::unordered_set<const google::protobuf::FieldDescriptor*> s_reported;
        if (s_reported.insert(pField).second)
            Warning("[Source2Mod] Protobuf field %s is a %s, the accessor used on it wants %s\n", std::string(pField->full_name()).c_str(),
                    pField->cpp_type_name(), pszMessageType ? pszMessageType : google::protobuf::FieldDescriptor::CppTypeName(eType));
        return false;
    }

    /* =========================
    Handles
    ========================= */

    // The void* a plugin holds is always the google::protobuf::Message -- what
    // the interface documents, what every accessor below reads, and the only
    // thing a nested message can be. The engine's object is a CNetMessagePB,
    // which has the protobuf as its *second* base, so the two addresses differ
    // and the conversion has to go through the type in both directions; a cast
    // through void* lands 48 bytes short of the message.
    static void* ToHandle(CNetMessage* pMsg)
    {
        if (!pMsg)
            return nullptr;

        google::protobuf::Message* pb = pMsg->ToPB<google::protobuf::Message>();
        return pb;
    }

    static CNetMessagePB<google::protobuf::Message>* FromHandle(void* pHandle)
    {
        return pHandle ? static_cast<CNetMessagePB<google::protobuf::Message>*>(static_cast<google::protobuf::Message*>(pHandle)) : nullptr;
    }

    /* =========================
    Allocation
    ========================= */

    void* NetworkMessagesManager::AllocateNetMessageByID(int iMsgid)
    {
        auto* netmsg = g_pNetworkMessages->FindNetworkMessageById(iMsgid);
        if (!netmsg)
            return nullptr;
        return ToHandle(netmsg->AllocateMessage());
    }

    void* NetworkMessagesManager::AllocateNetMessageByPartialName(const char* pszName)
    {
        auto* netmsg = g_pNetworkMessages->FindNetworkMessagePartial(pszName);
        if (!netmsg)
            return nullptr;
        return ToHandle(netmsg->AllocateMessage());
    }

    void NetworkMessagesManager::DeallocateNetMessage(void* pMsg)
    {
        if (!pMsg)
            return;
        delete FromHandle(pMsg);
    }

    /* =========================
    Field presence
    ========================= */

    bool NetworkMessagesManager::HasField(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(false);
        CHECK_FIELD_NOT_REPEATED(false);
        return msg->GetReflection()->HasField(*msg, field);
    }

    /* =========================
    int32
    ========================= */

    int NetworkMessagesManager::GetInt32(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0);
        CHECK_FIELD_NOT_REPEATED(0);
        CHECK_FIELD_TYPE(CPPTYPE_INT32, 0);

        if (field->cpp_type() == google::protobuf::FieldDescriptor::CPPTYPE_ENUM)
            return msg->GetReflection()->GetEnum(*msg, field)->number();

        return msg->GetReflection()->GetInt32(*msg, field);
    }

    int NetworkMessagesManager::GetRepeatedInt32(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0);
        CHECK_FIELD_REPEATED(0);
        CHECK_REPEATED_ELEMENT(iIndex, 0);
        CHECK_FIELD_TYPE(CPPTYPE_INT32, 0);

        if (field->cpp_type() == google::protobuf::FieldDescriptor::CPPTYPE_ENUM)
            return msg->GetReflection()->GetRepeatedEnum(*msg, field, iIndex)->number();

        return msg->GetReflection()->GetRepeatedInt32(*msg, field, iIndex);
    }

    void NetworkMessagesManager::SetInt32(void* pMsg, const char* fieldName, int iValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_INT32);

        if (field->cpp_type() == google::protobuf::FieldDescriptor::CPPTYPE_ENUM)
        {
            const google::protobuf::EnumValueDescriptor* pEnumValue = field->enum_type()->FindValueByNumber(iValue);
            if (!pEnumValue)
                return;
            msg->GetReflection()->SetEnum(msg, field, pEnumValue);
        }
        else
        {
            msg->GetReflection()->SetInt32(msg, field, iValue);
        }
    }

    void NetworkMessagesManager::SetRepeatedInt32(void* pMsg, const char* fieldName, int iIndex, int iValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_TYPE_VOID(CPPTYPE_INT32);

        if (field->cpp_type() == google::protobuf::FieldDescriptor::CPPTYPE_ENUM)
        {
            const google::protobuf::EnumValueDescriptor* pEnumValue = field->enum_type()->FindValueByNumber(iValue);
            if (!pEnumValue)
                return;
            msg->GetReflection()->SetRepeatedEnum(msg, field, iIndex, pEnumValue);
        }
        else
        {
            msg->GetReflection()->SetRepeatedInt32(msg, field, iIndex, iValue);
        }
    }

    void NetworkMessagesManager::AddInt32(void* pMsg, const char* fieldName, int iValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_INT32);

        if (field->cpp_type() == google::protobuf::FieldDescriptor::CPPTYPE_ENUM)
        {
            const google::protobuf::EnumValueDescriptor* pEnumValue = field->enum_type()->FindValueByNumber(iValue);
            if (!pEnumValue)
                return;
            msg->GetReflection()->AddEnum(msg, field, pEnumValue);
        }
        else
        {
            msg->GetReflection()->AddInt32(msg, field, iValue);
        }
    }

    /* =========================
    int64
    ========================= */

    int64_t NetworkMessagesManager::GetInt64(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0);
        CHECK_FIELD_NOT_REPEATED(0);
        CHECK_FIELD_TYPE(CPPTYPE_INT64, 0);
        return msg->GetReflection()->GetInt64(*msg, field);
    }

    int64_t NetworkMessagesManager::GetRepeatedInt64(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0);
        CHECK_FIELD_REPEATED(0);
        CHECK_REPEATED_ELEMENT(iIndex, 0);
        CHECK_FIELD_TYPE(CPPTYPE_INT64, 0);
        return msg->GetReflection()->GetRepeatedInt64(*msg, field, iIndex);
    }

    void NetworkMessagesManager::SetInt64(void* pMsg, const char* fieldName, int64_t iValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_INT64);
        msg->GetReflection()->SetInt64(msg, field, iValue);
    }

    void NetworkMessagesManager::SetRepeatedInt64(void* pMsg, const char* fieldName, int iIndex, int64_t iValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_TYPE_VOID(CPPTYPE_INT64);
        msg->GetReflection()->SetRepeatedInt64(msg, field, iIndex, iValue);
    }

    void NetworkMessagesManager::AddInt64(void* pMsg, const char* fieldName, int64_t iValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_INT64);
        msg->GetReflection()->AddInt64(msg, field, iValue);
    }

    /* =========================
    uint32
    ========================= */

    uint32_t NetworkMessagesManager::GetUInt32(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0);
        CHECK_FIELD_NOT_REPEATED(0);
        CHECK_FIELD_TYPE(CPPTYPE_UINT32, 0);
        return msg->GetReflection()->GetUInt32(*msg, field);
    }

    uint32_t NetworkMessagesManager::GetRepeatedUInt32(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0);
        CHECK_FIELD_REPEATED(0);
        CHECK_REPEATED_ELEMENT(iIndex, 0);
        CHECK_FIELD_TYPE(CPPTYPE_UINT32, 0);
        return msg->GetReflection()->GetRepeatedUInt32(*msg, field, iIndex);
    }

    void NetworkMessagesManager::SetUInt32(void* pMsg, const char* fieldName, uint32_t uValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_UINT32);
        msg->GetReflection()->SetUInt32(msg, field, uValue);
    }

    void NetworkMessagesManager::SetRepeatedUInt32(void* pMsg, const char* fieldName, int iIndex, uint32_t uValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_TYPE_VOID(CPPTYPE_UINT32);
        msg->GetReflection()->SetRepeatedUInt32(msg, field, iIndex, uValue);
    }

    void NetworkMessagesManager::AddUInt32(void* pMsg, const char* fieldName, uint32_t uValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_UINT32);
        msg->GetReflection()->AddUInt32(msg, field, uValue);
    }

    /* =========================
    uint64
    ========================= */

    uint64_t NetworkMessagesManager::GetUInt64(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0);
        CHECK_FIELD_NOT_REPEATED(0);
        CHECK_FIELD_TYPE(CPPTYPE_UINT64, 0);
        return msg->GetReflection()->GetUInt64(*msg, field);
    }

    uint64_t NetworkMessagesManager::GetRepeatedUInt64(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0);
        CHECK_FIELD_REPEATED(0);
        CHECK_REPEATED_ELEMENT(iIndex, 0);
        CHECK_FIELD_TYPE(CPPTYPE_UINT64, 0);
        return msg->GetReflection()->GetRepeatedUInt64(*msg, field, iIndex);
    }

    void NetworkMessagesManager::SetUInt64(void* pMsg, const char* fieldName, uint64_t uValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_UINT64);
        msg->GetReflection()->SetUInt64(msg, field, uValue);
    }

    void NetworkMessagesManager::SetRepeatedUInt64(void* pMsg, const char* fieldName, int iIndex, uint64_t uValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_TYPE_VOID(CPPTYPE_UINT64);
        msg->GetReflection()->SetRepeatedUInt64(msg, field, iIndex, uValue);
    }

    void NetworkMessagesManager::AddUInt64(void* pMsg, const char* fieldName, uint64_t uValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_UINT64);
        msg->GetReflection()->AddUInt64(msg, field, uValue);
    }

    /* =========================
    bool
    ========================= */

    bool NetworkMessagesManager::GetBool(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(false);
        CHECK_FIELD_NOT_REPEATED(false);
        CHECK_FIELD_TYPE(CPPTYPE_BOOL, false);
        return msg->GetReflection()->GetBool(*msg, field);
    }

    bool NetworkMessagesManager::GetRepeatedBool(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(false);
        CHECK_FIELD_REPEATED(false);
        CHECK_REPEATED_ELEMENT(iIndex, false);
        CHECK_FIELD_TYPE(CPPTYPE_BOOL, false);
        return msg->GetReflection()->GetRepeatedBool(*msg, field, iIndex);
    }

    void NetworkMessagesManager::SetBool(void* pMsg, const char* fieldName, bool bValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_BOOL);
        msg->GetReflection()->SetBool(msg, field, bValue);
    }

    void NetworkMessagesManager::SetRepeatedBool(void* pMsg, const char* fieldName, int iIndex, bool bValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_TYPE_VOID(CPPTYPE_BOOL);
        msg->GetReflection()->SetRepeatedBool(msg, field, iIndex, bValue);
    }

    void NetworkMessagesManager::AddBool(void* pMsg, const char* fieldName, bool bValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_BOOL);
        msg->GetReflection()->AddBool(msg, field, bValue);
    }

    /* =========================
    float
    ========================= */

    float NetworkMessagesManager::GetFloat(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0.0f);
        CHECK_FIELD_NOT_REPEATED(0.0f);
        CHECK_FIELD_TYPE(CPPTYPE_FLOAT, 0.0f);
        return msg->GetReflection()->GetFloat(*msg, field);
    }

    float NetworkMessagesManager::GetRepeatedFloat(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0.0f);
        CHECK_FIELD_REPEATED(0.0f);
        CHECK_REPEATED_ELEMENT(iIndex, 0.0f);
        CHECK_FIELD_TYPE(CPPTYPE_FLOAT, 0.0f);
        return msg->GetReflection()->GetRepeatedFloat(*msg, field, iIndex);
    }

    void NetworkMessagesManager::SetFloat(void* pMsg, const char* fieldName, float flValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_FLOAT);
        msg->GetReflection()->SetFloat(msg, field, flValue);
    }

    void NetworkMessagesManager::SetRepeatedFloat(void* pMsg, const char* fieldName, int iIndex, float flValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_TYPE_VOID(CPPTYPE_FLOAT);
        msg->GetReflection()->SetRepeatedFloat(msg, field, iIndex, flValue);
    }

    void NetworkMessagesManager::AddFloat(void* pMsg, const char* fieldName, float flValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_FLOAT);
        msg->GetReflection()->AddFloat(msg, field, flValue);
    }

    /* =========================
    double
    ========================= */

    double NetworkMessagesManager::GetDouble(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0.0);
        CHECK_FIELD_NOT_REPEATED(0.0);
        CHECK_FIELD_TYPE(CPPTYPE_DOUBLE, 0.0);
        return msg->GetReflection()->GetDouble(*msg, field);
    }

    double NetworkMessagesManager::GetRepeatedDouble(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0.0);
        CHECK_FIELD_REPEATED(0.0);
        CHECK_REPEATED_ELEMENT(iIndex, 0.0);
        CHECK_FIELD_TYPE(CPPTYPE_DOUBLE, 0.0);
        return msg->GetReflection()->GetRepeatedDouble(*msg, field, iIndex);
    }

    void NetworkMessagesManager::SetDouble(void* pMsg, const char* fieldName, double flValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_DOUBLE);
        msg->GetReflection()->SetDouble(msg, field, flValue);
    }

    void NetworkMessagesManager::SetRepeatedDouble(void* pMsg, const char* fieldName, int iIndex, double flValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_TYPE_VOID(CPPTYPE_DOUBLE);
        msg->GetReflection()->SetRepeatedDouble(msg, field, iIndex, flValue);
    }

    void NetworkMessagesManager::AddDouble(void* pMsg, const char* fieldName, double flValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_DOUBLE);
        msg->GetReflection()->AddDouble(msg, field, flValue);
    }

    /* =========================
    string
    ========================= */

    std::string NetworkMessagesManager::GetString(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD({});
        CHECK_FIELD_NOT_REPEATED({});
        CHECK_FIELD_TYPE(CPPTYPE_STRING, {});
        return msg->GetReflection()->GetString(*msg, field);
    }

    std::string NetworkMessagesManager::GetRepeatedString(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD({});
        CHECK_FIELD_REPEATED({});
        CHECK_REPEATED_ELEMENT(iIndex, {});
        CHECK_FIELD_TYPE(CPPTYPE_STRING, {});
        return msg->GetReflection()->GetRepeatedString(*msg, field, iIndex);
    }

    void NetworkMessagesManager::SetString(void* pMsg, const char* fieldName, const char* pszValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_STRING);
        msg->GetReflection()->SetString(msg, field, pszValue);
    }

    void NetworkMessagesManager::SetRepeatedString(void* pMsg, const char* fieldName, int iIndex, const char* pszValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_TYPE_VOID(CPPTYPE_STRING);
        msg->GetReflection()->SetRepeatedString(msg, field, iIndex, pszValue);
    }

    void NetworkMessagesManager::AddString(void* pMsg, const char* fieldName, const char* pszValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_STRING);
        msg->GetReflection()->AddString(msg, field, pszValue);
    }

    /* =========================
    Vector2D
    ========================= */

    Vector2D NetworkMessagesManager::GetVector2D(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        Vector2D vec{0.0f, 0.0f};
        GETCHECK_FIELD(vec);
        CHECK_FIELD_NOT_REPEATED(vec);
        CHECK_FIELD_MESSAGE("CMsgVector2D", vec);

        const CMsgVector2D* msgVec2d = (const CMsgVector2D*)&msg->GetReflection()->GetMessage(*msg, field);
        vec.x = msgVec2d->x();
        vec.y = msgVec2d->y();
        return vec;
    }

    Vector2D NetworkMessagesManager::GetRepeatedVector2D(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        Vector2D vec{0.0f, 0.0f};
        GETCHECK_FIELD(vec);
        CHECK_FIELD_REPEATED(vec);
        CHECK_REPEATED_ELEMENT(iIndex, vec);
        CHECK_FIELD_MESSAGE("CMsgVector2D", vec);

        const CMsgVector2D* msgVec2d = (const CMsgVector2D*)&msg->GetReflection()->GetRepeatedMessage(
            *msg, field, iIndex);
        vec.x = msgVec2d->x();
        vec.y = msgVec2d->y();
        return vec;
    }

    void NetworkMessagesManager::SetVector2D(void* pMsg, const char* fieldName, Vector2D vecValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_MESSAGE_VOID("CMsgVector2D");

        CMsgVector2D* msgVec2d = (CMsgVector2D*)msg->GetReflection()->MutableMessage(msg, field);
        msgVec2d->set_x(vecValue.x);
        msgVec2d->set_y(vecValue.y);
    }

    void NetworkMessagesManager::SetRepeatedVector2D(void* pMsg, const char* fieldName, int iIndex, Vector2D vecValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_MESSAGE_VOID("CMsgVector2D");

        CMsgVector2D* msgVec2d = (CMsgVector2D*)msg->GetReflection()->MutableRepeatedMessage(msg, field, iIndex);
        msgVec2d->set_x(vecValue.x);
        msgVec2d->set_y(vecValue.y);
    }

    void NetworkMessagesManager::AddVector2D(void* pMsg, const char* fieldName, Vector2D vecValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_MESSAGE_VOID("CMsgVector2D");

        CMsgVector2D* msgVec2d = (CMsgVector2D*)msg->GetReflection()->AddMessage(msg, field);
        msgVec2d->set_x(vecValue.x);
        msgVec2d->set_y(vecValue.y);
    }

    /* =========================
    Vector
    ========================= */

    Vector NetworkMessagesManager::GetVector(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        Vector vec{0.0f, 0.0f, 0.0f};
        GETCHECK_FIELD(vec);
        CHECK_FIELD_NOT_REPEATED(vec);
        CHECK_FIELD_MESSAGE("CMsgVector", vec);

        const CMsgVector* msgVec = (const CMsgVector*)&msg->GetReflection()->GetMessage(*msg, field);
        vec.x = msgVec->x();
        vec.y = msgVec->y();
        vec.z = msgVec->z();
        return vec;
    }

    Vector NetworkMessagesManager::GetRepeatedVector(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        Vector vec{0.0f, 0.0f, 0.0f};
        GETCHECK_FIELD(vec);
        CHECK_FIELD_REPEATED(vec);
        CHECK_REPEATED_ELEMENT(iIndex, vec);
        CHECK_FIELD_MESSAGE("CMsgVector", vec);

        const CMsgVector* msgVec = (const CMsgVector*)&msg->GetReflection()->GetRepeatedMessage(*msg, field, iIndex);
        vec.x = msgVec->x();
        vec.y = msgVec->y();
        vec.z = msgVec->z();
        return vec;
    }

    void NetworkMessagesManager::SetVector(void* pMsg, const char* fieldName, Vector vecValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_MESSAGE_VOID("CMsgVector");

        CMsgVector* msgVec = (CMsgVector*)msg->GetReflection()->MutableMessage(msg, field);
        msgVec->set_x(vecValue.x);
        msgVec->set_y(vecValue.y);
        msgVec->set_z(vecValue.z);
    }

    void NetworkMessagesManager::SetRepeatedVector(void* pMsg, const char* fieldName, int iIndex, Vector vecValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_MESSAGE_VOID("CMsgVector");

        CMsgVector* msgVec = (CMsgVector*)msg->GetReflection()->MutableRepeatedMessage(msg, field, iIndex);
        msgVec->set_x(vecValue.x);
        msgVec->set_y(vecValue.y);
        msgVec->set_z(vecValue.z);
    }

    void NetworkMessagesManager::AddVector(void* pMsg, const char* fieldName, Vector vecValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_MESSAGE_VOID("CMsgVector");

        CMsgVector* msgVec = (CMsgVector*)msg->GetReflection()->AddMessage(msg, field);
        msgVec->set_x(vecValue.x);
        msgVec->set_y(vecValue.y);
        msgVec->set_z(vecValue.z);
    }

    /* =========================
    Color
    ========================= */

    Color NetworkMessagesManager::GetColor(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        Color color{255, 255, 255, 255};
        GETCHECK_FIELD(color);
        CHECK_FIELD_NOT_REPEATED(color);
        CHECK_FIELD_MESSAGE("CMsgRGBA", color);

        const CMsgRGBA* msgColor = (const CMsgRGBA*)&msg->GetReflection()->GetMessage(*msg, field);
        color.SetColor(msgColor->r(), msgColor->g(), msgColor->b(), msgColor->a());
        return color;
    }

    Color NetworkMessagesManager::GetRepeatedColor(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        Color color{255, 255, 255, 255};
        GETCHECK_FIELD(color);
        CHECK_FIELD_REPEATED(color);
        CHECK_REPEATED_ELEMENT(iIndex, color);
        CHECK_FIELD_MESSAGE("CMsgRGBA", color);

        const CMsgRGBA* msgColor = (const CMsgRGBA*)&msg->GetReflection()->GetRepeatedMessage(*msg, field, iIndex);
        color.SetColor(msgColor->r(), msgColor->g(), msgColor->b(), msgColor->a());
        return color;
    }

    void NetworkMessagesManager::SetColor(void* pMsg, const char* fieldName, Color clrValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_MESSAGE_VOID("CMsgRGBA");

        CMsgRGBA* msgColor = (CMsgRGBA*)msg->GetReflection()->MutableMessage(msg, field);
        msgColor->set_r(clrValue.r());
        msgColor->set_g(clrValue.g());
        msgColor->set_b(clrValue.b());
        msgColor->set_a(clrValue.a());
    }

    void NetworkMessagesManager::SetRepeatedColor(void* pMsg, const char* fieldName, int iIndex, Color clrValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_MESSAGE_VOID("CMsgRGBA");

        CMsgRGBA* msgColor = (CMsgRGBA*)msg->GetReflection()->MutableRepeatedMessage(msg, field, iIndex);
        msgColor->set_r(clrValue.r());
        msgColor->set_g(clrValue.g());
        msgColor->set_b(clrValue.b());
        msgColor->set_a(clrValue.a());
    }

    void NetworkMessagesManager::AddColor(void* pMsg, const char* fieldName, Color clrValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_MESSAGE_VOID("CMsgRGBA");

        CMsgRGBA* msgColor = (CMsgRGBA*)msg->GetReflection()->AddMessage(msg, field);
        msgColor->set_r(clrValue.r());
        msgColor->set_g(clrValue.g());
        msgColor->set_b(clrValue.b());
        msgColor->set_a(clrValue.a());
    }

    /* =========================
    QAngle
    ========================= */

    QAngle NetworkMessagesManager::GetQAngle(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        QAngle angle{0.0f, 0.0f, 0.0f};
        GETCHECK_FIELD(angle);
        CHECK_FIELD_NOT_REPEATED(angle);
        CHECK_FIELD_MESSAGE("CMsgQAngle", angle);

        const CMsgQAngle* msgAngle = (const CMsgQAngle*)&msg->GetReflection()->GetMessage(*msg, field);
        angle.x = msgAngle->x();
        angle.y = msgAngle->y();
        angle.z = msgAngle->z();
        return angle;
    }

    QAngle NetworkMessagesManager::GetRepeatedQAngle(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        QAngle angle{0.0f, 0.0f, 0.0f};
        GETCHECK_FIELD(angle);
        CHECK_FIELD_REPEATED(angle);
        CHECK_REPEATED_ELEMENT(iIndex, angle);
        CHECK_FIELD_MESSAGE("CMsgQAngle", angle);

        const CMsgQAngle* msgAngle = (const CMsgQAngle*)&msg->GetReflection()->GetRepeatedMessage(*msg, field, iIndex);
        angle.x = msgAngle->x();
        angle.y = msgAngle->y();
        angle.z = msgAngle->z();
        return angle;
    }

    void NetworkMessagesManager::SetQAngle(void* pMsg, const char* fieldName, QAngle angValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_MESSAGE_VOID("CMsgQAngle");

        CMsgQAngle* msgAngle = (CMsgQAngle*)msg->GetReflection()->MutableMessage(msg, field);
        msgAngle->set_x(angValue.x);
        msgAngle->set_y(angValue.y);
        msgAngle->set_z(angValue.z);
    }

    void NetworkMessagesManager::SetRepeatedQAngle(void* pMsg, const char* fieldName, int iIndex, QAngle angValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_MESSAGE_VOID("CMsgQAngle");

        CMsgQAngle* msgAngle = (CMsgQAngle*)msg->GetReflection()->MutableRepeatedMessage(msg, field, iIndex);
        msgAngle->set_x(angValue.x);
        msgAngle->set_y(angValue.y);
        msgAngle->set_z(angValue.z);
    }

    void NetworkMessagesManager::AddQAngle(void* pMsg, const char* fieldName, QAngle angValue)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_MESSAGE_VOID("CMsgQAngle");

        CMsgQAngle* msgAngle = (CMsgQAngle*)msg->GetReflection()->AddMessage(msg, field);
        msgAngle->set_x(angValue.x);
        msgAngle->set_y(angValue.y);
        msgAngle->set_z(angValue.z);
    }

    /* =========================
    bytes
    ========================= */

    int NetworkMessagesManager::GetBytes(uint8_t* pOut, void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0);
        CHECK_FIELD_NOT_REPEATED(0);
        CHECK_FIELD_TYPE(CPPTYPE_STRING, 0);

        std::string s = msg->GetReflection()->GetString(*msg, field);
        if (pOut)
            std::memcpy(pOut, s.data(), s.size());
        return (int)s.size();
    }

    int NetworkMessagesManager::GetRepeatedBytes(uint8_t* pOut, void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0);
        CHECK_FIELD_REPEATED(0);
        CHECK_REPEATED_ELEMENT(iIndex, 0);
        CHECK_FIELD_TYPE(CPPTYPE_STRING, 0);

        std::string s = msg->GetReflection()->GetRepeatedString(*msg, field, iIndex);
        if (pOut)
            std::memcpy(pOut, s.data(), s.size());
        return (int)s.size();
    }

    void NetworkMessagesManager::SetBytes(void* pMsg, const char* fieldName, const char* pszValue, int iValueLength)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_NOT_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_STRING);
        msg->GetReflection()->SetString(msg, field, std::string(pszValue, (size_t)iValueLength));
    }

    void NetworkMessagesManager::SetRepeatedBytes(void* pMsg, const char* fieldName, int iIndex, const char* pszValue,
                                                  int iValueLength)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_REPEATED_ELEMENT_VOID(iIndex);
        CHECK_FIELD_TYPE_VOID(CPPTYPE_STRING);
        msg->GetReflection()->SetRepeatedString(msg, field, iIndex, std::string(pszValue, (size_t)iValueLength));
    }

    void NetworkMessagesManager::AddBytes(void* pMsg, const char* fieldName, const char* pszValue, int iValueLength)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        CHECK_FIELD_TYPE_VOID(CPPTYPE_STRING);
        msg->GetReflection()->AddString(msg, field, std::string(pszValue, (size_t)iValueLength));
    }

    /* =========================
    Nested messages
    ========================= */

    void* NetworkMessagesManager::GetNestedMessage(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(nullptr);
        CHECK_FIELD_NOT_REPEATED(nullptr);
        CHECK_FIELD_TYPE(CPPTYPE_MESSAGE, nullptr);
        return (void*)msg->GetReflection()->MutableMessage(msg, field);
    }

    void* NetworkMessagesManager::GetRepeatedNestedMessage(void* pMsg, const char* fieldName, int iIndex)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(nullptr);
        CHECK_FIELD_REPEATED(nullptr);
        CHECK_REPEATED_ELEMENT(iIndex, nullptr);
        CHECK_FIELD_TYPE(CPPTYPE_MESSAGE, nullptr);
        return (void*)msg->GetReflection()->MutableRepeatedMessage(msg, field, iIndex);
    }

    void* NetworkMessagesManager::AddNestedMessage(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(nullptr);
        CHECK_FIELD_REPEATED(nullptr);
        CHECK_FIELD_TYPE(CPPTYPE_MESSAGE, nullptr);
        return (void*)msg->GetReflection()->AddMessage(msg, field);
    }

    /* =========================
    Repeated field utilities
    ========================= */

    int NetworkMessagesManager::GetRepeatedFieldSize(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD(0);
        CHECK_FIELD_REPEATED(0);
        return msg->GetReflection()->FieldSize(*msg, field);
    }

    void NetworkMessagesManager::ClearRepeatedField(void* pMsg, const char* fieldName)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        GETCHECK_FIELD_VOID();
        CHECK_FIELD_REPEATED_VOID();
        msg->GetReflection()->ClearField(msg, field);
    }

    void NetworkMessagesManager::Clear(void* pMsg)
    {
        google::protobuf::Message* msg = (google::protobuf::Message*)pMsg;
        if (msg)
            msg->Clear();
    }

    /* =========================
    Sending
    ========================= */

    bool NetworkMessagesManager::SendMessageToClient(void* pMsg, CPlayerSlot slot, bool bReliable)
    {
        CServerSideClient* client = clients::clientsManager.GetServerSideClient(slot);
        auto* message = FromHandle(pMsg);
        if (!client || !message || !client->GetNetChannel())
            return false;
        return client->SendNetMessage(message, bReliable ? BUF_RELIABLE : BUF_DEFAULT);
    }

    void NetworkMessagesManager::SendMessage(void* pMsg, int iMsgid, CPlayerSlot slot)
    {
        CNetMessagePB<google::protobuf::Message>* msg = FromHandle(pMsg);
        if (!msg)
            return;

        auto* netmsg = g_pNetworkMessages->FindNetworkMessageById(iMsgid);
        if (!netmsg)
            return;

        CReliableSingleUserRecipientFilter filter(slot);
        shared::g_pGameEventSystem->PostEventAbstract(-1, false, &filter, netmsg, msg, 0);
    }

    void NetworkMessagesManager::SendMessageToPlayers(void* pMsg, int iMsgid, uint64_t uPlayermask)
    {
        CNetMessagePB<google::protobuf::Message>* msg = FromHandle(pMsg);
        if (!msg)
            return;

        auto* netmsg = g_pNetworkMessages->FindNetworkMessageById(iMsgid);
        if (!netmsg)
            return;

        CRecipientFilter filter;
        filter.MakeReliable();
        filter.AddPlayersFromBitMask(PlayerBitVecFromMask(uPlayermask));

        shared::g_pGameEventSystem->PostEventAbstract(-1, false, &filter, netmsg, msg, 0);
    }

    /* =========================
    Hooks
    ========================= */

    Source2ModNetMessageHookId NetworkMessagesManager::HookServerMessage(PluginId iOwner, NetMessageServerHook handler)
    {
        return m_serverHooks.Add(iOwner, std::move(handler));
    }

    bool NetworkMessagesManager::UnhookServerMessage(PluginId iOwner, const NetMessageServerHook& handler)
    {
        return m_serverHooks.RemoveHandler(iOwner, handler);
    }

    Source2ModNetMessageHookId NetworkMessagesManager::HookClientMessage(PluginId iOwner, NetMessageClientHook handler)
    {
        return m_clientHooks.Add(iOwner, std::move(handler));
    }

    bool NetworkMessagesManager::UnhookClientMessage(PluginId iOwner, const NetMessageClientHook& handler)
    {
        return m_clientHooks.RemoveHandler(iOwner, handler);
    }

    Source2ModNetMessageHookId NetworkMessagesManager::HookServerInternalMessage(PluginId iOwner, NetMessageClientHook handler)
    {
        virtualhooks::virtuals.WantSendNetMessage();
        return m_serverInternalHooks.Add(iOwner, std::move(handler));
    }

    bool NetworkMessagesManager::UnhookServerInternalMessage(PluginId iOwner, const NetMessageClientHook& handler)
    {
        return m_serverInternalHooks.RemoveHandler(iOwner, handler);
    }

    bool NetworkMessagesManager::UnhookNetMessage(Source2ModHookId iId)
    {
        return m_serverHooks.RemoveId(iId) || m_clientHooks.RemoveId(iId) || m_serverInternalHooks.RemoveId(iId);
    }

    void NetworkMessagesManager::RemoveAllForPlugin(PluginId iId)
    {
        // Without this the engine would keep calling a std::function whose
        // target lives in a library that has just been closed.
        m_serverHooks.RemoveOwner(iId);
        m_clientHooks.RemoveOwner(iId);
        m_serverInternalHooks.RemoveOwner(iId);
    }

    /* =========================
    Dispatch helpers (called from hook sites)
    ========================= */

    Action DispatchServerHook(uint64_t* pClients, int iMessageid, CNetMessage* pNetmsg)
    {
        void* msg = ToHandle(pNetmsg);

        Action result = Action::Ignore;
        for (auto& cb : networkMessagesManager.m_serverHooks.Snapshot())
        {
            Action a = cb(pClients, iMessageid, msg);
            if (a > result)
                result = a;
        }
        return result;
    }

    Action DispatchClientHook(CPlayerSlot slot, int iMessageid, CNetMessage* pNetmsg)
    {
        void* msg = ToHandle(pNetmsg);

        Action result = Action::Ignore;
        for (auto& cb : networkMessagesManager.m_clientHooks.Snapshot())
        {
            Action a = cb(slot, iMessageid, msg);
            if (a > result)
                result = a;
        }
        return result;
    }

    Action DispatchServerInternalHook(CPlayerSlot slot, int iMessageid, CNetMessage* pNetmsg)
    {
        void* msg = ToHandle(pNetmsg);

        Action result = Action::Ignore;
        for (auto& cb : networkMessagesManager.m_serverInternalHooks.Snapshot())
        {
            Action a = cb(slot, iMessageid, msg);
            if (a > result)
                result = a;
        }
        return result;
    }
}
