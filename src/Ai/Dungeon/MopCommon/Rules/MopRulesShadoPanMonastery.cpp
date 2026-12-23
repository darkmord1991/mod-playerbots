/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopDungeonRules.h"

// Shado-Pan Monastery (map 959), scripts in src/server/scripts/DC/Pandaria/ShadoPanMonastery. Radii: SpellRadius.dbc.
//
// Left to the generic AI on purpose:
// - Gu Cloudstrike's Static Field (56803, 9 yd): AvoidAoeAction sees the stalkers.
// - The Azure Serpent's Lightning Breath: 80 yd long and over in 2 s, nobody at range gets out in time.
// - The balls of fire (Fragrant Lotus, Snowdrift and his copies) roll 100 yd straight on and hit within 0.5 yd:
//   "run away from it" would be along their way.
// - Sha of Violence's Disorienting Smash: one player within 10 yd of him, no cast time.
// - Taran Zhu's hate: a bot loses it by itself once the Haze of Hate is on it (spell_taran_zhu_hate).
namespace MopDungeonBots
{
namespace
{
enum ShadoPanMonasteryIds : uint32
{
    // Master Snowdrift and his lesson
    NPC_FLYING_SNOW = 56473,
    NPC_MASTER_SNOWDRIFT = 56541,
    NPC_SNOWDRIFT_CLONE = 56713,
    SPELL_WHIRLING_STEEL = 106646,   // 10 s on her, 106645 hits within 3 yd every second
    SPELL_FISTS_OF_FURY = 106853,    // 1 s cast, 5 s channel, 106854 hits every 0.5 s
    SPELL_TORNADO_KICK = 106434,     // 1.5 s cast, 5 s channel, 106433 hits every second
    SPELL_PARRY_STANCE = 106454,     // 2 s cast, then 4 s on him
    SPELL_CHASE_DOWN = 118961,       // on the player he runs after

    // Taran Zhu
    NPC_TARAN_ZHU = 56884,
    NPC_GRIPPING_HATRED = 59804,
    SPELL_RING_OF_MALICE = 131521,   // 15 s on him, 131522 hits every 0.5 s
};

constexpr HazardRule HAZARDS[] = {
    // Whirling Steel: 3 yd round Flying Snow, who runs after one player with it. She is selectable, so the generic
    // avoidance does not see her. 8 yd leave the hunted player a lead.
    {NPC_FLYING_SNOW, 8.0f, SPELL_WHIRLING_STEEL},
    // Ring of Malice: hits from 8.5 yd (RingOfMaliceSafeRange) to 15 yd round him. Melee stand inside it anyway, the
    // others go out.
    {NPC_TARAN_ZHU, 16.5f, SPELL_RING_OF_MALICE, false, ROLE_RANGED},
    // Chase Down: he hunts one player for a while, that player keeps away.
    {NPC_MASTER_SNOWDRIFT, 12.0f, 0, false, ROLE_ALL, SPELL_CHASE_DOWN},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Tornado Kick: 8 yd round him, with a knockback. He does not move meanwhile.
    {NPC_MASTER_SNOWDRIFT, SPELL_TORNADO_KICK, 0, 0, 11.0f},
};

constexpr ConeRule CONES[] = {
    // Fists of Fury: 10 yd, 24 degrees in all. He keeps facing where the tank stood at the start of the cast, so the
    // tank steps out as well.
    {NPC_MASTER_SNOWDRIFT, SPELL_FISTS_OF_FURY, 0, 25.0f, 13.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // His two copies have little health (HealthModifier 0.08, he has 9.7) and each throws a ball of fire every 2 s in
    // the last phase, until it dies (npc_snowdrift_clone).
    {NPC_MASTER_SNOWDRIFT, 0, {NPC_SNOWDRIFT_CLONE}},
    // Gripping Hatred: three at a time, pulls everybody into its pool every 12 s until it dies.
    {NPC_TARAN_ZHU, 0, {NPC_GRIPPING_HATRED}},
};

constexpr HoldFireRule HOLD_FIRES[] = {
    // Parry Stance: he parries and answers every hit with Quivering Palm or a Flying Kick (once a second at most).
    {NPC_MASTER_SNOWDRIFT, SPELL_PARRY_STANCE},
};
}  // namespace

DungeonRules const RULES_SHADO_PAN_MONASTERY = {
    .mapId = 959,
    .strategy = "mop-spm",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .priorityAdds = PRIORITY_ADDS,
    .holdFires = HOLD_FIRES,
};
}  // namespace MopDungeonBots
