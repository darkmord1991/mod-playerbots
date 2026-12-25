/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "Creature.h"
#include "EncounterHelpers.h"
#include "MopCommonShared.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Playerbots.h"
#include "SpellAuras.h"

// Antorus, the Burning Throne (map 1712). Scripts in src/server/scripts/DC/BrokenIsles/Antorus. A bot of level 255
// has about 216,000 health. The circles that the scripts measure with GetFighters or IsWithinDist2d reach 1.5 yd
// further, by the combat reach of the player.
//
// Left to the generic AI or to the scripts on purpose:
// - AntorusBossAI takes at most 5 to 40 % of a bot's health with one blow (StrikeSparing). Rows are only for blows that
//   come several at a time, for damage over time (it has no such limit) and for what somebody has to do.
// - Garothi: a free bot counts as catching a missile of the Annihilation. The Searing Barrage flies at everybody.
// - Felhounds: Desolate Path (a lane that is seen for 2 s only), Enflamed (hurts a bot alone), Molten Touch.
// - High Command: the pods work alone at half their pace, bots do not set off the mines (20 % once), Chaos Pulse is
//   interrupted by the generic AI.
// - Hasabel: bots are never taken to the side platforms.
// - Eonar: all demons end beside her, so nobody needs the jump pads. Purifiers and destructors come last by themselves.
// - Imonar: grenades, stasis traps, blastwire (8 to 12 % once) and the sleep gas (3 s) cost less than the way round
//   them. Bots that do not run over the bridge are brought after 20 s.
// - Kin'garoth: the Ruiner (15 % for each pass), Diabolic Bombs and Detonation Charges.
// - Varimathras: standing alone (10 % every 20 s), Marked Prey, Necrotic Embrace (goes over to two bots only).
// - Coven: Shadow Blades (12 % each), Orb of Frost, Chilled Blood.
// - Argus: cones, scythes, Cosmic Ray, modules and gifts (8 to 20 % once; bots near a gift count), the souls and the
//   tree (the script leads the dead).
namespace MopDungeonBots
{
namespace
{
enum AntorusIds : uint32
{
    // Numbers of the encounters in antorus_dc.h
    ENCOUNTER_ANT_GAROTHI = 0,
    ENCOUNTER_ANT_FELHOUNDS = 1,
    ENCOUNTER_ANT_HASABEL = 3,
    ENCOUNTER_ANT_IMONAR = 5,
    ENCOUNTER_ANT_KINGAROTH = 6,
    ENCOUNTER_ANT_COVEN = 8,
    ENCOUNTER_ANT_ARGUS = 10,

    // The invisible trigger on which the scripts lay their marks and zones (PlaceMark); the aura says what it is
    NPC_ANT_MARK = 12999,

    // Garothi Worldbreaker
    NPC_GAROTHI = 122450,
    NPC_GAROTHI_DECIMATOR = 122773,
    NPC_GAROTHI_ANNIHILATOR = 122778,
    SPELL_GAROTHI_BOMBARDMENT_MARK = 246220,     // 7 s on his victim
    SPELL_GAROTHI_ANNIHILATION_CIRCLE = 244799,  // 6 s
    SPELL_GAROTHI_DECIMATION_MARK = 244410,      // 5 s
    SPELL_GAROTHI_APOCALYPSE_DRIVE = 244152,     // 30 s
    SPELL_GAROTHI_ERADICATION = 244969,          // 5.5 s cast
    SPELL_GAROTHI_SURGING_FEL = 249970,          // heroic, 4 s before the stripe burns

    // Felhounds of Sargeras
    NPC_SHATUG = 122135,
    NPC_FHARG = 122477,
    SPELL_SHATUG_CONSUMING_SPHERE = 244107,
    SPELL_SHATUG_SIPHONED = 248819,
    SPELL_SHATUG_WEIGHT_OF_DARKNESS = 254429,    // heroic

    // Antoran High Command
    NPC_ERODUS = 122333,
    NPC_SVIRAX = 122367,
    NPC_ISHKAR = 122369,
    NPC_COMMAND_SHOCKTROOPER = 122718,
    NPC_COMMAND_FELSHIELD = 122867,
    NPC_COMMAND_PYROMANCER = 122890,
    SPELL_COMMAND_EXPLOIT_WEAKNESS = 244892,
    SPELL_SHOCKTROOPER_BLADESTORM = 253038,      // 6 s

    // Portal Keeper Hasabel
    NPC_HASABEL = 122104,
    NPC_HASABEL_VULCANAR = 122211,
    NPC_HASABEL_DACIDION = 122212,
    NPC_HASABEL_EILGAR = 122213,
    NPC_HASABEL_BLAZING_IMP = 122783,
    NPC_HASABEL_FELSILK_WEB = 122897,
    NPC_HASABEL_STALKER = 123223,
    NPC_HASABEL_SKITTERER = 123702,
    SPELL_HASABEL_COLLAPSING_WORLD = 243984,     // 8 s cast of a trigger
    SPELL_HASABEL_FELSTORM_BARRAGE = 244001,     // 6 s cast of a trigger, the blow after 4 s
    SPELL_HASABEL_REALITY_TEAR = 244016,
    SPELL_VULCANAR_SUPERNOVA_LOOK = 64469,       // 2 s

    // Eonar
    NPC_EONAR_HOUND = 123191,
    NPC_EONAR_FELGUARD = 123451,
    NPC_EONAR_FEL_LORD = 123452,
    NPC_EONAR_OBFUSCATOR = 124207,
    NPC_EONAR_KERAPTERON = 124227,
    SPELL_EONAR_RAIN_OF_FEL = 248332,            // 5 s
    SPELL_EONAR_FEL_WAKE_LOOK = 248365,          // heroic

    // Imonar the Soulhunter
    NPC_IMONAR = 124158,
    NPC_IMONAR_SHIP = 124704,
    SPELL_IMONAR_SHOCK_LANCE = 247367,
    SPELL_IMONAR_SEVER = 247687,
    SPELL_IMONAR_EMPOWERED_SHOCK_LANCE = 250255,
    SPELL_IMONAR_MINE_LOOK = 247939,
    SPELL_IMONAR_BRIDGE_MINE_LOOK = 247944,
    SPELL_IMONAR_CHARGED_BLASTS_MARK = 257197,   // 7.5 s

    // Kin'garoth
    NPC_KINGAROTH = 122578,
    NPC_REAVER_ANNIHILATOR = 123906,
    NPC_REAVER_DECIMATOR = 123921,
    NPC_REAVER_DEMOLISHER = 123929,
    SPELL_KINGAROTH_FORGING_STRIKE = 254919,
    SPELL_KINGAROTH_APOCALYPSE_PROTOCOL = 246516,  // 40 s
    SPELL_KINGAROTH_PURGING_LOOK = 248048,
    SPELL_REAVER_DECIMATION_MARK = 246687,
    SPELL_REAVER_DEMOLISH_MARK = 246698,         // 6 s

    // Varimathras
    NPC_VARIMATHRAS = 122366,
    SPELL_VARIMATHRAS_MISERY = 243961,
    SPELL_VARIMATHRAS_FISSURE_LOOK = 244003,     // 5 s

    // The Coven of Shivarra
    NPC_ASARA = 122467,
    NPC_NOURA = 122468,
    NPC_DIIMA = 122469,
    NPC_TORMENT_NORGANNON = 123503,
    NPC_TORMENT_GOLGANNETH = 124164,
    NPC_TORMENT_KHAZGOROTH = 124166,
    NPC_TORMENT_AMANTHUL = 125837,
    SPELL_NOURA_FIERY_STRIKE = 244899,
    SPELL_NOURA_WHIRLING_SABER_LOOK = 245630,
    SPELL_NOURA_FULMINATING_PULSE = 253520,      // heroic, 10 s
    SPELL_DIIMA_FLASHFREEZE = 245518,
    SPELL_ASARA_STORM_SAFE_LOOK = 255232,        // heroic, 15 s on each of six places

    // Aggramar
    NPC_AGGRAMAR = 121975,
    NPC_AGGRAMAR_FLAME = 121985,
    NPC_AGGRAMAR_EMBER = 122532,
    SPELL_AGGRAMAR_FOE_BREAKER_MARK = 244291,
    SPELL_AGGRAMAR_WAKE_OF_FLAME = 244693,       // 2 s cast
    SPELL_AGGRAMAR_CORRUPT_AEGIS = 244894,
    SPELL_AGGRAMAR_SEARING_TEMPEST = 245301,     // 6 s cast
    SPELL_AGGRAMAR_FOE_BREAKER = 245458,         // 3.5 s cast
    SPELL_AGGRAMAR_FLAME_REND = 245463,          // 3.5 s cast
    SPELL_EMBER_MOLTEN_REMNANTS = 245905,        // heroic, 18 s

    // Argus the Unmaker
    NPC_ARGUS = 124828,
    NPC_ARGUS_CONSTELLAR = 127192,
    SPELL_ARGUS_DEATH_FOG_LOOK = 248290,
    SPELL_ARGUS_SWEEPING_SCYTHE = 248499,
    SPELL_ARGUS_SOULBOMB = 251570,               // 15 s
    SPELL_ARGUS_GOLGANNETHS_WRATH = 255648,
    SPELL_ARGUS_DEADLY_SCYTHE = 258039,          // heroic
};

constexpr HazardRule HAZARDS[] = {
    // Annihilator of Kin'garoth, before Garothi: missiles at three players' places, 4 yd, up to 30 % each. A group that
    // stands together takes them all. Garothi has the same circles; there a free bot counts as catching by itself.
    {NPC_ANT_MARK, 6.0f, SPELL_GAROTHI_ANNIHILATION_CIRCLE},
    // Felhounds. A ball of 8 yd rolls through the room for 20 s, 5 to 10 % a second.
    {NPC_ANT_MARK, 10.0f, SPELL_SHATUG_CONSUMING_SPHERE},
    // One look for several blows, drawn as large as the blow (scale = radius / 5): Hasabel, Vulcanar's Supernova (6 yd,
    // up to 25 %); Kin'garoth, Apocalypse Blast (8 yd, 12 %); Aggramar, meteors (6 or 12 yd) and flares (12 to 18 yd).
    {.entry = NPC_ANT_MARK, .keepRadius = 3.0f, .needAura = SPELL_VULCANAR_SUPERNOVA_LOOK, .perScale = 5.0f},
    // Eonar, heroic. Eight fires of 4 yd in a row, 7,108 a second each.
    {NPC_ANT_MARK, 6.0f, SPELL_EONAR_FEL_WAKE_LOOK},
    // Imonar. Two mines every 14 s that lie for a minute: 4 yd, 10 % and 8,468 every two seconds for 10 s, half of the
    // health in all.
    {NPC_ANT_MARK, 7.0f, SPELL_IMONAR_MINE_LOOK},
    {NPC_ANT_MARK, 7.0f, SPELL_IMONAR_BRIDGE_MINE_LOOK},
    // Kin'garoth. The floors of the three chambers: 13 yd, 8 % a second. The marks are gone while a Reaver is built.
    {NPC_ANT_MARK, 15.5f, SPELL_KINGAROTH_PURGING_LOOK},
    // Varimathras. Up to five fissures of 5 yd on players' places, 20 % each at the same moment.
    {NPC_ANT_MARK, 7.0f, SPELL_VARIMATHRAS_FISSURE_LOOK},
    // Coven. Noura's saber: 5 yd, 6 % a second, walks back to her for 30 s.
    {NPC_ANT_MARK, 8.0f, SPELL_NOURA_WHIRLING_SABER_LOOK},
    // Aggramar, heroic. What is left of an ember: 8 yd for 18 s, 5 % a second.
    {NPC_AGGRAMAR_EMBER, 10.0f, SPELL_EMBER_MOLTEN_REMNANTS},
    // Argus. The fog begins with 5 yd and grows to 10, 4 % a second. The trigger grows with it.
    {.entry = NPC_ANT_MARK, .keepRadius = 2.3f, .needAura = SPELL_ARGUS_DEATH_FOG_LOOK, .perScale = 5.2f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Garothi. 92,934 less 1.5 % for each yard, up to 40 %, twice in a fight. The tank stays: without anybody in his
    // reach he hits the whole raid.
    {NPC_GAROTHI, SPELL_GAROTHI_ERADICATION, 0, 0, 50.0f, ROLE_NOT_TANK},
    // High Command. 5 yd, 10,913 a second for 6 s, and two of them come together.
    {NPC_COMMAND_SHOCKTROOPER, SPELL_SHOCKTROOPER_BLADESTORM, SPELL_SHOCKTROOPER_BLADESTORM, 0, 8.5f, ROLE_NOT_TANK},
    // Hasabel. Within 28 yd of the place up to 35 %, further away 20 %. The melee would lose more than they save.
    {NPC_ANT_MARK, SPELL_HASABEL_COLLAPSING_WORLD, 0, 0, 29.5f, ROLE_RANGED},
    // Aggramar, at the end of his row of blows. 35 yd, 25 % and two seconds of confusion.
    {NPC_AGGRAMAR, SPELL_AGGRAMAR_SEARING_TEMPEST, 0, 0, 37.5f, ROLE_NOT_TANK},
    // While his shield is up he burns 12 yd around him, 4 % a second. Nobody can hurt him then.
    {NPC_AGGRAMAR, 0, SPELL_AGGRAMAR_CORRUPT_AEGIS, 0, 14.0f},
};

// Rows without a spell and an aura count for the whole fight: these blows come every six to ten seconds without a cast.
constexpr ConeRule CONES[] = {
    // High Command. Exploit Weakness: 45,434 without a limit for bots, 60 degrees, 10 yd. Only the tank stands in it,
    // or the second one has the same marks and cannot take over.
    {NPC_SVIRAX, 0, 0, 32.0f, 12.0f, 0, ROLE_ALL, true},
    {NPC_ISHKAR, 0, 0, 32.0f, 12.0f, 0, ROLE_ALL, true},
    {NPC_ERODUS, 0, 0, 32.0f, 12.0f, 0, ROLE_ALL, true},
    // Kin'garoth. Forging Strike: 5 yd round the tank, and three times as hard for whoever carries its mark.
    {NPC_KINGAROTH, 0, 0, 15.0f, 40.0f, 0, ROLE_ALL, true},
    // Varimathras. Shadow Strike: 30 degrees, 15 yd, up to 30 %, and Misery: no healing for 3 s.
    {NPC_VARIMATHRAS, 0, 0, 17.0f, 17.0f, 0, ROLE_ALL, true},
    // Aggramar. Foe Breaker: 180 degrees, 15 yd. Whoever was hit takes six times as much from the next one.
    {NPC_AGGRAMAR, SPELL_AGGRAMAR_FOE_BREAKER, 0, 92.0f, 18.0f, 0, ROLE_ALL, true},
    // Three waves of fire run from him over the room, 15 % and 23 % more in four seconds.
    {NPC_AGGRAMAR, SPELL_AGGRAMAR_WAKE_OF_FLAME, 0, 9.0f, 60.0f, 0, ROLE_NOT_TANK},
    {NPC_AGGRAMAR, SPELL_AGGRAMAR_WAKE_OF_FLAME, 0, 9.0f, 60.0f, 0, ROLE_NOT_TANK, false, 90.0f},
    {NPC_AGGRAMAR, SPELL_AGGRAMAR_WAKE_OF_FLAME, 0, 9.0f, 60.0f, 0, ROLE_NOT_TANK, false, -90.0f},
    // Argus. His scythe: 120 degrees, 20 yd, up to 30 % and harder with each mark.
    {NPC_ARGUS, 0, 0, 62.0f, 21.5f, 0, ROLE_ALL, true},
};

constexpr SafeZoneRule SAFE_ZONES[] = {
    // High Command. The Fusillade takes 40 % of a bot in the open and 12 % of one within 25 yd of the Felshield.
    {NPC_ERODUS, 0, 0, NPC_COMMAND_FELSHIELD, 23.0f, 24.0f, ROLE_RANGED, 15.0f},
    // Aggramar. Flame Rend: 308,057 shared by the bots within 40 yd. He is so wide that a caster can stand 43 yd away.
    {NPC_AGGRAMAR, SPELL_AGGRAMAR_FLAME_REND, 0, NPC_AGGRAMAR, 38.0f, 39.0f, ROLE_RANGED, 36.0f},
};

constexpr SpreadRule SPREADS[] = {
    // Garothi. 12 yd, up to 30 %, three and more at a time.
    {SPELL_GAROTHI_DECIMATION_MARK, 13.5f},
    // Eonar. Three at a time, 8 yd, 20 % each.
    {SPELL_EONAR_RAIN_OF_FEL, 10.0f},
    // Kin'garoth's Reavers. 10 yd, 25 % each, up to three.
    {SPELL_REAVER_DECIMATION_MARK, 11.5f},
    // Coven, heroic. 6 yd, 15 % each, up to three.
    {SPELL_NOURA_FULMINATING_PULSE, 8.5f},
    // Argus. 122,879 that fall off over 35 yd: a player beside the bearer dies.
    {SPELL_ARGUS_SOULBOMB, 25.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Imonar: grenades, shots, and in the last part a bomb for each player.
    {NPC_IMONAR, 8.0f},
    // Kin'garoth. While he builds, embers fall on up to three players' places every two seconds for 38 s: 8 yd, 12 %
    // each, at most one of them for a bot. A dark circle shows the place for 3 s.
    {NPC_KINGAROTH, 10.0f},
    // Coven. Golganneth's fury (2 yd) and Noura's pulse (6 yd). One of these two always fights.
    {NPC_NOURA, 6.0f},
    {NPC_ASARA, 6.0f},
    // Aggramar. Scorching Blaze: 3.5 yd round up to nine players every 6.5 s, three times 5 %. A clump would lose all.
    {NPC_AGGRAMAR, 7.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Garothi. One of the two cannons has to fall within 30 s, or everybody loses 75 %. Without the Decimator he only
    // has the missiles that bots catch.
    {.bossEntry = NPC_GAROTHI,
     .bossAura = SPELL_GAROTHI_APOCALYPSE_DRIVE,
     .addEntries = {NPC_GAROTHI_DECIMATOR, NPC_GAROTHI_ANNIHILATOR},
     .roles = ROLE_TANK | ROLE_DPS,
     .sameTarget = true},
    // High Command. Three demons every 34 s. The pyromancer's bolt takes 46,639 (9 s cast).
    {NPC_SVIRAX, 0, {NPC_COMMAND_PYROMANCER, NPC_COMMAND_SHOCKTROOPER}},
    {NPC_ISHKAR, 0, {NPC_COMMAND_PYROMANCER, NPC_COMMAND_SHOCKTROOPER}},
    {NPC_ERODUS, 0, {NPC_COMMAND_PYROMANCER, NPC_COMMAND_SHOCKTROOPER}},
    {.bossEntry = NPC_SVIRAX,
     .bossAura = 0,
     .addEntries = {NPC_COMMAND_SHOCKTROOPER, NPC_COMMAND_PYROMANCER},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    {.bossEntry = NPC_ISHKAR,
     .bossAura = 0,
     .addEntries = {NPC_COMMAND_SHOCKTROOPER, NPC_COMMAND_PYROMANCER},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    {.bossEntry = NPC_ERODUS,
     .bossAura = 0,
     .addEntries = {NPC_COMMAND_SHOCKTROOPER, NPC_COMMAND_PYROMANCER},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    // Hasabel. A web holds a player. As long as a guard lives his gate stays open and burns everybody, up to 8 % every
    // two or three seconds. Those of the side platforms are out of sight.
    {.bossEntry = NPC_HASABEL,
     .bossAura = 0,
     .addEntries = {NPC_HASABEL_FELSILK_WEB, NPC_HASABEL_VULCANAR, NPC_HASABEL_DACIDION, NPC_HASABEL_EILGAR},
     .needsSight = true},
    {.bossEntry = NPC_HASABEL,
     .bossAura = 0,
     .addEntries = {NPC_HASABEL_STALKER, NPC_HASABEL_SKITTERER, NPC_HASABEL_BLAZING_IMP},
     .needsSight = true},
    {.bossEntry = NPC_HASABEL,
     .bossAura = 0,
     .addEntries = {NPC_HASABEL_VULCANAR, NPC_HASABEL_DACIDION, NPC_HASABEL_EILGAR, NPC_HASABEL_STALKER},
     .roles = ROLE_TANK,
     .needsSight = true,
     .offTankOnly = true},
    // Eonar has no boss that fights. An obfuscator halves what all others take. The flyers can be reached by the ranged
    // ones long before they are down.
    {0, 0, {NPC_EONAR_KERAPTERON}, ROLE_RANGED_DPS},
    {0, 0, {NPC_EONAR_OBFUSCATOR, NPC_EONAR_FELGUARD, NPC_EONAR_HOUND, NPC_EONAR_FEL_LORD}},
    // Kin'garoth. For half a minute a new Reaver takes more damage and does nothing, and each death takes 6 % (heroic
    // 4 %) of his health. The chambers are 75 yd away from him.
    {.bossEntry = NPC_KINGAROTH,
     .bossAura = 0,
     .addEntries = {NPC_REAVER_DEMOLISHER, NPC_REAVER_DECIMATOR, NPC_REAVER_ANNIHILATOR},
     .range = 100.0f},
    {.bossEntry = NPC_KINGAROTH,
     .bossAura = 0,
     .addEntries = {NPC_REAVER_DEMOLISHER, NPC_REAVER_DECIMATOR, NPC_REAVER_ANNIHILATOR},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    // Coven. The titans burn the whole room until they are dead or 50 s have gone.
    {0, 0, {NPC_TORMENT_AMANTHUL, NPC_TORMENT_GOLGANNETH, NPC_TORMENT_KHAZGOROTH, NPC_TORMENT_NORGANNON}},
    // Aggramar. An ember that reaches him burns everybody for 10 % and 3,477 a second, each one more than the last. The
    // two big flames keep his shield up.
    {NPC_AGGRAMAR, 0, {NPC_AGGRAMAR_EMBER, NPC_AGGRAMAR_FLAME}},
    {.bossEntry = NPC_AGGRAMAR,
     .bossAura = 0,
     .addEntries = {NPC_AGGRAMAR_FLAME},
     .roles = ROLE_TANK,
     .offTankOnly = true},
    // Argus. Seven of them, and he cannot be hurt before the last is dead. They hit harder the longer they live.
    {.bossEntry = 0, .bossAura = 0, .addEntries = {NPC_ARGUS_CONSTELLAR}, .sameTarget = true},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    // Felhounds. Within 40 yd of each other (60 with more players than bots) both hit twice as hard. These places are
    // 77 yd apart; Shatug stays where he stands.
    {NPC_SHATUG, 0, 0, -3214.3f, 10367.7f, -155.4f, 8.0f},
    {NPC_FHARG, 0, 0, -3265.0f, 10425.0f, -155.5f, 8.0f},
    // Coven. Two sisters within 20 yd take 20 % (with more players than bots 99 %) less damage. These places are 44 yd
    // apart, and between the lines of Khaz'goroth's fire.
    {NPC_NOURA, 0, 0, -12654.8f, -2811.4f, 2475.5f, 6.0f},
    {NPC_DIIMA, 0, 0, -12614.2f, -2828.3f, 2475.5f, 6.0f},
};

// The scripts take the boss off a tank bot by themselves (RelieveTank). These rows keep it from taunting him back.
constexpr TankSwapRule TANK_SWAPS[] = {
    {NPC_SVIRAX, SPELL_COMMAND_EXPLOIT_WEAKNESS, 2},
    {NPC_ISHKAR, SPELL_COMMAND_EXPLOIT_WEAKNESS, 2},
    {NPC_ERODUS, SPELL_COMMAND_EXPLOIT_WEAKNESS, 2},
    {NPC_HASABEL, SPELL_HASABEL_REALITY_TEAR, 2},
    {NPC_IMONAR, SPELL_IMONAR_SHOCK_LANCE, 3},
    {NPC_IMONAR, SPELL_IMONAR_SEVER, 3},
    {NPC_IMONAR, SPELL_IMONAR_EMPOWERED_SHOCK_LANCE, 3},
    // Three times the damage with the mark
    {NPC_KINGAROTH, SPELL_KINGAROTH_FORGING_STRIKE, 1},
    {NPC_VARIMATHRAS, SPELL_VARIMATHRAS_MISERY, 1},
    {NPC_NOURA, SPELL_NOURA_FIERY_STRIKE, 3},
    {NPC_DIIMA, SPELL_DIIMA_FLASHFREEZE, 4},
    // Six times the damage with the mark
    {NPC_AGGRAMAR, SPELL_AGGRAMAR_FOE_BREAKER_MARK, 1},
    {NPC_ARGUS, SPELL_ARGUS_SWEEPING_SCYTHE, 2},
    {NPC_ARGUS, SPELL_ARGUS_DEADLY_SCYTHE, 2},
};

constexpr IgnoreRule IGNORES[] = {
    // Eonar. A flyer is out of reach until the end of its way. Who runs under it does nothing else.
    {NPC_EONAR_KERAPTERON, 0, ROLE_TANK | ROLE_MELEE_DPS, false, 5.0f},
};

constexpr TankSplitRule TANK_SPLITS[] = {
    {{NPC_SHATUG, NPC_FHARG}, true},
    {{NPC_ASARA, NPC_NOURA, NPC_DIIMA}, true},
};

constexpr float MARK_SCAN = 45.0f;
constexpr float STEP_SCAN = 18.0f;
// The bot leaves this far before the edge, and goes this far past it.
constexpr float STEP_ENTER_MARGIN = 0.3f;
constexpr float STEP_EXIT_MARGIN = 1.0f;
constexpr float STEP_CASTER_REACH = 28.0f;
constexpr uint32 STEP_ANGLES = 12;

struct AntorusCircle
{
    Position Centre;
    float Radius;
};

// A straight strip in front of a place
struct AntorusLane
{
    Position Start;                          // with the direction of the strip
    float Length;
    float HalfWidth;
};

struct AntorusDangers
{
    std::vector<AntorusCircle> Circles;
    std::vector<AntorusLane> Lanes;

    bool IsFree(Position const& spot, float margin) const
    {
        for (AntorusCircle const& circle : Circles)
            if (spot.GetExactDist2d(&circle.Centre) < circle.Radius + margin)
                return false;

        for (AntorusLane const& lane : Lanes)
        {
            float const x = spot.GetPositionX() - lane.Start.GetPositionX();
            float const y = spot.GetPositionY() - lane.Start.GetPositionY();
            float const cosine = std::cos(lane.Start.GetOrientation());
            float const sine = std::sin(lane.Start.GetOrientation());
            float const along = x * cosine + y * sine;
            if (along > -margin && along < lane.Length + margin &&
                std::abs(y * cosine - x * sine) < lane.HalfWidth + margin)
                return false;
        }

        return true;
    }
};

Position GetAntorusPoint(Position const& centre, float distance, float angle)
{
    return Position(centre.GetPositionX() + std::cos(angle) * distance,
                    centre.GetPositionY() + std::sin(angle) * distance, centre.GetPositionZ());
}

SpecialSpot StayHere(Player* bot)
{
    return {true, bot->GetPosition(), false, true};
}

// The nearest place outside of all dangers, if there is one in reach of the target.
SpecialSpot FindAntorusStepAside(Player* bot, AntorusDangers const& dangers, SpecialSpot const& last)
{
    // The step under way goes on to its end, or the bot would stop at the edge.
    if (last.active && !last.hold && bot->isMoving() && bot->GetExactDist2d(&last.spot) < STEP_SCAN &&
        bot->GetExactDist2d(&last.spot) > 0.8f && dangers.IsFree(last.spot, STEP_ENTER_MARGIN))
        return last;

    if (dangers.IsFree(*bot, STEP_ENTER_MARGIN))
        return {};

    Unit* target = ObjectAccessor::GetUnit(*bot, bot->GetTarget());
    float reach = 0.0f;
    if (target && bot->IsValidAttackTarget(target))
        reach = (GetRole(bot) & ROLE_RANGED) ? STEP_CASTER_REACH + target->GetCombatReach()
                                             : bot->GetMeleeRange(target);

    for (bool const inReach : {true, false})
    {
        if (inReach && reach <= 0.0f)
            continue;

        GroundLooks looks(bot);
        // The widest strip is 20 yd across.
        for (float const distance : {3.0f, 5.0f, 7.0f, 9.0f, 12.0f, 16.0f})
            for (uint32 i = 0; i < STEP_ANGLES; ++i)
            {
                float const angle = bot->GetOrientation() + 2.0f * float(M_PI) * float(i) / float(STEP_ANGLES);
                Position spot = GetAntorusPoint(*bot, distance, angle);
                // The second round takes only the places that the first one left out.
                bool const isInReach = reach > 0.0f && target->GetExactDist2d(&spot) <= reach;
                if (isInReach != inReach || !dangers.IsFree(spot, STEP_EXIT_MARGIN))
                    continue;

                if (looks.Find(spot) && dangers.IsFree(spot, STEP_ENTER_MARGIN))
                    return {true, spot};
            }
    }

    return {};
}

// Blows that everybody near their victim shares

struct AntorusSoak
{
    Position Place;
    float Radius;
    uint8 Holders;
};

constexpr float SOAK_HEALTH_PCT = 70.0f;
constexpr float SOAK_TANK = 100.0f;
constexpr float SOAK_TOO_WEAK = 50.0f;

// The blow that this bot has to share, or nullptr. Every bot goes through the same list and comes to the same answer.
AntorusSoak const* FindOwnSoak(Player* bot, std::vector<AntorusSoak> const& soaks)
{
    if (soaks.empty())
        return nullptr;

    std::vector<Player*> members = GetOtherMembers(bot);
    members.push_back(bot);
    for (AntorusSoak const& soak : soaks)
    {
        std::size_t missing = soak.Holders;
        std::vector<std::pair<float, Player*>> candidates;
        for (Player* member : members)
        {
            float distance = member->GetExactDist2d(&soak.Place);
            // A player goes where he likes. If he stands there, he counts.
            if (!GET_PLAYERBOT_AI(member))
            {
                if (distance < soak.Radius && missing)
                    --missing;
                continue;
            }

            if (GetRole(member) == ROLE_TANK)
                distance += SOAK_TANK;
            if (member->GetHealthPct() < SOAK_HEALTH_PCT)
                distance += SOAK_TOO_WEAK;
            candidates.emplace_back(distance, member);
        }

        missing = std::min(missing, candidates.size());
        std::partial_sort(candidates.begin(), candidates.begin() + missing, candidates.end());
        for (std::size_t i = 0; i < missing; ++i)
        {
            if (candidates[i].second == bot)
                return &soak;

            std::erase(members, candidates[i].second);
        }
    }

    return nullptr;
}

SpecialSpot GoToSoak(Player* bot, std::vector<AntorusSoak> const& soaks)
{
    AntorusSoak const* own = FindOwnSoak(bot, soaks);
    if (!own)
        return {};

    return bot->GetExactDist2d(&own->Place) < own->Radius - 1.5f ? StayHere(bot) : SpecialSpot{true, own->Place};
}

// A bot survives such a blow alone, the scripts see to that; a player does not.
void CollectMarkedPlayers(Player* bot, uint32 mark, float radius, uint8 holders, std::vector<AntorusSoak>& soaks)
{
    for (Player* member : GetOtherMembers(bot))
        if (!GET_PLAYERBOT_AI(member) && HasSpellAura(member, mark))
            // The marked one is among those who count.
            soaks.push_back({member->GetPosition(), radius, uint8(holders + 1)});
}

// Garothi Worldbreaker

// The two ways along the edges of the field: from the edge of his reach (30 yd) 42 yd away from him.
struct BombardmentWay
{
    Position Start;
    Position End;
};

BombardmentWay const BOMBARDMENT_WAYS[2] = {
    {{-3316.5f, 9804.6f, -63.5f}, {-3322.5f, 9763.0f, -63.5f}},
    {{-3268.5f, 9804.6f, -63.5f}, {-3274.5f, 9763.0f, -63.5f}},
};
constexpr float BOMBARDMENT_ARRIVED = 1.5f;
constexpr float BOMBARDMENT_LEFT = 5.0f;
// 7 yd, with the reach of the player and the place that the middle of the missile misses
constexpr float BOMBARDMENT_RADIUS = 9.0f;
constexpr float SURGING_FEL_LENGTH = 90.0f;
constexpr float SURGING_FEL_HALF_WIDTH = 7.5f;
constexpr float SURGING_FEL_SCAN = 100.0f;

// Is the line from a to b nearer to the place than this?
bool IsNearWay(BombardmentWay const& way, Position const& place, float distance)
{
    AntorusDangers dangers;
    Position start = way.Start;
    start.SetOrientation(way.Start.GetAngle(&way.End));
    dangers.Lanes.push_back({start, way.Start.GetExactDist2d(&way.End), distance});
    return !dangers.IsFree(place, 0.0f);
}

// Fel Bombardment every 20 s: a mark of seven seconds on the tank, and then five missiles, one a second, 30 % each. One
// comes down 1.3 s after the shot, 7 yd round the place where the tank was then. So the tank takes the mark to the edge
// of the field and runs along it as soon as the mark is gone. No aura tells that missiles fly; the answer before does.
SpecialSpot FindBombardmentSpot(Player* bot, SpecialSpot const& last)
{
    BombardmentWay const* own = nullptr;
    if (last.active)
        for (BombardmentWay const& way : BOMBARDMENT_WAYS)
            if (last.spot.GetExactDist2d(&way.Start) < 0.1f || last.spot.GetExactDist2d(&way.End) < 0.1f)
                own = &way;

    if (!HasSpellAura(bot, SPELL_GAROTHI_BOMBARDMENT_MARK))
    {
        // Whoever is stopped on the way goes back to the fight.
        if (!own || bot->GetExactDist2d(&own->End) < BOMBARDMENT_ARRIVED ||
            (!bot->isMoving() && bot->GetExactDist2d(&own->Start) > BOMBARDMENT_LEFT))
            return {};

        return {true, own->End};
    }

    if (!own)
    {
        // The way that fewer others stand on, then the nearer one.
        std::vector<Player*> const members = GetOtherMembers(bot);
        std::pair<std::size_t, float> best = {};
        for (BombardmentWay const& way : BOMBARDMENT_WAYS)
        {
            std::pair<std::size_t, float> const cost = {
                std::count_if(members.begin(), members.end(), [&way](Player* member)
                {
                    return IsNearWay(way, *member, BOMBARDMENT_RADIUS);
                }),
                bot->GetExactDist2d(&way.Start)};
            if (!own || cost < best)
            {
                own = &way;
                best = cost;
            }
        }
    }

    return {true, own->Start, false, bot->GetExactDist2d(&own->Start) < BOMBARDMENT_ARRIVED};
}

SpecialSpot FindGarothiSpot(Player* bot, SpecialSpot const& last)
{
    if (GetRole(bot) == ROLE_TANK)
    {
        SpecialSpot const run = FindBombardmentSpot(bot, last);
        if (run.active)
            return run;
    }

    if (!bot->GetMap()->IsHeroic())
        return {};

    // Surging Fel, during the 30 s in which a cannon has to fall: a stripe of 15 yd over the whole field every ten
    // seconds, up to 30 %.
    AntorusDangers dangers;
    for (Creature* mark : GetLiving(bot, NPC_ANT_MARK, SURGING_FEL_SCAN))
        if (HasSpellAura(mark, SPELL_GAROTHI_SURGING_FEL))
            dangers.Lanes.push_back({mark->GetPosition(), SURGING_FEL_LENGTH, SURGING_FEL_HALF_WIDTH});

    return FindAntorusStepAside(bot, dangers, last);
}

// Felhounds of Sargeras

// 8 yd, with the reach of the player
constexpr float HOUND_MARK_RADIUS = 9.5f;

SpecialSpot FindFelhoundsSpot(Player* bot)
{
    if (GetRole(bot) == ROLE_TANK)
        return {};

    std::vector<AntorusSoak> soaks;
    // Siphon Corruption: 49,221, shared by all near the marked one.
    CollectMarkedPlayers(bot, SPELL_SHATUG_SIPHONED, HOUND_MARK_RADIUS, 3, soaks);
    // Weight of Darkness, heroic: three have to stand together, or all of them flee in fear.
    CollectMarkedPlayers(bot, SPELL_SHATUG_WEIGHT_OF_DARKNESS, HOUND_MARK_RADIUS, 2, soaks);
    return GoToSoak(bot, soaks);
}

// Portal Keeper Hasabel

constexpr float BARRAGE_SCAN = 100.0f;
constexpr float BARRAGE_LENGTH = 100.0f;
constexpr float BARRAGE_HALF_WIDTH = 10.0f;

// Felstorm Barrage: four seconds after the gate begins, 20 yd wide over the whole platform, up to 30 % and a push. In
// heroic three gates, one every two seconds.
SpecialSpot FindHasabelSpot(Player* bot, SpecialSpot const& last)
{
    AntorusDangers dangers;
    for (Creature* mark : GetLiving(bot, NPC_ANT_MARK, BARRAGE_SCAN))
        if (IsCasting(mark, SPELL_HASABEL_FELSTORM_BARRAGE))
            dangers.Lanes.push_back({mark->GetPosition(), BARRAGE_LENGTH, BARRAGE_HALF_WIDTH});

    return FindAntorusStepAside(bot, dangers, last);
}

// Imonar the Soulhunter

constexpr float IMONAR_SCAN = 62.0f;
constexpr float SHIP_SCAN = 120.0f;
constexpr float CHARGED_BLASTS_LENGTH = 120.0f;
constexpr float CHARGED_BLASTS_HALF_WIDTH = 5.0f;
constexpr int32 CHARGED_BLASTS_WARN_MS = 3000;
// A bomb hangs over its place as high as it flies in two seconds.
constexpr float BOMB_MIN_HEIGHT = 38.0f;
constexpr float BOMB_MAX_HEIGHT = 54.0f;
constexpr float BOMB_RADIUS = 4.5f;
constexpr float MINE_RADIUS = 5.5f;

SpecialSpot FindImonarSpot(Player* bot, SpecialSpot const& last)
{
    // Charged Blasts: a ship shoots along the line to a marked player, 25 % and 14,388 every three seconds for 6 s for
    // everybody within 5 yd of the line. The shot follows the marked one, so he stands still at the end.
    std::vector<Player*> aims;
    bool isMarked = false;
    std::vector<Player*> members = GetOtherMembers(bot);
    members.push_back(bot);
    for (Player* member : members)
    {
        Aura const* mark = GetSpellAura(member, SPELL_IMONAR_CHARGED_BLASTS_MARK);
        if (!mark || mark->GetDuration() > CHARGED_BLASTS_WARN_MS)
            continue;

        if (member == bot)
            isMarked = true;
        else
            aims.push_back(member);
    }

    AntorusDangers dangers;
    // Empowered Shrapnel in the last part: three times a bomb near each player, 10 % and 5,525 every two seconds, more
    // with each hit. Its trigger carries nothing, it hangs high above the place.
    for (Creature* mark : GetLiving(bot, NPC_ANT_MARK, IMONAR_SCAN))
    {
        float const height = mark->GetPositionZ() - bot->GetPositionZ();
        if (height > BOMB_MIN_HEIGHT && height < BOMB_MAX_HEIGHT)
            dangers.Circles.push_back({mark->GetPosition(), BOMB_RADIUS});
        // Not from a bomb onto a mine.
        else if (HasSpellAura(mark, SPELL_IMONAR_MINE_LOOK) || HasSpellAura(mark, SPELL_IMONAR_BRIDGE_MINE_LOOK))
            dangers.Circles.push_back({mark->GetPosition(), MINE_RADIUS});
    }

    if (isMarked)
        return StayHere(bot);

    // Nobody knows which ship follows whom: all lines count.
    if (!aims.empty())
        for (Creature* ship : GetLiving(bot, NPC_IMONAR_SHIP, SHIP_SCAN))
            for (Player* aim : aims)
            {
                Position start = ship->GetPosition();
                start.SetOrientation(ship->GetAngle(aim));
                dangers.Lanes.push_back({start, CHARGED_BLASTS_LENGTH, CHARGED_BLASTS_HALF_WIDTH});
            }

    return FindAntorusStepAside(bot, dangers, last);
}

// Kin'garoth

// 10 yd, with the reach of the player
constexpr float DEMOLISH_RADIUS = 11.5f;
constexpr float REAVER_SCAN = 100.0f;
// In front of a chamber, where the script puts bots that stand on its burning floor
constexpr float CHAMBER_DOOR = 28.0f;
constexpr float CHAMBER_DOOR_NEAR = 3.0f;

// Left, right, back; they face the middle of the forge.
Position const CHAMBERS[3] = {
    {-10635.07f, 8142.42f, 1873.17f, 5.65f},
    {-10514.54f, 8142.44f, 1873.17f, 3.76f},
    {-10574.77f, 8024.12f, 1873.14f, 1.57f},
};

SpecialSpot FindKingarothSpot(Player* bot)
{
    uint8 const role = GetRole(bot);
    if (role == ROLE_TANK)
        return {};

    // Demolish: 184,146 shared by all within 10 yd of the marked one.
    std::vector<AntorusSoak> soaks;
    CollectMarkedPlayers(bot, SPELL_REAVER_DEMOLISH_MARK, DEMOLISH_RADIUS, 4, soaks);
    SpecialSpot const soak = GoToSoak(bot, soaks);
    if (soak.active || !(role & ROLE_DPS))
        return soak;

    // While he builds nobody can hurt him. The new Reavers stand in chambers that one does not see from the middle, and
    // an add out of sight is no target: so go to the door of the nearest one.
    if (!FindEngagedBoss(bot, NPC_KINGAROTH, 0, SPELL_KINGAROTH_APOCALYPSE_PROTOCOL))
        return {};

    Creature* nearest = nullptr;
    for (Creature* reaver : GetLiving(bot, {NPC_REAVER_ANNIHILATOR, NPC_REAVER_DECIMATOR, NPC_REAVER_DEMOLISHER},
                                      REAVER_SCAN))
    {
        if (bot->IsWithinLOSInMap(reaver))
            return {};

        if (!nearest || bot->GetExactDist2d(reaver) < bot->GetExactDist2d(nearest))
            nearest = reaver;
    }

    if (!nearest)
        return {};

    Position const* const chamber = std::min_element(std::begin(CHAMBERS), std::end(CHAMBERS),
        [nearest](Position const& left, Position const& right)
        {
            return nearest->GetExactDist2d(&left) < nearest->GetExactDist2d(&right);
        });
    Position const door = GetAntorusPoint(*chamber, CHAMBER_DOOR, chamber->GetOrientation());
    return bot->GetExactDist2d(&door) < CHAMBER_DOOR_NEAR ? SpecialSpot{} : SpecialSpot{true, door};
}

// The Coven of Shivarra

constexpr float COVEN_SCAN = 90.0f;
constexpr float KHAZGOROTH_LENGTH = 42.5f;
constexpr float KHAZGOROTH_HALF_WIDTH = 4.0f;
// 8.5 yd and the reach of the player: 10 yd
constexpr float STORM_SAFE_RADIUS = 8.0f;

SpecialSpot FindCovenSpot(Player* bot, SpecialSpot const& last)
{
    std::vector<Creature*> places;
    AntorusDangers dangers;
    for (Creature* creature : GetLiving(bot, {NPC_ANT_MARK, NPC_TORMENT_KHAZGOROTH}, COVEN_SCAN))
        if (creature->GetEntry() == NPC_TORMENT_KHAZGOROTH)
            // Fire in a line from each of them, 4 % a second for up to 50 s.
            dangers.Lanes.push_back({creature->GetHomePosition(), KHAZGOROTH_LENGTH, KHAZGOROTH_HALF_WIDTH});
        else if (HasSpellAura(creature, SPELL_ASARA_STORM_SAFE_LOOK))
            places.push_back(creature);

    // Storm of Darkness, heroic: 3 % a second for 13 s everywhere but in six places. The melee stay with their sister,
    // the ranged ones can fight from there.
    if (GetRole(bot) & ROLE_RANGED)
    {
        std::erase_if(places, [&dangers](Creature* place) { return !dangers.IsFree(*place, 0.0f); });
        if (!places.empty())
        {
            Creature* nearest = *std::min_element(places.begin(), places.end(), [bot](Creature* left, Creature* right)
            {
                return bot->GetExactDist2d(left) < bot->GetExactDist2d(right);
            });
            if (bot->GetExactDist2d(nearest) > STORM_SAFE_RADIUS)
                return {true, nearest->GetPosition()};

            return dangers.IsFree(*bot, 0.0f) ? StayHere(bot) : SpecialSpot{true, nearest->GetPosition()};
        }
    }

    return FindAntorusStepAside(bot, dangers, last);
}

// Argus the Unmaker

constexpr float WRATH_SCAN = 80.0f;
constexpr float WRATH_RADIUS = 16.5f;
constexpr float WRATH_SPOT = 12.0f;

// Golganneth's Wrath at 70 % of his health: whoever is more than 18 yd from the middle loses 4 % a second for ten
// seconds. It begins after five.
SpecialSpot FindArgusSpot(Player* bot)
{
    for (Creature* mark : GetLiving(bot, NPC_ANT_MARK, WRATH_SCAN))
    {
        if (!HasSpellAura(mark, SPELL_ARGUS_GOLGANNETHS_WRATH))
            continue;

        if (bot->GetExactDist2d(mark) < WRATH_RADIUS)
            return {};

        Position spot = GetAntorusPoint(*mark, WRATH_SPOT, mark->GetAngle(bot));
        return {true, FindGround(bot, spot) ? spot : mark->GetPosition()};
    }

    return {};
}

SpecialSpot FindAntorusSpot(Player* bot, SpecialSpot const& last)
{
    if (!bot->IsInCombat())
        return {};

    std::optional<uint32> const encounter = EncounterHelpers::GetBossInProgress(bot, 1712);
    if (!encounter)
        return {};

    switch (*encounter)
    {
        case ENCOUNTER_ANT_GAROTHI:
            return FindGarothiSpot(bot, last);
        case ENCOUNTER_ANT_FELHOUNDS:
            return FindFelhoundsSpot(bot);
        case ENCOUNTER_ANT_HASABEL:
            return FindHasabelSpot(bot, last);
        case ENCOUNTER_ANT_IMONAR:
            return FindImonarSpot(bot, last);
        case ENCOUNTER_ANT_KINGAROTH:
            return FindKingarothSpot(bot);
        case ENCOUNTER_ANT_COVEN:
            return FindCovenSpot(bot, last);
        case ENCOUNTER_ANT_ARGUS:
            return FindArgusSpot(bot);
        default:
            return {};
    }
}
}  // namespace

DungeonRules const RULES_LEGION_ANTORUS = {
    .mapId = 1712,
    .strategy = "legion-ant",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .safeZones = SAFE_ZONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSpots = TANK_SPOTS,
    .tankSwaps = TANK_SWAPS,
    .ignores = IGNORES,
    .tankSplits = TANK_SPLITS,
    .specialSpot = &FindAntorusSpot,
};
}  // namespace MopDungeonBots
