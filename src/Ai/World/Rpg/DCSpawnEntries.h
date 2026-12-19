/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCSPAWNENTRIES_H
#define PLAYERBOTS_DCSPAWNENTRIES_H

#include <algorithm>
#include <vector>

#include "CreatureData.h"
#include "ObjectMgr.h"

// Every creature entry a spawn point can hold: its own `creature`.`id`, the `spawn_entry` list it rolls among on
// each (re)spawn, and the entries its spawn group hands out (`spawn_group_entry`). Core #28488 replaced
// `creature_multispawn` and CreatureData id2/id3 with these tables (merge53). No duplicates, no 0.
inline std::vector<uint32> DCCreatureSpawnEntries(CreatureData const& data)
{
    std::vector<uint32> entries;
    auto const add = [&entries](uint32 entry)
    {
        if (entry && std::find(entries.begin(), entries.end(), entry) == entries.end())
            entries.push_back(entry);
    };

    add(data.id);
    if (SpawnEntryList const* list = sObjectMgr->GetSpawnEntries(SPAWN_TYPE_CREATURE, data.spawnId))
        for (SpawnEntryChoice const& choice : *list)
            add(choice.entry);

    if (data.spawnGroupId)
        if (SpawnGroupRollData const* roll = sObjectMgr->GetSpawnGroupRollData(data.spawnGroupId, SPAWN_TYPE_CREATURE))
            for (SpawnGroupEntryLimit const& limit : roll->entries)
                add(limit.entry);

    return entries;
}

#endif
