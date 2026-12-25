/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonShared.h"

// Court of Stars (map 1571), scripts in src/server/scripts/DC/BrokenIsles/CourtOfStars. Radii and cones: spell_dbc and
// spell_cone. A bot of level 245 has about 200,000 health. The scripts let no single hit of a boss take more than a
// quarter of a bot's health, of an image not more than 8 %; stuns, bleedings and heaps of bots are not limited.
//
// Left to the generic AI or to the scripts on purpose:
// - Gerdo's Arcane Lockdown (a bot loses a charge every two seconds), his guards (they come to the group and have a
//   tenth of his health) and the Streetsweeper: 36,000 once in 18 seconds, in a line that is seen for two seconds.
// - Talixae's guards: with bots alone she sends them away herself. Whirling Blades: 20,000 within 5 yd and little more.
//   Imps come to the group and have the least health, so they die first.
// - Melandrus' images: a gale of theirs takes 8 % at most. His Enveloping Winds hold one player for four seconds.
//   Whoever is blown over the edge is brought back.
// - The mask, the spy, the beacons, the canal: the instance does it for bots.
// - The Guardian Construct's Charged Smash (209495) lies on the ground: AvoidAoeAction sees it.
namespace MopDungeonBots
{
namespace
{
enum CourtOfStarsIds : uint32
{
    // Patrol Captain Gerdo
    NPC_GERDO = 104215,
    SPELL_RESONANT_SLASH = 207261,          // 3 s cast, he keeps the facing

    // Talixae Flamewreath and her guard
    NPC_TALIXAE = 104217,
    NPC_JAZSHARIU = 104273,
    SPELL_SHOCKWAVE = 207979,               // 1.5 s cast

    // the spy
    NPC_GERENTH_THE_VILE = 108151,
    SPELL_CARRION_SWARM = 214688,           // 2.5 s cast

    // Advisor Melandrus
    NPC_MELANDRUS = 104218,
    SPELL_PIERCING_GALE = 209628,           // 2 s cast
};

constexpr ConeRule CONES[] = {
    // Every 12 seconds 42,000 and a stun of four seconds, 60 degrees wide and 20 yd long, ahead of him and behind his
    // back at once: the tank, melee and everybody behind the tank.
    {NPC_GERDO, SPELL_RESONANT_SLASH, 0, 30.0f, 22.0f},
    {NPC_GERDO, SPELL_RESONANT_SLASH, 0, 30.0f, 22.0f, 0, ROLE_ALL, false, 180.0f},
    // 90 degrees, 10 yd: 32,000 and a stun of three seconds every 11 seconds.
    {NPC_JAZSHARIU, SPELL_SHOCKWAVE, 0, 45.0f, 12.0f},
    // 80 degrees, 20 yd: 31,000 and another 26,000 in eight seconds, every 14 seconds.
    {NPC_GERENTH_THE_VILE, SPELL_CARRION_SWARM, 0, 40.0f, 22.0f},
    // 10 degrees, 40 yd: 27,000 and a throw of 17 yd, off the terrace if it lies that way. It is aimed at the tank.
    {NPC_MELANDRUS, SPELL_PIERCING_GALE, 0, 8.0f, 42.0f, 0, ROLE_NOT_TANK},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Infernal Eruption bursts under every player at once, 18,000 within 3 yd: in a heap everybody takes them all.
    {NPC_TALIXAE, 5.5f, ROLE_RANGED},
    // Blade Surge: he charges at one of them, 16,600 and a bleeding of 49,000 in 12 seconds within 5 yd of where he
    // lands (209667).
    {NPC_MELANDRUS, 7.5f, ROLE_RANGED},
};
}  // namespace

DungeonRules const RULES_LEGION_COURT_OF_STARS = {
    .mapId = 1571,
    .strategy = "legion-cos",
    .cones = CONES,
    .looseGroups = LOOSE_GROUPS,
};
}  // namespace MopDungeonBots
