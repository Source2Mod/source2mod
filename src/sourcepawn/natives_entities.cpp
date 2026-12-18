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
 * The schema and entity part of the SourcePawn API (source2mod/schema.inc,
 * source2mod/entities.inc): Source2ModSchema's generic field access behind
 * the generated class methodmaps, the C++ helper methods of the schema
 * classes, and Source2ModEntities.
 *
 * An entity is an entity handle (index + serial, see EntityCell): a value
 * kept after its entity is removed reads as gone instead of finding whatever
 * reuses the index. Anything else the schema reaches -- services,
 * the scene node, the game rules -- is a SchemaObject: a handle the core
 * keeps, which remembers how it was reached (an entity and the fields from
 * it, or the game rules) and finds the object again on every use, so a
 * stale one reads as gone instead of reading freed memory.
 */
#include "natives.h"
#include "core/data/coreconfig.h"
#include "core/runtime/shared.h"
#include "handles.h"
#include "scriptplugin.h"

#include "core/game/entities.h"
#include "core/game/addresses.h"
#include "utils/log.h"

#include <tier0/memalloc.h>
#include <tier0/utlstring.h>
#include <source2mod/ISource2ModEntities.h>
#include <recipientfilter.h>
#include "source2mod/utils/playermask.h"
#include <source2mod/sdk/schemasystem_helper.h>
#include <source2mod/sdk/schema/classes/CAttributeList.h>
#include <source2mod/sdk/schema/classes/CBaseEntity.h>
#include <source2mod/sdk/schema/classes/CBaseModelEntity.h>
#include <source2mod/sdk/schema/classes/CBasePlayerWeapon.h>
#include <source2mod/sdk/schema/classes/CCSCustomHudLayout.h>
#include <source2mod/sdk/schema/classes/CCSGameRules.h>
#include <source2mod/sdk/schema/classes/CCSPlayerController.h>
#include <source2mod/sdk/schema/classes/CCSPlayerLegacyJump.h>
#include <source2mod/sdk/schema/classes/CCSPlayer_MovementServices.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawn.h>
#include <source2mod/sdk/schema/classes/CCSPlayerPawnBase.h>
#include <source2mod/sdk/schema/classes/CCSObserverPawn.h>
#include <source2mod/sdk/schema/classes/CCSWeaponBaseVData.h>
#include <source2mod/sdk/schema/classes/CDecoyProjectile.h>
#include <source2mod/sdk/schema/classes/CFlashbangProjectile.h>
#include <source2mod/sdk/schema/classes/CGameSceneNode.h>
#include <source2mod/sdk/schema/classes/CHEGrenadeProjectile.h>
#include <source2mod/sdk/schema/classes/CMolotovProjectile.h>
#include <source2mod/sdk/schema/classes/CPlayerControllerComponent.h>
#include <source2mod/sdk/schema/classes/CPlayerPawnComponent.h>
#include <source2mod/sdk/schema/classes/CPlayer_ItemServices.h>
#include <source2mod/sdk/schema/classes/CPlayer_WeaponServices.h>
#include <source2mod/sdk/schema/classes/CPointWorldText.h>
#include <source2mod/sdk/schema/classes/CSkeletonInstance.h>
#include <source2mod/sdk/schema/classes/CSmokeGrenadeProjectile.h>
#include <source2mod/utils/plat.h>

#include <entity2/entitykeyvalues.h>
#include <resourcefile/resourcetype.h>

#include <schemalib/schemaclassinfo.h>
#include <schemalib/schematype.h>
#include <schemasystem/schemasystem.h>
#include <sp_callable.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

using namespace SourcePawn;

namespace sourcepawn
{
    namespace
    {
        CEntityInstance* CheckEntity(IPluginContext* pCtx, cell_t iEntity)
        {
            return EntityArg(pCtx, iEntity);
        }

        // An entity argument that may be NULL_ENTITY (-1).
        CEntityInstance* OptionalEntity(IPluginContext* pCtx, cell_t iEntity, bool* pOk)
        {
            return OptionalEntityArg(pCtx, iEntity, pOk);
        }

        template <typename T>
        T* As(IPluginContext* pCtx, cell_t iEntity)
        {
            return static_cast<T*>(CheckEntity(pCtx, iEntity));
        }

        // The optional trailing Source2ModHookChain argument at params[n]:
        // HookChain_Default (-1), or a script built before it existed, keeps
        // the C++ helper's own default.
        HookChain ChainArg(const cell_t* pParams, int n, HookChain eDef = HookChain::Run)
        {
            if (pParams[0] < n || pParams[n] < 0)
                return eDef;
            return pParams[n] ? HookChain::Bypass : HookChain::Run;
        }

        // ---- schema fields --------------------------------------------------------

        enum class Kind
        {
            Int,
            Float,
            Bool,
            Handle,
            Vector,
            Color,
            CharArray,
            StringPtr,      // CUtlSymbolLarge, CUtlString, CGlobalSymbol: a char* at the field
            Floats,         // Vector2D, RotationVector, Quaternion, Vector4D: size / 4 floats in a row
            Resource,       // CStrongHandle<T>, CStrongHandleCopyable<T>: a ResourceHandle_t
            Pointer,        // to a schema class
            Embedded,       // a schema class in place
            Array,          // a fixed array of anything but char (elem* below)
            Other,
        };

        struct Field
        {
            bool found = false;
            std::string declClass;
            std::string name;
            int offset = 0;
            int size = 0;
            bool isSigned = true;
            Kind kind = Kind::Other;
            std::string typeName;
            // Kind::Array: how many elements, and what one of them is.
            int count = 0;
            int elemSize = 0;
            bool elemSigned = true;
            Kind elemKind = Kind::Other;
            std::string elemTypeName;
        };

        CSchemaClassInfo* FindClass(const char* pszName)
        {
            CSchemaSystem* system = shared::g_pSchemaSystem;
            CSchemaSystemTypeScope* scope = system ? system->FindTypeScopeForModule(MODULE_PREFIX "server" MODULE_EXT) : nullptr;
            return scope ? scope->FindDeclaredClass(pszName).Get() : nullptr;
        }

        void Classify(CSchemaType* pType, Field& f)
        {
            f.typeName = pType->m_sTypeName.Get();
            int size = 0;
            uint8 align = 0;
            pType->GetSizeAndAlignment(size, align);
            f.size = size;

            switch (pType->m_eTypeCategory)
            {
            case SCHEMA_TYPE_BUILTIN:
                switch (static_cast<CSchemaType_Builtin*>(pType)->m_eBuiltinType)
                {
                case SCHEMA_BUILTIN_TYPE_FLOAT32:
                case SCHEMA_BUILTIN_TYPE_FLOAT64:
                    f.kind = Kind::Float;
                    return;
                case SCHEMA_BUILTIN_TYPE_BOOL:
                    f.kind = Kind::Bool;
                    return;
                case SCHEMA_BUILTIN_TYPE_UINT8:
                case SCHEMA_BUILTIN_TYPE_UINT16:
                case SCHEMA_BUILTIN_TYPE_UINT32:
                case SCHEMA_BUILTIN_TYPE_UINT64:
                    f.isSigned = false;
                    f.kind = Kind::Int;
                    return;
                default:
                    f.kind = Kind::Int;
                    return;
                }
            case SCHEMA_TYPE_DECLARED_ENUM:
                f.kind = Kind::Int;
                return;
            case SCHEMA_TYPE_FIXED_ARRAY:
            {
                auto* arr = static_cast<CSchemaType_FixedArray*>(pType);
                if (!arr->m_pElementType)
                    return;
                if (strcmp(arr->m_pElementType->m_sTypeName.Get(), "char") == 0)
                {
                    f.kind = Kind::CharArray;
                    return;
                }
                Field elem;
                Classify(arr->m_pElementType, elem);
                f.kind = Kind::Array;
                f.count = arr->m_nElementCount;
                f.elemSize = arr->m_nElementSize;
                f.elemSigned = elem.isSigned;
                f.elemKind = elem.kind;
                f.elemTypeName = elem.typeName;
                return;
            }
            case SCHEMA_TYPE_POINTER:
                f.kind = Kind::Pointer;
                return;
            case SCHEMA_TYPE_DECLARED_CLASS:
                f.kind = Kind::Embedded;
                break;
            default:
                break;
            }

            const std::string& n = f.typeName;
            if (n.rfind("CHandle<", 0) == 0 || n == "CEntityHandle")
                f.kind = Kind::Handle;
            else if (n == "Vector" || n == "QAngle" || n == "VectorWS")
                f.kind = Kind::Vector;
            else if (n == "Color")
                f.kind = Kind::Color;
            // CGameSoundEventName: the event name's char* first (checked on an
            // ambient_generic's m_iszSound, 1.42.0.1).
            else if (n == "CUtlSymbolLarge" || n == "CUtlString" || n == "CGlobalSymbol" || n == "CGameSoundEventName")
                f.kind = Kind::StringPtr;
            else if (n == "Vector2D" || n == "RotationVector" || n == "Quaternion" || n == "Vector4D")
            {
                f.kind = Kind::Floats;
                f.count = size / 4;
            }
            else if (n.rfind("CStrongHandle<", 0) == 0 || n.rfind("CStrongHandleCopyable<", 0) == 0)
                f.kind = Kind::Resource;
            else if (n == "GameTime_t")
            {
                f.kind = Kind::Float;
                f.size = 4;
            }
            else if (n == "GameTick_t" || n == "CEntityIndex" || n == "CPlayerSlot" || n == "CUtlStringToken")
            {
                f.kind = Kind::Int;
                f.size = 4;
            }
        }

        // By class and field name, through the class's bases; cached.
        const Field& FindField(const char* pszClassName, const char* pszFieldName)
        {
            static std::unordered_map<std::string, Field> s_cache;
            std::string key = std::string(pszClassName) + "::" + pszFieldName;
            auto it = s_cache.find(key);
            if (it != s_cache.end())
                return it->second;

            Field f;
            f.name = pszFieldName;
            for (CSchemaClassInfo* c = FindClass(pszClassName); c && !f.found; c = c->m_nNumBaseClasses ? c->m_pBaseClasses[0].m_pClass : nullptr)
            {
                for (uint16 i = 0; i < c->m_nNumFields; i++)
                {
                    if (strcmp(c->m_pFields[i].m_pName, pszFieldName) == 0)
                    {
                        f.found = true;
                        f.declClass = c->m_pName;
                        f.offset = c->m_pFields[i].m_nSingleInheritanceOffset;
                        Classify(c->m_pFields[i].m_pType, f);
                        break;
                    }
                }
            }
            return s_cache.emplace(std::move(key), std::move(f)).first->second;
        }

        // ---- SchemaObject ---------------------------------------------------------

        enum class Root
        {
            Entity,
            GameRules,
            Raw,
        };

        struct SchemaRef : HandleObject
        {
            Root root = Root::Entity;
            CEntityHandle entity;
            void* raw = nullptr;
            std::vector<std::pair<std::string, std::string>> chain;   // (class, field) from the root
            mutable uint32_t lastUsed = 0;
            size_t blockSize = 0;   // Source2ModMemoryBlock: *At stays inside it
        };

        std::unordered_map<std::string, cell_t> g_refsByKey;
        uint32_t g_refUseClock = 0;
        size_t g_refPurgeAt = 4096;

        // Raw addresses have nothing to say when they are dead, and Offset in a
        // loop makes a new one each step from the handle table every type
        // shares. Past this many, the least recently used half goes: a script
        // still holding one of those gets "Invalid Handle", not a stale address.
        constexpr size_t kMaxRawRefs = 16384;

        void* FollowStep(void* pBase, const std::string& strCls, const std::string& strField)
        {
            if (!pBase)
                return nullptr;
            const Field& f = FindField(strCls.c_str(), strField.c_str());
            if (!f.found)
                return nullptr;
            uint8_t* addr = static_cast<uint8_t*>(pBase) + f.offset;
            if (f.kind == Kind::Pointer)
                return *reinterpret_cast<void**>(addr);
            if (f.kind == Kind::Embedded)
                return addr;
            return nullptr;
        }

        void* ResolveRef(const SchemaRef& ref)
        {
            void* base = nullptr;
            ref.lastUsed = ++g_refUseClock;
            switch (ref.root)
            {
            case Root::Entity:
                base = ref.entity.IsValid() ? GameEntitySystem()->GetEntityInstance(ref.entity) : nullptr;
                break;
            case Root::GameRules:
                base = entities::entitiesManager.GetGameRules();
                break;
            case Root::Raw:
                base = ref.raw;
                break;
            }
            for (const auto& [cls, field] : ref.chain)
                base = FollowStep(base, cls, field);
            return base;
        }

        // The handle for this way of reaching an object, made once.
        cell_t RefFor(Root eRoot, CEntityHandle entity, void* pRaw, std::vector<std::pair<std::string, std::string>> chain)
        {
            std::string key = std::to_string(static_cast<int>(eRoot)) + ":" + std::to_string(entity.ToInt()) + ":"
                + std::to_string(reinterpret_cast<uintptr_t>(pRaw));
            for (const auto& [cls, field] : chain)
                key += "/" + cls + "::" + field;

            auto it = g_refsByKey.find(key);
            if (it != g_refsByKey.end())
            {
                if (auto* found = static_cast<SchemaRef*>(Handles().Read(it->second, Types().schemaObject)))
                {
                    found->lastUsed = ++g_refUseClock;
                    return it->second;
                }
            }

            // Entities come and go; drop the references whose entity is gone
            // before the table grows on.
            if (g_refsByKey.size() > g_refPurgeAt)
            {
                std::vector<std::pair<uint32_t, std::unordered_map<std::string, cell_t>::iterator>> rawRefs;
                for (auto i = g_refsByKey.begin(); i != g_refsByKey.end();)
                {
                    auto* r = static_cast<SchemaRef*>(Handles().Read(i->second, Types().schemaObject));
                    if (!r || (r->root == Root::Entity && !GameEntitySystem()->GetEntityInstance(r->entity)))
                    {
                        if (r)
                            Handles().Free(i->second, 0, true);
                        i = g_refsByKey.erase(i);
                    }
                    else
                    {
                        if (r->root == Root::Raw)
                            rawRefs.emplace_back(r->lastUsed, i);
                        ++i;
                    }
                }

                if (rawRefs.size() > kMaxRawRefs)
                {
                    const auto half = rawRefs.begin() + static_cast<std::ptrdiff_t>(rawRefs.size() / 2);
                    std::nth_element(rawRefs.begin(), half, rawRefs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
                    for (auto i = rawRefs.begin(); i != half; ++i)
                    {
                        Handles().Free(i->second->second, 0, true);
                        g_refsByKey.erase(i->second);
                    }
                }

                // Not again for every new reference while the table stays this big.
                g_refPurgeAt = std::max<size_t>(4096, g_refsByKey.size() * 2);
            }

            auto* ref = new SchemaRef();
            ref->root = eRoot;
            ref->entity = entity;
            ref->raw = pRaw;
            ref->chain = std::move(chain);
            ref->lastUsed = ++g_refUseClock;
            const cell_t handle = Handles().Create(Types().schemaObject, ref, 0);
            if (handle)
                g_refsByKey[key] = handle;
            else
                delete ref;
            return handle;
        }

        // What an `instance` argument points at: an entity (handle), or a SchemaObject.
        void* Base(IPluginContext* pCtx, cell_t iInstance, const SchemaRef** ppRef = nullptr)
        {
            if (ppRef)
                *ppRef = nullptr;
            if (IsEntityCell(iInstance))
                return CheckEntity(pCtx, iInstance);
            if (iInstance == -1)
            {
                pCtx->ThrowNativeError("Null schema object");
                return nullptr;
            }
            auto* r = static_cast<SchemaRef*>(ReadHandle(pCtx, iInstance, Types().schemaObject));
            if (!r)
                return nullptr;
            if (ppRef)
                *ppRef = r;
            void* base = ResolveRef(*r);
            if (!base)
                pCtx->ThrowNativeError("Schema object %x no longer exists", iInstance);
            return base;
        }

        // The object behind a SchemaObject `this` (services, game rules).
        template <typename T>
        T* ObjectOf(IPluginContext* pCtx, cell_t iInstance)
        {
            if (iInstance == 0)
            {
                pCtx->ThrowNativeError("Null schema object");
                return nullptr;
            }
            return static_cast<T*>(Base(pCtx, iInstance));
        }

        struct Access
        {
            uint8_t* base = nullptr;
            uint8_t* addr = nullptr;
            const Field* field = nullptr;
            const SchemaRef* ref = nullptr;   // how base was reached, when not an entity cell
        };

        bool Lookup(IPluginContext* pCtx, const cell_t* pParams, Access& a, Kind eWant, const char* pszWhat)
        {
            const char* cls = LocalString(pCtx, pParams[2]);
            const char* name = LocalString(pCtx, pParams[3]);
            const Field& f = FindField(cls, name);
            if (!f.found)
            {
                pCtx->ThrowNativeError("No field %s::%s in the running game's schema", cls, name);
                return false;
            }
            const bool ok = f.kind == eWant || (eWant == Kind::Int && f.kind == Kind::Bool) || (eWant == Kind::StringPtr && f.kind == Kind::CharArray);
            if (!ok)
            {
                pCtx->ThrowNativeError("Field %s::%s is %s, not %s", cls, name, f.typeName.c_str(), pszWhat);
                return false;
            }
            if (pParams[1] == 0)
            {
                pCtx->ThrowNativeError("Null schema object");
                return false;
            }
            void* base = Base(pCtx, pParams[1], &a.ref);
            if (!base)
                return false;
            a.base = static_cast<uint8_t*>(base);
            a.addr = a.base + f.offset;
            a.field = &f;
            return true;
        }

        // The object `ref` reaches after its first `depth` steps.
        void* ResolveRefTo(const SchemaRef& ref, size_t uDepth)
        {
            SchemaRef partial;
            partial.root = ref.root;
            partial.entity = ref.entity;
            partial.raw = ref.raw;
            partial.chain.assign(ref.chain.begin(), ref.chain.begin() + uDepth);
            return ResolveRef(partial);
        }

        // Field `name` of `cls` at `base` changed; `base` was reached through the
        // first `depth` steps of `ref` (no ref: an entity).
        void NotifyField(void* pBase, const SchemaRef* pRef, size_t uDepth, const char* pszCls, const char* pszName, int iExtra)
        {
            const SchemaKey key = schema::GetOffset(pszCls, hash_32_fnv1a_const(pszCls), pszName, hash_32_fnv1a_const(pszName));
            if (!pBase || !key.valid || !key.networked)
                return;

            // The way the C++ field setters take (schema::FieldStateChanged): read
            // off the schema, the chainer (services, game rules), the entity, or
            // the NetworkVar_<field> wrapper of an embedded object with a vtable
            // (m_Collision, m_Glow).
            const uintptr_t object = reinterpret_cast<uintptr_t>(pBase);
            const schema::ClassNsc nsc = schema::GetClassNsc(pszCls, hash_32_fnv1a_const(pszCls));
            if (const int16_t chain = static_cast<int16_t>(nsc & 0xFFFF))
            {
                ChainNetworkStateChanged(object + chain, key.offset + iExtra);
                return;
            }
            if (nsc & schema::CLASS_NSC_ENTITY)
            {
                EntityNetworkStateChanged(object, key.offset + iExtra);
                return;
            }
            if ((nsc & schema::CLASS_NSC_VIRTUAL) && schema::NetworkVarStateChanged(object, key.offset + iExtra))
                return;

            // A plain struct embedded in its owner (m_vecViewOffset): the owner
            // marks the whole embedded field changed, as Utilities.SetStateChanged(
            // pawn, "CBaseModelEntity", "m_vecViewOffset") does. Unlike C++, the
            // path here says exactly who the owner is.
            if (pRef && uDepth > 0)
            {
                const auto& [ownerCls, ownerField] = pRef->chain[uDepth - 1];
                const Field& step = FindField(ownerCls.c_str(), ownerField.c_str());
                if (step.found && step.kind == Kind::Embedded)
                    NotifyField(ResolveRefTo(*pRef, uDepth - 1), pRef, uDepth - 1, step.declClass.c_str(), step.name.c_str(), 0);
            }
        }

        // A networked field changed: tell the owner, through the class's
        // chainer when it has one -- what SCHEMA_FIELD's setter does.
        void Changed(const Access& a, int iExtra = 0)
        {
            NotifyField(a.base, a.ref, a.ref ? a.ref->chain.size() : 0, a.field->declClass.c_str(), a.field->name.c_str(), iExtra);
        }

        // Element `params[index]` of a fixed array field (instance, class,
        // field, index, ...): a.addr is the element, `extra` its offset in
        // the field. Throws on a field that is no such array, a wrong element
        // type or an index outside the array.
        bool LookupElement(IPluginContext* pCtx, const cell_t* pParams, Access& a, int& iExtra, Kind eWant, const char* pszWhat)
        {
            const char* cls = LocalString(pCtx, pParams[2]);
            const char* name = LocalString(pCtx, pParams[3]);
            const Field& f = FindField(cls, name);
            if (!f.found)
            {
                pCtx->ThrowNativeError("No field %s::%s in the running game's schema", cls, name);
                return false;
            }
            const bool ok = f.kind == Kind::Array
                && (f.elemKind == eWant || (eWant == Kind::Int && f.elemKind == Kind::Bool));
            if (!ok)
            {
                pCtx->ThrowNativeError("Field %s::%s is %s, not an array of %s", cls, name, f.typeName.c_str(), pszWhat);
                return false;
            }
            const cell_t index = pParams[4];
            if (index < 0 || index >= f.count)
            {
                pCtx->ThrowNativeError("Index %d out of bounds for %s::%s (%d elements)", index, cls, name, f.count);
                return false;
            }
            if (pParams[1] == 0)
            {
                pCtx->ThrowNativeError("Null schema object");
                return false;
            }
            void* base = Base(pCtx, pParams[1], &a.ref);
            if (!base)
                return false;
            iExtra = index * f.elemSize;
            a.base = static_cast<uint8_t*>(base);
            a.addr = a.base + f.offset + iExtra;
            a.field = &f;
            return true;
        }

        cell_t ReadInt(const uint8_t* pAddr, int iSize, bool bIsSigned)
        {
            switch (iSize)
            {
            case 1:
                return bIsSigned ? *reinterpret_cast<const int8_t*>(pAddr) : *pAddr;
            case 2:
                return bIsSigned ? *reinterpret_cast<const int16_t*>(pAddr) : *reinterpret_cast<const uint16_t*>(pAddr);
            case 8:
                return static_cast<cell_t>(*reinterpret_cast<const int64_t*>(pAddr));
            default:
                return *reinterpret_cast<const int32_t*>(pAddr);
            }
        }

        void WriteInt(uint8_t* pAddr, int iSize, cell_t iValue)
        {
            switch (iSize)
            {
            case 1:
                *pAddr = static_cast<uint8_t>(iValue);
                break;
            case 2:
                *reinterpret_cast<int16_t*>(pAddr) = static_cast<int16_t>(iValue);
                break;
            case 8:
                *reinterpret_cast<int64_t*>(pAddr) = iValue;
                break;
            default:
                *reinterpret_cast<int32_t*>(pAddr) = iValue;
                break;
            }
        }

        // Source2ModSchema.GetInt(any instance, const char[] className, const char[] field)
        // A 64-bit field does not fit a cell: GetInt64 / SetInt64.
        bool Not64(IPluginContext* pCtx, const Access& a, const char* pszUse)
        {
            if (a.field->size != 8)
                return true;
            pCtx->ThrowNativeError("Field %s::%s is 64-bit: use %s", a.field->declClass.c_str(), a.field->name.c_str(), pszUse);
            return false;
        }

        cell_t N_GetInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            return Lookup(pCtx, pParams, a, Kind::Int, "an integer") && Not64(pCtx, a, "GetInt64") ? ReadInt(a.addr, a.field->size, a.field->isSigned) : 0;
        }

        // Source2ModSchema.Set*(object, class, field, ...) under "FollowCS2ServerGuidelines".
        template <cell_t (*SET)(IPluginContext*, const cell_t*)>
        cell_t Guarded(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* cls = LocalString(pCtx, pParams[2]);
            const char* name = LocalString(pCtx, pParams[3]);
            if (schema::IsGuidelineField(name) && coreconfig::coreConfig.FollowCS2ServerGuidelines)
                return pCtx->ThrowNativeError("Cannot set %s::%s with \"FollowCS2ServerGuidelines\" enabled", cls, name);
            return SET(pCtx, pParams);
        }

        cell_t N_SetInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (Lookup(pCtx, pParams, a, Kind::Int, "an integer") && Not64(pCtx, a, "SetInt64"))
            {
                WriteInt(a.addr, a.field->size, a.field->kind == Kind::Bool ? (pParams[4] != 0) : pParams[4]);
                Changed(a);
            }
            return 0;
        }

        // Source2ModSchema.GetInt64 / SetInt64: a 64-bit integer field as two
        // cells, value[0] the low half (GetInt would lose the high one).
        cell_t N_GetInt64(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Int, "an integer"))
                return 0;
            if (a.field->size != 8)
                return pCtx->ThrowNativeError("Field %s::%s is %d bytes, not 64-bit: use GetInt",
                                             a.field->declClass.c_str(), a.field->name.c_str(), a.field->size);
            const uint64_t v = *reinterpret_cast<const uint64_t*>(a.addr);
            cell_t* out;
            pCtx->LocalToPhysAddr(pParams[4], &out);
            out[0] = static_cast<cell_t>(v & 0xFFFFFFFFu);
            out[1] = static_cast<cell_t>(v >> 32);
            return 0;
        }

        cell_t N_SetInt64(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Int, "an integer"))
                return 0;
            if (a.field->size != 8)
                return pCtx->ThrowNativeError("Field %s::%s is %d bytes, not 64-bit: use SetInt",
                                             a.field->declClass.c_str(), a.field->name.c_str(), a.field->size);
            cell_t* in;
            pCtx->LocalToPhysAddr(pParams[4], &in);
            *reinterpret_cast<uint64_t*>(a.addr) = static_cast<uint32_t>(in[0]) | (static_cast<uint64_t>(static_cast<uint32_t>(in[1])) << 32);
            Changed(a);
            return 0;
        }

        // ---- fixed arrays (SCHEMA_FIELD_POINTER in C++) ------------------------------

        // Source2ModSchema.GetArraySize(className, field): elements of a fixed
        // array field, 0 for anything else.
        cell_t N_GetArraySize(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Field& f = FindField(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            return f.found && f.kind == Kind::Array ? f.count : 0;
        }

        cell_t N_GetArrayInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            int extra;
            if (!LookupElement(pCtx, pParams, a, extra, Kind::Int, "integers"))
                return 0;
            if (a.field->elemSize == 8)
                return pCtx->ThrowNativeError("Elements of %s::%s are 64-bit: use GetArrayInt64", a.field->declClass.c_str(), a.field->name.c_str());
            if (a.field->elemKind == Kind::Bool)
                return *a.addr != 0;
            return ReadInt(a.addr, a.field->elemSize, a.field->elemSigned);
        }

        cell_t N_SetArrayInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            int extra;
            if (!LookupElement(pCtx, pParams, a, extra, Kind::Int, "integers"))
                return 0;
            if (a.field->elemSize == 8)
                return pCtx->ThrowNativeError("Elements of %s::%s are 64-bit: use SetArrayInt64", a.field->declClass.c_str(), a.field->name.c_str());
            if (a.field->elemKind == Kind::Bool)
                *a.addr = pParams[5] ? 1 : 0;
            else
                WriteInt(a.addr, a.field->elemSize, pParams[5]);
            Changed(a, extra);
            return 0;
        }

        cell_t N_GetArrayInt64(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            int extra;
            if (!LookupElement(pCtx, pParams, a, extra, Kind::Int, "integers"))
                return 0;
            if (a.field->elemSize != 8)
                return pCtx->ThrowNativeError("Elements of %s::%s are not 64-bit: use GetArrayInt", a.field->declClass.c_str(), a.field->name.c_str());
            const uint64_t v = *reinterpret_cast<const uint64_t*>(a.addr);
            cell_t* out;
            pCtx->LocalToPhysAddr(pParams[5], &out);
            out[0] = static_cast<cell_t>(v & 0xFFFFFFFFu);
            out[1] = static_cast<cell_t>(v >> 32);
            return 0;
        }

        cell_t N_SetArrayInt64(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            int extra;
            if (!LookupElement(pCtx, pParams, a, extra, Kind::Int, "integers"))
                return 0;
            if (a.field->elemSize != 8)
                return pCtx->ThrowNativeError("Elements of %s::%s are not 64-bit: use SetArrayInt", a.field->declClass.c_str(), a.field->name.c_str());
            cell_t* in;
            pCtx->LocalToPhysAddr(pParams[5], &in);
            *reinterpret_cast<uint64_t*>(a.addr) = static_cast<uint32_t>(in[0]) | (static_cast<uint64_t>(static_cast<uint32_t>(in[1])) << 32);
            Changed(a, extra);
            return 0;
        }

        cell_t N_GetArrayFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            int extra;
            if (!LookupElement(pCtx, pParams, a, extra, Kind::Float, "floats"))
                return 0;
            const float v = a.field->elemSize == 8 ? static_cast<float>(*reinterpret_cast<double*>(a.addr)) : *reinterpret_cast<float*>(a.addr);
            return sp_ftoc(v);
        }

        cell_t N_SetArrayFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            int extra;
            if (!LookupElement(pCtx, pParams, a, extra, Kind::Float, "floats"))
                return 0;
            if (a.field->elemSize == 8)
                *reinterpret_cast<double*>(a.addr) = sp_ctof(pParams[5]);
            else
                *reinterpret_cast<float*>(a.addr) = sp_ctof(pParams[5]);
            Changed(a, extra);
            return 0;
        }

        cell_t N_GetArrayVector(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            int extra;
            if (!LookupElement(pCtx, pParams, a, extra, Kind::Vector, "vectors"))
                return 0;
            cell_t* out;
            pCtx->LocalToPhysAddr(pParams[5], &out);
            for (int i = 0; i < 3; i++)
                out[i] = sp_ftoc(reinterpret_cast<float*>(a.addr)[i]);
            return 0;
        }

        cell_t N_SetArrayVector(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            int extra;
            if (!LookupElement(pCtx, pParams, a, extra, Kind::Vector, "vectors"))
                return 0;
            cell_t* in;
            pCtx->LocalToPhysAddr(pParams[5], &in);
            for (int i = 0; i < 3; i++)
                reinterpret_cast<float*>(a.addr)[i] = sp_ctof(in[i]);
            Changed(a, extra);
            return 0;
        }

        cell_t N_GetArrayHandle(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            int extra;
            if (!LookupElement(pCtx, pParams, a, extra, Kind::Handle, "entity handles"))
                return -1;
            const CEntityHandle h = *reinterpret_cast<CEntityHandle*>(a.addr);
            return EntityCell(h.IsValid() ? GameEntitySystem()->GetEntityInstance(h) : nullptr);
        }

        cell_t N_SetArrayHandle(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            int extra;
            if (!LookupElement(pCtx, pParams, a, extra, Kind::Handle, "entity handles"))
                return 0;
            bool ok;
            CEntityInstance* other = OptionalEntity(pCtx, pParams[5], &ok);
            if (!ok)
                return 0;
            *reinterpret_cast<CEntityHandle*>(a.addr) = other ? other->GetRefEHandle() : CEntityHandle();
            Changed(a, extra);
            return 0;
        }

        cell_t N_GetArrayString(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            int extra;
            if (!LookupElement(pCtx, pParams, a, extra, Kind::StringPtr, "strings"))
                return 0;
            const char* s = *reinterpret_cast<const char* const*>(a.addr);
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[5], pParams[6], s ? s : "", &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_GetBool(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            return Lookup(pCtx, pParams, a, Kind::Bool, "a bool") && *a.addr != 0;
        }

        cell_t N_SetBool(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (Lookup(pCtx, pParams, a, Kind::Bool, "a bool"))
            {
                *a.addr = pParams[4] ? 1 : 0;
                Changed(a);
            }
            return 0;
        }

        cell_t N_GetFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Float, "a float"))
                return 0;
            const float v = a.field->size == 8 ? static_cast<float>(*reinterpret_cast<double*>(a.addr)) : *reinterpret_cast<float*>(a.addr);
            return sp_ftoc(v);
        }

        cell_t N_SetFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Float, "a float"))
                return 0;
            if (a.field->size == 8)
                *reinterpret_cast<double*>(a.addr) = sp_ctof(pParams[4]);
            else
                *reinterpret_cast<float*>(a.addr) = sp_ctof(pParams[4]);
            Changed(a);
            return 0;
        }

        cell_t N_GetHandle(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Handle, "an entity handle"))
                return -1;
            const CEntityHandle h = *reinterpret_cast<CEntityHandle*>(a.addr);
            return EntityCell(h.IsValid() ? GameEntitySystem()->GetEntityInstance(h) : nullptr);
        }

        cell_t N_SetHandle(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Handle, "an entity handle"))
                return 0;
            bool ok;
            CEntityInstance* other = OptionalEntity(pCtx, pParams[4], &ok);
            if (!ok)
                return 0;
            *reinterpret_cast<CEntityHandle*>(a.addr) = other ? other->GetRefEHandle() : CEntityHandle();
            Changed(a);
            return 0;
        }

        cell_t N_GetEntityPointer(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Pointer, "a pointer"))
                return -1;
            return EntityCell(*reinterpret_cast<CEntityInstance**>(a.addr));
        }

        // Source2ModSchema.GetObject: a pointer to, or an embedded, schema object.
        cell_t N_GetObject(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* cls = LocalString(pCtx, pParams[2]);
            const char* name = LocalString(pCtx, pParams[3]);
            const Field& f = FindField(cls, name);
            if (!f.found || (f.kind != Kind::Pointer && f.kind != Kind::Embedded))
                return pCtx->ThrowNativeError("Field %s::%s is not a schema object", cls, name);
            if (pParams[1] == 0)
                return pCtx->ThrowNativeError("Null schema object");

            const SchemaRef* parent = nullptr;
            void* base = Base(pCtx, pParams[1], &parent);
            if (!base || !FollowStep(base, cls, name))
                return 0;

            std::vector<std::pair<std::string, std::string>> chain;
            if (parent)
                chain = parent->chain;
            chain.emplace_back(cls, name);

            if (parent)
                return RefFor(parent->root, parent->entity, parent->raw, std::move(chain));
            CEntityInstance* ent = static_cast<CEntityInstance*>(base);
            return RefFor(Root::Entity, ent->GetRefEHandle(), nullptr, std::move(chain));
        }

        cell_t N_GetVector(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Vector, "a vector"))
                return 0;
            cell_t* out;
            pCtx->LocalToPhysAddr(pParams[4], &out);
            for (int i = 0; i < 3; i++)
                out[i] = sp_ftoc(reinterpret_cast<float*>(a.addr)[i]);
            return 0;
        }

        cell_t N_SetVector(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Vector, "a vector"))
                return 0;
            cell_t* in;
            pCtx->LocalToPhysAddr(pParams[4], &in);
            for (int i = 0; i < 3; i++)
                reinterpret_cast<float*>(a.addr)[i] = sp_ctof(in[i]);
            Changed(a);
            return 0;
        }

        cell_t N_GetColor(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Color, "a color"))
                return 0;
            cell_t* out;
            pCtx->LocalToPhysAddr(pParams[4], &out);
            for (int i = 0; i < 4; i++)
                out[i] = a.addr[i];
            return 0;
        }

        cell_t N_SetColor(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Color, "a color"))
                return 0;
            cell_t* in;
            pCtx->LocalToPhysAddr(pParams[4], &in);
            for (int i = 0; i < 4; i++)
                a.addr[i] = static_cast<uint8_t>(in[i]);
            Changed(a);
            return 0;
        }

        cell_t N_GetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::StringPtr, "a string"))
                return 0;
            std::string value;
            if (a.field->kind == Kind::CharArray)
                value.assign(reinterpret_cast<const char*>(a.addr), strnlen(reinterpret_cast<const char*>(a.addr), static_cast<size_t>(a.field->size)));
            else if (const char* s = *reinterpret_cast<const char* const*>(a.addr))
                value = s;
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[4], pParams[5], value.c_str(), &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_SetString(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::StringPtr, "a string"))
                return 0;
            const char* src = LocalString(pCtx, pParams[4]);
            // The engine's pooled string: the game compares it by pointer, so
            // the value has to be the engine's own symbol for the text.
            if (a.field->typeName == "CGlobalSymbol")
            {
                *reinterpret_cast<CGlobalSymbol*>(a.addr) = MakeGlobalSymbol(src);
                Changed(a);
                return 0;
            }
            // tier0's own CUtlString::Set: the old text is freed and the new one
            // allocated by the allocator the game frees it with.
            if (a.field->typeName == "CUtlString")
            {
                reinterpret_cast<CUtlString*>(a.addr)->Set(src);
                Changed(a);
                return 0;
            }
            if (a.field->kind != Kind::CharArray)
                return pCtx->ThrowNativeError("Field %s::%s (%s) cannot be set from a script; only char arrays, CUtlString and CGlobalSymbol can",
                                             a.field->declClass.c_str(), a.field->name.c_str(), a.field->typeName.c_str());
            const size_t len = std::min(strlen(src), static_cast<size_t>(a.field->size) - 1);
            memcpy(a.addr, src, len);
            a.addr[len] = '\0';
            Changed(a);
            return 0;
        }

        // ---- reflection: the running game's server schema ---------------------------

        CSchemaClassInfo* BaseOf(const CSchemaClassInfo* c)
        {
            return c && c->m_nNumBaseClasses ? c->m_pBaseClasses[0].m_pClass : nullptr;
        }

        /// Every class of the server's type scope (m_ClassBindings), unordered.
        std::vector<CSchemaClassInfo*> AllServerClasses()
        {
            std::vector<CSchemaClassInfo*> out;
            CSchemaSystem* system = shared::g_pSchemaSystem;
            CSchemaSystemTypeScope* scope = system ? system->FindTypeScopeForModule(MODULE_PREFIX "server" MODULE_EXT) : nullptr;
            if (!scope)
                return out;
            auto& bindings = scope->m_ClassBindings;
            std::vector<UtlTSHashHandle_t> handles(static_cast<size_t>(bindings.Count()));
            const int n = handles.empty() ? 0 : bindings.GetElements(0, static_cast<int>(handles.size()), handles.data());
            out.reserve(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i)
                if (CSchemaClassInfo* c = bindings.Element(handles[i]))
                    out.push_back(c);
            return out;
        }

        PluginId OwnerOf(IPluginContext* pCtx)
        {
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            return plugin ? plugin->Id() : 0;
        }

        // GetClassFields(className, includeBases) -> ArrayList of field names, the
        // class's own first, then its bases'; null when there is no such class.
        cell_t N_GetClassFields(IPluginContext* pCtx, const cell_t* pParams)
        {
            CSchemaClassInfo* c = FindClass(LocalString(pCtx, pParams[1]));
            if (!c)
                return 0;
            const bool bases = pParams[0] >= 2 && pParams[2];
            std::vector<std::string> names;
            for (; c; c = bases ? BaseOf(c) : nullptr)
                for (uint16 i = 0; i < c->m_nNumFields; ++i)
                    names.emplace_back(c->m_pFields[i].m_pName);
            return FillStringList(pCtx, 0, names, false, 64, OwnerOf(pCtx));
        }

        // GetFieldTypeName(className, field, buffer, maxlen): the schema type's name
        // ("int32", "CHandle< CBaseEntity >", "Vector", ...); 0 for no such field.
        cell_t N_GetFieldTypeName(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Field& f = FindField(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[3], pParams[4], f.found ? f.typeName.c_str() : "", &written);
            return f.found ? static_cast<cell_t>(written) : 0;
        }

        // GetBaseClassName(className, buffer, maxlen): false at the root or for no such class.
        cell_t N_GetBaseClassName(IPluginContext* pCtx, const cell_t* pParams)
        {
            const CSchemaClassInfo* base = BaseOf(FindClass(LocalString(pCtx, pParams[1])));
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], base ? base->m_pName : "", nullptr);
            return base != nullptr;
        }

        // GetSubclassNames(baseClass, direct) -> ArrayList, sorted: every server class
        // deriving from it (direct: only its children); "" = every class.
        cell_t N_GetSubclassNames(IPluginContext* pCtx, const cell_t* pParams)
        {
            const std::string base = LocalString(pCtx, pParams[1]);
            const bool direct = pParams[0] >= 2 && pParams[2];
            std::vector<std::string> names;
            for (CSchemaClassInfo* c : AllServerClasses())
            {
                if (base.empty())
                {
                    names.emplace_back(c->m_pName);
                    continue;
                }
                int depth = 0;
                for (const CSchemaClassInfo* p = BaseOf(c); p && depth < 64; p = BaseOf(p), ++depth)
                {
                    if (base == p->m_pName)
                    {
                        names.emplace_back(c->m_pName);
                        break;
                    }
                    if (direct)
                        break;
                }
            }
            std::sort(names.begin(), names.end());
            return FillStringList(pCtx, 0, names, false, 64, OwnerOf(pCtx));
        }

        // GetFloats(instance, className, field, float[] values, count): a field of
        // floats in a row (Vector2D, RotationVector, Quaternion, Vector4D).
        // Returns how many the field holds; at most count are copied.
        cell_t N_GetFloats(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Floats, "a row of floats (Vector2D, RotationVector, Quaternion, Vector4D)"))
                return 0;
            cell_t* out = nullptr;
            if (pCtx->LocalToPhysAddr(pParams[4], &out) != SP_ERROR_NONE)
                return 0;
            const int n = std::min<int>(a.field->count, std::max<cell_t>(pParams[5], 0));
            const auto* values = reinterpret_cast<const float*>(a.addr);
            for (int i = 0; i < n; ++i)
                out[i] = sp_ftoc(values[i]);
            return a.field->count;
        }

        cell_t N_SetFloats(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Floats, "a row of floats (Vector2D, RotationVector, Quaternion, Vector4D)"))
                return 0;
            cell_t* in = nullptr;
            if (pCtx->LocalToPhysAddr(pParams[4], &in) != SP_ERROR_NONE)
                return 0;
            const int n = std::min<int>(a.field->count, std::max<cell_t>(pParams[5], 0));
            auto* values = reinterpret_cast<float*>(a.addr);
            for (int i = 0; i < n; ++i)
                values[i] = sp_ctof(in[i]);
            Changed(a);
            return 0;
        }

        // GetResourceName(instance, className, field, buffer, maxlen): the path of
        // the resource a CStrongHandle field holds ("materials/.../x.vmat"), ""
        // when it holds none.
        cell_t N_GetResourceName(IPluginContext* pCtx, const cell_t* pParams)
        {
            Access a;
            if (!Lookup(pCtx, pParams, a, Kind::Resource, "a resource handle (CStrongHandle)"))
                return 0;
            const ResourceHandle_t binding = *reinterpret_cast<const ResourceHandle_t*>(a.addr);
            const char* name = binding && binding->m_Name ? binding->m_Name->m_ResourceNameSymbol.String() : nullptr;
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[4], pParams[5], name ? name : "", &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_GetOffset(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Field& f = FindField(LocalString(pCtx, pParams[1]), LocalString(pCtx, pParams[2]));
            return f.found ? f.offset : -1;
        }

        // StateChanged(instance, className, field): NetworkStateChanged for a field
        // written behind the schema's back (a raw call, raw memory, an array element).
        cell_t N_StateChanged(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* cls = LocalString(pCtx, pParams[2]);
            const char* name = LocalString(pCtx, pParams[3]);
            const Field& f = FindField(cls, name);
            if (!f.found)
                return pCtx->ThrowNativeError("No field %s::%s in the running game's schema", cls, name);
            if (pParams[1] == 0)
                return pCtx->ThrowNativeError("Null schema object");
            Access a;
            a.base = static_cast<uint8_t*>(Base(pCtx, pParams[1], &a.ref));
            if (!a.base)
                return 0;
            a.addr = a.base + f.offset;
            a.field = &f;
            Changed(a);
            return 0;
        }

        // ---- raw memory at an offset (ISource2ModMemory's GetValue / Offset / Deref) --

        bool ReadVector(IPluginContext* pCtx, cell_t iAddr, Vector& vecOut);
        void WriteVector(IPluginContext* pCtx, cell_t iAddr, float x, float y, float z);

        // The address `offset` bytes into an entity or SchemaObject.
        uint8_t* At(IPluginContext* pCtx, cell_t iInstance, cell_t iOffset)
        {
            if (iInstance == 0)
            {
                pCtx->ThrowNativeError("Null schema object");
                return nullptr;
            }
            if (iOffset < 0)
            {
                pCtx->ThrowNativeError("Negative offset %d", iOffset);
                return nullptr;
            }
            if (const auto* ref = static_cast<const SchemaRef*>(Handles().Read(iInstance, Types().schemaObject)); ref && ref->blockSize && static_cast<size_t>(iOffset) >= ref->blockSize)
            {
                pCtx->ThrowNativeError("Offset %d is past the end of a block of %d bytes", iOffset, static_cast<int>(ref->blockSize));
                return nullptr;
            }
            auto* base = static_cast<uint8_t*>(Base(pCtx, iInstance));
            return base ? base + iOffset : nullptr;
        }

        // ---- Source2ModMemoryBlock ----------------------------------------------------

        // The engine's allocator, so that memory it takes over (Release) is freed
        // the way it expects. kBlockSlack: the *At check looks at where a value
        // starts, a Vector or int64 written at the last byte stays in the block.
        constexpr size_t kBlockSlack = 16;
        constexpr cell_t kMaxBlock = 64 * 1024 * 1024;

        struct MemoryBlock : SchemaRef
        {
            bool aligned = false;
        };

        void FreeBlock(MemoryBlock* pBlock)
        {
            // What was reached through it dies with it: "Invalid Handle", not a use after free.
            auto* start = static_cast<uint8_t*>(pBlock->raw);
            for (auto i = g_refsByKey.begin(); i != g_refsByKey.end();)
            {
                auto* r = static_cast<SchemaRef*>(Handles().Read(i->second, Types().schemaObject));
                auto* at = r && r->root == Root::Raw ? static_cast<uint8_t*>(r->raw) : nullptr;
                if (at && at >= start && at < start + pBlock->blockSize)
                {
                    Handles().Free(i->second, 0, true);
                    i = g_refsByKey.erase(i);
                }
                else
                    ++i;
            }
            if (pBlock->aligned)
                g_pMemAlloc->FreeAligned(pBlock->raw);
            else if (pBlock->raw)
                g_pMemAlloc->Free(pBlock->raw);
            delete pBlock;
        }

        HandleType MemoryBlockType()
        {
            static const HandleType t = Handles().CreateType("Source2ModMemoryBlock", [](void* p) { FreeBlock(static_cast<MemoryBlock*>(p)); }, Types().schemaObject, true);
            return t;
        }

        MemoryBlock* BlockOf(IPluginContext* pCtx, cell_t iHandle)
        {
            return static_cast<MemoryBlock*>(ReadHandle(pCtx, iHandle, MemoryBlockType()));
        }

        // Source2ModMemoryBlock(size, align)
        cell_t N_BlockNew(IPluginContext* pCtx, const cell_t* pParams)
        {
            const cell_t size = pParams[1];
            const cell_t align = pParams[0] >= 2 ? pParams[2] : 0;
            if (size <= 0 || size > kMaxBlock)
                return pCtx->ThrowNativeError("Bad block size %d", size);
            if (align < 0 || (align & (align - 1)))
                return pCtx->ThrowNativeError("Bad alignment %d", align);
            auto* block = new MemoryBlock();
            block->root = Root::Raw;
            block->blockSize = static_cast<size_t>(size);
            block->aligned = align > 0;
            const size_t total = block->blockSize + kBlockSlack;
            block->raw = align > 0 ? g_pMemAlloc->AllocAligned(total, align) : g_pMemAlloc->Alloc(total);
            if (!block->raw)
            {
                delete block;
                return pCtx->ThrowNativeError("Out of memory");
            }
            std::memset(block->raw, 0, total);
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            const cell_t handle = Handles().Create(MemoryBlockType(), block, plugin ? plugin->Id() : 0);
            if (!handle)
                FreeBlock(block);
            return handle;
        }

        cell_t N_BlockSize(IPluginContext* pCtx, const cell_t* pParams)
        {
            MemoryBlock* block = BlockOf(pCtx, pParams[1]);
            return block ? static_cast<cell_t>(block->blockSize) : 0;
        }

        bool BlockRange(IPluginContext* pCtx, MemoryBlock* pBlock, cell_t iOffset, cell_t iBytes)
        {
            if (iOffset < 0 || iBytes < 0 || static_cast<size_t>(iOffset) + static_cast<size_t>(iBytes) > pBlock->blockSize)
            {
                pCtx->ThrowNativeError("%d bytes at offset %d do not fit a block of %d bytes", iBytes, iOffset, static_cast<int>(pBlock->blockSize));
                return false;
            }
            return true;
        }

        // Fill(offset, value, bytes)
        cell_t N_BlockFill(IPluginContext* pCtx, const cell_t* pParams)
        {
            MemoryBlock* block = BlockOf(pCtx, pParams[1]);
            if (block && BlockRange(pCtx, block, pParams[2], pParams[4]))
                std::memset(static_cast<uint8_t*>(block->raw) + pParams[2], pParams[3], static_cast<size_t>(pParams[4]));
            return 0;
        }

        // CopyFrom(offset, src, srcOffset, bytes)
        cell_t N_BlockCopyFrom(IPluginContext* pCtx, const cell_t* pParams)
        {
            MemoryBlock* block = BlockOf(pCtx, pParams[1]);
            if (!block || !BlockRange(pCtx, block, pParams[2], pParams[5]))
                return 0;
            if (uint8_t* src = At(pCtx, pParams[3], pParams[4]))
                std::memmove(static_cast<uint8_t*>(block->raw) + pParams[2], src, static_cast<size_t>(pParams[5]));
            return 0;
        }

        // CopyTo(offset, dst, dstOffset, bytes)
        cell_t N_BlockCopyTo(IPluginContext* pCtx, const cell_t* pParams)
        {
            MemoryBlock* block = BlockOf(pCtx, pParams[1]);
            if (!block || !BlockRange(pCtx, block, pParams[2], pParams[5]))
                return 0;
            if (uint8_t* dst = At(pCtx, pParams[3], pParams[4]))
                std::memmove(dst, static_cast<uint8_t*>(block->raw) + pParams[2], static_cast<size_t>(pParams[5]));
            return 0;
        }

        // Release(): the memory is the engine's from now on, the handle goes.
        cell_t N_BlockRelease(IPluginContext* pCtx, const cell_t* pParams)
        {
            MemoryBlock* block = BlockOf(pCtx, pParams[1]);
            if (!block)
                return 0;
            if (block->aligned)
                return pCtx->ThrowNativeError("An aligned block cannot be released: the engine frees with the plain allocator");
            void* memory = block->raw;
            block->raw = nullptr;
            Handles().Free(pParams[1], 0, true);
            return SchemaObjectForPointer(memory);
        }

        // SetObjectAt(instance, offset, pointer): a pointer into memory; null writes 0.
        cell_t N_SetObjectAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* at = At(pCtx, pParams[1], pParams[2]);
            if (!at)
                return 0;
            *reinterpret_cast<void**>(at) = pParams[3] ? SchemaObjectPointer(pCtx, pParams[3]) : nullptr;
            return 0;
        }

        // GetStringAt(instance, offset, buffer, maxlen): chars stored right there, not a pointer to them.
        cell_t N_GetStringAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* at = At(pCtx, pParams[1], pParams[2]);
            size_t written = 0;
            if (at)
                pCtx->StringToLocalUTF8(pParams[3], pParams[4], reinterpret_cast<const char*>(at), &written);
            return static_cast<cell_t>(written);
        }

        // SetStringAt(instance, offset, value, maxBytes): always terminated inside maxBytes.
        cell_t N_SetStringAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* at = pParams[4] > 0 ? At(pCtx, pParams[1], pParams[2]) : nullptr;
            if (at)
            {
                std::strncpy(reinterpret_cast<char*>(at), LocalString(pCtx, pParams[3]), static_cast<size_t>(pParams[4]));
                at[pParams[4] - 1] = 0;
            }
            return 0;
        }

        int IntSize(IPluginContext* pCtx, cell_t iSize)
        {
            if (iSize != 1 && iSize != 2 && iSize != 4)
            {
                pCtx->ThrowNativeError("Integer size %d is not 1, 2 or 4", iSize);
                return 0;
            }
            return iSize;
        }

        // GetIntAt(instance, offset, size = 4, bool isSigned = true)
        cell_t N_GetIntAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* p = At(pCtx, pParams[1], pParams[2]);
            const int size = IntSize(pCtx, pParams[3]);
            return p && size ? ReadInt(p, size, pParams[4] != 0) : 0;
        }

        // SetIntAt(instance, offset, value, size = 4)
        cell_t N_SetIntAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* p = At(pCtx, pParams[1], pParams[2]);
            const int size = IntSize(pCtx, pParams[4]);
            if (p && size)
                WriteInt(p, size, pParams[3]);
            return 0;
        }

        cell_t N_GetInt64At(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (uint8_t* p = At(pCtx, pParams[1], pParams[2]))
            {
                const uint64_t v = *reinterpret_cast<const uint64_t*>(p);
                cell_t* out;
                pCtx->LocalToPhysAddr(pParams[3], &out);
                out[0] = static_cast<cell_t>(v & 0xFFFFFFFFu);
                out[1] = static_cast<cell_t>(v >> 32);
            }
            return 0;
        }

        cell_t N_SetInt64At(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (uint8_t* p = At(pCtx, pParams[1], pParams[2]))
            {
                cell_t* in;
                pCtx->LocalToPhysAddr(pParams[3], &in);
                *reinterpret_cast<uint64_t*>(p) = static_cast<uint32_t>(in[0]) | (static_cast<uint64_t>(static_cast<uint32_t>(in[1])) << 32);
            }
            return 0;
        }

        cell_t N_GetFloatAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* p = At(pCtx, pParams[1], pParams[2]);
            return p ? sp_ftoc(*reinterpret_cast<const float*>(p)) : 0;
        }

        cell_t N_SetFloatAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (uint8_t* p = At(pCtx, pParams[1], pParams[2]))
                *reinterpret_cast<float*>(p) = sp_ctof(pParams[3]);
            return 0;
        }

        cell_t N_GetVectorAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (uint8_t* p = At(pCtx, pParams[1], pParams[2]))
            {
                const auto* v = reinterpret_cast<const float*>(p);
                WriteVector(pCtx, pParams[3], v[0], v[1], v[2]);
            }
            return 0;
        }

        cell_t N_SetVectorAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* p = At(pCtx, pParams[1], pParams[2]);
            Vector v;
            if (p && ReadVector(pCtx, pParams[3], v))
                *reinterpret_cast<Vector*>(p) = v;
            return 0;
        }

        // A CHandle at the offset, as the entity.
        cell_t N_GetEntityAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* p = At(pCtx, pParams[1], pParams[2]);
            if (!p)
                return -1;
            const CEntityHandle h = *reinterpret_cast<const CEntityHandle*>(p);
            return EntityCell(h.IsValid() ? GameEntitySystem()->GetEntityInstance(h) : nullptr);
        }

        cell_t N_SetEntityAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* p = At(pCtx, pParams[1], pParams[2]);
            bool ok;
            CEntityInstance* other = OptionalEntity(pCtx, pParams[3], &ok);
            if (p && ok)
                *reinterpret_cast<CEntityHandle*>(p) = other ? other->GetRefEHandle() : CEntityHandle();
            return 0;
        }

        // The pointer stored at the offset (Deref), as a SchemaObject; 0 for null.
        cell_t N_GetObjectAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* p = At(pCtx, pParams[1], pParams[2]);
            return p ? SchemaObjectForPointer(*reinterpret_cast<void**>(p)) : 0;
        }

        // The object embedded at the offset (Offset), as a SchemaObject.
        cell_t N_GetEmbeddedAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* p = At(pCtx, pParams[1], pParams[2]);
            return p ? SchemaObjectForPointer(p) : 0;
        }

        // A char* stored at the offset (CUtlSymbolLarge, CUtlString, const char*).
        cell_t N_GetStringPointerAt(IPluginContext* pCtx, const cell_t* pParams)
        {
            uint8_t* p = At(pCtx, pParams[1], pParams[2]);
            const char* s = p ? *reinterpret_cast<const char* const*>(p) : nullptr;
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[3], pParams[4], s ? s : "", &written);
            return static_cast<cell_t>(written);
        }

        // ---- CUtlVector fields -------------------------------------------------------

        // A CUtlVector field (or a networked one, laid out the same: count, then
        // the element pointer): the vector itself.
        CUtlVector<uint8_t>* UtlVectorOf(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* cls = LocalString(pCtx, pParams[2]);
            const char* name = LocalString(pCtx, pParams[3]);
            const Field& f = FindField(cls, name);
            const bool vector = f.typeName.rfind("CUtlVector", 0) == 0 || f.typeName.rfind("CNetworkUtlVectorBase", 0) == 0
                || f.typeName.rfind("C_NetworkUtlVectorBase", 0) == 0;
            if (!f.found || !vector)
            {
                pCtx->ThrowNativeError("Field %s::%s is not a CUtlVector", cls, name);
                return nullptr;
            }
            if (pParams[1] == 0)
            {
                pCtx->ThrowNativeError("Null schema object");
                return nullptr;
            }
            auto* base = static_cast<uint8_t*>(Base(pCtx, pParams[1]));
            return base ? reinterpret_cast<CUtlVector<uint8_t>*>(base + f.offset) : nullptr;
        }

        cell_t N_GetUtlVectorCount(IPluginContext* pCtx, const cell_t* pParams)
        {
            CUtlVector<uint8_t>* v = UtlVectorOf(pCtx, pParams);
            return v ? v->Count() : 0;
        }

        // GetUtlVectorElement(instance, className, field, index, elementSize): element `index`
        // as a SchemaObject (read it with the *At natives, or view_as a schema class).
        cell_t N_GetUtlVectorElement(IPluginContext* pCtx, const cell_t* pParams)
        {
            CUtlVector<uint8_t>* v = UtlVectorOf(pCtx, pParams);
            if (!v)
                return 0;
            if (pParams[4] < 0 || pParams[4] >= v->Count())
                return pCtx->ThrowNativeError("Element %d is out of range (%d elements)", pParams[4], v->Count());
            if (pParams[5] <= 0)
                return pCtx->ThrowNativeError("Element size %d is invalid", pParams[5]);
            return SchemaObjectForPointer(v->Base() + static_cast<size_t>(pParams[4]) * pParams[5]);
        }

        // ---- CEntityInstance -----------------------------------------------------

        cell_t N_EntIsValid(IPluginContext*, const cell_t* pParams)
        {
            return EntityFromCell(pParams[1]) != nullptr;
        }

        // The index the handle carries, alive or not; -1 for NULL_ENTITY.
        cell_t N_EntGetEntityIndex(IPluginContext*, const cell_t* pParams)
        {
            return EntityCellIndex(pParams[1]);
        }

        cell_t N_EntGetClassname(IPluginContext* pCtx, const cell_t* pParams)
        {
            CEntityInstance* ent = CheckEntity(pCtx, pParams[1]);
            size_t written = 0;
            if (ent)
                pCtx->StringToLocalUTF8(pParams[2], pParams[3], ent->GetClassname(), &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_EntGetName(IPluginContext* pCtx, const cell_t* pParams)
        {
            CEntityInstance* ent = CheckEntity(pCtx, pParams[1]);
            size_t written = 0;
            if (ent)
            {
                const char* name = ent->m_pEntity->m_name.String();
                pCtx->StringToLocalUTF8(pParams[2], pParams[3], name ? name : "", &written);
            }
            return static_cast<cell_t>(written);
        }

        // ---- CBaseEntity and below ----------------------------------------------

        bool ReadVector(IPluginContext* pCtx, cell_t iAddr, Vector& vecOut)
        {
            cell_t* v;
            pCtx->LocalToPhysAddr(iAddr, &v);
            if (v == pCtx->GetNullRef(SP_NULL_VECTOR))
                return false;
            vecOut = Vector(sp_ctof(v[0]), sp_ctof(v[1]), sp_ctof(v[2]));
            return true;
        }

        void WriteVector(IPluginContext* pCtx, cell_t iAddr, float x, float y, float z)
        {
            cell_t* out;
            pCtx->LocalToPhysAddr(iAddr, &out);
            out[0] = sp_ftoc(x);
            out[1] = sp_ftoc(y);
            out[2] = sp_ftoc(z);
        }

        cell_t N_BaseFromIndex(IPluginContext*, const cell_t* pParams)
        {
            if (pParams[1] < 0 || pParams[1] >= MAX_TOTAL_ENTITIES)
                return -1;
            return EntityCell(CBaseEntity::FromIndex<CEntityInstance>(pParams[1]));
        }

        cell_t N_BaseCreateEntityByName(IPluginContext* pCtx, const cell_t* pParams)
        {
            return EntityCell(CBaseEntity::CreateEntityByName(LocalString(pCtx, pParams[1])));
        }

        // AcceptInput(input, activator = NULL_ENTITY, caller = NULL_ENTITY, value = "", chain)
        cell_t N_BaseAcceptInput(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            bool ok1, ok2;
            CEntityInstance* activator = OptionalEntity(pCtx, pParams[3], &ok1);
            CEntityInstance* caller = OptionalEntity(pCtx, pParams[4], &ok2);
            if (ent && ok1 && ok2)
                ent->AcceptInput(LocalString(pCtx, pParams[2]), activator, caller, LocalString(pCtx, pParams[5]), ChainArg(pParams, 6));
            return 0;
        }

        // AddEntityIOEvent(input, activator, caller, value, delay, chain)
        cell_t N_BaseAddEntityIOEvent(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            bool ok1, ok2;
            CEntityInstance* activator = OptionalEntity(pCtx, pParams[3], &ok1);
            CEntityInstance* caller = OptionalEntity(pCtx, pParams[4], &ok2);
            if (ent && ok1 && ok2)
                ent->AddEntityIOEvent(LocalString(pCtx, pParams[2]), activator, caller, LocalString(pCtx, pParams[5]), sp_ctof(pParams[6]), ChainArg(pParams, 7));
            return 0;
        }

        cell_t N_BaseGetAbsOrigin(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]))
            {
                const Vector v = ent->GetAbsOrigin();
                WriteVector(pCtx, pParams[2], v.x, v.y, v.z);
            }
            return 0;
        }

        // DispatchSpawn(StringMap keyValues = null, chain): the map's entries become the spawn keyvalues.
        cell_t N_BaseDispatchSpawn(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            if (!ent)
                return 0;
            CEntityKeyValues* keyValues = nullptr;
            if (pParams[0] >= 2 && pParams[2] != 0)
            {
                std::vector<std::pair<std::string, std::string>> entries;
                if (!StringMapStrings(pCtx, pParams[2], entries))
                    return 0;
                // The entity takes the keyvalues over; it releases them.
                keyValues = new CEntityKeyValues();
                for (const auto& [key, value] : entries)
                    keyValues->SetString(key.c_str(), value.c_str());
            }
            ent->DispatchSpawn(keyValues, ChainArg(pParams, 3));
            return 0;
        }

        // Teleport(position = NULL_VECTOR, angles = NULL_VECTOR, velocity = NULL_VECTOR, chain)
        cell_t N_BaseTeleport(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            if (!ent)
                return 0;
            Vector pos, ang, vel;
            const bool hasPos = ReadVector(pCtx, pParams[2], pos);
            const bool hasAng = ReadVector(pCtx, pParams[3], ang);
            const bool hasVel = ReadVector(pCtx, pParams[4], vel);
            const QAngle angles(ang.x, ang.y, ang.z);
            ent->Teleport(hasPos ? &pos : nullptr, hasAng ? &angles : nullptr, hasVel ? &vel : nullptr, ChainArg(pParams, 5));
            return 0;
        }

        cell_t N_BaseRemove(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]))
                ent->Remove(ChainArg(pParams, 2));
            return 0;
        }

        // GetAngRotation / GetAbsRotation / GetAbsVelocity (float[3])
        template <typename V, V (CBaseEntity::*GET)()>
        cell_t N_BaseGetVector(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]))
            {
                const V v = (ent->*GET)();
                WriteVector(pCtx, pParams[2], v.x, v.y, v.z);
            }
            return 0;
        }

        // SetAbsOrigin / SetAbsRotation / SetAngRotation / SetAbsVelocity / SetBaseVelocity (const float[3])
        template <typename V, void (CBaseEntity::*SET)(V)>
        cell_t N_BaseSetVector(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            Vector v;
            if (ent && ReadVector(pCtx, pParams[2], v))
                (ent->*SET)(V(v.x, v.y, v.z));
            return 0;
        }

        cell_t N_BaseGetVData(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            return ent ? SchemaObjectForPointer(ent->GetVData()) : 0;
        }

        cell_t N_BaseSetMoveType(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]))
                ent->SetMoveType(static_cast<MoveType_t>(pParams[2]));
            return 0;
        }

        cell_t N_BaseGetCollisionGroup(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            return ent ? ent->GetCollisionGroup() : 0;
        }

        cell_t N_BaseSetCollisionGroup(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]))
                ent->SetCollisionGroup(static_cast<uint8>(pParams[2]));
            return 0;
        }

        cell_t N_BaseCollisionRulesChanged(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]))
                ent->CollisionRulesChanged();
            return 0;
        }

        // DispatchParticleEffect(particle, attachType, attachmentPoint, resetAll, const int recipients[2], chain)
        cell_t N_BaseDispatchParticleEffect(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            if (!ent)
                return 0;
            cell_t* mask;
            pCtx->LocalToPhysAddr(pParams[6], &mask);
            const uint64_t recipients = static_cast<uint32_t>(mask[0]) | (static_cast<uint64_t>(static_cast<uint32_t>(mask[1])) << 32);
            // Everybody is C++'s default: no filter.
            CRecipientFilter filter;
            filter.MakeReliable();
            filter.AddPlayersFromBitMask(PlayerBitVecFromMask(recipients));
            ent->DispatchParticleEffect(LocalString(pCtx, pParams[2]), static_cast<ParticleAttachment_t>(pParams[3]), static_cast<uint8>(pParams[4]),
                                        pParams[5] != 0, recipients == ~0ull ? nullptr : &filter, ChainArg(pParams, 7));
            return 0;
        }

        cell_t N_BaseGetIndex(IPluginContext*, const cell_t* pParams)
        {
            return EntityCellIndex(pParams[1]);
        }

        cell_t N_BaseIsPlayerController(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            return ent ? EntityCell(ent->IsPlayerController()) : -1;
        }

        cell_t N_BaseIsPlayerPawn(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            return ent ? EntityCell(ent->IsPlayerPawn()) : -1;
        }

        cell_t N_BaseGetTeam(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            return ent ? static_cast<cell_t>(ent->GetTeam()) : CS_TEAM_NONE;
        }

        cell_t N_BaseIsAlive(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            return ent && ent->IsAlive();
        }

        cell_t N_BaseAddFlags(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]))
                ent->AddFlags(static_cast<uint32_t>(pParams[2]));
            return 0;
        }

        cell_t N_BaseClearFlags(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]))
                ent->ClearFlags(static_cast<uint32_t>(pParams[2]));
            return 0;
        }

        cell_t N_BaseHasFlags(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseEntity* ent = As<CBaseEntity>(pCtx, pParams[1]);
            return ent && ent->HasFlags(static_cast<uint32_t>(pParams[2]));
        }

        cell_t N_ModelGetModelName(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBaseModelEntity* ent = As<CBaseModelEntity>(pCtx, pParams[1]);
            size_t written = 0;
            if (ent)
            {
                const char* model = ent->GetModelName().String();
                pCtx->StringToLocalUTF8(pParams[2], pParams[3], model ? model : "", &written);
            }
            return static_cast<cell_t>(written);
        }

        cell_t N_ModelGetEyePosition(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBaseModelEntity* ent = As<CBaseModelEntity>(pCtx, pParams[1]))
            {
                const Vector v = ent->GetEyePosition();
                WriteVector(pCtx, pParams[2], v.x, v.y, v.z);
            }
            return 0;
        }

        cell_t N_ModelSetModel(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBaseModelEntity* ent = As<CBaseModelEntity>(pCtx, pParams[1]))
                ent->SetModel(LocalString(pCtx, pParams[2]), ChainArg(pParams, 3));
            return 0;
        }

        cell_t N_ModelSetBodyGroupByName(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBaseModelEntity* ent = As<CBaseModelEntity>(pCtx, pParams[1]))
                ent->SetBodyGroupByName(LocalString(pCtx, pParams[2]), pParams[3]);
            return 0;
        }

        // ---- controllers ----------------------------------------------------------

        cell_t N_PCSetPawn(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]);
            CBasePlayerPawn* pawn = As<CBasePlayerPawn>(pCtx, pParams[2]);
            if (pc && pawn)
                pc->SetPawn(pawn, ChainArg(pParams, 3));
            return 0;
        }

        cell_t N_PCGetPawn(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]);
            return pc ? EntityCell(pc->GetPawn()) : -1;
        }

        template <void (CBasePlayerController::*Print)(const char*)>
        cell_t N_PCPrint(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]))
                (pc->*Print)(LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_PCIsBot(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]);
            return pc && pc->IsBot();
        }

        cell_t N_PCDisconnect(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]))
            {
                const char* reason = LocalString(pCtx, pParams[3]);
                pc->Disconnect(static_cast<ENetworkDisconnectionReason>(pParams[2]), *reason ? reason : nullptr);
            }
            return 0;
        }

        cell_t N_PCExecuteClientCommand(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]))
                pc->ExecuteClientCommand(LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_PCExecuteClientCommandFromServer(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]))
                pc->ExecuteClientCommandFromServer(LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_PCGetPlayerSlot(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]);
            return pc ? pc->GetPlayerSlot().Get() : -1;
        }

        cell_t N_PCGetUserID(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]);
            return pc ? pc->GetUserID() : -1;
        }

        cell_t N_PCGetSteamID(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]))
                pCtx->StringToLocalUTF8(pParams[2], pParams[3], std::to_string(pc->GetSteamID()).c_str(), nullptr);
            return 0;
        }

        cell_t N_PCGetPlayerName(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]);
            size_t written = 0;
            if (pc)
                pCtx->StringToLocalUTF8(pParams[2], pParams[3], pc->GetPlayerName(), &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_PCGetIpAddress(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]))
                pCtx->StringToLocalUTF8(pParams[2], pParams[3], pc->GetIpAddress().Get(), nullptr);
            return 0;
        }

        cell_t N_PCReplicateConVar(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]))
                pc->ReplicateConVar(LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]));
            return 0;
        }

        cell_t N_CSFromSlot(IPluginContext*, const cell_t* pParams)
        {
            if (pParams[1] < 0 || pParams[1] >= shared::MaxClients())
                return -1;
            return EntityCell(CCSPlayerController::FromSlot(pParams[1]));
        }

        cell_t N_CSPrintToCenterHtml(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[1]))
                pc->PrintToCenterHtml(LocalString(pCtx, pParams[2]), pParams[3], pParams[4] != 0);
            return 0;
        }

        cell_t N_CSFromPawn(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerPawn* pawn = As<CCSPlayerPawn>(pCtx, pParams[1]);
            return pawn ? EntityCell(CCSPlayerController::FromPawn(pawn)) : -1;
        }

        cell_t N_CSFromUserId(IPluginContext*, const cell_t* pParams)
        {
            return EntityCell(CCSPlayerController::FromUserId(pParams[1]));
        }

        cell_t N_CSFromSteamId(IPluginContext* pCtx, const cell_t* pParams)
        {
            return EntityCell(CCSPlayerController::FromSteamId(static_cast<uint64>(std::strtoull(LocalString(pCtx, pParams[1]), nullptr, 10))));
        }

        // TakeDamage(attacker, damage, damageType, chain): C++ defaults to Bypass.
        cell_t N_CSTakeDamage(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[1]);
            bool ok;
            auto* attacker = static_cast<CCSPlayerController*>(OptionalEntity(pCtx, pParams[2], &ok));
            if (pc && ok)
                pc->TakeDamage(attacker, pParams[3], static_cast<DamageTypes_t>(pParams[4]), ChainArg(pParams, 5, HookChain::Bypass));
            return 0;
        }

        cell_t N_CSRespawn(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[1]))
                pc->Respawn(ChainArg(pParams, 2));
            return 0;
        }

        cell_t N_CSSwitchTeam(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[1]))
                pc->SwitchTeam(pParams[2], ChainArg(pParams, 3));
            return 0;
        }

        cell_t N_CSChangeTeam(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[1]))
                pc->ChangeTeam(pParams[2], ChainArg(pParams, 3));
            return 0;
        }

        cell_t N_CSGetPlayerPawn(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[1]);
            return pc ? EntityCell(pc->GetPlayerPawn()) : -1;
        }

        cell_t N_CSGetObserverPawn(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[1]);
            return pc ? EntityCell(pc->GetObserverPawn()) : -1;
        }

        cell_t N_PCSetPlayerName(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]))
                pc->SetPlayerName(LocalString(pCtx, pParams[2]));
            return 0;
        }

        cell_t N_PCIsConnected(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]);
            return pc && pc->IsConnected();
        }

        cell_t N_PCGetPawnState(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]);
            return static_cast<cell_t>(pc ? pc->GetPawnState() : CSPlayerState::STATE_WELCOME);
        }

        cell_t N_PCGetObserverTarget(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]);
            return pc ? EntityCell(pc->GetObserverTarget()) : -1;
        }

        cell_t N_CSGetPlayerPawnState(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[1]);
            return static_cast<cell_t>(pc ? pc->GetPlayerPawnState() : CSPlayerState::STATE_WELCOME);
        }

        template <int (CCSPlayerController::*Get)()>
        cell_t N_CSGetInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[1]);
            return pc ? (pc->*Get)() : 0;
        }

        template <void (CCSPlayerController::*Set)(int)>
        cell_t N_CSSetInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[1]))
                (pc->*Set)(pParams[2]);
            return 0;
        }

        cell_t N_CSSetArmor(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[1]))
                pc->SetArmor(pParams[2], pParams[0] >= 3 && pParams[3]);
            return 0;
        }

        cell_t N_LegacyJumpGetMovementServices(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerLegacyJump* jump = ObjectOf<CCSPlayerLegacyJump>(pCtx, pParams[1]);
            return jump ? SchemaObjectForPointer(jump->GetMovementServices()) : 0;
        }

        cell_t N_WorldTextSetMessage(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CPointWorldText* text = As<CPointWorldText>(pCtx, pParams[1]))
                text->SetMessage(LocalString(pCtx, pParams[2]));
            return 0;
        }

        // ---- pawns ----------------------------------------------------------------

        cell_t N_PawnCommitSuicide(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CBasePlayerPawn* pawn = As<CBasePlayerPawn>(pCtx, pParams[1]))
                pawn->CommitSuicide(pParams[2] != 0, pParams[3] != 0, ChainArg(pParams, 4));
            return 0;
        }

        cell_t N_PawnSnapViewAngles(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerPawn* pawn = As<CBasePlayerPawn>(pCtx, pParams[1]);
            Vector v;
            if (pawn && ReadVector(pCtx, pParams[2], v))
                pawn->SnapViewAngles(QAngle(v.x, v.y, v.z), ChainArg(pParams, 3));
            return 0;
        }

        cell_t N_PawnGetController(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerPawn* pawn = As<CBasePlayerPawn>(pCtx, pParams[1]);
            return pawn ? EntityCell(pawn->GetController()) : -1;
        }

        cell_t N_PawnGetDefaultController(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerPawn* pawn = As<CBasePlayerPawn>(pCtx, pParams[1]);
            return pawn ? EntityCell(pawn->GetDefaultController()) : -1;
        }

        cell_t N_CSPawnBaseGetOriginalController(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerPawnBase* pawn = As<CCSPlayerPawnBase>(pCtx, pParams[1]);
            return pawn ? EntityCell(pawn->GetOriginalController()) : -1;
        }

        cell_t N_CSPawnBaseCanMove(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSPlayerPawnBase* pawn = As<CCSPlayerPawnBase>(pCtx, pParams[1]);
            return pawn && pawn->CanMove();
        }

        cell_t N_CSPawnPostThink(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSPlayerPawn* pawn = As<CCSPlayerPawn>(pCtx, pParams[1]))
                pawn->PostThink(ChainArg(pParams, 2));
            return 0;
        }

        cell_t N_CSPawnGetEyeAngles(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSPlayerPawn* pawn = As<CCSPlayerPawn>(pCtx, pParams[1]))
            {
                const QAngle a = pawn->GetEyeAngles();
                WriteVector(pCtx, pParams[2], a.x, a.y, a.z);
            }
            return 0;
        }

        // ---- services and game rules (SchemaObjects) --------------------------------

        cell_t N_ItemsDropActive(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayer_ItemServices* items = ObjectOf<CPlayer_ItemServices>(pCtx, pParams[1]);
            CBasePlayerWeapon* weapon = As<CBasePlayerWeapon>(pCtx, pParams[2]);
            if (items && weapon)
                items->DropActivePlayerWeapon(weapon, ChainArg(pParams, 3));
            return 0;
        }

        cell_t N_ItemsRemoveWeapons(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CPlayer_ItemServices* items = ObjectOf<CPlayer_ItemServices>(pCtx, pParams[1]))
                items->RemoveWeapons(pParams[2] != 0, ChainArg(pParams, 3));
            return 0;
        }

        cell_t N_ItemsGiveNamedItem(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayer_ItemServices* items = ObjectOf<CPlayer_ItemServices>(pCtx, pParams[1]);
            return items ? EntityCell(items->GiveNamedItem(LocalString(pCtx, pParams[2]), ChainArg(pParams, 3))) : -1;
        }

        cell_t N_WeaponsCanUse(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayer_WeaponServices* ws = ObjectOf<CPlayer_WeaponServices>(pCtx, pParams[1]);
            CBasePlayerWeapon* weapon = As<CBasePlayerWeapon>(pCtx, pParams[2]);
            return ws && weapon && ws->CanUse(weapon);
        }

        cell_t N_WeaponsDropWeapon(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayer_WeaponServices* ws = ObjectOf<CPlayer_WeaponServices>(pCtx, pParams[1]);
            CBasePlayerWeapon* weapon = As<CBasePlayerWeapon>(pCtx, pParams[2]);
            if (!ws || !weapon)
                return 0;
            Vector target, velocity;
            const bool hasTarget = ReadVector(pCtx, pParams[3], target);
            const bool hasVelocity = ReadVector(pCtx, pParams[4], velocity);
            ws->DropWeapon(weapon, hasTarget ? &target : nullptr, hasVelocity ? &velocity : nullptr, ChainArg(pParams, 5));
            return 0;
        }

        cell_t N_WeaponsBumpWeapon(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayer_WeaponServices* ws = ObjectOf<CPlayer_WeaponServices>(pCtx, pParams[1]);
            CBasePlayerWeapon* weapon = As<CBasePlayerWeapon>(pCtx, pParams[2]);
            return ws && weapon ? ws->BumpWeapon(weapon, ChainArg(pParams, 3)) : 0;
        }

        cell_t N_WeaponsSelectItem(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayer_WeaponServices* ws = ObjectOf<CPlayer_WeaponServices>(pCtx, pParams[1]);
            CBasePlayerWeapon* weapon = As<CBasePlayerWeapon>(pCtx, pParams[2]);
            if (ws && weapon)
                ws->SelectItem(weapon, 0, ChainArg(pParams, 3));
            return 0;
        }

        cell_t N_WeaponsDestroy(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayer_WeaponServices* ws = ObjectOf<CPlayer_WeaponServices>(pCtx, pParams[1]);
            CBasePlayerWeapon* weapon = As<CBasePlayerWeapon>(pCtx, pParams[2]);
            if (ws && weapon)
                ws->Destroy(weapon, ChainArg(pParams, 3));
            return 0;
        }

        cell_t N_WeaponGetWeaponVData(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerWeapon* weapon = As<CBasePlayerWeapon>(pCtx, pParams[1]);
            return weapon ? SchemaObjectForPointer(weapon->GetWeaponVData()) : 0;
        }

        cell_t N_WeaponGetWeaponClassname(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerWeapon* weapon = As<CBasePlayerWeapon>(pCtx, pParams[1]);
            const char* name = weapon ? weapon->GetWeaponClassname() : nullptr;
            size_t written = 0;
            pCtx->StringToLocalUTF8(pParams[2], pParams[3], name ? name : "", &written);
            return static_cast<cell_t>(written);
        }

        cell_t N_WeaponVDataFromKey(IPluginContext* pCtx, const cell_t* pParams)
        {
            return SchemaObjectForPointer(CCSWeaponBaseVData::FromKey(LocalString(pCtx, pParams[1]), pParams[2]));
        }

        cell_t N_PawnComponentGetPlayerPawn(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayerPawnComponent* c = ObjectOf<CPlayerPawnComponent>(pCtx, pParams[1]);
            return c ? EntityCell(c->GetPlayerPawn()) : -1;
        }

        cell_t N_ControllerComponentGetPlayerController(IPluginContext* pCtx, const cell_t* pParams)
        {
            CPlayerControllerComponent* c = ObjectOf<CPlayerControllerComponent>(pCtx, pParams[1]);
            return c ? EntityCell(c->GetPlayerController()) : -1;
        }

        template <void (CAttributeList::*SET)(const char*, float, HookChain)>
        cell_t N_AttributesSet(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CAttributeList* list = ObjectOf<CAttributeList>(pCtx, pParams[1]))
                (list->*SET)(LocalString(pCtx, pParams[2]), sp_ctof(pParams[3]), ChainArg(pParams, 4));
            return 0;
        }

        cell_t N_SceneNodeGetSkeletonInstance(IPluginContext* pCtx, const cell_t* pParams)
        {
            CGameSceneNode* node = ObjectOf<CGameSceneNode>(pCtx, pParams[1]);
            return node ? SchemaObjectForPointer(node->GetSkeletonInstance()) : 0;
        }

        // EmitGrenade(position, angles, velocity, owner, itemDefIndex, chain), static on each projectile class.
        template <typename T>
        cell_t N_EmitGrenade(IPluginContext* pCtx, const cell_t* pParams)
        {
            Vector pos, ang, vel;
            ReadVector(pCtx, pParams[1], pos);
            ReadVector(pCtx, pParams[2], ang);
            ReadVector(pCtx, pParams[3], vel);
            bool ok;
            auto* owner = static_cast<CBaseEntity*>(OptionalEntity(pCtx, pParams[4], &ok));
            if (!ok)
                return -1;
            return EntityCell(T::EmitGrenade(pos, QAngle(ang.x, ang.y, ang.z), vel, owner, static_cast<uint32_t>(pParams[5]), ChainArg(pParams, 6)));
        }

        // CSmokeGrenadeProjectile.EmitGrenade(position, angles, velocity, team, owner, itemDefIndex, chain)
        cell_t N_EmitSmokeGrenade(IPluginContext* pCtx, const cell_t* pParams)
        {
            Vector pos, ang, vel;
            ReadVector(pCtx, pParams[1], pos);
            ReadVector(pCtx, pParams[2], ang);
            ReadVector(pCtx, pParams[3], vel);
            bool ok;
            auto* owner = static_cast<CBaseEntity*>(OptionalEntity(pCtx, pParams[5], &ok));
            if (!ok)
                return -1;
            return EntityCell(CSmokeGrenadeProjectile::EmitGrenade(pos, QAngle(ang.x, ang.y, ang.z), vel, pParams[4], owner,
                                                                static_cast<uint32_t>(pParams[6]), ChainArg(pParams, 7)));
        }

        cell_t N_RulesTerminateRound(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSGameRules* rules = ObjectOf<CCSGameRules>(pCtx, pParams[1]))
                rules->TerminateRound(sp_ctof(pParams[2]), pParams[3], static_cast<uint32>(pParams[4]), ChainArg(pParams, 5, HookChain::Bypass));
            return 0;
        }

        cell_t N_RulesGoToIntermission(IPluginContext* pCtx, const cell_t* pParams)
        {
            if (CCSGameRules* rules = ObjectOf<CCSGameRules>(pCtx, pParams[1]))
                rules->GoToIntermission(pParams[2] != 0, ChainArg(pParams, 3));
            return 0;
        }

        cell_t N_RulesFindPickerEntity(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSGameRules* rules = ObjectOf<CCSGameRules>(pCtx, pParams[1]);
            CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[2]);
            return rules && pc ? EntityCell(rules->FindPickerEntity(pc)) : -1;
        }

        cell_t N_RulesGetClientAimTarget(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSGameRules* rules = ObjectOf<CCSGameRules>(pCtx, pParams[1]);
            CCSPlayerController* pc = As<CCSPlayerController>(pCtx, pParams[2]);
            return rules && pc ? EntityCell(rules->GetClientAimTarget(pc)) : -1;
        }

        // ---- CCSCustomHudLayout ---------------------------------------------------

        // The optional controller argument: NULL_ENTITY for every player.
        bool HudController(IPluginContext* pCtx, cell_t iIndex, CCSPlayerController** ppOut)
        {
            bool ok;
            *ppOut = static_cast<CCSPlayerController*>(OptionalEntity(pCtx, iIndex, &ok));
            return ok;
        }

        cell_t N_HudCreate(IPluginContext* pCtx, const cell_t* pParams)
        {
            const char* target = LocalString(pCtx, pParams[2]);
            return EntityCell(CCSCustomHudLayout::Create(LocalString(pCtx, pParams[1]), *target ? target : nullptr));
        }

        cell_t N_HudGetLayoutState(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSCustomHudLayout* hud = As<CCSCustomHudLayout>(pCtx, pParams[1]);
            CCSPlayerController* pc;
            if (!hud || !HudController(pCtx, pParams[2], &pc))
                return 0;
            return SchemaObjectForPointer(&hud->GetLayoutState(pc));
        }

        cell_t N_HudSetHasClass(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSCustomHudLayout* hud = As<CCSCustomHudLayout>(pCtx, pParams[1]);
            CCSPlayerController* pc;
            if (hud && HudController(pCtx, pParams[5], &pc))
                hud->SetHasClass(LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]), pParams[4] != 0, pc);
            return 0;
        }

        cell_t N_HudSetDialogVariableString(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSCustomHudLayout* hud = As<CCSCustomHudLayout>(pCtx, pParams[1]);
            CCSPlayerController* pc;
            if (hud && HudController(pCtx, pParams[5], &pc))
                hud->SetDialogVariableString(LocalString(pCtx, pParams[2]), LocalString(pCtx, pParams[3]), LocalString(pCtx, pParams[4]), pc);
            return 0;
        }

        cell_t N_HudSetInputCaptureEnabled(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSCustomHudLayout* hud = As<CCSCustomHudLayout>(pCtx, pParams[1]);
            CCSPlayerController* pc;
            if (hud && HudController(pCtx, pParams[3], &pc))
                hud->SetInputCaptureEnabled(pParams[2] != 0, pc);
            return 0;
        }

        cell_t N_HudIsInputCaptureEnabled(IPluginContext* pCtx, const cell_t* pParams)
        {
            CCSCustomHudLayout* hud = As<CCSCustomHudLayout>(pCtx, pParams[1]);
            CCSPlayerController* pc;
            return hud && HudController(pCtx, pParams[2], &pc) && hud->IsInputCaptureEnabled(pc);
        }

        // ---- Source2ModEntities ---------------------------------------------------

        cell_t N_EntsGetGameRules(IPluginContext*, const cell_t*)
        {
            if (!entities::entitiesManager.GetGameRules())
                return 0;
            return RefFor(Root::GameRules, CEntityHandle(), nullptr, {});
        }

        cell_t N_EntsFindPickerEntity(IPluginContext* pCtx, const cell_t* pParams)
        {
            CBasePlayerController* pc = As<CBasePlayerController>(pCtx, pParams[1]);
            return pc ? EntityCell(entities::entitiesManager.FindPickerEntity(pc)) : -1;
        }

        cell_t N_EntsFindEntityByClassname(IPluginContext* pCtx, const cell_t* pParams)
        {
            bool ok;
            CEntityInstance* start = OptionalEntity(pCtx, pParams[1], &ok);
            return ok ? EntityCell(entities::entitiesManager.FindEntityByClassname(start, LocalString(pCtx, pParams[2]))) : -1;
        }

        // FindEntityByName(start, name, searching = NULL_ENTITY, activator = NULL_ENTITY, caller = NULL_ENTITY):
        // the last three resolve "!self", "!activator", "!caller", "!player".
        cell_t N_EntsFindEntityByName(IPluginContext* pCtx, const cell_t* pParams)
        {
            bool ok[4] = { true, true, true, true };
            CEntityInstance* args[4] = {};
            for (int i = 0; i < 4; i++)
            {
                const int p = i == 0 ? 1 : i + 2;
                if (p <= pParams[0])
                    args[i] = OptionalEntity(pCtx, pParams[p], &ok[i]);
            }
            if (!ok[0] || !ok[1] || !ok[2] || !ok[3])
                return -1;
            return EntityCell(entities::entitiesManager.FindEntityByName(args[0], LocalString(pCtx, pParams[2]), args[1], args[2], args[3]));
        }

        cell_t N_EntsCreateEntityByName(IPluginContext* pCtx, const cell_t* pParams)
        {
            return EntityCell(entities::entitiesManager.CreateEntityByName(LocalString(pCtx, pParams[1])));
        }

        // SpawnEntityByClassname(className, StringMap keyValues = null, origin = NULL_VECTOR, angles = NULL_VECTOR)
        cell_t N_EntsSpawnEntityByClassname(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::vector<std::pair<std::string, std::string>> entries;
            if (pParams[0] >= 2 && pParams[2] != 0 && !StringMapStrings(pCtx, pParams[2], entries))
                return 0;

            Vector origin, ang;
            const bool hasOrigin = pParams[0] >= 3 && ReadVector(pCtx, pParams[3], origin);
            const bool hasAngles = pParams[0] >= 4 && ReadVector(pCtx, pParams[4], ang);
            const QAngle angles(ang.x, ang.y, ang.z);

            const char* className = LocalString(pCtx, pParams[1]);
            CEntityKeyValues* keyValues = entities::entitiesManager.CreateEntityKeyValues(className, hasOrigin ? &origin : nullptr, hasAngles ? &angles : nullptr);
            if (!keyValues)
                return EntityCell(nullptr);

            // The spawn takes the keyvalues over; it releases them.
            for (const auto& [key, value] : entries)
                keyValues->SetString(key.c_str(), value.c_str());
            return EntityCell(entities::entitiesManager.SpawnEntityByClassname(className, keyValues));
        }

        // AcceptInput(target, input, activator, caller, value)
        cell_t N_EntsAcceptInput(IPluginContext* pCtx, const cell_t* pParams)
        {
            CEntityInstance* target = CheckEntity(pCtx, pParams[1]);
            bool ok1, ok2;
            CEntityInstance* activator = OptionalEntity(pCtx, pParams[3], &ok1);
            CEntityInstance* caller = OptionalEntity(pCtx, pParams[4], &ok2);
            if (target && ok1 && ok2)
                entities::entitiesManager.AcceptInput(target, LocalString(pCtx, pParams[2]), activator, caller, LocalString(pCtx, pParams[5]));
            return 0;
        }

        // Typed AcceptInput: the value goes to the input as that type (a variant_t of FIELD_INT32,
        // FIELD_FLOAT32, ...), not as a string the input parses. Params: target, input, value..., activator, caller.
        template <typename Make>
        cell_t TypedAcceptInput(IPluginContext* pCtx, const cell_t* pParams, int iEntityParams, Make make)
        {
            CEntityInstance* target = CheckEntity(pCtx, pParams[1]);
            bool ok1, ok2;
            CEntityInstance* activator = OptionalEntity(pCtx, pParams[iEntityParams], &ok1);
            CEntityInstance* caller = OptionalEntity(pCtx, pParams[iEntityParams + 1], &ok2);
            if (!target || !ok1 || !ok2)
                return 0;
            const variant_t value = make();
            return addresses::source2modAddresses.CEntityInstance_AcceptInput()(target, LocalString(pCtx, pParams[2]), activator, caller, value);
        }

        // (target, input, int value, activator, caller)
        cell_t N_EntsAcceptInputInt(IPluginContext* pCtx, const cell_t* pParams)
        {
            return TypedAcceptInput(pCtx, pParams, 4, [&] { return variant_t(static_cast<int32>(pParams[3])); });
        }

        // (target, input, float value, activator, caller)
        cell_t N_EntsAcceptInputFloat(IPluginContext* pCtx, const cell_t* pParams)
        {
            return TypedAcceptInput(pCtx, pParams, 4, [&] { return variant_t(static_cast<float32>(sp_ctof(pParams[3]))); });
        }

        // (target, input, bool value, activator, caller)
        cell_t N_EntsAcceptInputBool(IPluginContext* pCtx, const cell_t* pParams)
        {
            return TypedAcceptInput(pCtx, pParams, 4, [&] { return variant_t(pParams[3] != 0); });
        }

        // (target, input, const float value[3], activator, caller)
        cell_t N_EntsAcceptInputVector(IPluginContext* pCtx, const cell_t* pParams)
        {
            cell_t* v = nullptr;
            pCtx->LocalToPhysAddr(pParams[3], &v);
            const Vector vec = v ? Vector(sp_ctof(v[0]), sp_ctof(v[1]), sp_ctof(v[2])) : Vector(0, 0, 0);
            return TypedAcceptInput(pCtx, pParams, 4, [&] { return variant_t(vec, true); });
        }

        // (target, input, int r, int g, int b, int a, activator, caller)
        cell_t N_EntsAcceptInputColor(IPluginContext* pCtx, const cell_t* pParams)
        {
            const Color color(pParams[3], pParams[4], pParams[5], pParams[6]);
            return TypedAcceptInput(pCtx, pParams, 7, [&] { return variant_t(color); });
        }

        cell_t N_EntsAddEntityIOEvent(IPluginContext* pCtx, const cell_t* pParams)
        {
            CEntityInstance* target = CheckEntity(pCtx, pParams[1]);
            bool ok1, ok2;
            CEntityInstance* activator = OptionalEntity(pCtx, pParams[3], &ok1);
            CEntityInstance* caller = OptionalEntity(pCtx, pParams[4], &ok2);
            if (target && ok1 && ok2)
                entities::entitiesManager.AddEntityIOEvent(target, LocalString(pCtx, pParams[2]), activator, caller,
                                                           LocalString(pCtx, pParams[5]), sp_ctof(pParams[6]));
            return 0;
        }

        PluginId CallerId(IPluginContext* pCtx)
        {
            ScriptPlugin* plugin = ScriptPlugin::FromContext(pCtx);
            return plugin ? plugin->Id() : 0;
        }

        // A script's entity listener: four optional functions.
        class ScriptEntityListener final : public IEntityListener
        {
        public:
            PluginId owner = 0;
            IPluginFunction* created = nullptr;
            IPluginFunction* spawned = nullptr;
            IPluginFunction* deleted = nullptr;
            IPluginFunction* parentChanged = nullptr;
            CEntityHandle only;     // for one entity; invalid for every one

            void OnEntityCreated(CEntityInstance* e) override { Fire(created, e); }
            void OnEntitySpawned(CEntityInstance* e) override { Fire(spawned, e); }
            void OnEntityDeleted(CEntityInstance* e) override { Fire(deleted, e); }
            void OnEntityParentChanged(CEntityInstance* e, CEntityInstance* pParent) override
            {
                if (!parentChanged)
                    return;
                sp::CallArgs args;
                args.PushCell(EntityCell(e));
                args.PushCell(EntityCell(pParent));
                Invoke(parentChanged, args);
            }

        private:
            static void Fire(IPluginFunction* pFn, CEntityInstance* e)
            {
                if (!pFn)
                    return;
                sp::CallArgs args;
                args.PushCell(EntityCell(e));
                Invoke(pFn, args);
            }
        };

        class ScriptOutputListener final : public IEntityOutputListener
        {
        public:
            PluginId owner = 0;
            IPluginFunction* fn = nullptr;
            CEntityHandle only;

            Action OnEntityOutput(CEntityInstance* pCaller, const char* pszOutput, CEntityInstance* pActivator, float flDelay, bool bPost) override
            {
                sp::CallArgs args;
                args.PushCell(EntityCell(pCaller));
                args.PushString(pszOutput ? pszOutput : "");
                args.PushCell(EntityCell(pActivator));
                args.PushFloat(flDelay);
                args.PushCell(bPost ? 1 : 0);
                cell_t res = 0;
                Invoke(fn, args, &res);
                return static_cast<Action>(std::clamp<cell_t>(res, 0, 2));
            }
        };

        cell_t g_nextListenerId = 1;
        std::map<cell_t, std::unique_ptr<ScriptEntityListener>> g_entityListeners;
        std::map<cell_t, std::unique_ptr<ScriptOutputListener>> g_outputListeners;

        IPluginFunction* OptionalFunction(IPluginContext* pCtx, cell_t iId)
        {
            return iId == 0 || iId == -1 ? nullptr : pCtx->GetFunctionById(static_cast<funcid_t>(iId));
        }

        // A listener for one entity is dropped by the core with the entity;
        // the script's object goes on the next add, once the handle no longer
        // resolves. Never during a dispatch of its own: the core skips a
        // dropped entry without touching the listener.
        template <typename MAP>
        void SweepGone(MAP& map)
        {
            std::erase_if(map, [](const auto& e) { return e.second->only.IsValid() && !e.second->only.Get(); });
        }

        // AddEntityListener(created, spawned, deleted, parentChanged, designerName, entity)
        cell_t N_EntsAddEntityListener(IPluginContext* pCtx, const cell_t* pParams)
        {
            bool ok;
            CEntityInstance* entity = OptionalEntity(pCtx, pParams[6], &ok);
            if (!ok)
                return 0;
            SweepGone(g_entityListeners);

            auto listener = std::make_unique<ScriptEntityListener>();
            listener->owner = CallerId(pCtx);
            listener->created = OptionalFunction(pCtx, pParams[1]);
            listener->spawned = OptionalFunction(pCtx, pParams[2]);
            listener->deleted = OptionalFunction(pCtx, pParams[3]);
            listener->parentChanged = OptionalFunction(pCtx, pParams[4]);
            if (entity)
                listener->only = entity->GetRefEHandle();
            const char* designer = LocalString(pCtx, pParams[5]);
            entities::entitiesManager.AddEntityListener(listener->owner, listener.get(), *designer ? designer : nullptr, entity);
            const cell_t id = g_nextListenerId++;
            g_entityListeners[id] = std::move(listener);
            return id;
        }

        cell_t N_EntsRemoveEntityListener(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto it = g_entityListeners.find(pParams[1]);
            if (it == g_entityListeners.end() || it->second->owner != CallerId(pCtx))
                return 0;
            entities::entitiesManager.RemoveEntityListener(it->second.get());
            g_entityListeners.erase(it);
            return 1;
        }

        // AddEntityOutputListener(callback, designerName, output, entity)
        cell_t N_EntsAddEntityOutputListener(IPluginContext* pCtx, const cell_t* pParams)
        {
            IPluginFunction* fn = pCtx->GetFunctionById(static_cast<funcid_t>(pParams[1]));
            if (!fn)
                return pCtx->ThrowNativeError("Invalid function id (%X)", pParams[1]);
            bool ok;
            CEntityInstance* entity = OptionalEntity(pCtx, pParams[4], &ok);
            if (!ok)
                return 0;
            SweepGone(g_outputListeners);

            auto listener = std::make_unique<ScriptOutputListener>();
            listener->owner = CallerId(pCtx);
            listener->fn = fn;
            if (entity)
                listener->only = entity->GetRefEHandle();
            const char* designer = LocalString(pCtx, pParams[2]);
            const char* output = LocalString(pCtx, pParams[3]);
            entities::entitiesManager.AddEntityOutputListener(listener->owner, listener.get(), *designer ? designer : nullptr,
                                                              *output ? output : nullptr, entity);
            const cell_t id = g_nextListenerId++;
            g_outputListeners[id] = std::move(listener);
            return id;
        }

        cell_t N_EntsRemoveEntityOutputListener(IPluginContext* pCtx, const cell_t* pParams)
        {
            auto it = g_outputListeners.find(pParams[1]);
            if (it == g_outputListeners.end() || it->second->owner != CallerId(pCtx))
                return 0;
            entities::entitiesManager.RemoveEntityOutputListener(it->second.get());
            g_outputListeners.erase(it);
            return 1;
        }

        // FindAllEntitiesByDesignerName(name) -> ArrayList of entities (UTIL_FindAllEntitiesByDesignerName).
        cell_t N_EntsFindAllEntitiesByDesignerName(IPluginContext* pCtx, const cell_t* pParams)
        {
            std::vector<cell_t> found;
            for (CEntityInstance* e : UTIL_FindAllEntitiesByDesignerName<CEntityInstance>(LocalString(pCtx, pParams[1])))
                found.push_back(EntityCell(e));
            return NewCellList(found, CallerId(pCtx));
        }

        const sp_nativeinfo_t g_entityNatives[] = {
            // source2mod/schema.inc
            { "Source2ModSchema.GetInt", N_GetInt },
            { "Source2ModSchema.SetInt", Guarded<N_SetInt> },
            { "Source2ModSchema.GetInt64", N_GetInt64 },
            { "Source2ModSchema.SetInt64", Guarded<N_SetInt64> },
            { "Source2ModSchema.GetArraySize", N_GetArraySize },
            { "Source2ModSchema.GetArrayInt", N_GetArrayInt },
            { "Source2ModSchema.SetArrayInt", Guarded<N_SetArrayInt> },
            { "Source2ModSchema.GetArrayInt64", N_GetArrayInt64 },
            { "Source2ModSchema.SetArrayInt64", Guarded<N_SetArrayInt64> },
            { "Source2ModSchema.GetArrayFloat", N_GetArrayFloat },
            { "Source2ModSchema.SetArrayFloat", Guarded<N_SetArrayFloat> },
            { "Source2ModSchema.GetArrayVector", N_GetArrayVector },
            { "Source2ModSchema.SetArrayVector", Guarded<N_SetArrayVector> },
            { "Source2ModSchema.GetArrayHandle", N_GetArrayHandle },
            { "Source2ModSchema.SetArrayHandle", Guarded<N_SetArrayHandle> },
            { "Source2ModSchema.GetArrayString", N_GetArrayString },
            { "Source2ModSchema.GetFloat", N_GetFloat },
            { "Source2ModSchema.SetFloat", Guarded<N_SetFloat> },
            { "Source2ModSchema.GetBool", N_GetBool },
            { "Source2ModSchema.SetBool", Guarded<N_SetBool> },
            { "Source2ModSchema.GetHandle", N_GetHandle },
            { "Source2ModSchema.SetHandle", Guarded<N_SetHandle> },
            { "Source2ModSchema.GetEntityPointer", N_GetEntityPointer },
            { "Source2ModSchema.GetObject", N_GetObject },
            { "Source2ModSchema.GetVector", N_GetVector },
            { "Source2ModSchema.SetVector", Guarded<N_SetVector> },
            { "Source2ModSchema.GetColor", N_GetColor },
            { "Source2ModSchema.SetColor", Guarded<N_SetColor> },
            { "Source2ModSchema.GetString", N_GetString },
            { "Source2ModSchema.SetString", Guarded<N_SetString> },
            { "Source2ModSchema.GetOffset", N_GetOffset },
            { "Source2ModSchema.GetFloats", N_GetFloats },
            { "Source2ModSchema.SetFloats", N_SetFloats },
            { "Source2ModSchema.GetResourceName", N_GetResourceName },
            { "Source2ModSchema.GetClassFields", N_GetClassFields },
            { "Source2ModSchema.GetFieldTypeName", N_GetFieldTypeName },
            { "Source2ModSchema.GetBaseClassName", N_GetBaseClassName },
            { "Source2ModSchema.GetSubclassNames", N_GetSubclassNames },
            { "Source2ModSchema.StateChanged", N_StateChanged },
            { "Source2ModSchema.GetIntAt", N_GetIntAt },
            { "Source2ModSchema.SetIntAt", N_SetIntAt },
            { "Source2ModSchema.GetInt64At", N_GetInt64At },
            { "Source2ModSchema.SetInt64At", N_SetInt64At },
            { "Source2ModSchema.GetFloatAt", N_GetFloatAt },
            { "Source2ModSchema.SetFloatAt", N_SetFloatAt },
            { "Source2ModSchema.GetVectorAt", N_GetVectorAt },
            { "Source2ModSchema.SetVectorAt", N_SetVectorAt },
            { "Source2ModSchema.GetEntityAt", N_GetEntityAt },
            { "Source2ModSchema.SetEntityAt", N_SetEntityAt },
            { "Source2ModSchema.GetObjectAt", N_GetObjectAt },
            { "Source2ModSchema.GetEmbeddedAt", N_GetEmbeddedAt },
            { "Source2ModSchema.GetStringPointerAt", N_GetStringPointerAt },
            { "Source2ModSchema.SetObjectAt", N_SetObjectAt },
            { "Source2ModSchema.GetStringAt", N_GetStringAt },
            { "Source2ModSchema.SetStringAt", N_SetStringAt },
            { "Source2ModMemoryBlock.Source2ModMemoryBlock", N_BlockNew },
            { "Source2ModMemoryBlock.Size.get", N_BlockSize },
            { "Source2ModMemoryBlock.Fill", N_BlockFill },
            { "Source2ModMemoryBlock.CopyFrom", N_BlockCopyFrom },
            { "Source2ModMemoryBlock.CopyTo", N_BlockCopyTo },
            { "Source2ModMemoryBlock.Release", N_BlockRelease },
            { "Source2ModSchema.GetUtlVectorCount", N_GetUtlVectorCount },
            { "Source2ModSchema.GetUtlVectorElement", N_GetUtlVectorElement },
            { "CEntityInstance.IsValid", N_EntIsValid },
            { "CEntityInstance.GetClassname", N_EntGetClassname },
            { "CEntityInstance.GetName", N_EntGetName },
            { "CEntityInstance.GetEntityIndex", N_EntGetEntityIndex },
            // sdk/schema/classes/*.inc, from tools/sp_schemagen/methods.inc
            { "CBaseEntity.FromIndex", N_BaseFromIndex },
            { "CBaseEntity.CreateEntityByName", N_BaseCreateEntityByName },
            { "CBaseEntity.AcceptInput", N_BaseAcceptInput },
            { "CBaseEntity.GetAbsOrigin", N_BaseGetAbsOrigin },
            { "CBaseEntity.DispatchSpawn", N_BaseDispatchSpawn },
            { "CBaseEntity.Teleport", N_BaseTeleport },
            { "CBaseEntity.Remove", N_BaseRemove },
            { "CBaseEntity.GetIndex", N_BaseGetIndex },
            { "CBaseEntity.IsPlayerController", N_BaseIsPlayerController },
            { "CBaseEntity.IsPlayerPawn", N_BaseIsPlayerPawn },
            { "CBaseEntity.GetTeam", N_BaseGetTeam },
            { "CBaseEntity.IsAlive", N_BaseIsAlive },
            { "CBaseEntity.AddFlags", N_BaseAddFlags },
            { "CBaseEntity.ClearFlags", N_BaseClearFlags },
            { "CBaseEntity.HasFlags", N_BaseHasFlags },
            { "CBaseEntity.AddEntityIOEvent", N_BaseAddEntityIOEvent },
            { "CBaseEntity.GetAngRotation", N_BaseGetVector<QAngle, &CBaseEntity::GetAngRotation> },
            { "CBaseEntity.GetAbsRotation", N_BaseGetVector<QAngle, &CBaseEntity::GetAbsRotation> },
            { "CBaseEntity.GetAbsVelocity", N_BaseGetVector<Vector, &CBaseEntity::GetAbsVelocity> },
            { "CBaseEntity.SetAbsOrigin", N_BaseSetVector<Vector, &CBaseEntity::SetAbsOrigin> },
            { "CBaseEntity.SetAbsRotation", N_BaseSetVector<QAngle, &CBaseEntity::SetAbsRotation> },
            { "CBaseEntity.SetAngRotation", N_BaseSetVector<QAngle, &CBaseEntity::SetAngRotation> },
            { "CBaseEntity.SetAbsVelocity", N_BaseSetVector<Vector, &CBaseEntity::SetAbsVelocity> },
            { "CBaseEntity.SetBaseVelocity", N_BaseSetVector<Vector, &CBaseEntity::SetBaseVelocity> },
            { "CBaseEntity.GetVData", N_BaseGetVData },
            { "CBaseEntity.SetMoveType", N_BaseSetMoveType },
            { "CBaseEntity.GetCollisionGroup", N_BaseGetCollisionGroup },
            { "CBaseEntity.SetCollisionGroup", N_BaseSetCollisionGroup },
            { "CBaseEntity.CollisionRulesChanged", N_BaseCollisionRulesChanged },
            { "CBaseEntity.DispatchParticleEffect", N_BaseDispatchParticleEffect },
            { "CBaseModelEntity.GetModelName", N_ModelGetModelName },
            { "CBaseModelEntity.GetEyePosition", N_ModelGetEyePosition },
            { "CBaseModelEntity.SetModel", N_ModelSetModel },
            { "CBaseModelEntity.SetBodyGroup", N_ModelSetBodyGroupByName },
            { "CBasePlayerController.SetPawn", N_PCSetPawn },
            { "CBasePlayerController.GetPawn", N_PCGetPawn },
            { "CBasePlayerController.PrintToConsole", N_PCPrint<&CBasePlayerController::PrintToConsole> },
            { "CBasePlayerController.PrintToChat", N_PCPrint<&CBasePlayerController::PrintToChat> },
            { "CBasePlayerController.PrintToCenter", N_PCPrint<&CBasePlayerController::PrintToCenter> },
            { "CBasePlayerController.PrintToCenterAlert", N_PCPrint<&CBasePlayerController::PrintToCenterAlert> },
            { "CBasePlayerController.IsBot", N_PCIsBot },
            { "CBasePlayerController.Disconnect", N_PCDisconnect },
            { "CBasePlayerController.ExecuteClientCommand", N_PCExecuteClientCommand },
            { "CBasePlayerController.ExecuteClientCommandFromServer", N_PCExecuteClientCommandFromServer },
            { "CBasePlayerController.GetPlayerSlot", N_PCGetPlayerSlot },
            { "CBasePlayerController.GetSlot", N_PCGetPlayerSlot },
            { "CBasePlayerController.GetUserID", N_PCGetUserID },
            { "CBasePlayerController.GetSteamID", N_PCGetSteamID },
            { "CBasePlayerController.GetPlayerName", N_PCGetPlayerName },
            { "CBasePlayerController.GetIpAddress", N_PCGetIpAddress },
            { "CBasePlayerController.ReplicateConVar", N_PCReplicateConVar },
            { "CCSPlayerController.FromSlot", N_CSFromSlot },
            { "CCSPlayerController.FromPawn", N_CSFromPawn },
            { "CCSPlayerController.FromUserId", N_CSFromUserId },
            { "CCSPlayerController.FromSteamId", N_CSFromSteamId },
            { "CCSPlayerController.TakeDamage", N_CSTakeDamage },
            { "CCSPlayerController.PrintToCenterHtml", N_CSPrintToCenterHtml },
            { "CCSPlayerController.Respawn", N_CSRespawn },
            { "CCSPlayerController.SwitchTeam", N_CSSwitchTeam },
            { "CCSPlayerController.ChangeTeam", N_CSChangeTeam },
            { "CCSPlayerController.GetPlayerPawn", N_CSGetPlayerPawn },
            { "CCSPlayerController.GetObserverPawn", N_CSGetObserverPawn },
            { "CBasePlayerController.SetPlayerName", N_PCSetPlayerName },
            { "CBasePlayerController.IsConnected", N_PCIsConnected },
            { "CBasePlayerController.GetPawnState", N_PCGetPawnState },
            { "CBasePlayerController.GetObserverTarget", N_PCGetObserverTarget },
            { "CCSPlayerController.GetPlayerPawnState", N_CSGetPlayerPawnState },
            { "CCSPlayerController.GetHealth", N_CSGetInt<&CCSPlayerController::GetHealth> },
            { "CCSPlayerController.GetMaxHealth", N_CSGetInt<&CCSPlayerController::GetMaxHealth> },
            { "CCSPlayerController.SetHealth", N_CSSetInt<&CCSPlayerController::SetHealth> },
            { "CCSPlayerController.AddHealth", N_CSSetInt<&CCSPlayerController::AddHealth> },
            { "CCSPlayerController.SetMaxHealth", N_CSSetInt<&CCSPlayerController::SetMaxHealth> },
            { "CCSPlayerController.SetArmor", N_CSSetArmor },
            { "CCSPlayerController.AddArmor", N_CSSetInt<&CCSPlayerController::AddArmor> },
            { "CCSPlayerLegacyJump.GetMovementServices", N_LegacyJumpGetMovementServices },
            { "CPointWorldText.SetMessage", N_WorldTextSetMessage },
            { "CBasePlayerPawn.CommitSuicide", N_PawnCommitSuicide },
            { "CBasePlayerPawn.SnapViewAngles", N_PawnSnapViewAngles },
            { "CBasePlayerPawn.GetController", N_PawnGetController },
            { "CBasePlayerPawn.GetDefaultController", N_PawnGetDefaultController },
            { "CCSPlayerPawnBase.GetOriginalController", N_CSPawnBaseGetOriginalController },
            { "CCSPlayerPawnBase.CanMove", N_CSPawnBaseCanMove },
            { "CCSPlayerPawn.GetEyeAngles", N_CSPawnGetEyeAngles },
            { "CCSPlayerPawn.PostThink", N_CSPawnPostThink },
            { "CBasePlayerWeapon.GetWeaponVData", N_WeaponGetWeaponVData },
            { "CBasePlayerWeapon.GetWeaponClassname", N_WeaponGetWeaponClassname },
            { "CCSWeaponBaseVData.FromKey", N_WeaponVDataFromKey },
            { "CPlayerPawnComponent.GetPlayerPawn", N_PawnComponentGetPlayerPawn },
            { "CPlayerControllerComponent.GetPlayerController", N_ControllerComponentGetPlayerController },
            { "CPlayer_WeaponServices.Destroy", N_WeaponsDestroy },
            { "CAttributeList.SetOrAddAttribute", N_AttributesSet<&CAttributeList::SetOrAddAttribute> },
            { "CAttributeList.SetOrAddAttributeValueByName", N_AttributesSet<&CAttributeList::SetOrAddAttributeValueByName> },
            { "CGameSceneNode.GetSkeletonInstance", N_SceneNodeGetSkeletonInstance },
            { "CDecoyProjectile.EmitGrenade", N_EmitGrenade<CDecoyProjectile> },
            { "CFlashbangProjectile.EmitGrenade", N_EmitGrenade<CFlashbangProjectile> },
            { "CHEGrenadeProjectile.EmitGrenade", N_EmitGrenade<CHEGrenadeProjectile> },
            { "CMolotovProjectile.EmitGrenade", N_EmitGrenade<CMolotovProjectile> },
            { "CSmokeGrenadeProjectile.EmitGrenade", N_EmitSmokeGrenade },
            { "CCSGameRules.GoToIntermission", N_RulesGoToIntermission },
            { "CCSGameRules.FindPickerEntity", N_RulesFindPickerEntity },
            { "CCSGameRules.GetClientAimTarget", N_RulesGetClientAimTarget },
            { "CCSCustomHudLayout.Create", N_HudCreate },
            { "CCSCustomHudLayout.GetLayoutState", N_HudGetLayoutState },
            { "CCSCustomHudLayout.SetHasClass", N_HudSetHasClass },
            { "CCSCustomHudLayout.SetDialogVariableString", N_HudSetDialogVariableString },
            { "CCSCustomHudLayout.SetInputCaptureEnabled", N_HudSetInputCaptureEnabled },
            { "CCSCustomHudLayout.IsInputCaptureEnabled", N_HudIsInputCaptureEnabled },
            { "Source2ModEntities.FindAllEntitiesByDesignerName", N_EntsFindAllEntitiesByDesignerName },
            { "Source2ModEntities.AddEntityListener", N_EntsAddEntityListener },
            { "Source2ModEntities.RemoveEntityListener", N_EntsRemoveEntityListener },
            { "Source2ModEntities.AddEntityOutputListener", N_EntsAddEntityOutputListener },
            { "Source2ModEntities.RemoveEntityOutputListener", N_EntsRemoveEntityOutputListener },
            { "CPlayer_ItemServices.DropActivePlayerWeapon", N_ItemsDropActive },
            { "CPlayer_ItemServices.RemoveWeapons", N_ItemsRemoveWeapons },
            { "CPlayer_ItemServices.GiveNamedItem", N_ItemsGiveNamedItem },
            { "CPlayer_WeaponServices.CanUse", N_WeaponsCanUse },
            { "CPlayer_WeaponServices.DropWeapon", N_WeaponsDropWeapon },
            { "CPlayer_WeaponServices.BumpWeapon", N_WeaponsBumpWeapon },
            { "CPlayer_WeaponServices.SelectItem", N_WeaponsSelectItem },
            { "CCSGameRules.TerminateRound", N_RulesTerminateRound },
            // source2mod/entities.inc
            { "Source2ModEntities.GetGameRules", N_EntsGetGameRules },
            { "Source2ModEntities.FindPickerEntity", N_EntsFindPickerEntity },
            { "Source2ModEntities.FindEntityByClassname", N_EntsFindEntityByClassname },
            { "Source2ModEntities.FindEntityByName", N_EntsFindEntityByName },
            { "Source2ModEntities.CreateEntityByName", N_EntsCreateEntityByName },
            { "Source2ModEntities.SpawnEntityByClassname", N_EntsSpawnEntityByClassname },
            { "Source2ModEntities.AcceptInput", N_EntsAcceptInput },
            { "Source2ModEntities.AcceptInputInt", N_EntsAcceptInputInt },
            { "Source2ModEntities.AcceptInputFloat", N_EntsAcceptInputFloat },
            { "Source2ModEntities.AcceptInputBool", N_EntsAcceptInputBool },
            { "Source2ModEntities.AcceptInputVector", N_EntsAcceptInputVector },
            { "Source2ModEntities.AcceptInputColor", N_EntsAcceptInputColor },
            { "Source2ModEntities.AddEntityIOEvent", N_EntsAddEntityIOEvent },
            { nullptr, nullptr },
        };
    }

    void* SchemaObjectPointer(IPluginContext* pCtx, cell_t iHandle)
    {
        return Base(pCtx, iHandle);
    }

    cell_t SchemaObjectForPointer(void* pPtr)
    {
        // A pointer the game handed back, with nothing to find it again by:
        // good for as long as the object it points at.
        return pPtr ? RefFor(Root::Raw, CEntityHandle(), pPtr, {}) : 0;
    }

    // An entity cell: the top bit (so it is never a plain index nor a Handle,
    // which stay positive), 16 bits of the serial, 15 of the index. -1 is
    // CEntityHandle's own invalid value and NULL_ENTITY.
    namespace
    {
        constexpr uint32_t kEntityFlag = 1u << 31;
        constexpr uint32_t kCellIndexMask = 0x7FFF;
        constexpr uint32_t kCellSerialMask = 0xFFFF;
    }

    cell_t EntityCell(CEntityHandle handle)
    {
        if (!handle.IsValid())
            return -1;
        return static_cast<cell_t>(kEntityFlag | ((static_cast<uint32_t>(handle.GetSerialNumber()) & kCellSerialMask) << 15)
                                   | (static_cast<uint32_t>(handle.GetEntryIndex()) & kCellIndexMask));
    }

    cell_t EntityCell(CEntityInstance* pInst)
    {
        return pInst ? EntityCell(pInst->GetRefEHandle()) : -1;
    }

    bool IsEntityCell(cell_t iValue)
    {
        return iValue != -1 && (static_cast<uint32_t>(iValue) & kEntityFlag) != 0;
    }

    cell_t EntityCellIndex(cell_t iValue)
    {
        return IsEntityCell(iValue) ? static_cast<cell_t>(static_cast<uint32_t>(iValue) & kCellIndexMask) : -1;
    }

    CEntityInstance* EntityFromCell(cell_t iValue)
    {
        if (!IsEntityCell(iValue))
            return nullptr;
        const uint32_t raw = static_cast<uint32_t>(iValue);
        CEntityInstance* inst = CBaseEntity::FromIndex<CEntityInstance>(static_cast<int>(raw & kCellIndexMask));
        if (!inst || (static_cast<uint32_t>(inst->GetRefEHandle().GetSerialNumber()) & kCellSerialMask) != ((raw >> 15) & kCellSerialMask))
            return nullptr;
        return inst;
    }

    CEntityInstance* EntityArg(IPluginContext* pCtx, cell_t iValue)
    {
        if (iValue == -1)
        {
            pCtx->ThrowNativeError("Null entity");
            return nullptr;
        }
        if (!IsEntityCell(iValue))
        {
            pCtx->ThrowNativeError("%d is not an entity (entities are handles: CBaseEntity.FromIndex makes one from an index)", iValue);
            return nullptr;
        }
        CEntityInstance* inst = EntityFromCell(iValue);
        if (!inst)
            pCtx->ThrowNativeError("Entity %d (handle %x) no longer exists", EntityCellIndex(iValue), iValue);
        return inst;
    }

    CEntityInstance* OptionalEntityArg(IPluginContext* pCtx, cell_t iValue, bool* pOk)
    {
        *pOk = true;
        if (iValue == -1)
            return nullptr;
        CEntityInstance* inst = EntityArg(pCtx, iValue);
        *pOk = inst != nullptr;
        return inst;
    }

    CEntityHandle HandleFromCell(cell_t iValue)
    {
        // A cell keeps 16 bits of the serial: the live entity gives the whole handle.
        CEntityInstance* inst = EntityFromCell(iValue);
        return inst ? inst->GetRefEHandle() : CEntityHandle();
    }

    void ForgetEntityListeners(PluginId iId)
    {
        // Off the manager first, whichever way the script went.
        std::erase_if(g_entityListeners, [iId](const auto& e)
        {
            if (e.second->owner != iId)
                return false;
            entities::entitiesManager.RemoveEntityListener(e.second.get());
            return true;
        });
        std::erase_if(g_outputListeners, [iId](const auto& e)
        {
            if (e.second->owner != iId)
                return false;
            entities::entitiesManager.RemoveEntityOutputListener(e.second.get());
            return true;
        });
    }

    const sp_nativeinfo_t* GetEntityNatives()
    {
        return g_entityNatives;
    }
}
