/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <cmath>
#include <vector>

#include "Creature.h"
#include "MopCommonShared.h"
#include "ObjectAccessor.h"
#include "Player.h"

// The Emerald Nightmare (map 1520), scripts in src/server/scripts/DC/BrokenIsles/EmeraldNightmare. Radii: the scripts,
// plus 1.5 yd for the combat reach of the player. The scripts take at most a fixed part of a bot's health with each
// hit: the percentages here. Players of flesh and blood have no such limit.
//
// The ground effects of this raid are marks (12999) that carry the look of a spell. The scripts measure the distance
// by themselves, so AvoidAoeAction sees none of them.
//
// Left to the scripts on purpose:
// - Change of the tanks: they turn the boss to another tank after Overwhelm (Ursoc), Eye of Fate (Il'gynoth), Spear of
//   Nightmares (Cenarius), Darkening Soul and Blackened (Xavius). Only Elerethe's talons have a row here.
// - Ursoc's charge goes through the raid once for every player, and his roar is shared by all within 25 yd (at most
//   35 % for a bot): both want the raid together.
// - The Dragons of Nightmare: marks end at six stacks on a bot, so nobody has to change sides. A Nightmare Bloom hurts
//   more people if nobody stands in it, so nothing keeps bots away from one.
// - Il'gynoth: the way into the heart and out of it. Elerethe: the storm, the ways between the platforms.
// - Cenarius: Creeping Nightmares stop at 25 stacks on a bot, 1 % of its health every two seconds. The breath of the
//   drake (1 % a second) and Scorned Touch (8 % for neighbours) cost little.
// - Xavius: a bot never gets more than 60 Corruption and never goes mad; blades, eruptions, fire and shadows take 10 %
//   at most. Tainted Discharge shrinks with every player who stands in it. The Corruption Meteor is shared by all
//   within 16 yd (172,100 on normal, at most 35 % of a bot): the more stand there, the better, and most do anyway.
namespace MopDungeonBots
{
namespace
{
enum EmeraldNightmareIds : uint32
{
    // The mark of the scripts (World Invisible Trigger); its aura tells what it is
    NPC_EN_MARK = 12999,

    // Nythendra
    NPC_NYTHENDRA = 102672,
    NPC_CORRUPTED_VERMIN = 102998,
    NPC_CORRUPTED_VERMIN_DECAY = 111005,
    SPELL_INFESTED_GROUND = 203044,
    SPELL_ROT = 203096,                  // 9 s
    SPELL_INFESTED_BREATH = 202977,      // draws breath, then five hits
    SPELL_SWELL = 203647,

    // Ursoc
    SPELL_IMAGE_MIASMA = 197960,

    // Elerethe Renferal, and the Nightmother before her
    NPC_ELERETHE_RENFERAL = 106087,
    NPC_VENOMOUS_SPIDERLING = 107459,
    NPC_NIGHTMOTHER = 111980,
    SPELL_NECROTIC_VENOM_MARK = 215449,  // 10 s
    SPELL_NECROTIC_VENOM_DOT = 215460,   // 6 s
    SPELL_VENOMOUS_POOL = 213123,
    SPELL_TWISTING_MARK = 210863,        // 10 s
    SPELL_TWISTING_LOOK = 210792,
    SPELL_RAKING_TALONS = 215582,

    // Il'gynoth
    NPC_ILGYNOTH = 105393,               // the heart
    NPC_DOMINATOR_TENTACLE = 105304,
    NPC_DEATHGLARE_TENTACLE = 105322,
    NPC_CORRUPTOR_TENTACLE = 105383,
    NPC_NIGHTMARE_HORROR = 105591,
    NPC_NIGHTMARE_ICHOR = 105721,
    SPELL_CURSED_BLOOD = 215128,         // 8 s
    SPELL_GROUND_SLAM = 208689,          // 2 s cast
    SPELL_NIGHTMARE_CORRUPTION = 208931,

    // Dragons of Nightmare
    NPC_YSONDRE = 102679,
    NPC_TAERAR = 102681,
    NPC_LETHON = 102682,
    NPC_EMERISS = 102683,
    NPC_DREAD_HORROR = 103044,
    NPC_DEFILED_SPIRIT = 103080,
    NPC_MUSHROOM_SMALL = 103095,
    NPC_MUSHROOM_MEDIUM = 103096,
    NPC_MUSHROOM_BIG = 103097,
    NPC_SPIRIT_SHADE = 103100,
    NPC_SHADE_OF_TAERAR = 103145,
    NPC_ESSENCE_OF_CORRUPTION = 103691,
    SPELL_CORRUPTED_BREATH = 203028,     // 2 s until it hits
    SPELL_SHADE_BREATH = 204767,
    SPELL_SEEPING_FOG = 205337,
    SPELL_VOLATILE_INFECTION = 203787,   // 90 s

    // Cenarius
    NPC_CENARIUS = 104636,
    NPC_NIGHTMARE_ANCIENT = 105468,
    NPC_ROTTEN_DRAKE = 105494,
    NPC_TWISTED_SISTER = 105495,
    NPC_NIGHTMARE_BRAMBLES = 106167,
    NPC_CORRUPTED_WISP = 106304,
    NPC_ENTANGLING_ROOTS = 108040,
    SPELL_BRAMBLES = 210311,

    // Xavius
    NPC_XAVIUS = 103769,
    NPC_LURKING_TERROR = 103694,
    NPC_CORRUPTION_HORROR = 103695,
    NPC_NIGHTMARE_TENTACLE = 104592,
    NPC_INCONCEIVABLE_HORROR = 105611,

    // A dark zone on the ground, used for several things (FindEmeraldNightmareSpot)
    SPELL_DARK_ZONE = 64469,
};

constexpr HazardRule HAZARDS[] = {
    // Nythendra: 3 % a second within 5 yd, for three minutes. Rot leaves one every three seconds under its carriers.
    {NPC_EN_MARK, 6.5f, SPELL_INFESTED_GROUND},
    // Swollen vermin burst three times, 6 % each, within 8 yd (10 yd for those of the Decays).
    {NPC_CORRUPTED_VERMIN, 10.0f, SPELL_SWELL},
    {NPC_CORRUPTED_VERMIN_DECAY, 11.5f, SPELL_SWELL},
    // Heroic Ursoc: 2 % a second within 20 yd for ten minutes, where an image was; the image itself scares people.
    {NPC_EN_MARK, 21.5f, SPELL_IMAGE_MIASMA},
    // Elerethe: the pools last 90 s, 3 % a second within 5 yd. A tornado stands for 30 s and throws people off.
    {NPC_EN_MARK, 6.5f, SPELL_VENOMOUS_POOL},
    {NPC_EN_MARK, 8.0f, SPELL_TWISTING_LOOK},
    // Il'gynoth: the pools that Ichors and Dominators leave, 3.5 yd.
    {NPC_EN_MARK, 5.0f, SPELL_NIGHTMARE_CORRUPTION},
    // Dragons, and Rothos before them: whoever stands in the fog falls asleep, 5 yd.
    {NPC_EN_MARK, 7.0f, SPELL_SEEPING_FOG},
    // Roots people beside it, and after six seconds takes 15 % within 10 yd.
    {NPC_DEFILED_SPIRIT, 11.5f},
    // Heroic: mushrooms burst after three seconds, 12 % within 4, 7 and 10 yd.
    {NPC_MUSHROOM_SMALL, 5.5f},
    {NPC_MUSHROOM_MEDIUM, 8.5f},
    {NPC_MUSHROOM_BIG, 11.5f},
    // Cenarius: thorns that hold people for six seconds, 2.5 yd, and the swarm that sows them. It is slow.
    {NPC_EN_MARK, 4.0f, SPELL_BRAMBLES},
    {NPC_NIGHTMARE_BRAMBLES, 6.0f},
};

constexpr ConeRule CONES[] = {
    // 70 degrees, 75 yd, five hits of 8 %, at a random player: the tank can stand in it as well.
    {NPC_NYTHENDRA, SPELL_INFESTED_BREATH, 0, 35.0f, 75.0f},
    // 3.5 yd to each side, 40 yd, at a random player: 30 % and a push.
    {NPC_DOMINATOR_TENTACLE, SPELL_GROUND_SLAM, 0, 18.0f, 41.5f, 0, ROLE_NOT_TANK},
    // Eye of Fate has no cast: a beam through the one it fights, 25 % for whoever stands within 2.5 yd of the line.
    {NPC_NIGHTMARE_HORROR, 0, 0, 12.0f, 41.5f, 0, ROLE_ALL, true},
    // 40 degrees, 45 yd: 20 %, for the tank 45 %.
    {NPC_YSONDRE, SPELL_CORRUPTED_BREATH, 0, 20.0f, 46.5f, 0, ROLE_NOT_TANK},
    {NPC_TAERAR, SPELL_CORRUPTED_BREATH, 0, 20.0f, 46.5f, 0, ROLE_NOT_TANK},
    {NPC_LETHON, SPELL_CORRUPTED_BREATH, 0, 20.0f, 46.5f, 0, ROLE_NOT_TANK},
    {NPC_EMERISS, SPELL_CORRUPTED_BREATH, 0, 20.0f, 46.5f, 0, ROLE_NOT_TANK},
    {NPC_SHADE_OF_TAERAR, SPELL_SHADE_BREATH, 0, 20.0f, 46.5f, 0, ROLE_NOT_TANK},
};

constexpr SpreadRule SPREADS[] = {
    // Nythendra: 5 % every three seconds for everybody within 8 yd, and the ground under the carrier.
    {SPELL_ROT, 9.5f},
    // Elerethe: after the mark a pool every second for six seconds, and 3 % for neighbours. The other mark turns into
    // a tornado.
    {SPELL_NECROTIC_VENOM_MARK, 12.0f},
    {SPELL_NECROTIC_VENOM_DOT, 12.0f},
    {SPELL_TWISTING_MARK, 12.0f},
    // Il'gynoth: bursts within 11 yd.
    {SPELL_CURSED_BLOOD, 12.5f},
    // Dragons: 3 % every three seconds within 10 yd, for 90 s, and there are several carriers.
    {SPELL_VOLATILE_INFECTION, 11.5f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    {NPC_ELERETHE_RENFERAL, 0, {NPC_VENOMOUS_SPIDERLING}},
    // Il'gynoth: twenty bursts of dead Ichors open the way to the heart. The small tentacles shoot at everybody, the
    // Horror and the Dominators need tanks. The heart itself can only be hit while the raid is inside.
    {0, 0, {NPC_NIGHTMARE_ICHOR, NPC_DEATHGLARE_TENTACLE, NPC_CORRUPTOR_TENTACLE, NPC_NIGHTMARE_HORROR}},
    {0, 0, {NPC_DOMINATOR_TENTACLE}},
    {0, 0, {NPC_ILGYNOTH}, ROLE_TANK | ROLE_DPS},
    // Dragons: a Spirit Shade that gets to a dragon heals it, all four share their health.
    {NPC_YSONDRE, 0, {NPC_SPIRIT_SHADE, NPC_ESSENCE_OF_CORRUPTION, NPC_SHADE_OF_TAERAR, NPC_DREAD_HORROR}},
    // Cenarius, second phase: the roots drain Malfurion, and with his death the fight is lost.
    {NPC_CENARIUS, 0, {NPC_ENTANGLING_ROOTS}},
    // Three seeds every 75 s. The sister heals the others; the wisps die quickly and burst at one player after another.
    {NPC_CENARIUS, 0, {NPC_CORRUPTED_WISP, NPC_TWISTED_SISTER, NPC_ROTTEN_DRAKE, NPC_NIGHTMARE_ANCIENT}},
    // Xavius: six Inconceivable Horrors drift to him from 50 yd away; each that arrives hurts everybody every second.
    // The tentacles shoot until they are dead, a terror infects whoever it touches.
    {NPC_XAVIUS, 0, {NPC_INCONCEIVABLE_HORROR, NPC_NIGHTMARE_TENTACLE, NPC_LURKING_TERROR, NPC_CORRUPTION_HORROR}},
};

constexpr TankSwapRule TANK_SWAPS[] = {
    // Two blows, 2.1 s apart; the first one doubles the second. The script does not turn her.
    {NPC_ELERETHE_RENFERAL, SPELL_RAKING_TALONS, 1},
};

constexpr IgnoreRule IGNORES[] = {
    // Passive adds have no victim, and that lures tanks away from the boss.
    {NPC_NIGHTMARE_ICHOR, 0, ROLE_TANK},
    {NPC_DEATHGLARE_TENTACLE, 0, ROLE_TANK},
    {NPC_CORRUPTOR_TENTACLE, 0, ROLE_TANK},
    {NPC_SPIRIT_SHADE, 0, ROLE_TANK},
    {NPC_CORRUPTED_WISP, 0, ROLE_TANK},
    {NPC_ENTANGLING_ROOTS, 0, ROLE_TANK},
    {NPC_INCONCEIVABLE_HORROR, 0, ROLE_TANK},
    {NPC_NIGHTMARE_TENTACLE, 0, ROLE_TANK},
    {NPC_LURKING_TERROR, 0, ROLE_TANK},
};

constexpr TankSplitRule TANK_SPLITS[] = {
    // The two Dominators are 56 yd apart and do not move. One without a tank in reach roars at the whole raid.
    {{NPC_DOMINATOR_TENTACLE, NPC_NIGHTMARE_HORROR}, true},
    // Two dragons at a time. A tank with both of them would take both breaths, and turn them over the raid.
    {{NPC_YSONDRE, NPC_TAERAR, NPC_LETHON, NPC_EMERISS}, true},
    {{NPC_CENARIUS, NPC_NIGHTMARE_ANCIENT, NPC_ROTTEN_DRAKE, NPC_TWISTED_SISTER}},
    {{NPC_XAVIUS, NPC_CORRUPTION_HORROR}},
};

// Dark zones: the same picture stands for different things, so a hazard row would also send bots away from the
// harmless ones, and in the fight with Xavius away from the player with the meteor.

// Cenarius: under every Spear, 9 yd for 90 s, 4 % a second. Tank and boss have to leave it.
constexpr float NIGHTMARES_RADIUS = 10.5f;
// Elerethe and the Nightmother jump there after three or four seconds: 25 % in the middle, much less from 15 yd on.
constexpr float AMBUSH_RADIUS = 15.5f;
// Twice the wider radius and a little more, so that the way out does not end in the next one.
constexpr float ZONE_SCAN = 34.0f;
constexpr float ZONE_ENTER_MARGIN = 0.3f;
constexpr float ZONE_EXIT_MARGIN = 1.5f;
constexpr float CASTER_REACH = 28.0f;
constexpr uint32 STEP_ANGLES = 12;

bool IsFree(Position const& spot, std::vector<Position> const& zones, float radius)
{
    return std::none_of(zones.begin(), zones.end(), [&spot, radius](Position const& zone)
    {
        return spot.GetExactDist2d(&zone) < radius;
    });
}

// 0: dark zones mean nothing in this fight.
float GetZoneRadius(Player* bot)
{
    for (Creature* boss : GetLiving(bot, {NPC_CENARIUS, NPC_ELERETHE_RENFERAL, NPC_NIGHTMOTHER}, 100.0f))
        if (boss->IsInCombat())
            return boss->GetEntry() == NPC_CENARIUS ? NIGHTMARES_RADIUS : AMBUSH_RADIUS;

    return 0.0f;
}

SpecialSpot FindEmeraldNightmareSpot(Player* bot, SpecialSpot const& last)
{
    if (!bot->IsInCombat())
        return {};

    std::vector<Position> zones;
    for (Creature* mark : GetLiving(bot, NPC_EN_MARK, ZONE_SCAN))
        if (HasSpellAura(mark, SPELL_DARK_ZONE))
            zones.push_back(mark->GetPosition());

    float const radius = zones.empty() ? 0.0f : GetZoneRadius(bot);
    if (radius <= 0.0f)
        return {};

    // The step under way goes on to its end, or the bot would stop at the edge.
    if (last.active && bot->isMoving() && bot->GetExactDist2d(&last.spot) < ZONE_SCAN &&
        bot->GetExactDist2d(&last.spot) > 0.8f && IsFree(last.spot, zones, radius + ZONE_ENTER_MARGIN))
        return last;

    if (IsFree(*bot, zones, radius + ZONE_ENTER_MARGIN))
        return {};

    Unit* target = ObjectAccessor::GetUnit(*bot, bot->GetTarget());
    // A tank takes the boss along, so any place is good for him.
    bool const isBound = target && bot->IsValidAttackTarget(target) && !(GetRole(bot) & ROLE_TANK);
    float const reach = !isBound ? 0.0f
        : (GetRole(bot) & ROLE_RANGED) ? CASTER_REACH + target->GetCombatReach() : bot->GetMeleeRange(target);

    // First the places from which the bot still reaches its target, then all others.
    for (bool const inReach : {true, false})
    {
        if (inReach && !isBound)
            continue;

        GroundLooks looks(bot);
        for (float const distance : {4.0f, 8.0f, 12.0f, 17.0f})
            for (uint32 i = 0; i < STEP_ANGLES; ++i)
            {
                float const angle = bot->GetOrientation() + 2.0f * float(M_PI) * float(i) / float(STEP_ANGLES);
                Position spot(bot->GetPositionX() + std::cos(angle) * distance,
                              bot->GetPositionY() + std::sin(angle) * distance, bot->GetPositionZ());
                if ((isBound && target->GetExactDist2d(&spot) <= reach) != inReach ||
                    !IsFree(spot, zones, radius + ZONE_EXIT_MARGIN))
                    continue;

                if (looks.Find(spot) && IsFree(spot, zones, radius + ZONE_ENTER_MARGIN))
                    return {true, spot};
            }
    }

    return {};
}
}  // namespace

DungeonRules const RULES_LEGION_EMERALD_NIGHTMARE = {
    .mapId = 1520,
    .strategy = "legion-en",
    .hazards = HAZARDS,
    .cones = CONES,
    .spreads = SPREADS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSwaps = TANK_SWAPS,
    .ignores = IGNORES,
    .tankSplits = TANK_SPLITS,
    .specialSpot = &FindEmeraldNightmareSpot,
};
}  // namespace MopDungeonBots
