/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopDungeonRules.h"

// Scarlet Halls (1001). Ids and numbers from src/server/scripts/DC/Pandaria/ScarletHalls and Spell.csv.
// Covered by the module itself: the burning book cases (59155, pulse 113616, 15 yd), the Exploding Shots of the archery
// hall (59683, pulse 114861, 5 yd), the interrupt of Pyroblast (113690) and Fireball Volley (113691) and the dispel of
// Quickened Mind (113682).
namespace MopDungeonBots
{
namespace
{
enum ScarletHallsIds : uint32
{
    // Houndmaster Braun
    NPC_HOUNDMASTER_BRAUN = 59303,
    SPELL_PIERCING_THROW = 114004,

    // The cannons on the way to Harlan
    NPC_SCARLET_CANNONEER = 59293,

    // Armsmaster Harlan
    NPC_ARMSMASTER_HARLAN = 58632,
    NPC_SCARLET_DEFENDER = 58998,
    SPELL_BLADES_OF_LIGHT = 111216,

    // Flameweaver Koegler
    NPC_FLAMEWEAVER_KOEGLER = 59150,
    SPELL_BOOK_BURNER = 113364,
    SPELL_GREATER_DRAGONS_BREATH = 113641,
};

constexpr HazardRule HAZARDS[] = {
    // Blades of Light: he whirls through the room (8 yd/s) and hits everyone within 8 yd each second (111394).
    {NPC_ARMSMASTER_HARLAN, 12.0f, SPELL_BLADES_OF_LIGHT},
};

constexpr RunOutRule RUN_OUTS[] = {
    // The six seconds of cast before the whirl (the aura comes after them): start it from outside the 8 yd.
    {NPC_ARMSMASTER_HARLAN, SPELL_BLADES_OF_LIGHT, 0, 0, 14.0f},
};

constexpr ConeRule CONES[] = {
    // Piercing Throw: two seconds of channel at a random player, then the blade hits all within 2 yd of the line.
    // 35 degrees at melee distance (2 to 5 yd) is that line; the ranged ones stand apart by the loose group row.
    {NPC_HOUNDMASTER_BRAUN, SPELL_PIERCING_THROW, 0, 35.0f, 8.0f, 0, ROLE_MELEE_DPS},
    // Book Burner: three seconds of cast at a book case; target type 24 = 12 degrees to each side, 40 yd.
    {NPC_FLAMEWEAVER_KOEGLER, SPELL_BOOK_BURNER, 0, 15.0f, 40.0f},
    // Greater Dragon's Breath: 12 degrees to each side, 40 yd, one full turn in ten seconds, to a random side. Only
    // within 10 yd a player can outrun it (36 degrees a second = 6.3 yd/s at 10 yd), so the safe zone row brings
    // everybody near him first.
    {NPC_FLAMEWEAVER_KOEGLER, SPELL_GREATER_DRAGONS_BREATH, 0, 20.0f, 40.0f, CONE_TURN_SEEN},
};

constexpr SafeZoneRule SAFE_ZONES[] = {
    // The breath: a ring round him, not his feet. Nearer than 2 yd everybody counts as in front of him.
    {NPC_FLAMEWEAVER_KOEGLER, SPELL_GREATER_DRAGONS_BREATH, 0, NPC_FLAMEWEAVER_KOEGLER, 8.0f, 9.0f, ROLE_ALL, 6.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Death Blossom (114242) hits within 5 yd of where he lands, Piercing Throw within 2 yd of its line.
    {NPC_HOUNDMASTER_BRAUN, 6.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Three cannons in a row fire at everybody within 30 yd (113719). Only their cannoneers can be killed.
    {0, 0, {NPC_SCARLET_CANNONEER}, ROLE_DPS, 1, false, false, false, false, 32.0f},
    // While he whirls nobody can stand next to him: beat the Defenders he called.
    {NPC_ARMSMASTER_HARLAN, SPELL_BLADES_OF_LIGHT, {NPC_SCARLET_DEFENDER}, ROLE_TANK | ROLE_DPS},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    // The middle of the library (his own teleport point): all eight book cases are 19 to 20 yd away and burn 15 yd.
    {NPC_FLAMEWEAVER_KOEGLER, 0, 0, 1298.21f, 549.49f, 12.79f, 4.0f},
};
}  // namespace

DungeonRules const RULES_SCARLET_HALLS = {
    .mapId = 1001,
    .strategy = "mop-sh",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .safeZones = SAFE_ZONES,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSpots = TANK_SPOTS,
};
}  // namespace MopDungeonBots
