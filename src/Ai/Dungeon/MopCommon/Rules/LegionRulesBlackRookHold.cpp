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
#include "Player.h"
#include "WorldSession.h"

// Black Rook Hold (map 1501), scripts in src/server/scripts/DC/BrokenIsles/BlackRookHold. Amounts from spell_dbc for
// the normal difficulty; a player of 236 has about 93,500 health there. Areas of spells reach 1.5 yd further than their
// radius, by the combat reach of the player; circles that the scripts measure themselves do not.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees the dynamic objects: Illysanna's Eye Beams and the trail of her Dark Rush (2 yd), the Fel Vomit
//   of the bats (3 yd).
// - Interrupts: Dark Mending of the Ghostly Councilors.
// - Dark Rush hits only the three marked players, wherever they are. Vengeful Shear, Unerring Shear, Brutal Haymaker
//   and Coup de Grace are for the tank and his healer.
// - Earthshaking Stomp and Shadow Bolt Volley hit everybody. During Dreadlord's Guile nobody can choose Dantalionax.
// - The boulders on the stairs: 9 yd a second on a narrow stair. The script hurts a bot half as much and at most once
//   in ten seconds; a step aside there could end below.
// - Knife Dance (20 yd, 3,846 a second): too wide to run from.
namespace MopDungeonBots
{
namespace
{
enum BlackRookHoldIds : uint32
{
    // On the way
    NPC_SOUL_TORN_CHAMPION = 98243,
    NPC_RISEN_ARCHER = 98275,
    NPC_GHOSTLY_PROTECTOR = 98368,
    NPC_LADY_VELANDRAS = 98538,
    NPC_COMMANDER_SHEMDAHSOHN = 98706,
    NPC_WYRMTONGUE_SCAVENGER = 98792,
    NPC_WRATHGUARD_BLADELORD = 98810,
    NPC_FLYING_BLADE = 100861,               // the Amalgam's scythe and Kur'talos' glaives
    NPC_RISEN_LANCER = 102095,
    NPC_FELSPITE_DOMINATOR = 102788,
    SPELL_SACRIFICE_SOUL = 200105,           // 1.5 s cast, 15 s channel
    SPELL_BONEBREAKING_STRIKE = 200261,      // 3 s cast
    SPELL_ARROW_BARRAGE = 200345,            // 5 s channel
    SPELL_INDIGESTION = 200913,              // 1.5 s cast, 6 s channel
    SPELL_BRUTAL_ASSAULT = 201139,           // 1.5 s cast, 2 s channel
    SPELL_STRIKE_DOWN = 225732,              // 1.7 s cast

    // Amalgam of Souls
    NPC_AMALGAM_OF_SOULS = 98542,
    NPC_SOUL_ECHO = 99090,
    NPC_RESTLESS_SOUL = 99664,
    SPELL_REAP_SOUL = 194956,                // 3 s cast

    // Illysanna Ravencrest
    NPC_ILLYSANNA = 98696,
    NPC_EYE_BEAM = 100436,
    NPC_SOUL_TORN_VANGUARD = 100485,
    NPC_ARENA_ARCANIST = 100486,

    // Smashspite the Hateful
    NPC_SMASHSPITE = 98949,
    SPELL_HATEFUL_GAZE = 198079,             // 5 s channel, on the one he stares at
    SPELL_FEL_VOMIT = 198446,                // 6 s, on the one the bat has chosen
    SPELL_HATEFUL_CHARGE_MARK = 224188,      // 60 s, stacks

    // Lord Kur'talos Ravencrest
    NPC_LATOSIUS = 98970,
    NPC_DANTALIONAX = 99611,
    NPC_CLOUD_OF_HYPNOSIS = 100994,
    NPC_STINGING_SWARM = 101008,
    NPC_IMAGE_OF_LATOSIUS = 101028,
    SPELL_DARK_BLAST = 198820,               // 2.5 s cast
    SPELL_DARK_OBLITERATION = 199567,        // 2.5 s cast
};

constexpr HazardRule HAZARDS[] = {
    // One rises every second for 12 s where the player with the Soul Echoes stands, and bursts 4 s later: 13,862 within
    // 5 yd, 35 % of it for a bot. Lord Etheldrin does the same.
    {NPC_SOUL_ECHO, 7.5f},
    // The place that burns creeps after one player with 4.5 yd a second and leaves a pool every second: 11,026 a
    // second.
    {NPC_EYE_BEAM, 5.0f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Four blows of 25,202 on whoever he fights, if they stay within 10 yd of him; he stands still for it.
    {NPC_WRATHGUARD_BLADELORD, SPELL_BRUTAL_ASSAULT, 0, 0, 14.0f, ROLE_TANK},
};

constexpr ConeRule CONES[] = {
    // At his victim: 42,528 in 20 yd and 54 degrees, and a fifth more damage taken for 30 s.
    {NPC_AMALGAM_OF_SOULS, SPELL_REAP_SOUL, 0, 30.0f, 23.0f},
    // 20,397 in 10 yd and 54 degrees.
    {NPC_LADY_VELANDRAS, SPELL_STRIKE_DOWN, 0, 30.0f, 13.0f},
    // 9,907 and 4 s of stun in 10 yd and 40 degrees; 3 s are enough for the tank as well.
    {NPC_SOUL_TORN_CHAMPION, SPELL_BONEBREAKING_STRIKE, 0, 23.0f, 13.0f},
    {NPC_COMMANDER_SHEMDAHSOHN, SPELL_BONEBREAKING_STRIKE, 0, 23.0f, 13.0f},
    {NPC_SOUL_TORN_VANGUARD, SPELL_BONEBREAKING_STRIKE, 0, 23.0f, 13.0f},
    // 3,365 a second in 40 yd and 25 degrees (200344).
    {NPC_RISEN_ARCHER, SPELL_ARROW_BARRAGE, 0, 15.0f, 42.0f},
    // 6,993 a second in 15 yd and 25 degrees (200914).
    {NPC_WYRMTONGUE_SCAVENGER, SPELL_INDIGESTION, 0, 15.0f, 18.0f},
};

constexpr SpreadRule SPREADS[] = {
    // After 6 s the bat spits nine pools in a row through the place of the marked player, 17,327 a second for 30 s.
    {SPELL_FEL_VOMIT, 9.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Brutal Glaive jumps over up to five players who stand near each other (7.5 yd between them): 8,742, and 4,411
    // every 2 s for 30 s.
    {NPC_ILLYSANNA, 11.0f},
    // Raven's Dive: 19,232 and 5 s of stun within 6 yd of the place where a random player stood.
    {NPC_RISEN_LANCER, 8.5f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Heroic and mythic: seven souls, a seventieth of his health each, walk to him for 25 s. Each one that arrives
    // makes his Soul Burst over everybody (18,902) half as strong again.
    {NPC_AMALGAM_OF_SOULS, 0, {NPC_RESTLESS_SOUL}},
    // They come while she is on her ledge; the Arcanist (heroic) hits harder with every cast.
    {NPC_ILLYSANNA, 0, {NPC_ARENA_ARCANIST, NPC_SOUL_TORN_VANGUARD}},
    // Heroic and mythic: 17,642 every 2 s for the one it has chosen, until it is dead or 12 s are over.
    {NPC_DANTALIONAX, 0, {NPC_STINGING_SWARM}},
    // As long as one of them fights, three new bats come every 10 s, six times.
    {NPC_FELSPITE_DOMINATOR, 0, {NPC_FELSPITE_DOMINATOR}},
    // Sacrifice Soul: it takes three times the damage and its friends a quarter of it.
    {NPC_GHOSTLY_PROTECTOR, SPELL_SACRIFICE_SOUL, {NPC_GHOSTLY_PROTECTOR}},
};

Position const AMALGAM_CENTER = {3251.35f, 7582.79f, 12.75f, 0.0f};
Position const SMASHSPITE_CENTER = {3269.27f, 7289.28f, 231.47f, 0.0f};
Position const KURTALOS_CENTER = {3186.70f, 7411.99f, 270.38f, 0.0f};
constexpr float ARENA_RADIUS = 45.0f;

// A circle that a bot has to stay out of.
struct Circle
{
    Position centre;
    float radius;
};

// The same for a strip that begins at a caster. Before a brief one the bot waits until it is over.
struct Strip
{
    Position from;
    float facing;
    float length;
    float halfWidth;
    bool isBrief;
};

struct Danger
{
    std::vector<Circle> circles;
    std::vector<Strip> strips;
};

Position PointFrom(Position const& centre, float angle, float distance)
{
    return Position(centre.GetPositionX() + std::cos(angle) * distance,
                    centre.GetPositionY() + std::sin(angle) * distance, centre.GetPositionZ());
}

SpecialSpot StayHere(Player* bot) { return {true, bot->GetPosition(), false, true}; }

bool IsInStrip(Strip const& strip, Position const& spot, float margin)
{
    float const x = spot.GetPositionX() - strip.from.GetPositionX();
    float const y = spot.GetPositionY() - strip.from.GetPositionY();
    float const along = x * std::cos(strip.facing) + y * std::sin(strip.facing);
    float const aside = y * std::cos(strip.facing) - x * std::sin(strip.facing);
    return along > -1.5f - margin && along < strip.length + margin && std::fabs(aside) < strip.halfWidth + margin;
}

bool IsSafe(Danger const& danger, Position const& spot)
{
    return std::none_of(danger.circles.begin(), danger.circles.end(), [&spot](Circle const& circle)
    {
        return circle.centre.GetExactDist2d(&spot) < circle.radius;
    }) && std::none_of(danger.strips.begin(), danger.strips.end(), [&spot](Strip const& strip)
    {
        return IsInStrip(strip, spot, 0.0f);
    });
}

// The nearest place outside of everything, on the side of the bot's own target. A cone row would look at one caster
// only and could send the bot into the strip of the next.
SpecialSpot FindSafeSpot(Player* bot, Danger const& danger, SpecialSpot const& last)
{
    constexpr float EDGE = 3.0f;

    if (IsSafe(danger, *bot))
    {
        bool const isAtEdge = std::any_of(danger.strips.begin(), danger.strips.end(), [bot](Strip const& strip)
        {
            return strip.isBrief && IsInStrip(strip, *bot, EDGE);
        });
        return isAtEdge ? StayHere(bot) : SpecialSpot();
    }

    if (last.active && !last.hold && bot->isMoving() && IsSafe(danger, last.spot))
        return last;

    Unit* target = bot->GetVictim();
    GroundLooks looks(bot);
    for (float const distance : {4.0f, 8.0f, 12.0f, 16.0f})
    {
        std::vector<Position> spots;
        for (uint32 i = 0; i < 8; ++i)
        {
            Position const spot = PointFrom(*bot, float(i) * float(M_PI) / 4.0f, distance);
            if (IsSafe(danger, spot))
                spots.push_back(spot);
        }

        if (target)
            std::sort(spots.begin(), spots.end(), [target](Position const& left, Position const& right)
            {
                return target->GetExactDist2d(&left) < target->GetExactDist2d(&right);
            });

        for (Position& spot : spots)
            if (looks.Find(spot) && IsSafe(danger, spot))
                return {true, spot};
    }

    return {};
}

// Swirling Scythe: 13,462 and a throw for everybody within 4 yd of its way. It flies 34 yd at 8 yd a second.
SpecialSpot FindScytheSpot(Player* bot, SpecialSpot const& last)
{
    Danger danger;
    for (Creature* scythe : GetLiving(bot, NPC_FLYING_BLADE, 45.0f))
        danger.strips.push_back({scythe->GetPosition(), scythe->GetOrientation(), 36.0f, 5.0f, true});

    return danger.strips.empty() ? SpecialSpot() : FindSafeSpot(bot, danger, last);
}

// Hateful Gaze (heroic and mythic): he stares for 5 s at whoever is farthest away and then runs into the first player
// on the way: 35,282, and twice as much with every charge within a minute. So somebody without the mark steps in front
// of a marked victim, and all others leave the way.
SpecialSpot FindGazeSpot(Player* bot, SpecialSpot const& last)
{
    constexpr float BEFORE_VICTIM = 5.0f;
    constexpr float HALF_WIDTH = 4.0f;

    Creature* smashspite = FindEngagedBoss(bot, NPC_SMASHSPITE, SPELL_HATEFUL_GAZE);
    if (!smashspite)
        return {};

    std::vector<Player*> group = GetOtherMembers(bot);
    group.push_back(bot);
    Player* victim = nullptr;
    for (Player* member : group)
        if (HasSpellAura(member, SPELL_HATEFUL_GAZE))
            victim = member;

    if (!victim)
        return {};

    if (victim == bot)
        return StayHere(bot);

    // The same one for every bot that asks.
    Player* shield = nullptr;
    if (HasSpellAura(victim, SPELL_HATEFUL_CHARGE_MARK))
        for (Player* member : group)
            if (member != victim && member->GetSession()->IsBot() && (GetRole(member) & ROLE_DPS) &&
                !HasSpellAura(member, SPELL_HATEFUL_CHARGE_MARK) &&
                (!shield || member->GetGUID() < shield->GetGUID()))
                shield = member;

    if (shield == bot)
    {
        Position spot = PointFrom(*victim, victim->GetAngle(smashspite), BEFORE_VICTIM);
        if (bot->GetExactDist2d(&spot) < 1.0f)
            return StayHere(bot);

        return FindGround(bot, spot) ? SpecialSpot{true, spot} : SpecialSpot();
    }

    Danger danger;
    danger.strips.push_back({smashspite->GetPosition(), smashspite->GetAngle(victim),
                             smashspite->GetExactDist2d(victim), HALF_WIDTH, true});
    return FindSafeSpot(bot, danger, last);
}

// Dark Blast and Dark Obliteration: 36,593 and 42,528 in a strip 100 yd long and 12 yd wide. In Dreadlord's Guile an
// image casts every 1.6 s from another side of the hall. Kur'talos' glaives fly to and fro on their line for 30 s,
// 14 yd a second, 21,854 each time (2.5 yd). The cloud puts everybody to sleep once for 4 s (3.5 yd).
SpecialSpot FindKurtalosSpot(Player* bot, SpecialSpot const& last)
{
    constexpr float BLADE_WAY = 22.0f;

    Danger danger;
    for (Creature* creature :
         GetLiving(bot, {NPC_LATOSIUS, NPC_IMAGE_OF_LATOSIUS, NPC_FLYING_BLADE, NPC_CLOUD_OF_HYPNOSIS}, 80.0f))
    {
        float const facing = creature->GetOrientation();
        switch (creature->GetEntry())
        {
            case NPC_FLYING_BLADE:
                danger.strips.push_back({PointFrom(*creature, facing + float(M_PI), BLADE_WAY), facing,
                                         2.0f * BLADE_WAY, 3.5f, false});
                break;
            case NPC_CLOUD_OF_HYPNOSIS:
                danger.circles.push_back({creature->GetPosition(), 5.0f});
                break;
            default:
                if (IsCasting(creature, SPELL_DARK_BLAST) || IsCasting(creature, SPELL_DARK_OBLITERATION))
                    danger.strips.push_back({creature->GetPosition(), facing, 100.0f, 7.5f, true});
                break;
        }
    }

    return danger.strips.empty() && danger.circles.empty() ? SpecialSpot() : FindSafeSpot(bot, danger, last);
}

SpecialSpot FindBlackRookHoldSpot(Player* bot, SpecialSpot const& last)
{
    if (!bot->IsInCombat())
        return {};

    if (bot->GetExactDist(&KURTALOS_CENTER) < ARENA_RADIUS)
        return FindKurtalosSpot(bot, last);
    if (bot->GetExactDist(&SMASHSPITE_CENTER) < ARENA_RADIUS)
        return FindGazeSpot(bot, last);

    return bot->GetExactDist(&AMALGAM_CENTER) < ARENA_RADIUS ? FindScytheSpot(bot, last) : SpecialSpot();
}
}  // namespace

DungeonRules const RULES_LEGION_BLACK_ROOK_HOLD = {
    .mapId = 1501,
    .strategy = "legion-brh",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .specialSpot = &FindBlackRookHoldSpot,
};
}  // namespace MopDungeonBots
