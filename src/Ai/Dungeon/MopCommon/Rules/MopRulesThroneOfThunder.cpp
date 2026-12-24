/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "Creature.h"
#include "EncounterHelpers.h"
#include "GameObject.h"
#include "InstanceScript.h"
#include "MopCommonShared.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Playerbots.h"

// Throne of Thunder (map 1098). Scripts in src/server/scripts/DC/Pandaria/ThroneOfThunder. Radii: SpellRadius.dbc or
// the scripts. The circles that the scripts measure with IsWithinDist2d reach 1.5 yd further, by the combat reach of
// the player.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees Horridon's sand traps (69346), living poison (69313) and frozen orbs (69268), Tortos'
//   rockfall (68219), and Megaera's pools of cinders (70432).
// - Horridon's orbs of control, the kick at Tortos' shells, Durumu's three beams, his life drain and his maze: the
//   scripts play them for bots or take little from them.
// - Ji-Kun's nests: bots do not fly. Her brood comes down to them.
// - Kazra'jin's Overload (137149): it strikes back only at who hits him, and with a player in the raid only damage on
//   the possessed elder counts.
// - The trash between Ji-Kun and the Twin Consorts: everything that hurts there is capped for bots.
// - AvoidAoeAction sees the Crimson Wakes of the Dark Animus (69951).
// - The scripts share or cap most damage for bots: Caustic Gas and the spines of Primordius, Matter Swap and Full Power
//   of the Animus, Lei Shen's Static Shock, Overcharge and Bouncing Bolt (a bot within 18 yd takes it).
// - Thunderstruck costs a bot at most 30 % of its health wherever it stands, so running away gains nothing.
// - Lei Shen walks from conduit to conduit by himself while a bot holds him: no spot for his tank in those phases.
// - Impale of Iron Qon keeps one stack on a bot: no change of the tanks.
// - Primordius' pools: his script hands them to the bots nearby.
namespace MopDungeonBots
{
namespace
{
enum ThroneOfThunderIds : uint32
{
    // On the way to Horridon
    SPELL_DRAZKIL_STORMCLOUD = 139900,           // 10 min on two players, until he is dead

    // Jin'rokh the Breaker
    NPC_JINROKH = 69465,
    NPC_JINROKH_CONDUCTIVE_WATER = 69469,
    NPC_JINROKH_LIGHTNING_FISSURE = 69609,
    SPELL_JINROKH_LIGHTNING_STORM = 137313,      // 2.5 s cast, 15 s
    SPELL_JINROKH_ELECTRIFIED = 137978,          // on a pool after the storm
    SPELL_JINROKH_FOCUSED_LIGHTNING = 137422,    // on the player whom the ball follows
    SPELL_JINROKH_STATIC_WOUND = 138349,         // on his victim, ten at a time

    // Horridon
    NPC_HORRIDON = 68476,
    NPC_HORRIDON_JALAK = 69374,
    NPC_HORRIDON_DINOMANCER = 69221,
    NPC_HORRIDON_VENOM_PRIEST = 69164,
    NPC_HORRIDON_VENOMOUS_EFFUSION = 69314,
    NPC_HORRIDON_NOVA_TOTEM = 69215,
    NPC_HORRIDON_BEAST_SHAMAN = 69176,
    NPC_HORRIDON_WASTEWALKER = 69175,
    NPC_HORRIDON_FROZEN_WARLORD = 69178,
    SPELL_HORRIDON_DOUBLE_SWIPE = 136741,
    SPELL_HORRIDON_CHARGE_SWIPE = 136770,
    SPELL_HORRIDON_TRIPLE_PUNCTURE = 136767,

    // Council of Elders
    NPC_COUNCIL_SUL = 69078,
    NPC_COUNCIL_MALAKK = 69131,
    NPC_COUNCIL_MARLI = 69132,
    NPC_COUNCIL_KAZRAJIN = 69134,
    NPC_COUNCIL_LIVING_SAND = 69153,
    NPC_COUNCIL_CHARGE_MARKER = 69453,
    NPC_COUNCIL_BLESSED_SPIRIT = 69480,
    NPC_COUNCIL_SHADOWED_SPIRIT = 69548,
    NPC_COUNCIL_TWISTED_FATE_1 = 69740,
    NPC_COUNCIL_TWISTED_FATE_2 = 69746,
    SPELL_COUNCIL_POSSESSED = 136442,
    SPELL_COUNCIL_FIRST_QUICKSAND = 136851,
    SPELL_COUNCIL_QUICKSAND = 137572,
    SPELL_COUNCIL_MARKED_SOUL = 137359,          // on the player whom the shadowed spirit hunts
    SPELL_COUNCIL_BITING_COLD = 136992,
    SPELL_COUNCIL_FROSTBITE = 136922,
    SPELL_COUNCIL_FRIGID_ASSAULT = 136903,       // on Malakk's victim, the fifteenth stuns
    SPELL_COUNCIL_DISCHARGE = 137166,            // heroic, on Kazra'jin

    // Tortos
    NPC_TORTOS = 67977,
    NPC_TORTOS_WHIRL_TURTLE = 67966,

    // Megaera
    NPC_MEGAERA_FLAMING_HEAD = 70212,
    NPC_MEGAERA_FROZEN_HEAD = 70235,
    NPC_MEGAERA_VENOMOUS_HEAD = 70247,
    NPC_MEGAERA_ARCANE_HEAD = 70252,             // heroic
    NPC_MEGAERA_NETHER_WYRM = 70507,             // heroic
    NPC_MEGAERA_ICY_GROUND = 70446,
    NPC_MEGAERA_TORRENT_OF_ICE = 70439,
    SPELL_MEGAERA_TORRENT_OF_ICE = 139857,       // on the player whom the beam follows
    SPELL_MEGAERA_CINDERS = 139822,

    // Ji-Kun
    NPC_JIKUN = 69712,
    NPC_JIKUN_FEED_POOL = 68188,
    NPC_JIKUN_JUVENILE = 70095,
    NPC_JIKUN_NEST_GUARDIAN = 70134,             // heroic
    SPELL_JIKUN_INFECTED_TALONS = 140092,

    // Durumu the Forgotten
    NPC_DURUMU = 68036,
    NPC_DURUMU_POOL = 45979,                     // a general bunny; the lights in his maze are others of them
    NPC_DURUMU_CRIMSON_FOG = 69050,
    NPC_DURUMU_AMBER_FOG = 69051,                // heroic
    NPC_DURUMU_WANDERING_EYE = 68024,            // heroic
    NPC_DURUMU_AZURE_FOG = 69052,                // its death costs everybody 64,000-74,000
    SPELL_DURUMU_POOL_LOOK = 140506,
    SPELL_DURUMU_LINGERING_GAZE = 134626,        // 3.5 s on two players (25 players: five)
    SPELL_DURUMU_SERIOUS_WOUND = 133767,

    // Numbers of the encounters in throne_of_thunder_dc.h
    ENCOUNTER_IRON_QON = 9,
    ENCOUNTER_TWIN_CONSORTS = 10,
    ENCOUNTER_LEI_SHEN = 11,

    // Scenery of the Consorts and of Lei Shen: the display says what it is
    NPC_THRONE_SCENERY = 69147,

    // Primordius
    NPC_PRIMORDIUS = 69017,
    NPC_PRIMORDIUS_FLUID = 69069,
    NPC_PRIMORDIUS_HORROR = 69070,           // heroic
    SPELL_MALFORMED_BLOOD = 136050,

    // Dark Animus
    NPC_DARK_ANIMUS = 69427,
    NPC_ANIMUS_GOLEM = 69701,
    NPC_ANIMUS_LARGE_GOLEM = 69700,
    NPC_ANIMUS_MASSIVE_GOLEM = 69699,
    SPELL_ANIMUS_EXPLOSIVE_SLAM = 138569,

    // Iron Qon
    NPC_QON_QUETZAL = 68080,
    NPC_QON_LIGHTNING_CLOUD = 70660,
    SPELL_QON_LIGHTNING_STORM = 136192,
    SPELL_QON_FIRE_PATCH = 134758,           // dynamic objects of the spears
    SPELL_QON_STORM_PATCH = 136421,
    SPELL_QON_FROST_PATCH = 136451,

    // Twin Consorts
    NPC_LULIN = 68905,
    NPC_SUEN = 68904,
    NPC_CONSORTS_BEAST_OF_NIGHTMARES = 69479,
    NPC_CONSORTS_ICE_COMET = 69596,
    SPELL_SUEN_BLAZING_RADIANCE = 139412,    // on her, one more every two seconds of the day
    SPELL_SUEN_NUCLEAR_INFERNO = 137491,     // heroic: 4 s cast, then 8 s
    DISPLAY_SUEN_FIRE = 30998,

    // Lei Shen
    NPC_LEI_SHEN = 68397,
    NPC_LEI_SHEN_BALL_LIGHTNING = 69232,
    NPC_LEI_SHEN_LESSER_DIFFUSED = 69012,
    NPC_LEI_SHEN_DIFFUSED = 69013,
    NPC_LEI_SHEN_GREATER_DIFFUSED = 69014,
    NPC_LEI_SHEN_UNHARNESSED_POWER = 69133,
    SPELL_LEI_SHEN_DECAPITATED = 134916,
    SPELL_LEI_SHEN_FUSION_SLASH = 136478,
    SPELL_LEI_SHEN_LIGHTNING_WHIP = 136850,  // 4 s cast, he keeps the facing
    SPELL_LEI_SHEN_OVERWHELMING_POWER = 136913,  // on him in the last phase
    SPELL_LEI_SHEN_ELECTRICAL_SHOCK = 136914,
    DISPLAY_LEI_SHEN_PUDDLE = 23310,
    DISPLAY_LEI_SHEN_WHIP_BALL = 48108,
    // Types of the instance script: the floor of a quarter
    DATA_LEI_SHEN_FLOOR_SOUTH = 129,
    DATA_LEI_SHEN_FLOOR_NORTH = 130,
    DATA_LEI_SHEN_FLOOR_WEST = 131,
    DATA_LEI_SHEN_FLOOR_EAST = 132,

    // Ra-den (heroic)
    NPC_RA_DEN = 69473,
    NPC_RA_DEN_ESSENCE_OF_ANIMA = 69869,
    NPC_RA_DEN_ESSENCE_OF_VITA = 69870,
    NPC_RA_DEN_SANGUINE_HORROR = 69871,
    NPC_RA_DEN_CRACKLING_STALKER = 69872,
    NPC_RA_DEN_CORRUPTED_ANIMA = 69957,
    NPC_RA_DEN_CORRUPTED_VITA = 69958,

    // On the way to Lei Shen
    NPC_THUNDER_LORD = 69821,
    NPC_LIGHTNING_GUARDIAN = 69834,
    SPELL_CONDUCTIVE_SHIELD = 140296,        // 10 s of every 20 s, the two take turns
};

constexpr HazardRule HAZARDS[] = {
    // Jin'rokh. After a storm a pool is 34 yd wide (FullRadius), takes 2 % a second from bots and makes nature damage
    // 80 % worse (138470). The middle of the room, where the tank holds him, lies more than 36 yd from every pool.
    {NPC_JINROKH_CONDUCTIVE_WATER, 34.5f, SPELL_JINROKH_ELECTRIFIED},
    // The ball bursts through the whole pool if its player stands in one (137530): 20 % for everybody in it. A pool
    // reaches 3.3 yd for each point of its scale.
    {NPC_JINROKH_CONDUCTIVE_WATER, 1.0f, 0, false, ROLE_NOT_TANK, SPELL_JINROKH_FOCUSED_LIGHTNING, 1, 3.3f},
    // Strikes within 2 yd each second, 5 % for bots, and has no aura that the generic AI sees.
    {NPC_JINROKH_LIGHTNING_FISSURE, 3.0f},
    // Council. SuckIn: 7.4 yd round a sand that has fallen, 3 % a second for bots.
    {NPC_COUNCIL_LIVING_SAND, 8.5f, SPELL_COUNCIL_FIRST_QUICKSAND},
    {NPC_COUNCIL_LIVING_SAND, 8.5f, SPELL_COUNCIL_QUICKSAND},
    // Here Kazra'jin lands: 5 yd, about 20,000 and a knock back (137122). On his way he strikes within 4 yd, 30 %.
    {NPC_COUNCIL_CHARGE_MARKER, 6.5f, 0, false, ROLE_NOT_TANK},
    // Its gift takes 60 % at 5 yd. It is slower than its player and leaps after 20 s.
    {NPC_COUNCIL_SHADOWED_SPIRIT, 14.0f, 0, false, ROLE_NOT_TANK, SPELL_COUNCIL_MARKED_SOUL},
    // Megaera. A patch of ice: 8.2 yd by script, 3 % a second for bots and a slow. Its visual has no damage effect.
    {NPC_MEGAERA_ICY_GROUND, 9.0f},
    // The beam follows its player at 4.5 yd a second and strikes within 5 yd: 3 % twice a second for bots.
    {NPC_MEGAERA_TORRENT_OF_ICE, 11.0f, 0, false, ROLE_NOT_TANK, SPELL_MEGAERA_TORRENT_OF_ICE},
    // Ji-Kun. 3.6 yd (npc_ji_kun_feed_pool), 4 % a second for bots. After three seconds the player is slimed as well:
    // 34,000 in 15 s and more damage from the next pools.
    {NPC_JIKUN_FEED_POOL, 4.6f},
    // Durumu. PoolRadius: 5 yd for 40 s, 4 % a second for bots.
    {NPC_DURUMU_POOL, 6.0f, SPELL_DURUMU_POOL_LOOK},
};

constexpr ConeRule CONES[] = {
    // Horridon. 104 degrees in all, 35 yd (136739), at most 30 % for a bot. It strikes after the cast, while he carries
    // the aura. The blow behind him (136740) comes at the same time. The safe wedges at his sides are 76 degrees each.
    {NPC_HORRIDON, SPELL_HORRIDON_DOUBLE_SWIPE, SPELL_HORRIDON_DOUBLE_SWIPE, 52.0f, 35.0f, 0, ROLE_ALL, true},
    {NPC_HORRIDON, SPELL_HORRIDON_CHARGE_SWIPE, SPELL_HORRIDON_CHARGE_SWIPE, 52.0f, 35.0f, 0, ROLE_ALL, true},
    {NPC_HORRIDON, SPELL_HORRIDON_DOUBLE_SWIPE, SPELL_HORRIDON_DOUBLE_SWIPE, 52.0f, 35.0f, 0, ROLE_ALL, true, 180.0f},
    {NPC_HORRIDON, SPELL_HORRIDON_CHARGE_SWIPE, SPELL_HORRIDON_CHARGE_SWIPE, 52.0f, 35.0f, 0, ROLE_ALL, true, 180.0f},
    // A line of 80 yd, 3 yd to each side (spell_lei_shen_lightning_whip): 134,219, a bot at most 30 % of its health.
    // 8 degrees are 3 yd at 21 yd; nearer to him the margin of the rule makes up for it.
    {NPC_LEI_SHEN, SPELL_LEI_SHEN_LIGHTNING_WHIP, 0, 8.0f, 80.0f, 0, ROLE_NOT_TANK},
};

constexpr SafeZoneRule SAFE_ZONES[] = {
    // Lightning Storm: 16,000 a second for 15 s on everybody, 80 % more in a pool. He stands in the middle of the room,
    // the only place that no pool reaches.
    {NPC_JINROKH, SPELL_JINROKH_LIGHTNING_STORM, SPELL_JINROKH_LIGHTNING_STORM, NPC_JINROKH, 2.0f, 2.3f, ROLE_ALL,
     1.0f},
};

constexpr SpreadRule SPREADS[] = {
    // Draz'kil. 11,472 every three seconds within 10 yd of each carrier (139901), and he makes two more every 15-25 s.
    {SPELL_DRAZKIL_STORMCLOUD, 11.5f},
    // Jin'rokh. The ball bursts within 8 yd of its player, up to 30 % for a bot (137374).
    {SPELL_JINROKH_FOCUSED_LIGHTNING, 9.0f},
    // Council, Malakk. 4 yd round the player: 5 % every two seconds, and 5 % each second.
    {SPELL_COUNCIL_BITING_COLD, 6.0f},
    {SPELL_COUNCIL_FROSTBITE, 6.0f},
    // Megaera. Where it ends or is dispelled a pool of 5 yd stays (139836).
    {SPELL_MEGAERA_CINDERS, 8.0f},
    // Durumu. It bursts within 15 yd of its player (133793), 11,500 for each of them, and leaves a pool there.
    {SPELL_DURUMU_LINGERING_GAZE, 16.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Caw (134375): 8 yd, 62,000-76,000, at most 20 % for a bot. Every 16 s on two who stand back (25 players: five).
    {NPC_JIKUN, 9.0f},
    // Four Crashing Stars (137129) at once on people at range, 44,739 within 8 yd each: who stands together takes all.
    {NPC_LULIN, 10.0f},
    // Light of Day (137403), 8 yd round one of them.
    {NPC_SUEN, 10.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Horridon. Jalak's cry hits everybody for 22,944, half as much again each time. The dinomancer heals him, and a
    // wounded one drops the orb that shuts the door. The priest's venom and his effusions hit the whole raid.
    {NPC_HORRIDON, 0, {NPC_HORRIDON_JALAK, NPC_HORRIDON_DINOMANCER, NPC_HORRIDON_VENOM_PRIEST,
                       NPC_HORRIDON_VENOMOUS_EFFUSION}},
    {NPC_HORRIDON, 0, {NPC_HORRIDON_NOVA_TOTEM, NPC_HORRIDON_BEAST_SHAMAN, NPC_HORRIDON_WASTEWALKER,
                       NPC_HORRIDON_FROZEN_WARLORD}},
    // Council. The hunting spirit first, then the fates (each hurts everybody every three seconds), then the spirit
    // that heals the elders.
    {NPC_COUNCIL_MARLI, 0, {NPC_COUNCIL_SHADOWED_SPIRIT, NPC_COUNCIL_TWISTED_FATE_1, NPC_COUNCIL_TWISTED_FATE_2}},
    {NPC_COUNCIL_MARLI, 0, {NPC_COUNCIL_BLESSED_SPIRIT}, ROLE_RANGED_DPS},
    // Heroic: damage on Kazra'jin comes back on the whole raid for 20 s, so another elder instead.
    {NPC_COUNCIL_KAZRAJIN, SPELL_COUNCIL_DISCHARGE, {NPC_COUNCIL_MALAKK, NPC_COUNCIL_MARLI, NPC_COUNCIL_SUL}},
    // A quarter of the possessed elder's health drives Gara'jal's soul out of him. At full power (68 s) he takes 2,300
    // a second from everybody, a tenth more each second.
    {NPC_COUNCIL_MALAKK, SPELL_COUNCIL_POSSESSED, {NPC_COUNCIL_MALAKK}},
    {NPC_COUNCIL_MARLI, SPELL_COUNCIL_POSSESSED, {NPC_COUNCIL_MARLI}},
    {NPC_COUNCIL_KAZRAJIN, SPELL_COUNCIL_POSSESSED, {NPC_COUNCIL_KAZRAJIN}},
    {NPC_COUNCIL_SUL, SPELL_COUNCIL_POSSESSED, {NPC_COUNCIL_SUL}},
    // Tortos. Only the shell of a beaten turtle stops his breath: 34,000 twice a second on everybody. Three come 21 s
    // after the start and then every 60 s, the first breath after 45 s. A beaten one has left the fight.
    {.bossEntry = NPC_TORTOS,
     .bossAura = 0,
     .addEntries = {NPC_TORTOS_WHIRL_TURTLE},
     .onlyInCombat = true,
     .sameTarget = true},
    // Megaera. The poison head lives on: for each dead one the fog sends acid rain, up to 25 % on the whole raid. For a
    // dead fire or frost head it aims at one player. The heads that are left take turns.
    {NPC_MEGAERA_VENOMOUS_HEAD, 0, {NPC_MEGAERA_NETHER_WYRM, NPC_MEGAERA_FROZEN_HEAD, NPC_MEGAERA_FLAMING_HEAD,
                                    NPC_MEGAERA_ARCANE_HEAD}},
    // Ji-Kun. Each juvenile cheeps at somebody every 5-15 s (140129), 10 yd, 20 % for bots, and one more comes every
    // 40 s. In sight only: with three players in the raid some stay in the nests below.
    {.bossEntry = NPC_JIKUN,
     .bossAura = 0,
     .addEntries = {NPC_JIKUN_JUVENILE, NPC_JIKUN_NEST_GUARDIAN},
     .needsSight = true},
    // Durumu. The beams go on until three crimson fogs are dead. Heroic: the amber fog bursts for 64,000-74,000 on
    // everybody (136123) if the yellow beam, which shows it for about seven seconds, leaves it alive.
    // The azure fog (69052) has to live: its death does the same (136124).
    {NPC_DURUMU, 0, {NPC_DURUMU_AMBER_FOG, NPC_DURUMU_CRIMSON_FOG, NPC_DURUMU_WANDERING_EYE}},
    // Heroic: blows up when it comes within 8 yd of him, for 45 % of a bot's health.
    {NPC_PRIMORDIUS, 0, {NPC_PRIMORDIUS_HORROR}, ROLE_RANGED_DPS},
    // The second tank holds it.
    {.bossEntry = NPC_PRIMORDIUS,
     .bossAura = 0,
     .addEntries = {NPC_PRIMORDIUS_HORROR},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    // Not the fluids: ten every 14 s have more health together than he has, he rages after 8 minutes, and one of twelve
    // that die leaves a pool that makes him evolve at once. Tanks would run after them and pull him along.
    {NPC_PRIMORDIUS, 0, {NPC_PRIMORDIUS}, ROLE_TANK | ROLE_DPS},
    // Awake golems only, the others cannot be attacked. A massive one gives him 36 anima when it dies: never those.
    {NPC_DARK_ANIMUS, 0, {NPC_ANIMUS_GOLEM, NPC_ANIMUS_LARGE_GOLEM, NPC_DARK_ANIMUS}},
    // It hunts the one who holds Lu'lin.
    {NPC_LULIN, 0, {NPC_CONSORTS_BEAST_OF_NIGHTMARES}, ROLE_TANK},
    // Each ball jumps at somebody every 4.5 s for 33,554, and has 1/300 of his health.
    {NPC_LEI_SHEN, 0, {NPC_LEI_SHEN_BALL_LIGHTNING, NPC_LEI_SHEN_GREATER_DIFFUSED, NPC_LEI_SHEN_DIFFUSED,
        NPC_LEI_SHEN_LESSER_DIFFUSED}, ROLE_RANGED_DPS},
    {NPC_LEI_SHEN, 0, {NPC_LEI_SHEN_UNHARNESSED_POWER}, ROLE_RANGED_DPS},
    {.bossEntry = NPC_LEI_SHEN,
     .bossAura = 0,
     .addEntries = {NPC_LEI_SHEN_GREATER_DIFFUSED, NPC_LEI_SHEN_DIFFUSED, NPC_LEI_SHEN_LESSER_DIFFUSED,
                    NPC_LEI_SHEN_UNHARNESSED_POWER},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    // Tanks would run after the balls. While he stands in the middle nobody can attack him, and all take the adds.
    {NPC_LEI_SHEN, 0, {NPC_LEI_SHEN}, ROLE_TANK | ROLE_MELEE_DPS},
    // He takes the essence that lives. With anima everybody loses 16,060 a second, with vita the raid is hit once.
    // The horror strikes everybody each second while nobody stands before it.
    {NPC_RA_DEN, 0, {NPC_RA_DEN_ESSENCE_OF_ANIMA, NPC_RA_DEN_SANGUINE_HORROR}},
    // An essence that he has called makes him 10 % stronger when it arrives. The stalker burns those within 8 yd when
    // it dies.
    {NPC_RA_DEN, 0, {NPC_RA_DEN_CORRUPTED_ANIMA, NPC_RA_DEN_CORRUPTED_VITA, NPC_RA_DEN_CRACKLING_STALKER},
        ROLE_RANGED_DPS},
    {.bossEntry = NPC_RA_DEN,
     .bossAura = 0,
     .addEntries = {NPC_RA_DEN_SANGUINE_HORROR, NPC_RA_DEN_CRACKLING_STALKER},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    // The first tank keeps him in the middle.
    {NPC_RA_DEN, 0, {NPC_RA_DEN}, ROLE_TANK | ROLE_DPS},
    // One shield is up at a time (UpdateAI of both): attack the other one.
    {NPC_THUNDER_LORD, SPELL_CONDUCTIVE_SHIELD, {NPC_LIGHTNING_GUARDIAN}, ROLE_TANK | ROLE_DPS},
    {NPC_LIGHTNING_GUARDIAN, SPELL_CONDUCTIVE_SHIELD, {NPC_THUNDER_LORD}, ROLE_TANK | ROLE_DPS},
};

constexpr HoldFireRule HOLD_FIRES[] = {
    // Heroic: damage on Kazra'jin comes back on the whole raid, up to 10 % a second.
    {NPC_COUNCIL_KAZRAJIN, SPELL_COUNCIL_DISCHARGE},
    // Once a second a blow at the shield is answered (140301): 17,895 on whoever struck and everybody within 6 yd.
    {NPC_THUNDER_LORD, SPELL_CONDUCTIVE_SHIELD},
    {NPC_LIGHTNING_GUARDIAN, SPELL_CONDUCTIVE_SHIELD},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    // Jin'rokh: Center of his script. No pool reaches it, and the storm starts there.
    {NPC_JINROKH, 0, 0, 5892.16f, 6263.58f, 124.70f, 8.0f},
    // Tortos stands still at (6038.69, 4923.87) and looks north; this is 22 yd in front of him. With nobody in his
    // reach he rages (136010).
    {NPC_TORTOS, 0, 0, 6040.10f, 4945.80f, -61.20f, 8.0f},
    // RoomCenter of boss_ra_den_dc.cpp. He sleeps 68 yd to the west of it. The essences come from 56 yd on opposite
    // sides, and he takes the first that reaches him: in the middle the raid has about 9 to 13 s.
    {NPC_RA_DEN, 0, 0, 5448.4f, 4656.1f, -2.5f, 8.0f},
};

constexpr UseRule USES[] = {
    // The click frees the one in the storm (6,710 a second, stunned). A bot gets free after 8 s, a player after 30.
    {NPC_QON_QUETZAL, 0, NPC_QON_LIGHTNING_CLOUD, false, SPELL_QON_LIGHTNING_STORM, 30.0f, 1, ROLE_RANGED_DPS},
};

constexpr TankSwapRule TANK_SWAPS[] = {
    // Jin'rokh: ten stacks every 22 s, one goes every three seconds. Each blow of his on who carries them hurts the
    // raid by 459 for each stack.
    {NPC_JINROKH, SPELL_JINROKH_STATIC_WOUND, 5},
    // Horridon: every 10-15 s, 85,000-99,000 before armour and 10 % more for each stack, 90 s.
    {NPC_HORRIDON, SPELL_HORRIDON_TRIPLE_PUNCTURE, 6},
    // Council, Malakk: fifteen stacks stun, they last 15 s.
    {NPC_COUNCIL_MALAKK, SPELL_COUNCIL_FRIGID_ASSAULT, 8},
    // Ji-Kun: every blow of hers adds one, 4,589 every three seconds, and none runs out while she goes on: 46,000 a
    // second after a minute. They last 10 s.
    {NPC_JIKUN, SPELL_JIKUN_INFECTED_TALONS, 8},
    // Durumu: 10 % less healing for each, one every 13 s, 60 s. With four of them the change comes when those of the
    // other tank have run out.
    {NPC_DURUMU, SPELL_DURUMU_SERIOUS_WOUND, 4},
    // One more every 15 s for 60 s, 4,589 every 3 s each.
    {NPC_PRIMORDIUS, SPELL_MALFORMED_BLOOD, 3},
    // 39,146 and 50 % more for each stack of the last 25 s, cast every 12.5 to 25 s.
    {NPC_ANIMUS_MASSIVE_GOLEM, SPELL_ANIMUS_EXPLOSIVE_SLAM, 3},
    // Twice the physical damage for 30 s.
    {NPC_LEI_SHEN, SPELL_LEI_SHEN_DECAPITATED, 1},
    // 89,479, and the next one within 60 s twice as much; he strikes every 42 s.
    {NPC_LEI_SHEN, SPELL_LEI_SHEN_FUSION_SLASH, 1},
    // Last phase: one stack for every blow, 1,117 a second each, gone after 8 s without a blow.
    {NPC_LEI_SHEN, SPELL_LEI_SHEN_ELECTRICAL_SHOCK, 10},
};

constexpr IgnoreRule IGNORES[] = {
    // Passive adds have no victim, and that lures tanks away from the boss.
    {NPC_TORTOS_WHIRL_TURTLE, 0, ROLE_TANK},
    {NPC_COUNCIL_BLESSED_SPIRIT, 0, ROLE_TANK},
    {NPC_COUNCIL_SHADOWED_SPIRIT, 0, ROLE_TANK},
    {NPC_COUNCIL_TWISTED_FATE_1, 0, ROLE_TANK},
    {NPC_COUNCIL_TWISTED_FATE_2, 0, ROLE_TANK},
    // Only a player with the blue beam uncovers it.
    {NPC_DURUMU_AZURE_FOG, 0, ROLE_ALL, true},
    // Primordius' fluids, see his row; the balls jump at whoever is near; the essence of
    // vita has to live.
    {NPC_PRIMORDIUS_FLUID, 0, ROLE_TANK | ROLE_DPS},
    {NPC_ANIMUS_MASSIVE_GOLEM, 0, ROLE_DPS},
    {NPC_LEI_SHEN_BALL_LIGHTNING, 0, ROLE_TANK | ROLE_MELEE_DPS},
    {NPC_RA_DEN_ESSENCE_OF_VITA, 0, ROLE_ALL, true},
};

constexpr TankSplitRule TANK_SPLITS[] = {
    // The poison and the fire head are 57 yd apart. A head that reaches nobody hits a random player's place for 57,000.
    {{NPC_MEGAERA_FLAMING_HEAD, NPC_MEGAERA_FROZEN_HEAD, NPC_MEGAERA_VENOMOUS_HEAD, NPC_MEGAERA_ARCANE_HEAD}},
    // Kazra'jin leaps around, nobody holds him.
    {{NPC_COUNCIL_SUL, NPC_COUNCIL_MALAKK, NPC_COUNCIL_MARLI}},
};

// Circles on the floor that the generic avoidance does not see

struct Circle
{
    Position Centre;
    float Radius;
};

constexpr float CIRCLE_SCAN = 14.0f;
// The bot leaves this far before the edge, and goes this far past it.
constexpr float CIRCLE_ENTER_MARGIN = 0.3f;
constexpr float CIRCLE_EXIT_MARGIN = 1.0f;
constexpr float CASTER_REACH = 28.0f;
constexpr uint32 CIRCLE_ANGLES = 12;

Position GetPointFrom(Position const& centre, float distance, float angle, float z)
{
    return Position(centre.GetPositionX() + std::cos(angle) * distance,
                    centre.GetPositionY() + std::sin(angle) * distance, z);
}

bool IsFree(Position const& spot, std::vector<Circle> const& circles, float margin)
{
    return std::none_of(circles.begin(), circles.end(), [&spot, margin](Circle const& circle)
    {
        return spot.GetExactDist2d(&circle.Centre) < circle.Radius + margin;
    });
}

// The nearest place outside of all circles, if there is one in reach of the target.
SpecialSpot FindStepAside(Player* bot, std::vector<Circle> const& circles, SpecialSpot const& last)
{
    // The step under way goes on to its end, or the bot would stop at the edge.
    if (last.active && !last.hold && bot->isMoving() && bot->GetExactDist2d(&last.spot) < CIRCLE_SCAN &&
        IsFree(last.spot, circles, CIRCLE_ENTER_MARGIN) && bot->GetExactDist2d(&last.spot) > 0.8f)
        return last;

    if (IsFree(*bot, circles, CIRCLE_ENTER_MARGIN))
        return {};

    Unit* target = ObjectAccessor::GetUnit(*bot, bot->GetTarget());
    float reach = 0.0f;
    if (target && bot->IsValidAttackTarget(target))
        reach = (GetRole(bot) & ROLE_RANGED) ? CASTER_REACH + target->GetCombatReach() : bot->GetMeleeRange(target);

    for (bool const inReach : {true, false})
    {
        if (inReach && reach <= 0.0f)
            continue;

        GroundLooks looks(bot);
        for (float const distance : {3.0f, 5.0f, 7.0f, 9.0f, 12.0f})
            for (uint32 i = 0; i < CIRCLE_ANGLES; ++i)
            {
                float const angle = bot->GetOrientation() + 2.0f * float(M_PI) * float(i) / float(CIRCLE_ANGLES);
                Position spot = GetPointFrom(*bot, distance, angle, bot->GetPositionZ());
                // The second round takes only the places that the first one left out.
                bool const isInReach = reach > 0.0f && target->GetExactDist2d(&spot) <= reach;
                if (isInReach != inReach || !IsFree(spot, circles, CIRCLE_EXIT_MARGIN))
                    continue;

                if (looks.Find(spot) && IsFree(spot, circles, CIRCLE_ENTER_MARGIN))
                    return {true, spot};
            }
    }

    return {};
}

// Iron Qon

Position const QON_CENTER = {6045.47f, 4693.22f, 142.92f, 0.0f};
// Where Quet'zal hangs in the air for 23 s (StormPlace).
Position const QON_STORM_PLACE = {6045.69f, 4707.01f, 167.71f, 0.0f};
// Within 30 yd of the middle a bot loses 3 % every 2 s, and more to the cyclones. The floor ends at 40 yd in the north.
constexpr float QON_STORM_EDGE = 33.0f;
constexpr float QON_STORM_SPOT = 35.0f;
// PatchRadius: measured from the middle of the player.
constexpr float QON_PATCH_RADIUS = 2.3f;

// Melee and tanks cannot reach him up there.
SpecialSpot FindWindStormSpot(Player* bot, std::vector<Circle> const& patches)
{
    if (GetRole(bot) & ROLE_RANGED)
        return {};

    std::list<Creature*> const quetzals = GetLiving(bot, NPC_QON_QUETZAL, 100.0f);
    if (quetzals.empty() || quetzals.front()->GetExactDist(&QON_STORM_PLACE) > 5.0f)
        return {};

    if (bot->GetExactDist2d(&QON_CENTER) > QON_STORM_EDGE && IsFree(*bot, patches, 0.0f))
        return {true, bot->GetPosition(), false, true};

    float const angle = QON_CENTER.GetAngle(bot);
    for (float const turn : {0.0f, 0.2f, -0.2f, 0.4f, -0.4f, 0.6f, -0.6f})
    {
        Position spot = GetPointFrom(QON_CENTER, QON_STORM_SPOT, angle + turn, bot->GetPositionZ());
        if (IsFree(spot, patches, CIRCLE_ENTER_MARGIN) && FindGround(bot, spot))
            return {true, spot};
    }

    return {};
}

// The spears leave five arms of patches for 45 s: 5,591 every 2.5 s, and the fire (137668) burns on for 15 s, 3,354 a
// second for each of two stacks. A friendly spear casts them, so the generic avoidance does not see them.
SpecialSpot FindIronQonSpot(Player* bot, SpecialSpot const& last)
{
    std::vector<Circle> patches;
    for (uint32 const spell : {SPELL_QON_FIRE_PATCH, SPELL_QON_STORM_PATCH, SPELL_QON_FROST_PATCH})
        for (Position const& place : EncounterHelpers::GetDynamicObjectPositions(bot, CIRCLE_SCAN, spell))
            patches.push_back({place, QON_PATCH_RADIUS});

    SpecialSpot const storm = FindWindStormSpot(bot, patches);
    return storm.active ? storm : FindStepAside(bot, patches, last);
}

// Twin Consorts

// FireRadius 3 and the reach of the player.
constexpr float SUEN_FIRE_RADIUS = 4.5f;
constexpr float SUEN_COMET_SCAN = 60.0f;
constexpr uint32 SUEN_RADIANCE_LIMIT = 3;
// A comet cools her within 8 yd. She stops 11 yd before her victim (both reaches and half a yard).
constexpr float SUEN_COOL_DISTANCE = 6.5f;
constexpr float SUEN_TANK_BEHIND_ICE = 5.0f;
// In the shadow: behind the comet, less than 2.5 yd to the side, within 6.5 yd of it (GiveShadow).
constexpr float SUEN_SHADOW_BEHIND_ICE = 4.0f;

Creature* FindComet(Player* bot, Unit* from)
{
    Creature* nearest = nullptr;
    for (Creature* comet : GetLiving(bot, NPC_CONSORTS_ICE_COMET, SUEN_COMET_SCAN))
        if (!nearest || from->GetExactDist2d(comet) < from->GetExactDist2d(nearest))
            nearest = comet;

    return nearest;
}

// On the far side of the comet, seen from her.
SpecialSpot GetSpotBehindIce(Creature* suen, Creature* comet, float distance)
{
    return {true, GetPointFrom(*comet, distance, suen->GetAngle(comet), comet->GetPositionZ())};
}

// Blazing Radiance: 5 % more fire damage every two seconds. In a raid of bots every comet cools her wherever she is;
// with a player among them only beside her, so the tank takes her there.
SpecialSpot FindCoolingSpot(Player* bot, Creature* suen)
{
    if (GetSpellStacks(suen, SPELL_SUEN_BLAZING_RADIANCE) < SUEN_RADIANCE_LIMIT)
        return {};

    std::vector<Player*> const members = GetOtherMembers(bot);
    if (std::all_of(members.begin(), members.end(), [](Player* member) { return GET_PLAYERBOT_AI(member) != nullptr; }))
        return {};

    Creature* comet = FindComet(bot, suen);
    return comet && suen->GetExactDist2d(comet) > SUEN_COOL_DISTANCE
               ? GetSpotBehindIce(suen, comet, SUEN_TANK_BEHIND_ICE)
               : SpecialSpot();
}

SpecialSpot FindConsortsSpot(Player* bot, SpecialSpot const& last)
{
    if (Creature* suen = FindEngagedBoss(bot, NPC_SUEN))
    {
        if (GetRole(bot) == ROLE_TANK)
        {
            if (suen->GetVictim() == bot)
            {
                SpecialSpot const cooling = FindCoolingSpot(bot, suen);
                if (cooling.active)
                    return cooling;
            }
        }
        // Heroic: eight times 22,369 on everybody (a bot 8 % of its health) who is not in the shadow of a comet.
        else if (IsCasting(suen, SPELL_SUEN_NUCLEAR_INFERNO) || HasSpellAura(suen, SPELL_SUEN_NUCLEAR_INFERNO))
            if (Creature* comet = FindComet(bot, bot))
                return GetSpotBehindIce(suen, comet, SUEN_SHADOW_BEHIND_ICE);
    }

    // Flames of Passion: a line of fires for 30 s, 3 % of a bot's health every second.
    std::vector<Circle> fires;
    for (Creature* scenery : GetLiving(bot, NPC_THRONE_SCENERY, CIRCLE_SCAN))
        if (scenery->GetDisplayId() == DISPLAY_SUEN_FIRE)
            fires.push_back({scenery->GetPosition(), SUEN_FIRE_RADIUS});

    return FindStepAside(bot, fires, last);
}

// Lei Shen

Position const LEI_SHEN_CENTER = {5710.45f, 4094.19f, 156.70f, 0.0f};
constexpr float LEI_SHEN_QUARTER_SPOT = 58.0f;
// CheckFloor: 5 yd and the reach of the player.
constexpr float LEI_SHEN_PUDDLE_RADIUS = 6.5f;
// Balls every 8 yd mark the line of a whip, which is 2 yd wide to each side: such circles cover it.
constexpr float LEI_SHEN_WHIP_RADIUS = 4.5f;
// The clouds of a dark quarter are 1.5 times as large and no puddles; a ball that falls is still above the floor.
constexpr float LEI_SHEN_PUDDLE_SCALE = 1.2f;
constexpr float LEI_SHEN_BALL_HEIGHT = 3.0f;

struct LeiShenQuarter
{
    uint32 Floor;
    float Angle;                             // seen from the middle (Conduits)
};

constexpr std::array<LeiShenQuarter, 4> LEI_SHEN_QUARTERS = {{
    {DATA_LEI_SHEN_FLOOR_NORTH, 0.0f},
    {DATA_LEI_SHEN_FLOOR_EAST, -float(M_PI_2)},
    {DATA_LEI_SHEN_FLOOR_SOUTH, float(M_PI)},
    {DATA_LEI_SHEN_FLOOR_WEST, float(M_PI_2)},
}};

// Last phase: two quarters are burnt out, and everybody there loses 2 % a second for the rest of the fight. The floor
// of a burnt one stays lit (EndSupercharge). With his tank this far out he stands 44 yd from the middle, and a circle
// of 31 yd round him lies in the good quarter.
SpecialSpot FindGoodQuarter(Player* bot)
{
    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance)
        return {};

    SpecialSpot best;
    for (LeiShenQuarter const& quarter : LEI_SHEN_QUARTERS)
    {
        GameObject* floor = instance->GetGameObject(quarter.Floor);
        if (!floor || floor->GetGoState() == GO_STATE_ACTIVE)
            continue;

        Position const spot =
            GetPointFrom(LEI_SHEN_CENTER, LEI_SHEN_QUARTER_SPOT, quarter.Angle, LEI_SHEN_CENTER.GetPositionZ());
        if (!best.active || bot->GetExactDist2d(&spot) < bot->GetExactDist2d(&best.spot))
            best = {true, spot};
    }

    return best;
}

SpecialSpot FindLeiShenSpot(Player* bot, SpecialSpot const& last)
{
    if (GetRole(bot) == ROLE_TANK)
        if (Creature* leiShen = FindEngagedBoss(bot, NPC_LEI_SHEN, 0, SPELL_LEI_SHEN_OVERWHELMING_POWER))
            if (leiShen->GetVictim() == bot)
                return FindGoodQuarter(bot);

    // Crashing Thunder leaves a puddle for 45 s, a whip its line for 16 s: 2 % of a bot's health a second, 4 % on the
    // line.
    std::vector<Circle> circles;
    for (Creature* scenery : GetLiving(bot, NPC_THRONE_SCENERY, CIRCLE_SCAN))
    {
        uint32 const display = scenery->GetDisplayId();
        if (display == DISPLAY_LEI_SHEN_PUDDLE && scenery->GetObjectScale() < LEI_SHEN_PUDDLE_SCALE)
            circles.push_back({scenery->GetPosition(), LEI_SHEN_PUDDLE_RADIUS});
        else if (display == DISPLAY_LEI_SHEN_WHIP_BALL &&
                 scenery->GetPositionZ() < LEI_SHEN_CENTER.GetPositionZ() + LEI_SHEN_BALL_HEIGHT)
            circles.push_back({scenery->GetPosition(), LEI_SHEN_WHIP_RADIUS});
    }

    return FindStepAside(bot, circles, last);
}

SpecialSpot FindThroneOfThunderSpot(Player* bot, SpecialSpot const& last)
{
    if (!bot->IsInCombat())
        return {};

    switch (EncounterHelpers::GetBossInProgress(bot, 1098).value_or(0))
    {
        case ENCOUNTER_IRON_QON:
            return FindIronQonSpot(bot, last);
        case ENCOUNTER_TWIN_CONSORTS:
            return FindConsortsSpot(bot, last);
        case ENCOUNTER_LEI_SHEN:
            return FindLeiShenSpot(bot, last);
        default:
            return {};
    }
}
}  // namespace

DungeonRules const RULES_THRONE_OF_THUNDER = {
    .mapId = 1098,
    .strategy = "mop-tot",
    .hazards = HAZARDS,
    .cones = CONES,
    .safeZones = SAFE_ZONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .holdFires = HOLD_FIRES,
    .tankSpots = TANK_SPOTS,
    .uses = USES,
    .tankSwaps = TANK_SWAPS,
    .ignores = IGNORES,
    .tankSplits = TANK_SPLITS,
    .specialSpot = &FindThroneOfThunderSpot,
};
}  // namespace MopDungeonBots
