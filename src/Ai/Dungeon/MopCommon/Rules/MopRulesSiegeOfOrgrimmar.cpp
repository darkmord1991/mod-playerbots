/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

#include "Creature.h"
#include "EncounterHelpers.h"
#include "MopCommonShared.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Playerbots.h"

// Siege of Orgrimmar (map 1136). Scripts in src/server/scripts/DC/Pandaria/SiegeOfOrgrimmar. Radii: SpellRadius.dbc or
// the scripts. The circles that the scripts measure with IsWithinDist2d or GetFighters reach 1.5 yd further, by the
// combat reach of the player.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees Softfoot's noxious pools (143235) and Korgra's poison clouds (147706).
// - The puddles that want healing, the lights and the residues of Norushen, the prisons, gifts and rifts of the Sha of
//   Pride, the towers, turrets and ropes of Galakras: the scripts play them for bots.
// - Blind Hatred: nobody stands closer than 20 yd to the middle of the Amalgam, where the line passes in two seconds.
//   Running ahead of it would cost more than the 28 % of a bot's health.
// - The burning arrows and the tidal waves of the Dragonmaw, Defiled Ground: small and capped for bots.
// - The Flames of Galakrond: the script burns the bots nearest to the goal wherever they stand.
// - Juggernaut: the crawler mines (a bot stamps on them by script), his drills (4 % a second, 2.5 yd, for a moment),
//   and the minute of siege, which hits everybody everywhere.
// - Dark Shamans: a bot under the Falling Ash or outside of it loses the same 30 %. The Foul Stream aims at a place
//   that only its end shows. The Ashen Elementals cannot be attacked.
// - Nazgrim: his Ravager runs at 8 yd a second and is past a bot before it has moved. Bots give him no rage in his
//   defensive stance.
// - Malkorok: the marks of his breath come 2.5 s before it, a bot in the middle of a sector needs 4 s to leave it. One
//   free bot counts for each Imploding Energy, wherever it stands.
// - Spoils of Pandaria: the script puts the bots into the rooms, opens the boxes and pulls the levers. Pools, storms
//   and bombs are nameless marks and hurt a bot only in their first three seconds, or once.
// - Thok: a downed jailer (71658) is not for bots. A bot that took his key would not know what to do with it, and the
//   next prison opens by itself only while the key is on him.
// - The city: what a player walks out of costs a bot at most a quarter of its health (SoOCityTrashAI::DamageDealt).
// - AvoidAoeAction sees the amber pools of Ka'roz (143740), the fires in Stormwind and the ones of Canned Heat.
// - Blackfuse: the script takes bots from the belt, and most hits are capped. The saws cut a bot once per flight. The
//   shredder's Death from Above costs 35 % once: who runs out of 15 yd would be back too early (5 s cast, 2.2 s jump).
// - Paragons: Aim, Multi-Shot, Diminish, Mutate and the gifts of the dead ones.
// - Garrosh: Whirling Corruption costs a bot the same at any distance, Annihilate spares bots in its cone. The iron
//   stars are wanted: nothing else kills the Warbringers under Hellscream's Warsong. So nobody touches the engineers.
// - The realms: the script brings everybody in and out, the dead as well.
namespace MopDungeonBots
{
namespace
{
enum SiegeOfOrgrimmarIds : uint32
{
    // On the way to Immerseus
    NPC_POOLS_VORTEX = 73409,
    NPC_POOLS_FALLEN_POOL_TENDER = 73342,

    // Immerseus
    NPC_IMMERSEUS = 71543,
    NPC_IMMERSEUS_SPLASH = 71544,                    // where a Sha Bolt came down, for 45 s
    NPC_IMMERSEUS_CRACK = 71548,
    NPC_IMMERSEUS_SHA_PUDDLE = 71603,
    SPELL_IMMERSEUS_CORROSIVE_BLAST = 143436,        // 2 s cast, then 45 s on whom it has hit
    SPELL_IMMERSEUS_SWIRL = 143309,                  // 3 s cast, 10 s
    SPELL_IMMERSEUS_SPRAY = 143410,                  // on a crack that sprays, 3 s cast, 10 s

    // The Fallen Protectors
    NPC_PROTECTORS_ROOK = 71475,
    NPC_PROTECTORS_HE = 71479,
    NPC_PROTECTORS_SUN = 71480,
    NPC_PROTECTORS_MISERY = 71476,
    NPC_PROTECTORS_GLOOM = 71477,
    NPC_PROTECTORS_ANGUISH = 71478,
    NPC_PROTECTORS_SORROW = 71481,
    NPC_PROTECTORS_DESPAIR = 71474,
    NPC_PROTECTORS_DESPERATION = 71482,
    NPC_PROTECTORS_DESPAIR_SPAWN = 71712,
    NPC_PROTECTORS_DESPERATION_SPAWN = 71993,
    SPELL_ROOK_VENGEFUL_STRIKES = 144396,            // 1 s cast, 3 s
    SPELL_ROOK_CORRUPTION_KICK = 143007,             // channel, 4 s

    // Before Norushen
    NPC_TERRACE_ZEAL = 72661,
    SPELL_ZEAL_SHA_SMASH = 145944,                   // 3 s cast

    // Norushen
    NPC_NORUSHEN_AMALGAM = 72276,
    NPC_NORUSHEN_MANIFESTATION = 72264,
    NPC_NORUSHEN_ESSENCE = 72263,
    NPC_TRIAL_MANIFESTATION = 71977,
    NPC_TRIAL_ESSENCE = 71976,
    NPC_TRIAL_BALL = 12999,                          // the script hangs the look of the ball on a world trigger
    SPELL_NORUSHEN_SELF_DOUBT = 146124,
    SPELL_TRIAL_TEAR_REALITY = 144482,               // 3 s cast
    SPELL_TRIAL_TEST_OF_SERENITY = 144849,           // on a damage dealer in the trial
    SPELL_TRIAL_BALL_LOOK = 145064,

    // Sha of Pride
    NPC_SHA_OF_PRIDE = 71734,
    NPC_PRIDE_REFLECTION = 72172,
    NPC_PRIDE_MANIFESTATION = 71946,
    SPELL_PRIDE_PRIDE = 144343,                      // on everybody during the fight, its charges are the pride
    SPELL_PRIDE_AURA_OF_PRIDE = 146817,              // 25 s on whoever has 75 pride or more
    SPELL_PRIDE_WOUNDED_PRIDE = 144358,
    SPELL_REFLECTION_RISES = 144784,                 // for 3 s, then it bursts

    // Galakras
    NPC_GALAKRAS_FLAMESLINGER = 72353,
    NPC_GALAKRAS_TOWER_GRUNT = 72941,
    NPC_GALAKRAS_DAGRYN = 72356,
    NPC_GALAKRAS_KRUGRUK = 72357,
    NPC_GALAKRAS_THRANOK = 72355,
    NPC_GALAKRAS_BEACH_SHAMAN = 72958,
    NPC_GALAKRAS_BEACH_TOTEM = 73094,
    NPC_GALAKRAS_BEACH_BANNER = 73088,
    NPC_GALAKRAS_BEACH_DEMOLISHER = 72947,
    NPC_GALAKRAS_BEACH_DRAKE = 72943,
    NPC_GALAKRAS_BEACH_STALKER = 72352,
    SPELL_DAGRYN_MUZZLE_SPRAY = 147825,              // 3 s cast, 1 s
    SPELL_KRUGRUK_ARCING_SMASH = 147688,             // 2 s cast
    SPELL_THRANOK_SKULL_CRACKER = 146848,            // 4.5 s cast
    SPELL_STALKER_SHADOW_ASSAULT = 146868,           // 1 s cast, 6 s
    SPELL_DRAKE_DRAKEFIRE = 148352,                  // stays on a drake that flies

    // DataTypes of siege_of_orgrimmar_dc.h
    ENCOUNTER_SOO_IMMERSEUS = 0,
    ENCOUNTER_SOO_NORUSHEN = 2,

    // The beach and the city
    NPC_SHORE_TIDAL_SHAMAN = 72367,
    NPC_SHORE_HEALING_TIDE_TOTEM = 73086,
    NPC_CITY_DARK_SHAMAN = 72451,
    NPC_CITY_POISON_BOLT_TOTEM = 72562,

    // Iron Juggernaut
    NPC_JUGGERNAUT = 71466,
    NPC_JUGGERNAUT_CUTTER_LASER = 72026,
    NPC_JUGGERNAUT_EXPLOSIVE_TAR = 71950,
    SPELL_JUGGERNAUT_IGNITE_ARMOR = 144467,      // on whom his Flame Vents hit
    SPELL_JUGGERNAUT_LASER_TARGET = 146325,      // on the player whom the laser follows

    // Kor'kron Dark Shamans
    NPC_SHAMANS_HAROMM = 71859,
    NPC_SHAMANS_KARDRIS = 71858,
    NPC_SHAMANS_DARKFANG = 71921,
    NPC_SHAMANS_BLOODCLAW = 71923,
    NPC_SHAMANS_TOXIC_STORM = 71801,
    NPC_SHAMANS_TOXIC_TORNADO = 71817,
    NPC_SHAMANS_FOUL_SLIME = 71825,
    SPELL_SHAMANS_FROSTSTORM_STRIKE = 144215,    // Haromm, on his victim
    SPELL_SHAMANS_WOLF_REND = 144304,            // the wolves, on their victim

    // General Nazgrim
    NPC_NAZGRIM = 71515,
    NPC_NAZGRIM_CRACK = 71697,                   // the start of a crack, it looks along it
    NPC_NAZGRIM_IRONBLADE = 71770,
    NPC_NAZGRIM_ARCWEAVER = 71771,
    NPC_NAZGRIM_ASSASSIN = 71772,
    NPC_NAZGRIM_WARSHAMAN = 71773,
    NPC_NAZGRIM_SNIPER = 71656,                  // heroic
    NPC_NAZGRIM_BANNER = 71626,
    NPC_NAZGRIM_HEALING_TIDE_TOTEM = 71610,
    SPELL_NAZGRIM_SUNDERING_BLOW = 143494,       // on his victim
    SPELL_NAZGRIM_IRONSTORM = 143420,            // on an Ironblade

    // Malkorok
    NPC_MALKOROK = 71454,
    NPC_MALKOROK_ARCING_SMASH = 71455,           // six of them in the middle, one for each sector
    NPC_MALKOROK_LIVING_CORRUPTION = 71644,      // heroic
    SPELL_MALKOROK_ARCING_SMASH = 142815,        // 4 s cast
    SPELL_MALKOROK_FATAL_STRIKE = 142990,        // on his victim
    SPELL_MALKOROK_DISPLACED_ENERGY = 142913,

    // Spoils of Pandaria
    NPC_SPOILS_AMBER_PRIEST = 71397,
    NPC_SPOILS_KUNCHONG = 71388,
    NPC_SPOILS_PHYLACTERY = 71392,
    NPC_SPOILS_BURIAL_URN = 71382,
    NPC_SPOILS_SPARK_OF_LIFE = 71433,
    NPC_SPOILS_STONE_STATUE = 72535,
    NPC_SPOILS_UNSTABLE_SPARK = 73104,           // heroic

    // Thok the Bloodthirsty
    NPC_THOK = 71529,
    NPC_THOK_JAILER = 71658,
    NPC_THOK_ICE_TOMB = 69398,
    NPC_THOK_CAVE_BAT = 73522,                   // heroic
    NPC_THOK_STARVED_YETI = 73526,               // heroic
    SPELL_THOK_ACCELERATION = 143411,            // on him from the first screech until he hunts
    SPELL_THOK_BLOOD_FRENZY = 143440,            // on him while he hunts
    SPELL_THOK_FIXATE = 143445,                  // on the player whom he hunts
    SPELL_THOK_PANIC = 143766,                   // of his roar, on who stands before him
    SPELL_THOK_ACID_BREATH = 143780,
    SPELL_THOK_FREEZING_BREATH = 143773,
    SPELL_THOK_SCORCHING_BREATH = 143767,

    // Numbers of the encounters in siege_of_orgrimmar_dc.h
    ENCOUNTER_BLACKFUSE = 11,
    ENCOUNTER_PARAGONS = 12,
    ENCOUNTER_GARROSH = 13,

    // The hall of the pipes
    NPC_PIPES_AGGRON = 72981,
    NPC_PIPES_GORODAN = 72964,
    NPC_PIPES_ENGINEER = 73095,
    SPELL_AGGRON_VIVISECTION = 146534,
    SPELL_GORODAN_DRILLSTORM = 146479,           // on himself while he chases somebody

    // The inner sanctum
    NPC_SANCTUM_AMBER_MASTER = 72929,
    NPC_SANCTUM_RESONATING_AMBER = 72966,
    NPC_SANCTUM_HARBINGER = 73452,

    // Siegecrafter Blackfuse
    NPC_BLACKFUSE = 71504,
    NPC_BLACKFUSE_SHREDDER = 71591,
    NPC_BLACKFUSE_LASER_TARGET = 71740,          // also Shanna's in the hall of the pipes
    NPC_BLACKFUSE_CRAWLER_MINE = 71788,
    NPC_BLACKFUSE_OVERCHARGED_MISSILE = 72832,   // heroic
    SPELL_BLACKFUSE_ELECTROSTATIC_CHARGE = 143385,

    // Paragons of the Klaxxi
    NPC_KLAXXI_SKEER = 71152,
    NPC_KLAXXI_HISEK = 71153,
    NPC_KLAXXI_KAROZ = 71154,
    NPC_KLAXXI_KORVEN = 71155,
    NPC_KLAXXI_KAZTIK = 71156,
    NPC_KLAXXI_XARIL = 71157,
    NPC_KLAXXI_RIKKAL = 71158,
    NPC_KLAXXI_IYYOKUK = 71160,
    NPC_KLAXXI_KILRUK = 71161,
    NPC_KLAXXI_KUNCHONG = 71420,
    NPC_KLAXXI_BLOOD = 71542,
    NPC_KLAXXI_AMBER_PARASITE = 71578,
    NPC_KLAXXI_GROUND_MARK = 12999,              // World Trigger: the look says what lies there
    SPELL_KLAXXI_VAPOR_LOOK = 41290,
    SPELL_RIKKAL_INJECTION = 143339,
    SPELL_XARIL_CAUSTIC_BLOOD = 142315,
    SPELL_KORVEN_VICIOUS_ASSAULT = 143977,       // on himself for 6 s
    SPELL_KAROZ_WHIRLING = 143701,               // on the player he has thrown at, 5 s

    // Garrosh Hellscream
    NPC_GARROSH = 71865,
    NPC_GARROSH_WARBRINGER = 71979,
    NPC_GARROSH_WOLF_RIDER = 71983,
    NPC_GARROSH_SIEGE_ENGINEER = 71984,
    NPC_GARROSH_DESECRATED_WEAPON = 72154,
    NPC_GARROSH_EMPOWERED_WEAPON = 72198,
    NPC_GARROSH_EMBODIED_DOUBT = 72236,
    NPC_GARROSH_EMBODIED_FEAR = 72237,
    NPC_GARROSH_EMBODIED_DESPAIR = 72238,
    NPC_GARROSH_MINION_OF_YSHAARJ = 72272,
    NPC_GARROSH_MANIFESTATION = 73253,           // heroic, last phase
    SPELL_GARROSH_SECOND_PHASE = 144842,         // his looks, kept to the end of the phase
    SPELL_GARROSH_THIRD_PHASE = 145246,
    SPELL_GARROSH_GRIPPING_DESPAIR = 145183,
    SPELL_GARROSH_EMPOWERED_GRIPPING = 145195,
};

constexpr HazardRule HAZARDS[] = {
    // Aqueous Defenders. A vortex round one player strikes everybody from 8.5 to 15 yd from its middle for 11 s (6 % of
    // a bot's health a second); inside of that it is calm. Ranged leave it, tanks and melee go on.
    {NPC_POOLS_VORTEX, 17.0f, 0, false, ROLE_RANGED},
    // Sha of Pride. Three seconds after it has risen under a player a Reflection bursts (144788, 2 yd round it, cap
    // 30 %, and 5 pride). The tank stays: the Sha does not come after him.
    {NPC_PRIDE_REFLECTION, 4.5f, SPELL_REFLECTION_RISES, false, ROLE_NOT_TANK},
    // Juggernaut. 8 % a second within 2.5 yd (StartCutterLaser); it crawls after its player for 10 s, 4.5 yd a second.
    {NPC_JUGGERNAUT_CUTTER_LASER, 5.0f},
    {NPC_JUGGERNAUT_CUTTER_LASER, 11.0f, 0, false, ROLE_NOT_TANK, SPELL_JUGGERNAUT_LASER_TARGET},
    // 2 % a second within 4 yd (SpreadTar), 15 patches in each siege.
    {NPC_JUGGERNAUT_EXPLOSIVE_TAR, 6.0f},
    // Dark Shamans. The storm stands for a minute: 8 % every 2 s within 9 yd. A tornado wanders: 5 % a second, 5 yd.
    {NPC_SHAMANS_TOXIC_STORM, 11.5f},
    {NPC_SHAMANS_TOXIC_TORNADO, 8.0f},
    // Nazgrim. Where a crack starts (OpenCrack): 91,774, a bot at most 30 %, 3.5 s after it shows. The rest is a cone.
    {NPC_NAZGRIM_CRACK, 5.0f},
    // Ironstorm: 6 % a second within 6 yd of the Ironblade.
    {NPC_NAZGRIM_IRONBLADE, 8.5f, SPELL_NAZGRIM_IRONSTORM, false, ROLE_NOT_TANK},
    // Spoils. Pulse of a spark: 55,924 within 4 yd every 3 s (142759), a bot at most 15 %.
    {NPC_SPOILS_SPARK_OF_LIFE, 6.0f, 0, false, ROLE_NOT_TANK},
    // Thok bites a bot for a third of its health when he reaches it (21 yd from his middle). He starts at 3 yd a second
    // and is as fast as a player after 30 s.
    {NPC_THOK, 35.0f, 0, false, ROLE_NOT_TANK, SPELL_THOK_FIXATE},
    // Follows a player at 4.5 yd a second. 3.5 yd (TickLaser): three times 4 %, then 2 % every 0.75 s.
    {NPC_BLACKFUSE_LASER_TARGET, 6.5f, 0, false, ROLE_NOT_TANK},
    // Drillstorm (146470): 8 yd, 3 % every half second for 15 s, he walks after one player at less than half speed.
    {NPC_PIPES_GORODAN, 11.0f, SPELL_GORODAN_DRILLSTORM},
    // AmberRadius 6 of soo_inner_sanctum_dc.cpp: 5 % every 1.5 s until its master is dead.
    {NPC_SANCTUM_RESONATING_AMBER, 8.5f, 0, false, ROLE_NOT_TANK},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Rook. 26,843 to everybody within 10 yd every second (143009), and a bleeding that comes with it (143010).
    {NPC_PROTECTORS_ROOK, SPELL_ROOK_CORRUPTION_KICK, SPELL_ROOK_CORRUPTION_KICK, 0, 12.5f},
    // Thranok. He pulls five players to his feet and strikes everybody within 10 yd for 178,959 (a bot at most 25 %).
    {NPC_GALAKRAS_THRANOK, SPELL_THRANOK_SKULL_CRACKER, 0, 0, 12.5f},
    // 3 s cast, 15 yd: 25 % of a bot's health, half of a tank's (BotShare).
    {NPC_PIPES_AGGRON, SPELL_AGGRON_VIVISECTION, 0, 0, 17.5f},
};

constexpr ConeRule CONES[] = {
    // Immerseus. A beam, 4 yd to each side (SwirlHalfWidth), goes 15 degrees a second to a random side: 15 % of a bot's
    // health every half second. 12 degrees are 4 yd at 20 yd, and 10 yd where the tank stands. The row stands before
    // the next one, which does not know that he turns.
    {NPC_IMMERSEUS, SPELL_IMMERSEUS_SWIRL, SPELL_IMMERSEUS_SWIRL, 12.0f, 100.0f, CONE_TURN_SEEN},
    // Corrosive Blast every 33-37 s at his victim: 30 degrees (spell_soo_immerseus_blast), 134,219 without a cap for
    // bots, and four times as much for who has had one in the last 45 s. Two seconds are too few to get out of the
    // middle of it 50 yd from him, so nobody but his victim stands in front of him.
    {NPC_IMMERSEUS, 0, 0, 15.0f, 100.0f, 0, ROLE_ALL, true},
    // Rook. 104 degrees, 15 yd (144397): six blows, 5 % each for a bot whom he does not aim at.
    {NPC_PROTECTORS_ROOK, SPELL_ROOK_VENGEFUL_STRIKES, SPELL_ROOK_VENGEFUL_STRIKES, 52.0f, 17.0f, 0, ROLE_ALL, true},
    // Zeal. 104 degrees, 25 yd: 458,871, a bot at most 60 %. He looks where he looked when the cast began.
    {NPC_TERRACE_ZEAL, SPELL_ZEAL_SHA_SMASH, 0, 52.0f, 27.0f},
    // Norushen, the trial of a damage dealer. 104 degrees, 15 yd: up to 35 %, and nobody heals him there.
    {NPC_TRIAL_MANIFESTATION, SPELL_TRIAL_TEAR_REALITY, 0, 52.0f, 17.0f},
    // Galakras, the captains of the towers. Three casts in a row out of the middle of the platform, 24 degrees, 40 and
    // 30 yd; the platform ends at 20 yd. Dagryn hits three times a cast for 8 %, Krugruk once for 25 %.
    {NPC_GALAKRAS_DAGRYN, SPELL_DAGRYN_MUZZLE_SPRAY, SPELL_DAGRYN_MUZZLE_SPRAY, 14.0f, 30.0f},
    {NPC_GALAKRAS_KRUGRUK, SPELL_KRUGRUK_ARCING_SMASH, 0, 14.0f, 30.0f},
    // An Ebon Stalker behind one player: 60 degrees, 9 yd (146872), twelve times up to 5 %.
    {NPC_GALAKRAS_BEACH_STALKER, SPELL_STALKER_SHADOW_ASSAULT, SPELL_STALKER_SHADOW_ASSAULT, 30.0f, 11.0f},
    // Juggernaut. Flame Vents every 8-12 s without a cast: 24 degrees in all, 50 yd, 67,109, and the armour burns.
    {NPC_JUGGERNAUT, 0, 0, 13.0f, 52.0f, 0, ROLE_ALL, true},
    // Nazgrim. A crack of 60 yd, 2.5 yd to each side: 4 degrees and the margin of the rule are 3 yd at 15 yd.
    {NPC_NAZGRIM_CRACK, 0, 0, 4.0f, 60.0f},
    // Malkorok. A sixth of the circle, 40 yd, 137,661 (142815), a bot at most 30 %.
    {NPC_MALKOROK_ARCING_SMASH, SPELL_MALKOROK_ARCING_SMASH, 0, 30.0f, 40.0f},
    // Thok. Roar and breaths every 11 s without a cast: 24 degrees in all, 80 yd (143426), and what they leave stacks.
    {NPC_THOK, 0, SPELL_THOK_ACCELERATION, 13.0f, 80.0f, 0, ROLE_ALL, true},
    // Tail Lash every 10 s: the 108 degrees behind him, 35 yd (LashTail), 20 % and a stun of 2 s.
    {NPC_THOK, 0, SPELL_THOK_ACCELERATION, 54.0f, 36.0f, 0, ROLE_ALL, true, 180.0f},
    // A bleed (10 yd, 45 degrees) and five blows (12 yd, 24 degrees), 30 % of a bot's health each.
    {NPC_KLAXXI_KORVEN, 0, SPELL_KORVEN_VICIOUS_ASSAULT, 23.0f, 13.5f, 0, ROLE_NOT_TANK},
};

constexpr SpreadRule SPREADS[] = {
    // Sha of Pride, from 75 pride on: 4.5 yd round each carrier (AuraOfPrideRadius), 5 % a second for 25 s.
    {SPELL_PRIDE_AURA_OF_PRIDE, 7.5f},
    // Malkorok. It bursts within 8 yd of its player when it ends (BurstRadius): 103,246, from a bot a fifth of it.
    {SPELL_MALKOROK_DISPLACED_ENERGY, 10.0f},
    // The one who is hit is stunned; whoever stands within 5 yd loses 5 % a second.
    {SPELL_KAROZ_WHIRLING, 7.0f, false},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Immerseus. Every 11-15 s a Sha Bolt on everybody leaves a splash of 5 yd for 45 s.
    {NPC_IMMERSEUS, 8.0f},
    // Juggernaut. Mortar Blast 8 yd (144316), Demolisher Cannons 6 yd on three players (144154): a heap takes all.
    {NPC_JUGGERNAUT, 8.0f},
    // Nazgrim. Magistrike 8 yd round its target (143431), and he lands with 10 yd at one of the ranged (143716).
    {NPC_NAZGRIM, 9.0f},
    // Malkorok. Seismic Slam 5 yd round a ranged player (142849).
    {NPC_MALKOROK, 7.0f},
    // Each red player (142736) and each blue one (142735) hits everybody within 10 yd, up to 30 % each: three of them
    // in one heap kill it.
    {NPC_KLAXXI_XARIL, 11.5f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // On the way. Corrupted Water: 103,246 on everybody after a cast of 10 s that can be interrupted.
    {0, 0, {NPC_POOLS_FALLEN_POOL_TENDER}, ROLE_DPS, 1, true},
    // Immerseus. Each puddle that gets to the middle (15 s) hurts everybody for 16,776 (143498), and he comes back with
    // more health. Everybody who can hit takes the nearest.
    {0, 0, {NPC_IMMERSEUS_SHA_PUDDLE}, ROLE_TANK | ROLE_DPS},
    // Protectors. Dark Meditation hurts everybody every second (143559) as long as Despair and Desperation live.
    {NPC_PROTECTORS_ROOK, 0, {NPC_PROTECTORS_DESPAIR, NPC_PROTECTORS_DESPERATION, NPC_PROTECTORS_DESPAIR_SPAWN,
                              NPC_PROTECTORS_DESPERATION_SPAWN}},
    // Gloom casts on two players every 3 s, Sorrow burns five every 9.5 s. The protector is back after all of them.
    {NPC_PROTECTORS_ROOK, 0, {NPC_PROTECTORS_GLOOM, NPC_PROTECTORS_SORROW, NPC_PROTECTORS_MISERY,
                              NPC_PROTECTORS_ANGUISH}},
    // Norushen, in the trial: with the Manifestation dead the trial is passed.
    {0, 0, {NPC_TRIAL_MANIFESTATION, NPC_TRIAL_ESSENCE}},
    // In the room. Damage on these two is not cut by the corruption of who deals it, and counts one and a half times on
    // the Amalgam (ShareWithAmalgam). An Essence also makes it stronger with every ball that arrives (145132).
    {NPC_NORUSHEN_AMALGAM, 0, {NPC_NORUSHEN_ESSENCE, NPC_NORUSHEN_MANIFESTATION}, ROLE_RANGED_DPS},
    {NPC_NORUSHEN_AMALGAM, 0, {NPC_NORUSHEN_MANIFESTATION, NPC_NORUSHEN_ESSENCE}, ROLE_MELEE_DPS},
    {.bossEntry = NPC_NORUSHEN_AMALGAM, .bossAura = 0, .addEntries = {NPC_NORUSHEN_MANIFESTATION}, .roles = ROLE_TANK,
     .offTankOnly = true},
    // Sha of Pride. The Manifestation casts Mocking Blast (51,623 and 5 pride) again and again until it is interrupted.
    {NPC_SHA_OF_PRIDE, 0, {NPC_PRIDE_MANIFESTATION, NPC_PRIDE_REFLECTION}, ROLE_RANGED_DPS},
    {NPC_SHA_OF_PRIDE, 0, {NPC_PRIDE_REFLECTION, NPC_PRIDE_MANIFESTATION}, ROLE_MELEE_DPS},
    // Galakras hangs in the air and is in no fight, so no boss is named. Twenty seconds after its captain's death the
    // rest of a tower gives up. Those on the beach do not see him.
    {0, 0, {NPC_GALAKRAS_DAGRYN, NPC_GALAKRAS_KRUGRUK}, ROLE_DPS, 1, false, true},
    // The totem heals all Dragonmaw 10 % every 3 s, the banner gives them 30 % more damage, the shaman heals 30 % with
    // a cast, and the demolisher fires at the bots in the tower.
    {0, 0, {NPC_GALAKRAS_BEACH_TOTEM, NPC_GALAKRAS_BEACH_BANNER, NPC_GALAKRAS_BEACH_SHAMAN,
            NPC_GALAKRAS_BEACH_DEMOLISHER}},
    // Beach. The totem has 6,100 health and heals 10 % of all every 2.5 s (146726), the shaman 1.1 million a cast.
    {NPC_SHORE_TIDAL_SHAMAN, 0, {NPC_SHORE_HEALING_TIDE_TOTEM, NPC_SHORE_TIDAL_SHAMAN}},
    // City. 42,445 within 20 yd every 2.6 s (145548), a bot at most 30 %; the totem has 30,600 health.
    {NPC_CITY_DARK_SHAMAN, 0, {NPC_CITY_POISON_BOLT_TOTEM}, ROLE_RANGED_DPS},

    // Dark Shamans. Sixteen slimes with 30,600 health each time; then the wolves, whose Rend grows without an end.
    {NPC_SHAMANS_HAROMM, 0, {NPC_SHAMANS_FOUL_SLIME}, ROLE_RANGED_DPS},
    {NPC_SHAMANS_HAROMM, 0, {NPC_SHAMANS_DARKFANG, NPC_SHAMANS_BLOODCLAW}},

    // Nazgrim. The totem heals 30 % every 3 s, the shaman 10 % a cast, the banner gives him rage.
    {NPC_NAZGRIM, 0, {NPC_NAZGRIM_HEALING_TIDE_TOTEM, NPC_NAZGRIM_WARSHAMAN, NPC_NAZGRIM_BANNER, NPC_NAZGRIM_ASSASSIN}},
    {NPC_NAZGRIM, 0, {NPC_NAZGRIM_ARCWEAVER, NPC_NAZGRIM_SNIPER, NPC_NAZGRIM_IRONBLADE}},
    // The second tank takes those who run at everybody; the first one stays with him.
    {.bossEntry = NPC_NAZGRIM,
     .bossAura = 0,
     .addEntries = {NPC_NAZGRIM_IRONBLADE, NPC_NAZGRIM_ARCWEAVER, NPC_NAZGRIM_WARSHAMAN},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    {NPC_NAZGRIM, 0, {NPC_NAZGRIM}, ROLE_TANK},

    // Malkorok, heroic. It slows everybody within 8 yd by 75 %, so the melee stay away.
    {NPC_MALKOROK, 0, {NPC_MALKOROK_LIVING_CORRUPTION}, ROLE_RANGED_DPS},

    // Spoils. Heroic: Supernova hits the whole room after a cast of 10 s. Each statue makes the warlord 10 % stronger
    // and stuns within 15 yd.
    {0, 0, {NPC_SPOILS_UNSTABLE_SPARK, NPC_SPOILS_STONE_STATUE}},
    // Whoever calls more: the priest up to five swarmers every 12 s, the urn a spark every 5.5 s.
    {0, 0, {NPC_SPOILS_AMBER_PRIEST, NPC_SPOILS_BURIAL_URN}},
    {0, 0, {NPC_SPOILS_SPARK_OF_LIFE}, ROLE_RANGED_DPS},

    // Thok. The tomb holds a player; the jailer's fall opens the prison that ends the hunt.
    {NPC_THOK, 0, {NPC_THOK_ICE_TOMB, NPC_THOK_JAILER, NPC_THOK_STARVED_YETI}},
    // The bats fly 5 yd over the ground.
    {NPC_THOK, 0, {NPC_THOK_CAVE_BAT}, ROLE_RANGED_DPS},
    // While he hunts nobody holds him: the tanks take the jailer.
    {NPC_THOK, SPELL_THOK_BLOOD_FRENZY, {NPC_THOK_JAILER}, ROLE_TANK},
    // Trash. The engineer mends the weakest for 28,679 a second. The ambers go with their master. The Harbinger hits
    // everybody for 34,000 every 18 s.
    {0, 0, {NPC_PIPES_ENGINEER, NPC_SANCTUM_AMBER_MASTER, NPC_SANCTUM_HARBINGER}, ROLE_DPS, 1, true, false, true},

    // Blackfuse. The missile (heroic) goes on until it is destroyed. Three mines creep at the raid, 8 % on everybody
    // each. The shredder's Overload grows by 30 % every 11 s.
    {NPC_BLACKFUSE, 0, {NPC_BLACKFUSE_OVERCHARGED_MISSILE, NPC_BLACKFUSE_CRAWLER_MINE, NPC_BLACKFUSE_SHREDDER},
        ROLE_RANGED_DPS},
    {NPC_BLACKFUSE, 0, {NPC_BLACKFUSE_OVERCHARGED_MISSILE, NPC_BLACKFUSE_SHREDDER}, ROLE_MELEE_DPS},
    {NPC_BLACKFUSE, 0, {NPC_BLACKFUSE_SHREDDER}, ROLE_TANK, 1, false, false, false, true},

    // Paragons. A Blood that arrives heals the weakest of them by the health it has left. The Kunchong lets go of a
    // player when it has lost a quarter of its health.
    {0, 0, {NPC_KLAXXI_BLOOD}, ROLE_DPS, 1, true, false, true},
    {NPC_KLAXXI_KAZTIK, 0, {NPC_KLAXXI_KUNCHONG}, ROLE_DPS, 1, false, false, true},
    // Each death heals the others to the full, so everybody hits the same one, in the order of the danger: the
    // parasites (their Feed has no cap) go with Rik'kal, the ambers with Korven, the reactions with Xaril.
    {0, 0, {NPC_KLAXXI_RIKKAL, NPC_KLAXXI_KORVEN, NPC_KLAXXI_XARIL, NPC_KLAXXI_IYYOKUK}, ROLE_DPS, 1, true},
    {0, 0, {NPC_KLAXXI_SKEER, NPC_KLAXXI_KAROZ, NPC_KLAXXI_HISEK, NPC_KLAXXI_KAZTIK}, ROLE_DPS, 1, true},
    {0, 0, {NPC_KLAXXI_KILRUK}, ROLE_DPS, 1, true},

    // Garrosh. The Wolf Rider heals the others by a quarter (144583).
    {NPC_GARROSH, 0, {NPC_GARROSH_MINION_OF_YSHAARJ, NPC_GARROSH_WOLF_RIDER, NPC_GARROSH_MANIFESTATION}},
    {NPC_GARROSH, 0, {NPC_GARROSH_DESECRATED_WEAPON}, ROLE_RANGED_DPS},
    // Those of the first phase that no iron star has met.
    {NPC_GARROSH, SPELL_GARROSH_SECOND_PHASE, {NPC_GARROSH_WARBRINGER}},
    // The realms: nobody can hurt him before all of them are dead. He is more than 100 yd away in two of the three, so
    // the row names no boss.
    {0, 0, {NPC_GARROSH_EMBODIED_DOUBT, NPC_GARROSH_EMBODIED_FEAR, NPC_GARROSH_EMBODIED_DESPAIR},
        ROLE_TANK | ROLE_DPS},
    // Not the Warbringers before that: Hellscream's Warsong gives six of them 6.9 million health together every 48 s.
    {NPC_GARROSH, 0, {NPC_GARROSH}},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    // Malkorok leaps to the middle for each smash (ArenaCenter); from there everybody can leave a sector.
    {NPC_MALKOROK, 0, 0, 1913.1f, -4949.8f, -198.9f, 8.0f},
    // Where he sleeps. The shredder comes down 71 yd away, and he mends it within 35 yd if a player is in the raid.
    {NPC_BLACKFUSE, 0, 0, 1977.7f, -5629.7f, -309.3f, 10.0f},
    // 47 yd from him on the line to the place where it lands: the healers reach both tanks.
    {NPC_BLACKFUSE_SHREDDER, 0, 0, 1931.0f, -5626.0f, -309.3f, 8.0f},
};

constexpr TankSwapRule TANK_SWAPS[] = {
    // The next Corrosive Blast is four times as hard for 45 s (mechanic 22), and it comes after 33-37 s.
    {NPC_IMMERSEUS, SPELL_IMMERSEUS_CORROSIVE_BLAST},
    // 40 % more from the next Unleashed Anger with each. The script gives the Amalgam to the other tank at three.
    {NPC_NORUSHEN_AMALGAM, SPELL_NORUSHEN_SELF_DOUBT, 3},
    // 15 s: every blow in this time gives the tank 5 pride. The script gives the Sha to the other tank as well.
    {NPC_SHA_OF_PRIDE, SPELL_PRIDE_WOUNDED_PRIDE},
    // 6,710 fire damage a second and 10 % more fire damage for each stack, 30 s.
    {NPC_JUGGERNAUT, SPELL_JUGGERNAUT_IGNITE_ARMOR, 3},
    // 25 % more frost damage for each stack, 30 s.
    {NPC_SHAMANS_HAROMM, SPELL_SHAMANS_FROSTSTORM_STRIKE, 3},
    // 4,589 a second for each stack, 15 s, renewed every 9.5 s, up to 99.
    {NPC_SHAMANS_DARKFANG, SPELL_SHAMANS_WOLF_REND, 3},
    {NPC_SHAMANS_BLOODCLAW, SPELL_SHAMANS_WOLF_REND, 3},
    // 10 % less armour for each stack, 30 s, and 5 rage for him.
    {NPC_NAZGRIM, SPELL_NAZGRIM_SUNDERING_BLOW, 3},
    // 10 % more damage for each stack, 30 s.
    {NPC_MALKOROK, SPELL_MALKOROK_FATAL_STRIKE, 8},
    // Thok roars first, later he breathes what he has eaten.
    {NPC_THOK, SPELL_THOK_PANIC, 2},
    {NPC_THOK, SPELL_THOK_ACID_BREATH, 2},
    {NPC_THOK, SPELL_THOK_FREEZING_BREATH, 2},
    {NPC_THOK, SPELL_THOK_SCORCHING_BREATH, 2},
    // 57,359, twice as much with each stack (60 s), every 16 s.
    {NPC_BLACKFUSE, SPELL_BLACKFUSE_ELECTROSTATIC_CHARGE, 2},
    // 9,177 a second for each stack, 12 s, every 9 s.
    {NPC_KLAXXI_RIKKAL, SPELL_RIKKAL_INJECTION, 3},
    // Whoever holds Rik'kal gives Skeer away.
    {NPC_KLAXXI_SKEER, SPELL_RIKKAL_INJECTION, 1},
    // 11,472 a second for each stack, 12 s, every 10 s. The script changes the tanks only at five.
    {NPC_KLAXXI_XARIL, SPELL_XARIL_CAUSTIC_BLOOD, 2},
    // 6,883 a second for each stack, 10 s, every 3.2 s; the empowered one hits everybody with half of it at its end.
    {NPC_GARROSH, SPELL_GARROSH_GRIPPING_DESPAIR, 3},
    {NPC_GARROSH, SPELL_GARROSH_EMPOWERED_GRIPPING, 3},
};

constexpr IgnoreRule IGNORES[] = {
    // Without a victim, so they would keep a tank from the bosses.
    {NPC_PROTECTORS_SUN, 0, ROLE_TANK},
    {NPC_NORUSHEN_ESSENCE, 0, ROLE_TANK},
    {NPC_GALAKRAS_BEACH_DEMOLISHER, 0, ROLE_TANK},
    {NPC_GALAKRAS_BEACH_BANNER, 0, ROLE_TANK},
    {NPC_GALAKRAS_BEACH_TOTEM, 0, ROLE_TANK},
    // Krugruk's drakes stay 60 yd over the beach; only a turret reaches them. Those of the waves never cast Drakefire.
    {NPC_GALAKRAS_BEACH_DRAKE, SPELL_DRAKE_DRAKEFIRE},
    // Galakras: the guards of the towers are not for those on the beach, and the other way round.
    {.entry = NPC_GALAKRAS_FLAMESLINGER, .heightGap = 15.0f},
    {.entry = NPC_GALAKRAS_TOWER_GRUNT, .heightGap = 15.0f},
    {.entry = NPC_GALAKRAS_DAGRYN, .heightGap = 15.0f},
    {.entry = NPC_GALAKRAS_KRUGRUK, .heightGap = 15.0f},
    // They stand still and have no victim, so a tank would take them for free and leave the others to run about.
    {NPC_SHORE_HEALING_TIDE_TOTEM, 0, ROLE_TANK},
    {NPC_CITY_POISON_BOLT_TOTEM, 0, ROLE_TANK},
    {NPC_NAZGRIM_HEALING_TIDE_TOTEM, 0, ROLE_TANK},
    {NPC_NAZGRIM_BANNER, 0, ROLE_TANK},
    {NPC_SPOILS_BURIAL_URN, 0, ROLE_TANK},
    {NPC_SPOILS_KUNCHONG, 0, ROLE_TANK},
    {NPC_SPOILS_PHYLACTERY, 0, ROLE_TANK},
    {NPC_SPOILS_STONE_STATUE, 0, ROLE_TANK},
    {NPC_SPOILS_UNSTABLE_SPARK, 0, ROLE_TANK},
    // Both keep to the player they have marked, whatever a tank does (SoONazgrimHunterAI).
    {NPC_NAZGRIM_ASSASSIN, 0, ROLE_TANK},
    {NPC_NAZGRIM_SNIPER, 0, ROLE_TANK},
    // Who hits a spark from near stands in its pulse, and in its burst of 8 yd.
    {NPC_SPOILS_SPARK_OF_LIFE, 0, ROLE_TANK | ROLE_MELEE_DPS},
    // It goes off among those who hit it from near.
    {NPC_BLACKFUSE_CRAWLER_MINE, 0, ROLE_TANK | ROLE_MELEE_DPS},
    // These two never strike and never move.
    {NPC_KLAXXI_HISEK, 0, ROLE_TANK},
    {NPC_KLAXXI_KAZTIK, 0, ROLE_TANK},
    // They have no victim. The parasites are at full health again every 10 s and go with Rik'kal.
    {NPC_KLAXXI_BLOOD, 0, ROLE_TANK},
    {NPC_KLAXXI_AMBER_PARASITE},
    // He starts the iron star that kills the Warbringers.
    {NPC_GARROSH_SIEGE_ENGINEER},
    // Cannot be destroyed.
    {NPC_GARROSH_EMPOWERED_WEAPON},
    // It stands in the middle of the ground that it spoils.
    {NPC_GARROSH_DESECRATED_WEAPON, 0, ROLE_TANK | ROLE_MELEE_DPS},
};

constexpr TankSplitRule TANK_SPLITS[] = {
    {{NPC_PROTECTORS_ROOK, NPC_PROTECTORS_HE}, true},
    // The two shamans share their health and strike different tanks; each has a wolf. One tank with both dies.
    {{NPC_SHAMANS_HAROMM, NPC_SHAMANS_KARDRIS}, true},
    {{NPC_SHAMANS_DARKFANG, NPC_SHAMANS_BLOODCLAW}, true},
    // He mends the shredder within 35 yd.
    {{NPC_BLACKFUSE, NPC_BLACKFUSE_SHREDDER}, true},
    // Three fight at a time, the next one comes when one is dead. Hisek and Kaz'tik need no tank.
    {{NPC_KLAXXI_RIKKAL, NPC_KLAXXI_SKEER, NPC_KLAXXI_KORVEN, NPC_KLAXXI_KAROZ, NPC_KLAXXI_IYYOKUK, NPC_KLAXXI_XARIL,
      NPC_KLAXXI_KILRUK}},
};

// Immerseus

struct ImmerseusPool
{
    Position Centre;
    float Radius;
};

constexpr float IMMERSEUS_POOL_SCAN = 14.0f;
// SplashRadius 5 and SprayRadius 2.5, and the reach of the player.
constexpr float IMMERSEUS_SPLASH_RADIUS = 6.5f;
constexpr float IMMERSEUS_SPRAY_RADIUS = 4.0f;
constexpr float IMMERSEUS_POOL_ENTER = 0.3f;
constexpr float IMMERSEUS_POOL_EXIT = 1.0f;
// CheckTank: a victim more than 50 yd (and its reach) from the middle gets a blast every two seconds. His own reach is
// 48.75 yd, so a tank that has just come into melee range stands at 51.
constexpr float IMMERSEUS_TANK_LIMIT = 50.0f;
constexpr float IMMERSEUS_TANK_REACH = 49.0f;
constexpr float IMMERSEUS_CASTER_REACH = 28.0f;
// The front that belongs to his victim: half of the 30 degrees of the blast and the margin of the cone rows.
constexpr float IMMERSEUS_FRONT = 0.42f;
constexpr uint32 IMMERSEUS_STEP_ANGLES = 12;

// He does not move. The generic step out of a circle sends a tank away from its target, and there the blast waits for
// him; a splash costs him 10 % of his health a second for 45 s. So everybody steps aside in reach of Immerseus.
SpecialSpot FindImmerseusSpot(Player* bot, SpecialSpot const& last)
{
    Creature* immerseus = FindEngagedBoss(bot, NPC_IMMERSEUS);
    if (!immerseus || immerseus->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE))
        return {};

    std::vector<ImmerseusPool> pools;
    for (Creature* splash : GetLiving(bot, NPC_IMMERSEUS_SPLASH, IMMERSEUS_POOL_SCAN))
        pools.push_back({splash->GetPosition(), IMMERSEUS_SPLASH_RADIUS});
    for (Creature* crack : GetLiving(bot, NPC_IMMERSEUS_CRACK, IMMERSEUS_POOL_SCAN))
        if (HasSpellAura(crack, SPELL_IMMERSEUS_SPRAY) || IsCasting(crack, SPELL_IMMERSEUS_SPRAY))
            pools.push_back({crack->GetPosition(), IMMERSEUS_SPRAY_RADIUS});

    auto const isDry = [&pools](Position const& spot, float margin)
    {
        return std::none_of(pools.begin(), pools.end(), [&spot, margin](ImmerseusPool const& pool)
        {
            return spot.GetExactDist2d(&pool.Centre) < pool.Radius + margin;
        });
    };

    bool const isHeld = immerseus->GetVictim() == bot;
    bool const isTooFar = isHeld && bot->GetExactDist2d(immerseus) > IMMERSEUS_TANK_LIMIT;

    // The step under way goes on to its end, or the bot would stop at the edge.
    if (last.active && bot->isMoving() && bot->GetExactDist2d(&last.spot) > 0.8f &&
        bot->GetExactDist2d(&last.spot) < IMMERSEUS_POOL_SCAN && isDry(last.spot, IMMERSEUS_POOL_ENTER))
        return last;

    if (!isTooFar && isDry(*bot, IMMERSEUS_POOL_ENTER))
        return {};

    float const reach = isHeld ? IMMERSEUS_TANK_REACH
                        : (GetRole(bot) & ROLE_RANGED) ? immerseus->GetCombatReach() + IMMERSEUS_CASTER_REACH
                                                       : bot->GetMeleeRange(immerseus) - 0.5f;
    auto const isGood = [&](Position const& spot)
    {
        if (immerseus->GetExactDist2d(&spot) > reach)
            return false;

        float const turn = Position::NormalizeOrientation(immerseus->GetAngle(&spot) - immerseus->GetOrientation());
        return isHeld || std::min(turn, 2.0f * float(M_PI) - turn) > IMMERSEUS_FRONT;
    };

    GroundLooks looks(bot);
    for (float const distance : {3.0f, 5.0f, 7.0f, 9.0f, 12.0f})
        for (uint32 i = 0; i < IMMERSEUS_STEP_ANGLES; ++i)
        {
            // A bot looks at him, so the first try is a step towards him.
            float const angle = bot->GetOrientation() + 2.0f * float(M_PI) * float(i) / float(IMMERSEUS_STEP_ANGLES);
            Position spot(bot->GetPositionX() + std::cos(angle) * distance,
                          bot->GetPositionY() + std::sin(angle) * distance, bot->GetPositionZ());
            if (isDry(spot, IMMERSEUS_POOL_EXIT) && isGood(spot) && looks.Find(spot) &&
                isDry(spot, IMMERSEUS_POOL_ENTER))
                return {true, spot};
        }

    return {};
}

// Norushen

constexpr float TRIAL_BALL_SCAN = 12.0f;
// TouchRadius 1.5 and the reach of the player.
constexpr float TRIAL_BALL_WIDTH = 3.3f;

// The ball flies straight on: does it come past the spot?
bool IsInWayOfTrialBall(Position const& spot, Creature* ball)
{
    float const x = spot.GetPositionX() - ball->GetPositionX();
    float const y = spot.GetPositionY() - ball->GetPositionY();
    float const cosine = std::cos(ball->GetOrientation());
    float const sine = std::sin(ball->GetOrientation());
    return x * cosine + y * sine > -1.0f && std::abs(y * cosine - x * sine) < TRIAL_BALL_WIDTH;
}

// A damage dealer is alone in the trial for up to 60 s, and nobody can heal him there. Each of the three or four
// Essences sends a ball every 6.5 s to where he stood when its cast began: 22,369 (144547), up to 20 % of his health.
SpecialSpot FindTrialSpot(Player* bot, SpecialSpot const& last)
{
    if (!HasSpellAura(bot, SPELL_TRIAL_TEST_OF_SERENITY))
        return {};

    std::vector<Creature*> balls;
    for (Creature* trigger : GetLiving(bot, NPC_TRIAL_BALL, TRIAL_BALL_SCAN))
        if (HasSpellAura(trigger, SPELL_TRIAL_BALL_LOOK))
            balls.push_back(trigger);

    auto const findBall = [&balls](Position const& spot) -> Creature*
    {
        auto const ball = std::find_if(balls.begin(), balls.end(), [&spot](Creature* candidate)
        {
            return IsInWayOfTrialBall(spot, candidate);
        });
        return ball != balls.end() ? *ball : nullptr;
    };

    if (last.active && bot->isMoving() && bot->GetExactDist2d(&last.spot) > 0.8f &&
        bot->GetExactDist2d(&last.spot) < TRIAL_BALL_SCAN && !findBall(last.spot))
        return last;

    Creature* ball = findBall(*bot);
    if (!ball)
        return {};

    // To the side of its way on which the bot stands already.
    float const side = std::sin(ball->GetAngle(bot) - ball->GetOrientation()) < 0.0f ? -1.0f : 1.0f;
    for (float const distance : {4.0f, 6.0f, 8.0f})
        for (float const direction : {side, -side})
        {
            float const angle = ball->GetOrientation() + direction * float(M_PI_2);
            Position spot(bot->GetPositionX() + std::cos(angle) * distance,
                          bot->GetPositionY() + std::sin(angle) * distance, bot->GetPositionZ());
            if (!findBall(spot) && FindGround(bot, spot) && !findBall(spot))
                return {true, spot};
        }

    return {};
}

// Circles on the floor that the generic avoidance does not see

struct SiegeCircle
{
    Position Centre;
    float Radius;
};

// The bot leaves this far before the edge, and goes this far past it.
constexpr float SIEGE_STEP_ENTER_MARGIN = 0.3f;
constexpr float SIEGE_STEP_EXIT_MARGIN = 1.0f;
constexpr float SIEGE_STEP_CASTER_REACH = 28.0f;
constexpr float SIEGE_STEP_LONGEST_STEP = 28.0f;
constexpr uint32 SIEGE_STEP_ANGLES = 12;

bool IsOutsideSiegeCircles(Position const& spot, std::vector<SiegeCircle> const& circles, float margin)
{
    return std::none_of(circles.begin(), circles.end(), [&spot, margin](SiegeCircle const& circle)
    {
        return spot.GetExactDist2d(&circle.Centre) < circle.Radius + margin;
    });
}

// The nearest place outside of all circles, if there is one in reach of the target.
SpecialSpot FindSiegeStepAside(Player* bot, std::vector<SiegeCircle> const& circles, SpecialSpot const& last)
{
    // The step under way goes on to its end, or the bot would stop at the edge.
    if (last.active && !last.hold && bot->isMoving() && bot->GetExactDist2d(&last.spot) < SIEGE_STEP_LONGEST_STEP &&
        IsOutsideSiegeCircles(last.spot, circles, SIEGE_STEP_ENTER_MARGIN) && bot->GetExactDist2d(&last.spot) > 0.8f)
        return last;

    if (IsOutsideSiegeCircles(*bot, circles, SIEGE_STEP_ENTER_MARGIN))
        return {};

    Unit* target = ObjectAccessor::GetUnit(*bot, bot->GetTarget());
    float reach = 0.0f;
    if (target && bot->IsValidAttackTarget(target))
        reach = (GetRole(bot) & ROLE_RANGED) ? SIEGE_STEP_CASTER_REACH + target->GetCombatReach()
                                             : bot->GetMeleeRange(target);

    for (bool const inReach : {true, false})
    {
        if (inReach && reach <= 0.0f)
            continue;

        GroundLooks looks(bot);
        for (float const distance : {3.0f, 5.0f, 7.0f, 9.0f, 12.0f, 16.0f, 20.0f, 26.0f})
            for (uint32 i = 0; i < SIEGE_STEP_ANGLES; ++i)
            {
                float const angle = bot->GetOrientation() + 2.0f * float(M_PI) * float(i) / float(SIEGE_STEP_ANGLES);
                Position spot(bot->GetPositionX() + std::cos(angle) * distance,
                              bot->GetPositionY() + std::sin(angle) * distance, bot->GetPositionZ());
                // The second round takes only the places that the first one left out.
                bool const isInReach = reach > 0.0f && target->GetExactDist2d(&spot) <= reach;
                if (isInReach != inReach || !IsOutsideSiegeCircles(spot, circles, SIEGE_STEP_EXIT_MARGIN))
                    continue;

                if (looks.Find(spot) && IsOutsideSiegeCircles(spot, circles, SIEGE_STEP_ENTER_MARGIN))
                    return {true, spot};
            }
    }

    return {};
}

// Paragons of the Klaxxi

constexpr float KLAXXI_VAPOR_SCAN = 14.0f;
// GroundSpots::Tick: 5 yd and the reach of the player.
constexpr float KLAXXI_VAPOR_RADIUS = 6.5f;

// Xaril's yellow reaction leaves a pool under each yellow player for 28 s: 3 % a second.
SpecialSpot FindKlaxxiVaporSpot(Player* bot, SpecialSpot const& last)
{
    if (!FindEngagedBoss(bot, NPC_KLAXXI_XARIL))
        return {};

    std::vector<SiegeCircle> pools;
    for (Creature* mark : GetLiving(bot, NPC_KLAXXI_GROUND_MARK, KLAXXI_VAPOR_SCAN))
        if (HasSpellAura(mark, SPELL_KLAXXI_VAPOR_LOOK))
            pools.push_back({mark->GetPosition(), KLAXXI_VAPOR_RADIUS});

    return FindSiegeStepAside(bot, pools, last);
}

// Garrosh Hellscream

// The iron star from the north (IronStarPlaces: 1059.92, -5520.20, heading 4.65) rolls through here, 8.5 yd wide to
// each side. The place is level with the middle of the room and 20 yd to the west of it.
Position const GARROSH_STAR_LANE = {1052.5f, -5639.4f, -317.4f, 0.0f};
constexpr float GARROSH_LANE_LEAVE = 5.0f;
constexpr float GARROSH_LANE_ARRIVE = 1.5f;
constexpr float GARROSH_GUARD_SCAN = 40.0f;
constexpr float GARROSH_WEAPON_SCAN = 45.0f;
constexpr float GARROSH_REALM_SCAN = 150.0f;
constexpr float GARROSH_REALM_NEAR = 45.0f;
// DesecratedRadius: with full health, less with less.
constexpr float GARROSH_WEAPON_RADIUS = 20.0f;
// His tank stays this much further out, or the melee behind Garrosh would still stand on it.
constexpr float GARROSH_TANK_MARGIN = 8.0f;

// First phase: a star from the north and one from the south every 45 to 49 s. Each Warbringer in the lane takes 2.4
// million, a bot a quarter of its health. So those who hold Garrosh or a Warbringer wait in the northern lane.
SpecialSpot FindGarroshLaneSpot(Player* bot, Creature* garrosh, SpecialSpot const& last)
{
    if (GetRole(bot) != ROLE_TANK)
        return {};

    bool isHolding = garrosh->GetVictim() == bot;
    if (!isHolding)
        for (Creature* guard : GetLiving(bot, NPC_GARROSH_WARBRINGER, GARROSH_GUARD_SCAN))
            isHolding = isHolding || guard->GetVictim() == bot;

    if (!isHolding)
        return {};

    float const distance = bot->GetExactDist2d(&GARROSH_STAR_LANE);
    if (distance < (last.active ? GARROSH_LANE_ARRIVE : GARROSH_LANE_LEAVE))
        return {};

    return {true, GARROSH_STAR_LANE};
}

// Later on the ground round an empowered weapon stays for the rest of the fight: 3 % a second.
SpecialSpot FindGarroshGroundSpot(Player* bot, Creature* garrosh, SpecialSpot const& last)
{
    float const margin = garrosh->GetVictim() == bot ? GARROSH_TANK_MARGIN : 0.0f;
    std::vector<SiegeCircle> grounds;
    for (Creature* weapon : GetLiving(bot, NPC_GARROSH_EMPOWERED_WEAPON, GARROSH_WEAPON_SCAN))
        grounds.push_back(
            {weapon->GetPosition(), GARROSH_WEAPON_RADIUS * (weapon->GetHealthPct() + 1.0f) / 100.0f + margin});

    return FindSiegeStepAside(bot, grounds, last);
}

// The realms: on the terrace of the Spring the last groups are up to 90 yd away, further than a bot looks for a target.
SpecialSpot FindGarroshRealmSpot(Player* bot)
{
    Creature* nearest = nullptr;
    for (uint32 entry : {NPC_GARROSH_EMBODIED_DOUBT, NPC_GARROSH_EMBODIED_FEAR, NPC_GARROSH_EMBODIED_DESPAIR})
        for (Creature* add : GetLiving(bot, entry, GARROSH_REALM_SCAN))
            if (!nearest || bot->GetExactDist(add) < bot->GetExactDist(nearest))
                nearest = add;

    if (!nearest || bot->GetExactDist(nearest) < GARROSH_REALM_NEAR)
        return {};

    return {true, nearest->GetPosition()};
}

SpecialSpot FindGarroshSpot(Player* bot, SpecialSpot const& last)
{
    Creature* garrosh = FindEngagedBoss(bot, NPC_GARROSH);
    if (!garrosh)
        return FindGarroshRealmSpot(bot);

    if (!HasSpellAura(garrosh, SPELL_GARROSH_SECOND_PHASE) && !HasSpellAura(garrosh, SPELL_GARROSH_THIRD_PHASE))
        return FindGarroshLaneSpot(bot, garrosh, last);

    return FindGarroshGroundSpot(bot, garrosh, last);
}

SpecialSpot FindSiegeOfOrgrimmarSpot(Player* bot, SpecialSpot const& last)
{
    if (!bot->IsInCombat())
        return {};

    std::optional<uint32> const encounter = EncounterHelpers::GetBossInProgress(bot, 1136);
    if (!encounter)
        return {};

    switch (*encounter)
    {
        case ENCOUNTER_SOO_IMMERSEUS:
            return FindImmerseusSpot(bot, last);
        case ENCOUNTER_SOO_NORUSHEN:
            return FindTrialSpot(bot, last);
        case ENCOUNTER_PARAGONS:
            return FindKlaxxiVaporSpot(bot, last);
        case ENCOUNTER_GARROSH:
            return FindGarroshSpot(bot, last);
        default:
            return {};
    }
}
}  // namespace

DungeonRules const RULES_SIEGE_OF_ORGRIMMAR = {
    .mapId = 1136,
    .strategy = "mop-soo",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSpots = TANK_SPOTS,
    .tankSwaps = TANK_SWAPS,
    .ignores = IGNORES,
    .tankSplits = TANK_SPLITS,
    .specialSpot = &FindSiegeOfOrgrimmarSpot,
};
}  // namespace MopDungeonBots
