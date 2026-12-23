/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopDungeonRules.h"

// Scarlet Monastery (1004). Ids and numbers from src/server/scripts/DC/Pandaria/ScarletMonastery and Spell.csv.
// Covered by the module itself: Thalnos' Spirit Gale cloud (115290, 5 yd) and the dispel of Evict Soul (115297),
// Korloff's Scorched Earth (59507, pulse 114464, 2 yd), the interrupts of Whitemane.
namespace MopDungeonBots
{
namespace
{
enum ScarletMonasteryIds : uint32
{
    // Thalnos the Soulrender
    NPC_THALNOS = 59789,
    NPC_EMPOWERING_SPIRIT = 59893,
    NPC_EVICTED_SOUL = 59974,

    // Brother Korloff
    NPC_BROTHER_KORLOFF = 59223,
    SPELL_FIRESTORM_KICK = 113764,
    SPELL_BLAZING_FISTS = 114807,

    // High Inquisitor Whitemane
    NPC_WHITEMANE = 2303977,
};

constexpr RunOutRule RUN_OUTS[] = {
    // Firestorm Kick: six seconds, 113766 hits everyone within 7 yd each second. He stands still.
    {NPC_BROTHER_KORLOFF, SPELL_FIRESTORM_KICK, 0, 0, 10.0f},
};

constexpr ConeRule CONES[] = {
    // Blazing Fists: six seconds, 114808 hits in 7 yd, target type 104 = 52 degrees to each side; he does not turn.
    {NPC_BROTHER_KORLOFF, SPELL_BLAZING_FISTS, 0, 52.0f, 9.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Flying Kick (114488) hits everyone within 5 yd of the player he flies at (KickHitRange).
    {NPC_BROTHER_KORLOFF, 6.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // An Empowering Spirit walks to a corpse and makes an Empowered Zombie of it; it is passive, so nothing else picks
    // it. Then the Evicted Souls: few hit points, and they fight with the looks of a player.
    {NPC_THALNOS, 0, {NPC_EMPOWERING_SPIRIT, NPC_EVICTED_SOUL}},
    // As soon as she can be hit: she heals herself and Durand (36678) and raises up to five dead Crusaders (113134,
    // ten seconds of cast). Interrupts go to the current target.
    {NPC_WHITEMANE, 0, {NPC_WHITEMANE}},
};
}  // namespace

DungeonRules const RULES_SCARLET_MONASTERY = {
    .mapId = 1004,
    .strategy = "mop-sm",
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
};
}  // namespace MopDungeonBots
