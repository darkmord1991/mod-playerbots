/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopDungeonRules.h"

// Siege of Niuzao Temple (map 1011), scripts in src/server/scripts/DC/Pandaria/SiegeOfNiuzaoTemple. Radii:
// SpellRadius.dbc.
//
// Left to the generic AI on purpose:
// - The pools of Wing Leader Ner'onok (121443, a persistent area of 2 yd): AvoidAoeAction leaves them.
// - Ner'onok's Gusting Winds (121282): a 4 s channel that everybody can interrupt; the wind does not push playerbots
//   (UpdateWinds in boss_wing_leader_neronok_dc.cpp) and the script frees them from the Quick-Dry Resin.
// - General Pa'valak's Tempest (119875): magic, so the healer dispels it. It cannot be interrupted.
// - The bombs of the Amberwing (120200, 5 yd): 5,200 damage at a random spot, with no warning a bot can see.
// - The small sap puddles of the trash (61965): 1,060 damage a second within 3 yd.
namespace MopDungeonBots
{
namespace
{
enum SiegeOfNiuzaoTempleIds : uint32
{
    // Vizier Jin'bak
    NPC_JINBAK = 61567,
    NPC_JINBAK_SAP_PUDDLE = 61613,
    NPC_SAP_GLOBULE = 61623,
    SPELL_GROW_STACKER = 119937,         // on the puddle during the fight only
    SPELL_SAP_RESIDUE = 119941,          // 871 damage a second for each stack, 10 s, one more every 3 s in it

    // Commander Vo'jak
    NPC_VOJAK = 61634,
    NPC_SIKTHIK_DEMOLISHER = 61670,
    SPELL_CARRYING_EXPLOSIVES = 121986,  // gone after the first hit
    SPELL_THOUSAND_BLADES = 120759,      // 4 s channel
    SPELL_DASHING_STRIKE_AURA = 120794,  // 5 s on him, 120807 hits every second

    // General Pa'valak
    NPC_PAVALAK = 61485,
    NPC_BLADE_RUSH_STALKER = 63720,
    NPC_SIEGE_EXPLOSIVE = 61452,
    SPELL_BULWARK = 119476,
    SPELL_BOMB_ARMED = 119702,
};

constexpr HazardRule HAZARDS[] = {
    // The puddle is a creature that grows: 4 yd for each point of its scale, 30 % more scale for each stack
    // (PuddleRadius, 119942). 15 yd is its edge at 9 stacks. When it grows on, it reaches those who stand nearest,
    // and each player it hits takes 3 stacks off (npc_sap_puddle), so nobody has to run in.
    {NPC_JINBAK_SAP_PUDDLE, 15.0f, SPELL_GROW_STACKER, false, ROLE_NOT_TANK},
    // Who has 4 stacks of the residue goes right out until they are gone, so the next one takes over.
    {NPC_JINBAK_SAP_PUDDLE, 4.0f, SPELL_GROW_STACKER, false, ROLE_NOT_TANK, SPELL_SAP_RESIDUE, 4, 4.0f},
    // Unstable Blast 121981: 16 yd, 11 % of a player's health for each demolisher, ten in a wave. The tank and melee
    // have to stand there.
    {NPC_SIKTHIK_DEMOLISHER, 17.0f, SPELL_CARRYING_EXPLOSIVES, false, ROLE_RANGED},
    // Blade Rush: the mark lies 2.5 s at a player's feet, then 124290 hits within 4 yd and Pa'valak charges to it
    // (124317, 8 yd in front of him).
    {NPC_BLADE_RUSH_STALKER, 10.0f},
    // Siege Explosives: armed after 5 s, go off after 9 s (npc_pavalak_siege_explosive), 119703 hits within 7 yd for
    // half of a player's health.
    {NPC_SIEGE_EXPLOSIVE, 8.5f, SPELL_BOMB_ARMED},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Dashing Strike (120807, 10 yd) and Thousand Blades (120760, 8 yd) follow each other every 13.5 s.
    {NPC_VOJAK, SPELL_THOUSAND_BLADES, SPELL_DASHING_STRIKE_AURA, 0, 12.0f, ROLE_NOT_TANK},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Three globules every 45.5 s, each feeds the puddle with 3 stacks. Little health (HealthModifier 0.06), and they
    // walk through the puddle: only for ranged.
    {NPC_JINBAK, 0, {NPC_SAP_GLOBULE}, ROLE_RANGED_DPS},
    // Shot from a distance a demolisher blows up between the other mantid (121982, 16 yd). The row names itself as the
    // boss: it counts once one of them is in the fight, not while the army waits below.
    {NPC_SIKTHIK_DEMOLISHER, 0, {NPC_SIKTHIK_DEMOLISHER}, ROLE_RANGED_DPS},
    // Bulwark absorbs 22 % of Pa'valak's health, and soldiers and bombs come until it breaks: melee stay on him,
    // the tank and ranged take the soldiers.
    {NPC_PAVALAK, SPELL_BULWARK, {NPC_PAVALAK}, ROLE_MELEE_DPS},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    // 24 yd from the middle of the puddle (1529.52, 5163.24): out of it up to 17 stacks, and he gives up at 40 yd.
    {NPC_JINBAK, 0, 0, 1516.0f, 5183.5f, 159.6f, 5.0f},
};
}  // namespace

DungeonRules const RULES_SIEGE_OF_NIUZAO_TEMPLE = {
    .mapId = 1011,
    .strategy = "mop-snt",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSpots = TANK_SPOTS,
};
}  // namespace MopDungeonBots
