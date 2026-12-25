/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <cmath>

#include "Creature.h"
#include "MopCommonShared.h"
#include "Player.h"

// Trial of Valor (map 1648), scripts in src/server/scripts/DC/BrokenIsles/TrialOfValor. Radii: the scripts and
// SpellRadius.dbc, plus 1.5 yd for the combat reach of the player. A bot of 255 has about 210,000 health; where a
// script takes at most a part of it, the number is given in percent.
//
// Ground effects are marks (12999) that carry the look of a spell; the scripts measure the distance by themselves, so
// AvoidAoeAction sees none of them.
//
// Left to the scripts on purpose:
// - Odyn: a runebearer that is after a bot walks into its rune by itself, and only there it can be hurt. In a raid
//   mostly of bots a lieutenant at 25 % kneels and waits for the other one. Stormforged Spear and both breaths of
//   Helya turn the boss to another tank. Spears of light, their fragments and the tempests hit once and are gone.
//   Shield of Light is shared by everybody on its line.
// - Guarm: a bot keeps its first colour, and all bots that a breath misses anger him like one player. His leap and his
//   charge take 20 and 25 %. The blow of his second head goes to another tank within 8 yd, if there is one.
// - Helya: Tentacle Strike is shared, and it needs somebody under it. Waves take 1 % a second from a bot, Taint, Fetid
//   Rot and the shots of the Mariner 6 to 15 % once. The way from shore to shore: bots go along.
//   Anchor Slam of the Grimelord takes 45 % of his tank and 20 % of those within 6 yd of him, after 1.5 s.
namespace MopDungeonBots
{
namespace
{
enum TrialOfValorIds : uint32
{
    // The mark of the scripts (World Invisible Trigger); its aura tells what it is
    NPC_TOV_MARK = 12999,

    // Odyn
    NPC_ODYN = 114263,
    NPC_HYRJA = 114360,
    NPC_HYMDALL = 114361,
    NPC_DANCING_BLADE = 114560,
    NPC_VALARJAR_RUNEBEARER = 114996,
    SPELL_HORN_OF_VALOR = 228012,         // 5 s cast
    SPELL_EXPEL_LIGHT = 228029,           // 3 s
    SPELL_STORM_OF_JUSTICE = 227807,      // 5 s
    SPELL_SPEAR_THUNDER = 228740,         // Odyn's third stage

    // Guarm
    NPC_GUARM = 114323,
    SPELL_FLASHING_FANGS = 227514,        // 1.5 s cast

    // Helya, and the beasts before her
    NPC_HELYA = 114537,
    NPC_BILEWATER_SLIME = 114553,
    NPC_DECAYING_MINION = 114568,
    NPC_GRIMELORD = 114709,
    NPC_NIGHT_WATCH_MARINER = 114809,
    NPC_GRIPPING_TENTACLE = 114900,
    NPC_DEEPBRINE_MONSTROSITY = 114932,
    SPELL_BILEWATER_BREATH = 227967,      // 3 s cast
    SPELL_CORRUPTED_BREATH = 228565,      // 4.5 s cast
    SPELL_ORB_OF_CORRUPTION_MARK = 229119,
    SPELL_ORB_OF_CORROSION_MARK = 230267,
    SPELL_LIQUEFACTION_BURST = 227992,    // stays as the look of the pool
    SPELL_DECAY = 228121,
    SPELL_SLUDGE_NOVA = 228390,           // 3 s cast
};

constexpr HazardRule HAZARDS[] = {
    // Hymdall: 12,000 a second within 6 yd, and the blade stays for 30 s.
    {NPC_DANCING_BLADE, 7.5f},
    // Helya: what a slime leaves (5 yd) and what a minion or an orb leaves (8 yd). 2 % a second for three minutes, or
    // until the next wave washes it away.
    {NPC_TOV_MARK, 6.5f, SPELL_LIQUEFACTION_BURST},
    {NPC_TOV_MARK, 9.5f, SPELL_DECAY},
};

constexpr RunOutRule RUN_OUTS[] = {
    // 90,000 within 15 yd, 30 % for a bot; he stands still for the five seconds.
    {NPC_HYMDALL, SPELL_HORN_OF_VALOR, 0, 0, 16.5f},
    // 37,000 within 15 yd, 20 % for a bot, every 24 s. The melee would lose more than they save.
    {NPC_GRIMELORD, SPELL_SLUDGE_NOVA, 0, 0, 16.5f, ROLE_RANGED},
};

constexpr ConeRule CONES[] = {
    // 25 degrees to each side, 25 yd: 89,000, at most 25 % for a bot that is no tank. Both tanks belong there.
    {NPC_GUARM, SPELL_FLASHING_FANGS, 0, 25.0f, 26.5f, 0, ROLE_NOT_TANK},
    // Ten degrees to each side, 100 yd: 25 %, then no armour for 30 s or nine tenths less healing for 12 s. The second
    // tank leaves as well, because the script hands her over to him after it.
    {NPC_HELYA, SPELL_BILEWATER_BREATH, 0, 10.0f, 101.5f, 0, ROLE_ALL, true},
    {NPC_HELYA, SPELL_CORRUPTED_BREATH, 0, 10.0f, 101.5f, 0, ROLE_ALL, true},
    // Two sprays at once, 67,000 each in a cone of 60 yd, after a cast of only one second: nobody stands before it.
    {NPC_DEEPBRINE_MONSTROSITY, 0, 0, 27.0f, 61.5f, 0, ROLE_NOT_TANK},
};

constexpr SpreadRule SPREADS[] = {
    // Hyrja: 28,000 within 8 yd.
    {SPELL_EXPEL_LIGHT, 9.5f},
    // Odyn: four carriers at a time, 11,600 within 8 yd of each of them, no limit for bots.
    {SPELL_STORM_OF_JUSTICE, 9.5f},
    // Helya: the orb follows its player and hurts everybody within 8 yd, 5,000 a second. The later ones leave Decay
    // wherever they pulse, so the player leads them away from the others.
    {SPELL_ORB_OF_CORRUPTION_MARK, 9.5f},
    {SPELL_ORB_OF_CORROSION_MARK, 9.5f},
};

// Helya is out of sight for a part of the raid during her second stage, so her rows do not ask for her.
constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Every rune that still burns costs a bot 15 % at the next Unerring Blast; there are three to five.
    {.bossEntry = NPC_ODYN, .bossAura = 0, .addEntries = {NPC_VALARJAR_RUNEBEARER}, .range = 80.0f},
    // A slime bursts after 15 s for as much of 20 % as it has health left; there are two to six. On heroic the Mariner
    // lights his lantern after 30 s. New crews come every 75 s.
    {0, 0, {NPC_BILEWATER_SLIME, NPC_NIGHT_WATCH_MARINER, NPC_GRIMELORD}},
    // Ten at a time, and they grow stronger the longer they stand. But the stage goes on until the tentacles are dead,
    // so melee stay with those.
    {0, 0, {NPC_DECAYING_MINION}, ROLE_RANGED_DPS},
    {.bossEntry = 0, .bossAura = 0, .addEntries = {NPC_GRIPPING_TENTACLE}, .range = 100.0f},
    {0, 0, {NPC_DECAYING_MINION}, ROLE_MELEE_DPS},
};

// Where a player holds one of the lieutenants, the two take next to no damage within 35 yd of each other. These places
// are 55 yd apart and 39 from where Odyn lands; healers in the middle reach both. In the third stage flames burn
// everything that is more than 29 yd away from the middle.
constexpr TankSpotRule TANK_SPOTS[] = {
    {NPC_HYRJA, 0, 0, 2428.0f, 556.0f, 749.0f, 8.0f},
    {NPC_HYMDALL, 0, 0, 2428.0f, 501.0f, 749.0f, 8.0f},
    {NPC_ODYN, 0, SPELL_SPEAR_THUNDER, 2428.8f, 528.6f, 749.0f, 8.0f},
};

constexpr IgnoreRule IGNORES[] = {
    // They fight nobody, and that lures tanks away from their boss.
    {NPC_VALARJAR_RUNEBEARER, 0, ROLE_TANK},
    {NPC_BILEWATER_SLIME, 0, ROLE_TANK},
};

constexpr TankSplitRule TANK_SPLITS[] = {
    // Each of the lieutenants needs a tank; on heroic one of them comes back beside Odyn.
    {{NPC_ODYN, NPC_HYRJA, NPC_HYMDALL}, true},
    // The two of the crew land 60 yd apart. In the third stage somebody has to stay with Helya, or she hurts everybody.
    {{NPC_HELYA, NPC_GRIMELORD, NPC_NIGHT_WATCH_MARINER}},
};

// Cleansing Flame: 12,400 a second for 26 of every 35 s outside of 29 yd from the middle of the hall (a wedge on the
// side of the throne is free as well). No bot lives through one of them.
Position const ODYN_HALL_CENTRE = {2428.83f, 528.594f, 748.995f, 0.0f};
constexpr float HALL_RADIUS = 92.0f;
constexpr float FLAME_EDGE = 27.0f;
constexpr float FLAME_GOAL = 20.0f;

SpecialSpot FindTrialOfValorSpot(Player* bot, SpecialSpot const& last)
{
    float const distance = bot->GetExactDist2d(&ODYN_HALL_CENTRE);
    // Once it goes in, a bot goes on to the goal, or it would stop at the edge.
    float const limit = last.active ? FLAME_GOAL + 1.5f : FLAME_EDGE;
    if (!bot->IsInCombat() || distance > HALL_RADIUS || distance <= limit ||
        std::abs(bot->GetPositionZ() - ODYN_HALL_CENTRE.GetPositionZ()) > 15.0f ||
        !FindEngagedBoss(bot, NPC_ODYN, 0, SPELL_SPEAR_THUNDER))
        return {};

    // Straight in, so that they do not all end on one spot.
    float const angle = ODYN_HALL_CENTRE.GetAngle(bot);
    return {true, Position(ODYN_HALL_CENTRE.GetPositionX() + std::cos(angle) * FLAME_GOAL,
                           ODYN_HALL_CENTRE.GetPositionY() + std::sin(angle) * FLAME_GOAL,
                           ODYN_HALL_CENTRE.GetPositionZ())};
}
}  // namespace

DungeonRules const RULES_LEGION_TRIAL_OF_VALOR = {
    .mapId = 1648,
    .strategy = "legion-tov",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSpots = TANK_SPOTS,
    .ignores = IGNORES,
    .tankSplits = TANK_SPLITS,
    .specialSpot = &FindTrialOfValorSpot,
};
}  // namespace MopDungeonBots
