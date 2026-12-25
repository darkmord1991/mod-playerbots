/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonShared.h"

// Cathedral of Eternal Night (map 1677), scripts in src/server/scripts/DC/BrokenIsles/CathedralOfEternalNight. Radii:
// SpellRadius.dbc or the scripts, cone angles: spell_cone. Areas and cones reach 1.5 yd further, by the combat reach of
// the player. A bot of 255 has about 210,000 health; heroic and Mythic hit harder than the numbers here.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees the persistent areas: Toxic Sap (236640), the puddles of Carrion Swarm (233176) and Shadow Wave
//   (238655), Blazing Death (236966), Burning Celerity (237573), Toxic Pollen (237320).
// - Agronox: his vines let go of a bot after five seconds, and they cannot be selected.
// - Thrashbite: the script makes a charge cost less than a quarter of the health, with or without a bookcase in the
//   way. The flying cudgel is three times as fast as a bot, and hits each of them once in three seconds at most.
// - Domatrax: he and Mephistroth come by themselves when bots are alone. Chaotic Energy costs everybody 44,300 every
//   38 s. In the dome of the Aegis (118884) a bot would take a tenth of it, but do a quarter of its damage and use the
//   dome up for the players.
// - Mephistroth: a bot on the way of a Shadow Blast takes 43,400 and spares Illidan four seconds; both are fine.
//   Illidan comes back after a minute anyway. The Aegis goes to humans only.
// - Charms, Blinding Glare: the script spares bots, or lets go after eight seconds.
namespace MopDungeonBots
{
namespace
{
enum CathedralOfEternalNightIds : uint32
{
    // Agronox, and three kinds of the same lasher in his garden
    NPC_FULMINATING_LASHER = 119169,
    NPC_FULMINATING_LASHER_GARDEN = 119978,
    NPC_FULMINATING_LASHER_HALL = 121318,

    // Thrashbite the Scornful
    NPC_THRASHBITE = 117194,
    NPC_BOOK_SATIRE = 121364,
    NPC_BOOK_FICTION = 121384,
    NPC_BOOK_BIOGRAPHY = 121392,
    SPELL_PULVERIZING_CUDGEL = 237276,       // 4 s cast

    // Domatrax
    NPC_DOMATRAX = 118804,
    NPC_FEL_PORTAL = 118834,
    NPC_PORTAL_IMP = 118801,
    NPC_PORTAL_SHIVARRA = 118802,
    NPC_PORTAL_FELGUARD = 119157,
    NPC_PORTAL_OVERFIEND = 121167,
    SPELL_FELSOUL_CLEAVE = 236543,           // 2 s cast

    // Mephistroth
    NPC_MEPHISTROTH = 116944,
    NPC_SHADOW_OF_MEPHISTROTH = 117590,
    SPELL_CARRION_SWARM = 233155,            // 3 s cast
    SPELL_DEMONIC_UPHEAVAL_MARK = 233963,    // 5 s
};

constexpr HazardRule HAZARDS[] = {
    // Every player has a lasher of its own. It explodes 8 yd beside its player and hits everybody within 10 yd for
    // 45,300: five of them in one place kill the group. It is slower than a bot (5 yd/s), so whoever it wants keeps
    // away from it until the others have shot it. The tank stays with the boss.
    {NPC_FULMINATING_LASHER, 12.0f, 0, true, ROLE_NOT_TANK},
};

constexpr RunOutRule RUN_OUTS[] = {
    // 15 yd round him 45,300, and 25,300 for everybody anywhere. He stands still for the four seconds of the cast.
    {NPC_THRASHBITE, SPELL_PULVERIZING_CUDGEL, 0, 0, 17.0f},
};

constexpr ConeRule CONES[] = {
    // 45 degrees, 20 yd, 44,300, at his tank.
    {NPC_DOMATRAX, SPELL_FELSOUL_CLEAVE, 0, 22.5f, 21.5f, 0, ROLE_NOT_TANK},
    // 60 degrees and as far as the summit goes, 44,300, at his tank. Three puddles stay in front of him.
    {NPC_MEPHISTROTH, SPELL_CARRION_SWARM, 0, 30.0f, 60.0f, 0, ROLE_NOT_TANK},
};

constexpr SpreadRule SPREADS[] = {
    // A spike comes up where its player stood at the end of the mark (243152): 88,600 within 5 yd, 44,300 within 18 yd.
    // Two players have it at a time.
    {SPELL_DEMONIC_UPHEAVAL_MARK, 20.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // 175,000 health each. In the garden too: they wake with the other plants there.
    {0, 0, {NPC_FULMINATING_LASHER, NPC_FULMINATING_LASHER_GARDEN, NPC_FULMINATING_LASHER_HALL}},
    // Mythic: two books each time he runs into a bookcase. One charms, one silences, one slows everybody.
    {NPC_THRASHBITE, 0, {NPC_BOOK_BIOGRAPHY, NPC_BOOK_SATIRE, NPC_BOOK_FICTION}},
    // Two passive portals at 90 and at 50 percent, a demon from each every 15 s until it is destroyed. In Mythic a
    // portal that lives for 21 s brings the Overfiend: 20,700 on everybody every three seconds.
    {NPC_DOMATRAX, 0, {NPC_PORTAL_OVERFIEND, NPC_FEL_PORTAL, NPC_PORTAL_SHIVARRA, NPC_PORTAL_FELGUARD}},
    {NPC_DOMATRAX, 0, {NPC_PORTAL_IMP}},
    // While he is in the shadows. They are passive, and each blast of theirs makes it four seconds longer.
    {NPC_MEPHISTROTH, 0, {NPC_SHADOW_OF_MEPHISTROTH}, ROLE_TANK | ROLE_DPS},
};

constexpr IgnoreRule IGNORES[] = {
    // Passive adds have no victim, and that lures the tank away from the boss.
    {NPC_FEL_PORTAL, 0, ROLE_TANK},
};
}  // namespace

DungeonRules const RULES_LEGION_CATHEDRAL_OF_ETERNAL_NIGHT = {
    .mapId = 1677,
    .strategy = "legion-coen",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .priorityAdds = PRIORITY_ADDS,
    .ignores = IGNORES,
};
}  // namespace MopDungeonBots
