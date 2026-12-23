/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopDungeonRules.h"

// Temple of the Jade Serpent (map 960), scripts in src/server/scripts/DC/Pandaria/TempleOfTheJadeSerpent. Radii:
// SpellRadius.dbc.
//
// Left to the generic AI on purpose:
// - Sha Residue under dead water (106653, 5 yd) and Liu's Jade Fire (56893, 3.5 yd): AvoidAoeAction sees them.
// - Wise Mari's Wash Away (106331): a player who crosses the beam is hit once, and so is one who stands still. The
//   raised stones are the answer to it and to the Corrupted Waters, not a cone rule.
// - Wise Mari's bubble and the Sha's Bounds of Reality only stop damage, they punish nobody: no hold fire rule, it
//   would also stop area spells on the adds beside them.
namespace MopDungeonBots
{
namespace
{
enum TempleOfTheJadeSerpentIds : uint32
{
    // Wise Mari
    NPC_WISE_MARI = 56448,
    NPC_CORRUPT_LIVING_WATER = 56511,
    NPC_CORRUPT_DROPLET = 56658,
    SPELL_WASH_AWAY = 106331,                // phase two, the turning beam
    SPELL_WATER_BUBBLE = 106062,             // phase one: she is immune, 106079 throws people out
    SPELL_HYDROLANCE = 106055,               // 4 s cast
    SPELL_HYDROLANCE_PULSE_AURA = 106098,    // 1.75 s after the cast, the pulses run outward

    // Lorewalker Stonestep: the trial of Strife and Peril
    NPC_STRIFE = 59051,
    NPC_PERIL = 59726,
    SPELL_INTENSITY = 113315,                // ten stacks turn into Ultimate Power
    SPELL_ULTIMATE_POWER = 113309,           // immune to damage for 15 s
    NPC_SUN = 56915,                         // the other trial, 3 to 7.5 yd above the floor

    // Liu Flameheart
    NPC_DRAGON_WAVE = 56789,
    SPELL_SERPENT_WAVE_PERIODIC = 106959,    // hits every 100 ms
    SPELL_JADE_FIRE_PERIODIC = 107108,       // the waves of her second phase

    // Sha of Doubt
    NPC_SHA_OF_DOUBT = 56439,
    NPC_FIGMENT_OF_DOUBT = 56792,
    SPELL_TOUCH_OF_NOTHINGNESS = 106113,     // 30 s on one player
    SPELL_BOUNDS_OF_REALITY = 117665,        // 30 s: he stands rooted and immune
};

constexpr HazardRule HAZARDS[] = {
    // The Water Bubble throws back everybody within 7 yd, four times a second. She is reached from 19 yd.
    {NPC_WISE_MARI, 8.0f, SPELL_WATER_BUBBLE},
    // Dragon Wave: 106938 has 3 yd, the wave runs 11.5 yd a second.
    {NPC_DRAGON_WAVE, 5.0f},
};

constexpr ConeRule CONES[] = {
    // Hydrolance: a row down the middle (3.5 yd) and five bursts of 5 yd, 24 degrees to both sides, 17.6 yd out.
    {NPC_WISE_MARI, SPELL_HYDROLANCE, SPELL_HYDROLANCE_PULSE_AURA, 41.0f, 23.0f},
    // Dragon Wave: it stands for 1.5 s and then runs straight ahead. People step out of its lane, not away from it.
    {NPC_DRAGON_WAVE, 0, SPELL_SERPENT_WAVE_PERIODIC, 8.0f, 30.0f},
    {NPC_DRAGON_WAVE, 0, SPELL_JADE_FIRE_PERIODIC, 8.0f, 30.0f},
};

constexpr SpreadRule SPREADS[] = {
    // Touch of Nothingness: 106228 hits everybody within 6 yd of the player every 2 s.
    {SPELL_TOUCH_OF_NOTHINGNESS, 8.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Phase two starts when the four Living Waters are dead. Each leaves three Droplets.
    {NPC_WISE_MARI, SPELL_WATER_BUBBLE, {NPC_CORRUPT_LIVING_WATER, NPC_CORRUPT_DROPLET}},
    // Ten stacks of Intensity make one of the two immune: the other one takes the hits before that and meanwhile.
    {NPC_STRIFE, SPELL_ULTIMATE_POWER, {NPC_PERIL}},
    {NPC_PERIL, SPELL_ULTIMATE_POWER, {NPC_STRIFE}},
    {NPC_STRIFE, SPELL_INTENSITY, {NPC_PERIL}, ROLE_DPS, 7},
    {NPC_PERIL, SPELL_INTENSITY, {NPC_STRIFE}, ROLE_DPS, 7},
    // The highest Sun is out of reach for melee.
    {0, 0, {NPC_SUN}, ROLE_RANGED_DPS, 1, true},
    // One Figment for each player. One that lives for 30 s hurts the whole group and heals the Sha.
    {NPC_SHA_OF_DOUBT, SPELL_BOUNDS_OF_REALITY, {NPC_FIGMENT_OF_DOUBT}, ROLE_TANK | ROLE_DPS},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    // Phase two: the dead water takes about 7,000 a second from everybody who stands in it, and the beam comes on top.
    // A strip of raised stone (z 174.698) 13.5 yd from Mari is safe from both, and melee reach her from 19 yd.
    {NPC_WISE_MARI, 0, SPELL_WASH_AWAY, 1060.5f, -2559.3f, 174.7f, 1.5f, ROLE_ALL},
};
}  // namespace

DungeonRules const RULES_TEMPLE_OF_JADE_SERPENT = {
    .mapId = 960,
    .strategy = "mop-tjs",
    .hazards = HAZARDS,
    .cones = CONES,
    .spreads = SPREADS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSpots = TANK_SPOTS,
};
}  // namespace MopDungeonBots
