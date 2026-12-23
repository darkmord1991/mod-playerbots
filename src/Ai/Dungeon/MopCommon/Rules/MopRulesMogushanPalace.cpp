/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopDungeonRules.h"

// Mogu'shan Palace (map 994), scripts in src/server/scripts/DC/Pandaria/MogushanPalace. Radii: SpellRadius.dbc.
//
// Left to the generic AI on purpose:
// - Xin's Animated Axes (61451, 4 yd): AvoidAoeAction sees them.
// - Kuai's Shockwave only throws people up, it deals no damage.
// - Haiyan's Meteor (34,400 in all) is shared by the players within 10 yd; no kind of rule brings the group together.
// - Xin's Inciting Roar reaches 100 yd, the darts of the crossbows are weak.
// - Xin's blades fly along two lanes, the nearer one 51 yd in front of his throne.
namespace MopDungeonBots
{
namespace
{
enum MogushanPalaceIds : uint32
{
    // Trial of the King
    NPC_KUAI = 61442,
    NPC_MING = 61444,
    NPC_WHIRLING_DERVISH = 61626,
    SPELL_MAGNETIC_FIELD = 120100,           // 2 s cast, 10 s channel, 120101 hits every second
    SPELL_CONFLAGRATE = 120160,              // Haiyan's, 5 s on the player

    // Gekkan
    NPC_GEKKAN = 61243,
    NPC_GEKKAN_IRONHIDE = 61337,
    NPC_GEKKAN_SKULKER = 61338,
    NPC_GEKKAN_ORACLE = 61339,
    NPC_GEKKAN_HEXXER = 61340,

    // Xin the Weaponmaster
    NPC_XIN = 61398,
    NPC_RING_OF_FIRE = 61499,
    SPELL_GROUND_SLAM = 119684,              // 3 s cast
    SPELL_RING_OF_FIRE_EXPLOSION = 119590,   // 2 s cast
    NPC_WALL_GEM = 63808,                    // a click on the lit one turns its trap off
    SPELL_GEM_LIT = 124524,
};

constexpr HazardRule HAZARDS[] = {
    // Ming's Whirling Dervish circles through the arena and throws up everybody within 3 yd.
    {NPC_WHIRLING_DERVISH, 6.0f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Magnetic Field: 10 yd round Ming. It pulls the players in again three times, so they leave again. He stands
    // still and does nothing else meanwhile.
    {NPC_MING, SPELL_MAGNETIC_FIELD, 0, 0, 12.0f},
    // The flame has drawn its circle and goes off in the middle: 6 yd.
    {NPC_RING_OF_FIRE, SPELL_RING_OF_FIRE_EXPLOSION, 0, 0, 8.0f},
    // Ground Slam: 30 yd in front of Xin. From where they stand, the ranged reach the end of the cone sooner than
    // its side.
    {NPC_XIN, SPELL_GROUND_SLAM, 0, 0, 33.0f, ROLE_RANGED},
};

constexpr ConeRule CONES[] = {
    // Ground Slam: 104 degrees in all. He turns to his victim when the cast begins and not again, so the tank gets
    // out as well.
    {NPC_XIN, SPELL_GROUND_SLAM, 0, 55.0f, 33.0f, 0, ROLE_TANK | ROLE_MELEE_DPS},
};

constexpr SpreadRule SPREADS[] = {
    // Conflagrate: when it ends, everybody within 5 yd of the player burns too. The player runs about confused.
    {SPELL_CONFLAGRATE, 7.0f, false},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Mu'Shiba (61453) leaves with Kuai.
    {NPC_KUAI, 0, {NPC_KUAI}},
    // Gekkan cannot die before his four guards. First the healer, then the caster, the rogue and at last the one with
    // the shield (everybody within 5 yd of it takes half the damage).
    {NPC_GEKKAN, 0, {NPC_GEKKAN_ORACLE, NPC_GEKKAN_HEXXER, NPC_GEKKAN_SKULKER, NPC_GEKKAN_IRONHIDE}},
};

constexpr UseRule USES[] = {
    // One of the gems lights up now and then; the ranged player next to it clicks it.
    {NPC_XIN, 0, NPC_WALL_GEM, false, 0, 100.0f, 1, ROLE_RANGED_DPS, SPELL_GEM_LIT},
};
}  // namespace

DungeonRules const RULES_MOGUSHAN_PALACE = {
    .mapId = 994,
    .strategy = "mop-mgp",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .priorityAdds = PRIORITY_ADDS,
    .uses = USES,
};
}  // namespace MopDungeonBots
