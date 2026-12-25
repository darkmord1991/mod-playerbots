/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonShared.h"

// Maw of Souls (map 1492), scripts in src/server/scripts/DC/BrokenIsles/MawOfSouls. Radii and cones: spell_dbc and
// spell_cone. A bot of level 245 has about 200,000 health.
//
// Left to the generic AI or to the scripts on purpose:
// - Harbaron's Nether Rip (194232, heroic) and the sludge of the Grimewalker (194101): AvoidAoeAction sees them.
// - Ymiron's Essences of Bane: they lie 20 yd and more from him and go by themselves. The Risen Warriors (heroic) have
//   180,000 health and come to the group. The Winds only throw people back.
// - Harbaron's line of scythes: 14,574 once at most, and nobody sees the line before it is cut.
// - Skjal: his skeletons come to the group, and he does not last longer than the second wave.
// - Helya's Brackwater Barrage (heroic): only the script knows which half of the deck she takes, it sends the bots.
// - Her Taint of the Sea and the waters that the pools spit: 1,400 a second and 6,300.
// - The way from the cliffs to the ship and down to the bow: the instance sets the bots down there.
namespace MopDungeonBots
{
namespace
{
enum MawOfSoulsIds : uint32
{
    // Ymiron, the Fallen King
    NPC_YMIRON = 96756,
    SPELL_SCREAMS_OF_THE_DEAD = 193364,     // 3 s cast

    // Harbaron
    NPC_HARBARON = 96754,
    NPC_SHACKLED_SERVITOR = 98693,
    NPC_SOUL_FRAGMENT = 98761,

    // Helya
    NPC_HELYA = 96759,
    NPC_DESTRUCTOR_TENTACLE = 99801,
    NPC_GRASPING_TENTACLE_1 = 98363,
    NPC_GRASPING_TENTACLE_2 = 100354,
    NPC_GRASPING_TENTACLE_3 = 100360,
    NPC_GRASPING_TENTACLE_4 = 100362,
    NPC_PIERCING_TENTACLE = 100188,
    NPC_SWIRLING_POOL = 102306,
    SPELL_CORRUPTED_BELLOW = 227233,        // 4.5 s cast, 3 s channel, she keeps the facing
};

constexpr HazardRule HAZARDS[] = {
    // Comes out of a hatch every eight seconds, while she is under water every two: 28,401 and a throw within 6 yd
    // after 3.5 s. The script sends the bots out, the row keeps them from walking back in.
    {NPC_PIERCING_TENTACLE, 8.0f},
    // Lies in its hatch until the end of the fight: 17,356 and a throw within 2.7 yd (TouchRadius).
    {NPC_SWIRLING_POOL, 4.5f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // 12 yd: 11,045 and five seconds of fear, every 23 seconds.
    {NPC_YMIRON, SPELL_SCREAMS_OF_THE_DEAD, 0, 0, 14.5f},
};

constexpr ConeRule CONES[] = {
    // 40 degrees in all (spell_cone), 60 yd: four times 8,039 down the deck, straight or to one side (BellowAngles).
    // The script sends the bots to her side, the row keeps them from walking back in.
    {NPC_HELYA, SPELL_CORRUPTED_BELLOW, 0, 20.0f, 62.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // The two halves of a torn soul are passive and run about; each hurts its player every second, 1,230 and a tenth
    // more each time, until it is dead. The Servitor hits everybody for 14,832 and grows by 15 % with every snap; it
    // stands up to 15 yd from him, where melee would not go by themselves.
    {NPC_HARBARON, 0, {NPC_SOUL_FRAGMENT, NPC_SHACKLED_SERVITOR}},
    // Passive adds have no victim, and that lures tanks away from the boss.
    {NPC_HARBARON, 0, {NPC_HARBARON}, ROLE_TANK},
    // Helya stands out in the water, more than 100 yd from most of the deck, so these rows name no boss. Six dead
    // tentacles of either kind bring her to the bow. A Destructor with nobody in its reach smashes the whole deck, a
    // fifth harder each time; the others only hold the rail and have no victim.
    {0, 0, {NPC_DESTRUCTOR_TENTACLE}, ROLE_TANK | ROLE_DPS},
    // All hit the same one: only the dead ones count.
    {0, 0, {NPC_GRASPING_TENTACLE_1, NPC_GRASPING_TENTACLE_2, NPC_GRASPING_TENTACLE_3, NPC_GRASPING_TENTACLE_4},
     ROLE_DPS, 1, false, false, true},
};
}  // namespace

DungeonRules const RULES_LEGION_MAW_OF_SOULS = {
    .mapId = 1492,
    .strategy = "legion-mos",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .priorityAdds = PRIORITY_ADDS,
};
}  // namespace MopDungeonBots
