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

#pragma once
#include "source2mod/ISource2ModSnapshots.h"

namespace snapshots {
    /**
     * The snapshot inspector (ISource2ModSnapshots): an entity encoded with its
     * class's flattened serializer (CEntityClass::m_flattenedSerializer) the
     * way the engine encodes it for a snapshot, read back through
     * ISerializedEntities / IFlattenedSerializers. Nothing is kept between
     * calls, so there is no app system and nothing per plugin.
     */
    class SnapshotsManager final : public ISource2ModSnapshots {
    public:
        bool IsAvailable() override;
        const char* GetNetworkClassName(CEntityInstance* pEntity) override;
        int GetFields(CEntityInstance* pEntity, SnapshotFieldCallback callback) override;
        bool GetField(CEntityInstance* pEntity, const char* pszName, char* pszValue, size_t nMaxlen) override;
        int Dump(CEntityInstance* pEntity, SnapshotLineCallback callback) override;
    };

    extern SnapshotsManager snapshotsManager;
}
