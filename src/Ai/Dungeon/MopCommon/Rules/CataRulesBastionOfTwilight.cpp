/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <cmath>
#include <list>
#include <vector>

#include "Creature.h"
#include "InstanceScript.h"
#include "MopCommonShared.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Playerbots.h"

// The Bastion of Twilight (map 671). Scripts in src/server/scripts/DC/BastionOfTwilight. Percentages are of a bot of
// level 190 with 140,000 health.
//
// Left to the generic AI or to the scripts on purpose:
// - Halfus: a raid of bots alone does not free the dragons itself, the script does it one after the other. Shadow Nova
//   (18 % for everybody every 8 s), Scorching Breath and the three stuns of the Furious Roar cannot be avoided.
// - Theralion: Dazzling Destruction and what waits in the Twilight Realm. The script brings bots back out of the realm.
// - Ascendant Council: Quake (46 %). The cyclones that protect from it throw people about, which costs more. Eruption,
//   Lightning Rod and Lightning Blast hit one or two for less than half their health. Gravity Crush (91 % in 6.5 s for
//   one random player) is for the healers.
// - Cho'gall: Conversion can be dispelled, Depravity interrupted. The corruption of the second phase has no way out.
namespace MopDungeonBots
{
namespace
{
enum BastionOfTwilightIds : uint32
{
    DATA_BOT_THERALION_AND_VALIONA = 1,         // GetBossState of the instance script
    DATA_BOT_CHOGALL = 3,

    // Shared: bombs, blood pools and other things without a body
    NPC_BOT_STALKER = 42098,

    // Halfus Wyrmbreaker
    NPC_BOT_HALFUS = 44600,
    NPC_BOT_PROTO_BEHEMOTH = 44687,
    NPC_BOT_SLATE_DRAGON = 44829,
    NPC_BOT_NETHER_SCION = 44828,
    NPC_BOT_STORM_RIDER = 44826,
    NPC_BOT_TIME_WARDEN = 44653,
    NPC_BOT_EMERALD_WHELP = 44641,

    // Theralion and Valiona
    NPC_BOT_VALIONA = 45992,
    NPC_BOT_THERALION = 45993,
    NPC_BOT_BREATH_DUMMY = 46147,
    NPC_BOT_FABULOUS_FLAMES = 46448,
    SPELL_BOT_TWILIGHT_FLAMES = 86194,
    SPELL_BOT_FABULOUS_FLAMES = 86506,
    SPELL_BOT_DEVOURING_FLAMES = 86840,
    SPELL_BOT_BLACKOUT = 86788,
    SPELL_BOT_ENGULFING_MAGIC = 86622,

    // Ascendant Council
    NPC_BOT_IGNACIOUS = 43686,
    NPC_BOT_FELUDIUS = 43687,
    NPC_BOT_ARION = 43688,
    NPC_BOT_TERRASTRA = 43689,
    NPC_BOT_GRAVITY_WELL = 44824,
    NPC_BOT_LAVA_SEED = 45420,
    SPELL_BOT_GLACIATE = 82746,
    SPELL_BOT_FLAME_TORRENT = 82777,
    SPELL_BOT_AEGIS_OF_FLAME = 82631,
    SPELL_BOT_THUNDERSHOCK = 83067,

    // Cho'gall
    NPC_BOT_CHOGALL = 43324,
    NPC_BOT_CHOGALL_IN_THE_HALL = 46965,
    NPC_BOT_CORRUPTING_ADHERENT = 43622,
    NPC_BOT_BLOOD_OF_THE_OLD_GOD = 43707,
    NPC_BOT_DARKENED_CREATION = 44045,
    SPELL_BOT_FESTERING_BLOOD = 82914,
    SPELL_BOT_CHOS_BLAST = 82518
};

constexpr uint32 PHASEMASK_BOT_TWILIGHT_REALM = 32;

constexpr HazardRule HAZARDS[] = {
    // Valiona, three times at the end of her flight: what she flew over burns for 7 s, 66 % a second within 8 yd.
    {NPC_BOT_BREATH_DUMMY, 10.0f, SPELL_BOT_TWILIGHT_FLAMES},
    // Theralion, for 45 s: 9 % a second within 12 yd.
    {NPC_BOT_FABULOUS_FLAMES, 13.5f, SPELL_BOT_FABULOUS_FLAMES},
    // Feludius, 1.5 s before a Water Bomb lands: 7 % within 6 yd, but whoever gets wet is frozen by the next Glaciate
    // for 10 s (18 % every 2 s), and nothing in this port dries him.
    {NPC_BOT_STALKER, 7.5f},
    // Elementium Monstrosity, 2 s before a Lava Seed bursts: 36 % within 4 yd, and there are many of them.
    {NPC_BOT_LAVA_SEED, 5.5f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Feludius, 15 s after the pull and then every 30 s, 3 s cast: 143 % beside him, 10 % less for each yard. From 10
    // yd past his and the bot's own reach on it is 7 %.
    {NPC_BOT_FELUDIUS, SPELL_BOT_GLACIATE, 0, 0, 15.0f},
};

constexpr ConeRule CONES[] = {
    // Valiona, 25 s after she landed and every 41 s: 46 % a second for 5 s, 24 degrees through the whole room.
    {NPC_BOT_VALIONA, SPELL_BOT_DEVOURING_FLAMES, 0, 16.0f, 100.0f},
    // Ignacious at his tank: 31 % a second for 3 s, 24 degrees and 18 yd.
    {NPC_BOT_IGNACIOUS, SPELL_BOT_FLAME_TORRENT, 0, 20.0f, 20.0f, 0, ROLE_NOT_TANK},
};

constexpr SafeZoneRule SAFE_ZONES[] = {
    // Arion, 66 s into the second phase and every minute, 3 s cast: 57 % for everybody who does not carry the Grounded
    // that a Gravity Well gives within 10 yd.
    {NPC_BOT_ARION, SPELL_BOT_THUNDERSHOCK, 0, NPC_BOT_GRAVITY_WELL, 8.0f, 9.0f, ROLE_ALL, 5.0f},
};

constexpr SpreadRule SPREADS[] = {
    // Theralion, 20 s on up to two people: all that they deal or heal hits everybody beside them as well.
    {SPELL_BOT_ENGULFING_MAGIC, 12.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // The fireballs of the Proto-Behemoth, 17 % within 4 yd every few seconds.
    {NPC_BOT_HALFUS, 6.0f},
    // Theralion from the air for 80 s, every 2.4 s: 18 % within 8 yd. Five in a heap would take 3.7 % a second.
    {NPC_BOT_VALIONA, 9.5f},
    // Each living Adherent every 6 s: 26 % and 10 of 100 corruption within 8 yd.
    {NPC_BOT_CHOGALL, 9.5f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Each dead dragon makes Halfus take twice the damage again, and the next one comes only when this one is dead.
    {NPC_BOT_HALFUS,
     0,
     {NPC_BOT_SLATE_DRAGON, NPC_BOT_NETHER_SCION, NPC_BOT_STORM_RIDER, NPC_BOT_TIME_WARDEN}},
    {NPC_BOT_HALFUS, 0, {NPC_BOT_EMERALD_WHELP}},
    // Rising Flames: 12 % for everybody every 2 s, up to 20 s, until the shield of 500,000 is gone and he can be
    // interrupted.
    {NPC_BOT_IGNACIOUS, SPELL_BOT_AEGIS_OF_FLAME, {NPC_BOT_IGNACIOUS}},
    // Cho'gall. The Creations (four every 30 s) and the Adherents fill up the corruption of the raid; at 100 a player
    // is lost.
    {NPC_BOT_CHOGALL,
     0,
     {NPC_BOT_DARKENED_CREATION, NPC_BOT_CORRUPTING_ADHERENT, NPC_BOT_BLOOD_OF_THE_OLD_GOD}},
};

constexpr TankSwapRule TANK_SWAPS[] = {
    // Every 47 s for 60 s: 21 % more damage from each stack.
    {NPC_BOT_CHOGALL, SPELL_BOT_CHOS_BLAST, 2},
};

constexpr IgnoreRule IGNORES[] = {
    // It breathes from a balcony that nobody can reach, and leaves with Halfus.
    {NPC_BOT_PROTO_BEHEMOTH},
    // Only a figure in the scene before Theralion and Valiona.
    {NPC_BOT_CHOGALL_IN_THE_HALL},
    // The one that is in the air, 25 yd up. They share their health, so nothing is lost.
    {NPC_BOT_VALIONA, 0, ROLE_ALL, false, 12.0f},
    {NPC_BOT_THERALION, 0, ROLE_ALL, false, 12.0f},
};

constexpr TankSplitRule TANK_SPLITS[] = {
    // Two at a time, and each of them hits like a raid boss.
    {{NPC_BOT_IGNACIOUS, NPC_BOT_FELUDIUS, NPC_BOT_ARION, NPC_BOT_TERRASTRA}},
};

constexpr KeepAuraRule KEEP_AURAS[] = {
    // Valiona. 154 % when it ends, divided among all within 8 yd: with six it is 26 % for each.
    {SPELL_BOT_BLACKOUT, 7.0f, 6},
};

// Circles on the floor that no row can describe

struct BastionCircle
{
    Position Centre;
    float Radius;
};

// The bot leaves this far before the edge, and goes this far past it.
constexpr float BASTION_STEP_ENTER_MARGIN = 0.3f;
constexpr float BASTION_STEP_EXIT_MARGIN = 1.0f;
constexpr float BASTION_STEP_CASTER_REACH = 28.0f;
constexpr float BASTION_STEP_LONGEST = 28.0f;
constexpr uint32 BASTION_STEP_ANGLES = 12;

bool IsOutsideBastionCircles(Position const& spot, std::vector<BastionCircle> const& circles, float margin)
{
    return std::none_of(circles.begin(), circles.end(), [&spot, margin](BastionCircle const& circle)
    {
        return spot.GetExactDist2d(&circle.Centre) < circle.Radius + margin;
    });
}

// The nearest place outside of all circles, if there is one in reach of the target.
SpecialSpot FindBastionStepAside(Player* bot, std::vector<BastionCircle> const& circles, SpecialSpot const& last)
{
    // The step under way goes on to its end, or the bot would stop at the edge.
    if (last.active && !last.hold && bot->isMoving() && bot->GetExactDist2d(&last.spot) < BASTION_STEP_LONGEST &&
        bot->GetExactDist2d(&last.spot) > 0.8f &&
        IsOutsideBastionCircles(last.spot, circles, BASTION_STEP_ENTER_MARGIN))
        return last;

    if (IsOutsideBastionCircles(*bot, circles, BASTION_STEP_ENTER_MARGIN))
        return {};

    Unit* target = ObjectAccessor::GetUnit(*bot, bot->GetTarget());
    float reach = 0.0f;
    if (target && bot->IsValidAttackTarget(target))
        reach = (GetRole(bot) & ROLE_RANGED) ? BASTION_STEP_CASTER_REACH + target->GetCombatReach()
                                             : bot->GetMeleeRange(target);

    for (bool const inReach : {true, false})
    {
        if (inReach && reach <= 0.0f)
            continue;

        GroundLooks looks(bot);
        for (float const distance : {3.0f, 5.0f, 7.0f, 9.0f, 12.0f, 16.0f, 20.0f, 26.0f})
            for (uint32 i = 0; i < BASTION_STEP_ANGLES; ++i)
            {
                float const angle = bot->GetOrientation() + 2.0f * float(M_PI) * float(i) / float(BASTION_STEP_ANGLES);
                Position spot(bot->GetPositionX() + std::cos(angle) * distance,
                              bot->GetPositionY() + std::sin(angle) * distance, bot->GetPositionZ());
                // The second round takes only the places that the first one left out.
                bool const isInReach = reach > 0.0f && target->GetExactDist2d(&spot) <= reach;
                if (isInReach != inReach || !IsOutsideBastionCircles(spot, circles, BASTION_STEP_EXIT_MARGIN))
                    continue;

                if (looks.Find(spot) && IsOutsideBastionCircles(spot, circles, BASTION_STEP_ENTER_MARGIN))
                    return {true, spot};
            }
    }

    return {};
}

SpecialSpot StayInPlace(Player* bot)
{
    return {true, bot->GetPosition(), false, true};
}

// Theralion and Valiona

constexpr float TWINS_SCAN = 160.0f;
constexpr float TWINS_AIRBORNE = 12.0f;
constexpr float TWINS_FLAMES_SCAN = 60.0f;

// DeepBreathLanes of the script: she flies along y, and what lies up to 7 yd beside the middle burns 8 yd round itself.
constexpr float BREATH_LANES_X[] = {-724.8f, -758.3f, -740.7f};
constexpr float BREATH_HALF_WIDTH = 17.0f;
constexpr float BREATH_EXIT_MARGIN = 1.5f;
// Only at the start of a lane, where she waits for 3.8 s, and on it she is at this height.
constexpr float BREATH_MIN_Z = 848.5f;
constexpr float BREATH_MAX_Z = 853.0f;
constexpr float BREATH_LANE_REACH = 3.0f;

float const* FindBreathLane(Creature* valiona)
{
    if (valiona->GetPositionZ() < BREATH_MIN_Z || valiona->GetPositionZ() > BREATH_MAX_Z)
        return nullptr;

    for (float const& lane : BREATH_LANES_X)
        if (std::abs(valiona->GetPositionX() - lane) < BREATH_LANE_REACH)
            return &lane;

    return nullptr;
}

// Out of the lane to the nearer side while she waits at its start: the whole lane costs 66 % a second.
SpecialSpot FindBreathSpot(Player* bot, float lane)
{
    float const offset = bot->GetPositionX() - lane;
    if (std::abs(offset) < BREATH_HALF_WIDTH)
    {
        float const nearSide = offset < 0.0f ? -1.0f : 1.0f;
        for (float const side : {nearSide, -nearSide})
        {
            Position spot(lane + side * (BREATH_HALF_WIDTH + BREATH_EXIT_MARGIN), bot->GetPositionY(),
                          bot->GetPositionZ());
            if (FindGround(bot, spot) && std::abs(spot.GetPositionX() - lane) >= BREATH_HALF_WIDTH)
                return {true, spot};
        }

        return {};
    }

    // Melee would walk back to a dragon that still stands in the lane.
    if (GetRole(bot) & ROLE_RANGED)
        return {};

    Unit* target = ObjectAccessor::GetUnit(*bot, bot->GetTarget());
    if (target && std::abs(target->GetPositionX() - lane) < BREATH_HALF_WIDTH)
        return StayInPlace(bot);

    return {};
}

constexpr float BLACKOUT_GATHERED = 5.0f;

// Valiona, 10 s after she landed and every 46 s, 15 s on one player. When it ends, however it ends, 154 % are divided
// among all within 8 yd of him. Everybody but her tank comes to him; he waits for them.
SpecialSpot FindBlackoutSpot(Player* bot, Creature* valiona)
{
    // The cone of her flames is worse.
    if (IsCasting(valiona, SPELL_BOT_DEVOURING_FLAMES))
        return {};

    if (HasSpellAura(bot, SPELL_BOT_BLACKOUT))
        return (GetRole(bot) & ROLE_RANGED) ? StayInPlace(bot) : SpecialSpot();

    if (valiona->GetVictim() == bot)
        return {};

    for (Player* member : GetOtherMembers(bot))
        if (HasSpellAura(member, SPELL_BOT_BLACKOUT))
        {
            if (bot->GetExactDist2d(member) < BLACKOUT_GATHERED)
                return StayInPlace(bot);

            return {true, member->GetPosition()};
        }

    return {};
}

// Round the middle, where Theralion lands. The first one without flames that is in reach of him counts for all.
Position const METEORITE_PLACES[] = {
    {-716.0f, -684.0f, 832.0f},
    {-765.0f, -684.0f, 832.0f},
    {-741.0f, -660.0f, 832.0f},
    {-741.0f, -709.0f, 832.0f},
};
constexpr float METEORITE_GATHERED = 2.5f;
constexpr float METEORITE_FLAMES = 17.0f;
constexpr float METEORITE_MIN_REACH = 8.0f;
constexpr float METEORITE_MAX_REACH = 34.0f;

// Valiona from the air for 80 s, every 7 s on somebody that Theralion does not attack: 88 % divided among all within
// 6 yd. Melee stand together anyway; the others need one place for all of them.
SpecialSpot FindMeteoriteSpot(Player* bot, Creature* theralion)
{
    if (!(GetRole(bot) & ROLE_RANGED) || HasSpellAura(bot, SPELL_BOT_ENGULFING_MAGIC))
        return {};

    std::list<Creature*> const flames = GetLiving(bot, NPC_BOT_FABULOUS_FLAMES, TWINS_FLAMES_SCAN);
    for (Position const& place : METEORITE_PLACES)
    {
        float const distance = theralion->GetExactDist2d(&place);
        bool const isBurning = std::any_of(flames.begin(), flames.end(), [&place](Creature* flame)
        {
            return HasSpellAura(flame, SPELL_BOT_FABULOUS_FLAMES) && flame->GetExactDist2d(&place) < METEORITE_FLAMES;
        });
        if (isBurning || distance < METEORITE_MIN_REACH || distance > METEORITE_MAX_REACH)
            continue;

        if (bot->GetExactDist2d(&place) < METEORITE_GATHERED)
            return StayInPlace(bot);

        return {true, place};
    }

    return {};
}

SpecialSpot FindTwinsSpot(Player* bot)
{
    // Neither of the two does anything in the Twilight Realm.
    if (bot->GetPhaseMask() & PHASEMASK_BOT_TWILIGHT_REALM)
        return {};

    std::list<Creature*> const valionas = GetLiving(bot, NPC_BOT_VALIONA, TWINS_SCAN);
    if (valionas.empty())
        return {};

    Creature* valiona = valionas.front();
    if (valiona->GetPositionZ() - bot->GetPositionZ() < TWINS_AIRBORNE)
        return FindBlackoutSpot(bot, valiona);

    if (float const* lane = FindBreathLane(valiona))
        return FindBreathSpot(bot, *lane);

    std::list<Creature*> const theralions = GetLiving(bot, NPC_BOT_THERALION, TWINS_SCAN);
    if (theralions.empty() || theralions.front()->GetPositionZ() - bot->GetPositionZ() > TWINS_AIRBORNE)
        return {};

    return FindMeteoriteSpot(bot, theralions.front());
}

// Cho'gall

constexpr float BLOOD_SCAN = 45.0f;
// 10 yd and 20 yd, both with the reach of the bot.
constexpr float SPILLED_BLOOD_RADIUS = 11.5f;
constexpr float FESTERING_BLOOD_RADIUS = 21.5f;
// His tank stays this much further out, or the melee behind Cho'gall would still stand in it.
constexpr float CHOGALL_TANK_MARGIN = 6.0f;

// The blood round each dead Adherent, until the second phase: 11 % and 5 of 100 corruption a second within 10 yd, and
// after Fester Blood 25 % every 2 s within 20 yd. The rows for hazards do not see the dead.
SpecialSpot FindChogallSpot(Player* bot, SpecialSpot const& last)
{
    Creature* chogall = FindEngagedBoss(bot, NPC_BOT_CHOGALL);
    if (!chogall)
        return {};

    float const margin = chogall->GetVictim() == bot ? CHOGALL_TANK_MARGIN : 0.0f;
    std::vector<BastionCircle> pools;
    std::list<Creature*> adherents;
    bot->GetCreatureListWithEntryInGrid(adherents, NPC_BOT_CORRUPTING_ADHERENT, BLOOD_SCAN);
    for (Creature* adherent : adherents)
        if (!adherent->IsAlive())
            pools.push_back({adherent->GetPosition(), SPILLED_BLOOD_RADIUS + margin});

    for (Creature* stalker : GetLiving(bot, NPC_BOT_STALKER, BLOOD_SCAN))
        if (HasSpellAura(stalker, SPELL_BOT_FESTERING_BLOOD))
            pools.push_back({stalker->GetPosition(), FESTERING_BLOOD_RADIUS + margin});

    return FindBastionStepAside(bot, pools, last);
}

SpecialSpot FindBastionOfTwilightSpot(Player* bot, SpecialSpot const& last)
{
    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance || !bot->IsInCombat())
        return {};

    if (instance->GetBossState(DATA_BOT_THERALION_AND_VALIONA) == IN_PROGRESS)
        return FindTwinsSpot(bot);

    if (instance->GetBossState(DATA_BOT_CHOGALL) == IN_PROGRESS)
        return FindChogallSpot(bot, last);

    return {};
}
}  // namespace

DungeonRules const RULES_CATA_BOT = {
    .mapId = 671,
    .strategy = "cata-bot",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .safeZones = SAFE_ZONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSwaps = TANK_SWAPS,
    .ignores = IGNORES,
    .tankSplits = TANK_SPLITS,
    .keepAuras = KEEP_AURAS,
    .specialSpot = &FindBastionOfTwilightSpot,
};
}  // namespace MopDungeonBots
