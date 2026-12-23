/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_CATACOMMONSHARED_H
#define PLAYERBOTS_CATACOMMONSHARED_H

#include <array>
#include <vector>

#include "Define.h"
#include "ObjectGuid.h"
#include "Position.h"

class Creature;
class Player;

// Table rows for the DarkChaos Cataclysm dungeon ports: The Stonecore (725), Lost City of the Tol'vir (755),
// Grim Batol (670) and Blackrock Caverns (645). The strategies `cata-sc`, `cata-lc`, `cata-gb` and `cata-brc` share
// the triggers and actions; the rows of the bot's map decide what they do. The ids come from
// src/server/scripts/DC/<Dungeon>; keep them in step.
namespace CataDungeonBots
{
// A creature to keep away from that the generic AoE avoidance does not see: its aura triggers no damage spell,
// or it is a selectable add that hunts one player.
struct HazardRule
{
    uint32 mapId;
    uint32 entry;
    float keepRadius;
    bool onlyWhenItsVictim;
};

// A boss spell that everyone runs out of, the tank too: while the boss casts castSpell, or while warnAura on the
// boss has warnMs or less to run.
struct RunOutRule
{
    uint32 mapId;
    uint32 bossEntry;
    uint32 castSpell;
    uint32 warnAura;
    int32 warnMs;
    float safeRadius;
};

// While the boss is engaged and the anchor creature exists, everyone stands within holdRadius of the anchor.
struct SafeZoneRule
{
    uint32 mapId;
    uint32 bossEntry;
    uint32 anchorEntry;
    float holdRadius;
    float leaveRadius;
};

// While the boss is engaged (and has bossAura, if set), the DPS attack these adds first.
struct PriorityAddRule
{
    uint32 mapId;
    uint32 bossEntry;
    uint32 bossAura;
    std::array<uint32, 3> addEntries;
    bool rangedOnly;
};

// While the boss is engaged and tanked by a tank bot, that tank walks it onto the hot spot until the boss carries
// heatAura with at least minStacks, and again when the aura has refreshMs or less to run; otherwise the tank holds
// the boss on the cool spot. From maxStacks on the tank lets the aura run out and starts over.
struct BossDragRule
{
    uint32 mapId;
    uint32 bossEntry;
    uint32 heatAura;
    uint32 heatAuraHeroic;
    uint8 minStacks;
    uint8 maxStacks;
    int32 refreshMs;
    float hotX;
    float hotY;
    float hotZ;
    // The tank stands this far past the hot spot, away from the boss, so the chasing boss stops on the spot.
    float hotOvershoot;
    float coolX;
    float coolY;
    float coolZ;
};

// The dragging tank counts as arrived within this distance (2D) of its spot.
constexpr float BOSS_DRAG_ARRIVE = 2.0f;

HazardRule const* FindHazardRule(uint32 mapId, uint32 entry);
RunOutRule const* FindRunOutRule(uint32 mapId, uint32 bossEntry);
SafeZoneRule const* FindSafeZoneRule(uint32 mapId, uint32 anchorEntry);
BossDragRule const* FindBossDragRule(uint32 mapId, uint32 bossEntry);

// The hazard that the bot stands deepest in, or empty.
ObjectGuid FindHazardGuid(Player* bot);
// The other live hazards of the same entry near the bot. An escape spot must not be in one of them.
std::vector<Position> CollectOtherHazards(Player* bot, Creature* except, float keepRadius);

// The boss whose run-out is active. The bot can already be out of range.
ObjectGuid FindRunOutBossGuid(Player* bot);

// The anchor of the active safe zone, or empty.
ObjectGuid FindSafeZoneAnchorGuid(Player* bot);

// The nearest priority add for this bot, or empty. The bot's role is checked here.
ObjectGuid FindPriorityAddGuid(Player* bot);

// The drag boss this bot tanks right now, or empty. Only tanks drag.
ObjectGuid FindDragBossGuid(Player* bot);
// Where the dragging tank stands now: past the hot spot or on the cool spot, by the boss's heat aura.
Position GetDragSpot(Creature* boss, BossDragRule const& rule);
}  // namespace CataDungeonBots

#endif
