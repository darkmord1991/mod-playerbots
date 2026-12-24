/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <cmath>

#include "Creature.h"
#include "Map.h"
#include "MopCommonShared.h"
#include "Player.h"

// Heart of Fear (map 1009), scripts in src/server/scripts/DC/Pandaria/HeartOfFear. Radii: SpellRadius.dbc, cone
// angles: Spell::SelectImplicitConeTargets. The circles that the scripts measure themselves (GetFighters,
// IsWithinDist2d) reach 1.5 yd further, by the combat reach of the player.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees the whirls of Ta'yak (62908) and of the Zephyrians (63599), Garalon's trail (63021),
//   Mel'jarak's pools of resin (67046) and Un'sok's burning and molten amber (62513, 62512).
// - Zor'lok's noise cancelling zones (62746): bots take the smaller damage without them, and a zone shelters only
//   three players (nine of 25).
// - Garalon's pheromones: his script hands them from bot to bot. The bots do not start a Crush.
// - Un'sok's constructs and the opening of Mel'jarak's prisons: the scripts play those for bots.
// - The change of the tanks at Shek'zeer (Eyes of the Empress, 123707): her script does it.
namespace MopDungeonBots
{
namespace
{
enum HeartOfFearIds : uint32
{
    // Imperial Vizier Zor'lok
    NPC_ZORLOK = 62980,
    NPC_ECHO_OF_ATTENUATION = 65173,         // heroic
    NPC_SONIC_RING = 62689,
    SPELL_ATTENUATION = 122440,              // 2 s cast, 12 s channel
    SPELL_EXHALE = 122761,                   // 2 s cast, 6 s channel, he keeps the facing

    // Blade Lord Ta'yak and the instructor who shares his Unseen Strike
    NPC_TAYAK = 62543,
    NPC_INSTRUCTOR_MALTIK = 64340,
    SPELL_UNSEEN_STRIKE_MARK = 123017,       // 5 s on one player
    SPELL_OVERWHELMING_ASSAULT = 123474,     // every 20.5 s, 45 s: the next one is 100 % stronger for each stack
    SPELL_BLADE_TEMPEST = 125310,            // heroic: 3 s cast, 6 s channel

    // Garalon
    NPC_GARALON = 62164,
    NPC_GARALON_LEG = 63053,
    SPELL_FURIOUS_SWIPE = 122735,            // 2.5 s cast, every 8 s, he keeps the facing

    // Wind Lord Mel'jarak
    NPC_MELJARAK = 62397,
    NPC_ZARTHIK_BATTLE_MENDER = 65498,
    NPC_SRATHIK_AMBER_TRAPPER = 65499,
    NPC_KORTHIK_ELITE_BLADEMASTER = 65500,
    SPELL_IMPALING_SPEAR = 122224,           // 2 s cast, 40 yd, 50 s of stun, any player can throw it
    SPELL_AMBER_PRISON_WARNING = 121881,     // 3 s on one player (25 players: two)
    SPELL_RECKLESSNESS_HEROIC = 125873,      // 30 s on him after a group has fallen

    // Amber-Shaper Un'sok
    NPC_UNSOK = 62511,
    NPC_LIVING_AMBER = 62691,
    NPC_AMBER_MONSTROSITY = 62711,
    SPELL_MASSIVE_STOMP = 122408,            // 1.5 s cast
    SPELL_AMBER_CARAPACE = 122540,           // on him while the Monstrosity lives: -99 % damage taken

    // Grand Empress Shek'zeer
    NPC_SHEKZEER = 62837,
    NPC_DISSONANCE_FIELD = 62847,
    NPC_KORTHIK_REAVER = 63591,
    NPC_SETTHIK_WINDBLADE = 64453,
    NPC_STICKY_RESIN = 63730,
    SPELL_CONSUMING_TERROR = 124849,         // 4 s cast, she keeps the facing
    SPELL_VISIONS_OF_DEMISE_MARK = 124862,   // 4 s on two players
    SPELL_ULTIMATE_CORRUPTION = 125451,      // on her in the last phase

    // On the way to Un'sok
    NPC_AMBER_RIDDEN_MUSHAN = 63568,
    NPC_AMBER_GROWTH = 64132,
};

constexpr HazardRule HAZARDS[] = {
    // It knocks back within 4 yd every second (123596), and who channels within 7 yd of it (FieldRadius) makes it burst
    // earlier: Sonic Discharge (123504), 44,739 to everybody.
    {NPC_DISSONANCE_FIELD, 9.0f},
    // Sticks to the first player within 2 yd (npc_shekzeer_sticky_resin), two seconds after it has landed at their
    // feet: 5,736 a second for 6 s and a slow. The tanks stand still for the group.
    {NPC_STICKY_RESIN, 4.5f, 0, false, ROLE_NOT_TANK},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Heroic. 125312 hits within 7 yd twice a second. He pulls everybody to him a second before the spinning starts.
    {NPC_TAYAK, SPELL_BLADE_TEMPEST, 0, 0, 9.0f},
    // 15 yd, 31,833 and a knock back. The tank holds it still.
    {NPC_AMBER_MONSTROSITY, SPELL_MASSIVE_STOMP, 0, 0, 16.5f, ROLE_NOT_TANK},
};

constexpr ConeRule CONES[] = {
    // 104 degrees in all, 40 yd, 68,831 (a bot: at most 40 % of its health). He aims at the carrier of the pheromones.
    // He rages if he hits fewer than two, so the tanks stay; his script counts tank bots as hit anyway.
    {NPC_GARALON, SPELL_FURIOUS_SWIPE, 0, 52.0f, 41.0f, 0, ROLE_NOT_TANK},
    // 104 degrees in all, 70 yd, 44,739 and 8 s of fear, aimed at a random player.
    {NPC_SHEKZEER, SPELL_CONSUMING_TERROR, 0, 52.0f, 71.0f},
};

constexpr SpreadRule SPREADS[] = {
    // It seals everybody within 2 yd of the marked player (spell_meljarak_amber_prison_warning).
    {SPELL_AMBER_PRISON_WARNING, 5.0f},
    // Then the player runs in fear and hurts everybody within 8 yd each second (spell_shekzeer_visions).
    {SPELL_VISIONS_OF_DEMISE_MARK, 11.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Wind Step (StepAway): everybody within 8 yd of a random player bleeds for 189,000 in 30 s.
    {NPC_TAYAK, 10.0f},
    // Last phase: Amber Volley (126939), 38,143 within 5 yd of a random player every two seconds.
    {NPC_UNSOK, 6.5f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Breaking a leg takes 3 % of his health and 15 % of his speed for 30 s, and blows from within 12 yd count twice.
    // Its own health is 3 % of his. A broken one cannot be attacked.
    {NPC_GARALON, 0, {NPC_GARALON_LEG}},
    // Heroic: he takes 600 % more damage.
    {NPC_MELJARAK, SPELL_RECKLESSNESS_HEROIC, {NPC_MELJARAK}},
    // The living Blademasters strike one player together, 34,415 each, every 19-29 s. The Menders heal a group by a
    // quarter. Each group shares its health.
    {NPC_MELJARAK, 0, {NPC_KORTHIK_ELITE_BLADEMASTER, NPC_ZARTHIK_BATTLE_MENDER, NPC_SRATHIK_AMBER_TRAPPER}},
    {NPC_UNSOK, SPELL_AMBER_CARAPACE, {NPC_AMBER_MONSTROSITY}},
    // No taunt works on them, and they burst within 8 yd when they die (122532, 14,453): only from afar.
    {NPC_UNSOK, 0, {NPC_LIVING_AMBER}, ROLE_RANGED_DPS},
    // Last phase: guards who are left do not matter any more.
    {NPC_SHEKZEER, SPELL_ULTIMATE_CORRUPTION, {NPC_SHEKZEER}},
    // While she is in her chrysalis: 165 s for all eight, who is left stays.
    {NPC_SHEKZEER, 0, {NPC_SETTHIK_WINDBLADE, NPC_KORTHIK_REAVER}},
    // It dies with the first of its four growths, and a growth has a quarter of its health.
    {NPC_AMBER_RIDDEN_MUSHAN, 0, {NPC_AMBER_GROWTH}},
};

constexpr ControlRule CONTROLS[] = {
    // Who holds more than he allows (HeldLimit: four with three groups alive, two with two) sees all of them freed. The
    // Trappers die last, so nobody attacks them before the Menders are dead.
    {NPC_MELJARAK, NPC_SRATHIK_AMBER_TRAPPER, SPELL_IMPALING_SPEAR, 2, NPC_ZARTHIK_BATTLE_MENDER},
};

constexpr TankSwapRule TANK_SWAPS[] = {
    // 150 % of a blow, 300 % with one stack, 450 % with two (CastGrowingBlow in heart_of_fear_dc.h). The stacks of the
    // first tank run out while the second one takes his two.
    {NPC_TAYAK, SPELL_OVERWHELMING_ASSAULT, 2},
};

// The hall of Zor'lok with its three platforms (OratiumCenter, OratiumRadius).
Position const ORATIUM = {-2275.27f, 258.48f, 406.38f, 0.0f};
constexpr float ORATIUM_RADIUS = 95.0f;
// Below this height the pheromones silence and hurt while he is on a platform (FloorZ).
constexpr float PHEROMONES_Z = 408.5f;

// All rings of an Attenuation fly along 16 lines (SonicStorm), 5.5 yd a second.
constexpr float RING_LINES_APART = float(M_PI) / 8.0f;
constexpr float RING_SCAN = 40.0f;
// In the middle between two lines a ring (122336, 2 yd) does not reach this far out. The platforms are 20 yd wide to
// each side of him.
constexpr float RING_GAP_NEAR = 15.0f;
constexpr float RING_GAP_FAR = 19.0f;

// Unseen Strike: bots within 40 yd of the marked player count as sharers (ShareOut).
constexpr float STRIKE_SHARE_RANGE = 36.0f;
constexpr float STRIKE_SHARE_SPOT = 30.0f;

Position GetSpotAround(Unit* centre, float angle, float distance, float z)
{
    return Position(centre->GetPositionX() + std::cos(angle) * distance,
                    centre->GetPositionY() + std::sin(angle) * distance, z);
}

// Exhale: twelve blows, at 3-4 stacks of Inhale 10,500 to 16,200 each, all on the first player between him and the
// chosen one. The tanks stand in the way, first the one who does not have him.
SpecialSpot FindExhaleSpot(Player* bot, Creature* zorlok)
{
    float const distance = zorlok->GetVictim() == bot ? 4.0f : 3.0f;
    Position spot = GetSpotAround(zorlok, zorlok->GetOrientation(), distance, bot->GetPositionZ());
    return FindGround(bot, spot) ? SpecialSpot{true, spot} : SpecialSpot();
}

// Attenuation: every second four rings fly out at right angles, the next four turned by the space of one line. Who
// stands next to the caster is hit six times (a bot: 15 % of its health each), in the middle between two lines nobody.
SpecialSpot FindRingGap(Player* bot, Creature* caster)
{
    // The one who has him stays: he sings when nobody is in his reach (Song of the Empress).
    if (caster->GetVictim() == bot || bot->GetExactDist2d(caster) > RING_SCAN)
        return {};

    for (Creature* ring : GetLiving(bot, NPC_SONIC_RING, RING_SCAN))
    {
        // A ring of the other caster flies past him.
        float const line = ring->GetOrientation();
        if (std::cos(caster->GetAngle(ring) - line) < 0.995f)
            continue;

        float const side = Position::NormalizeOrientation(caster->GetAngle(bot) - line);
        float const nearest = line + (std::floor(side / RING_LINES_APART) + 0.5f) * RING_LINES_APART;
        float const distance = std::clamp(bot->GetExactDist2d(caster), RING_GAP_NEAR, RING_GAP_FAR);
        for (float const gap : {0.0f, 1.0f, -1.0f, 2.0f, -2.0f})
        {
            Position spot = GetSpotAround(caster, nearest + gap * RING_LINES_APART, distance, bot->GetPositionZ());
            if (FindGround(bot, spot) && caster->GetExactDist2d(&spot) > RING_GAP_NEAR - 1.0f &&
                (bot->GetPositionZ() < PHEROMONES_Z || spot.GetPositionZ() > PHEROMONES_Z))
                return {true, spot};
        }

        return {};
    }

    return {};
}

SpecialSpot FindZorlokSpot(Player* bot)
{
    Creature* zorlok = FindEngagedBoss(bot, NPC_ZORLOK);
    if (!zorlok)
        return {};

    if (IsCasting(zorlok, SPELL_EXHALE))
        return GetRole(bot) == ROLE_TANK ? FindExhaleSpot(bot, zorlok) : SpecialSpot();

    if (HasSpellAura(zorlok, SPELL_ATTENUATION))
        return FindRingGap(bot, zorlok);

    Creature* echo = bot->GetMap()->IsHeroic()
                         ? FindEngagedBoss(bot, NPC_ECHO_OF_ATTENUATION, 0, SPELL_ATTENUATION)
                         : nullptr;
    return echo ? FindRingGap(bot, echo) : SpecialSpot();
}

// Unseen Strike (122994): 688,306 shared by everybody in front of him, five seconds after the mark. He strikes from
// 3 yd beside the marked player, on the side where he was. The script counts the other bots near the player as if they
// stood there, but no tanks.
SpecialSpot FindUnseenStrikeSpot(Player* bot)
{
    Player* marked = HasSpellAura(bot, SPELL_UNSEEN_STRIKE_MARK) ? bot : nullptr;
    if (!marked)
        for (Player* member : GetOtherMembers(bot))
            if (HasSpellAura(member, SPELL_UNSEEN_STRIKE_MARK))
            {
                marked = member;
                break;
            }

    if (!marked)
        return {};

    // The others come to the player.
    if (marked == bot)
        return {true, bot->GetPosition(), false, true};

    if (GetRole(bot) != ROLE_TANK)
    {
        if (bot->GetExactDist2d(marked) < STRIKE_SHARE_RANGE)
            return {};

        Position spot = GetSpotAround(marked, marked->GetAngle(bot), STRIKE_SHARE_SPOT, bot->GetPositionZ());
        return FindGround(bot, spot) ? SpecialSpot{true, spot} : SpecialSpot();
    }

    Creature* striker = FindEngagedBoss(bot, NPC_TAYAK);
    if (!striker)
        striker = FindEngagedBoss(bot, NPC_INSTRUCTOR_MALTIK);
    if (!striker)
        return {};

    // Behind the player, seen from him: in his cone wherever he appears.
    Position spot = GetSpotAround(marked, striker->GetAngle(marked), 2.0f, marked->GetPositionZ());
    return {true, FindGround(bot, spot) ? spot : marked->GetPosition()};
}

SpecialSpot FindHeartOfFearSpot(Player* bot, SpecialSpot const& /*last*/)
{
    if (!bot->IsInCombat())
        return {};

    return bot->GetExactDist2d(&ORATIUM) < ORATIUM_RADIUS ? FindZorlokSpot(bot) : FindUnseenStrikeSpot(bot);
}
}  // namespace

DungeonRules const RULES_HEART_OF_FEAR = {
    .mapId = 1009,
    .strategy = "mop-hof",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSwaps = TANK_SWAPS,
    .controls = CONTROLS,
    .specialSpot = &FindHeartOfFearSpot,
};
}  // namespace MopDungeonBots
