/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <cmath>
#include <limits>
#include <list>
#include <vector>

#include "Creature.h"
#include "MopCommonShared.h"
#include "Player.h"

// Gate of the Setting Sun (map 962), scripts in src/server/scripts/DC/Pandaria/GateOfTheSettingSun. Radii:
// SpellRadius.dbc.
//
// Left to the generic AI on purpose:
// - Striker Ga'dok's Strafing Run and Acid Bomb (116298, 115457) and Raigonn's Engulfing Winds (107278): NOT_SELECTABLE
//   creatures whose aura triggers a damage spell of 5 yd every second, so AvoidAoeAction leaves them.
// - Raigonn's Battering Headbutt (60 yd) and Stomp (100 yd): nobody gets out.
// - The cannons (59819) in Raigonn's courtyard: the gunners shoot the Weak Spot for 8 % every 10 s as long as nobody
//   rides on it (ShootAtWeakSpot), so a bot up there would only stop them.
namespace MopDungeonBots
{
namespace
{
enum GateOfTheSettingSunIds : uint32
{
    // Saboteur Kip'tilak
    NPC_KIPTILAK = 56906,
    NPC_STABLE_MUNITION = 56917,
    SPELL_STABLE_MUNITION = 109987,   // on it until it is set off
    SPELL_SABOTAGE = 107268,          // 5 s on a player

    // The stairs to Commander Ri'mok
    NPC_BOMB_STALKER = 56709,
    SPELL_FIRE_BOMB = 106875,  // 10 s on it, 106874 hits within 5 yd every second

    // Commander Ri'mok
    NPC_RIMOK = 56636,
    NPC_VISCOUS_FLUID = 56883,
    NPC_KRIKTHIK_SABOTEUR = 60447,
    SPELL_FRENZIED_ASSAULT = 107120,  // 1 s cast, 6 s channel, 107121 hits every 0.25 s
    SPELL_VISCOUS_FLUID = 107088,     // 30 s on each pool

    // Raigonn
    NPC_RAIGONN = 56877,
    NPC_WEAK_SPOT = 56895,
    NPC_PROTECTORATE = 56929,
    NPC_SWARM_BRINGER = 56930,
    SPELL_IMPERVIOUS_CARAPACE = 107118,  // the first phase: 99 % less damage
    SPELL_BROKEN_CARAPACE = 107146,      // the second phase
};

constexpr HazardRule HAZARDS[] = {
    // The bombs also fall between the fights, when AvoidAoeAction does not run: a group that waited there for a
    // resurrection burnt again and again.
    {NPC_BOMB_STALKER, 6.5f, SPELL_FIRE_BOMB},
    // Each pool gives the mantid within 6 yd 10 % more damage per stack, up to five (107091). The tank goes far enough
    // away that Ri'mok, who follows, leaves them too; he makes no new pool while he walks.
    {NPC_VISCOUS_FLUID, 12.0f, SPELL_VISCOUS_FLUID, false, ROLE_TANK},
    // Players within 6 yd deal 10 % less damage per stack (107122).
    {NPC_VISCOUS_FLUID, 7.0f, SPELL_VISCOUS_FLUID, false, ROLE_NOT_TANK},
    // Fixate (111723): he hunts one player for 15 s at half speed, and that player is 75 % faster. He reaches 25.5 yd
    // (CombatReach 7.56 of display 42663, scale 3).
    {NPC_RAIGONN, 30.0f, SPELL_BROKEN_CARAPACE, true, ROLE_NOT_TANK},
};

constexpr ConeRule CONES[] = {
    // Frenzied Assault: 107121 hits four times a second for half a swing, 9 yd, 60 degrees in all (no row in
    // spell_cone). He keeps facing where the tank stood at the start of the cast, so the tank steps out as well.
    {NPC_RIMOK, SPELL_FRENZIED_ASSAULT, 0, 30.0f, 11.0f},
};

constexpr SpreadRule SPREADS[] = {
    // Sabotage blows up on the player after 5 s: 113645 hits within 2 yd.
    {SPELL_SABOTAGE, 5.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Bombard (120559) throws a bomb at a player every 1.5 s for 15 s. It cannot be interrupted, it ends with him.
    {NPC_RIMOK, 0, {NPC_KRIKTHIK_SABOTEUR}},
    // The shell breaks when the Weak Spot on his back dies. Ranged reach it from the ground, melee do not: they take
    // the swarm, first the Swarm Bringer with his shield against heals (111600).
    {NPC_RAIGONN, SPELL_IMPERVIOUS_CARAPACE, {NPC_WEAK_SPOT}, ROLE_RANGED_DPS},
    {NPC_RAIGONN, SPELL_IMPERVIOUS_CARAPACE, {NPC_SWARM_BRINGER, NPC_PROTECTORATE}, ROLE_MELEE_DPS},
};

// Kip'tilak: each munition that goes off, and a player with Sabotage, sends a ball of fire 40 yd to the north, south,
// east and west; a ball hits within 2 yd and sets off the munitions on its way. World in Flames sets off all of them at
// 70 % and 30 % of his health. So people stand where the fewest of these lines cross.
constexpr float LINE_HALF_WIDTH = 2.6f;
constexpr float LINE_LENGTH = 42.0f;
// The munitions lie in x 702 to 740 and y 2292 to 2320.
constexpr float ROOM_MIN_X = 704.0f;
constexpr float ROOM_MAX_X = 738.0f;
constexpr float ROOM_MIN_Y = 2294.0f;
constexpr float ROOM_MAX_Y = 2318.0f;
constexpr float ROOM_STEP = 2.0f;
constexpr float RANGED_REACH = 28.0f;

struct FireLines
{
    std::vector<Position> crosses;
    std::vector<Position> balls;

    uint32 CountAt(float x, float y) const
    {
        uint32 count = 0;
        for (Position const& cross : crosses)
        {
            float const dx = std::abs(cross.GetPositionX() - x);
            float const dy = std::abs(cross.GetPositionY() - y);
            if ((dx < LINE_HALF_WIDTH && dy < LINE_LENGTH) || (dy < LINE_HALF_WIDTH && dx < LINE_LENGTH))
                ++count;
        }

        // A ball only counts for what lies before it.
        for (Position const& ball : balls)
        {
            float const dx = x - ball.GetPositionX();
            float const dy = y - ball.GetPositionY();
            float const cosine = std::cos(ball.GetOrientation());
            float const sine = std::sin(ball.GetOrientation());
            float const ahead = dx * cosine + dy * sine;
            if (ahead > -1.0f && ahead < LINE_LENGTH && std::abs(dy * cosine - dx * sine) < LINE_HALF_WIDTH)
                ++count;
        }

        return count;
    }
};

bool IsWorldInFlamesNear(Creature* boss)
{
    float const health = boss->GetHealthPct();
    return (health > 66.0f && health < 75.0f) || (health > 26.0f && health < 35.0f);
}

SpecialSpot FindSettingSunSpot(Player* bot, SpecialSpot const& /*last*/)
{
    Creature* boss = FindEngagedBoss(bot, NPC_KIPTILAK);
    if (!boss)
        return {};

    FireLines lines;
    for (Player* member : GetOtherMembers(bot))
        if (HasSpellAura(member, SPELL_SABOTAGE))
            lines.crosses.push_back(member->GetPosition());

    std::list<Creature*> balls;
    bot->GetCreatureListWithEntryInGrid(balls, {56911, 56918, 56919, 56920, 59205, 59206, 59207, 59208}, 60.0f);
    for (Creature* ball : balls)
        if (ball->IsAlive())
            lines.balls.push_back(ball->GetPosition());

    // Not all the time: between two of them everybody fights as usual.
    if (lines.crosses.empty() && lines.balls.empty() && !HasSpellAura(bot, SPELL_SABOTAGE) &&
        !IsWorldInFlamesNear(boss))
        return {};

    for (Creature* munition : GetLiving(bot, NPC_STABLE_MUNITION, 60.0f))
        if (HasSpellAura(munition, SPELL_STABLE_MUNITION))
            lines.crosses.push_back(munition->GetPosition());

    // The own place first, if the bot reaches him from there: it only moves for fewer lines, and then to the nearest
    // such spot.
    bool const isMelee = (GetRole(bot) & ROLE_RANGED) == 0;
    float const reach = isMelee ? bot->GetMeleeRange(boss) - 0.5f : RANGED_REACH;
    bool const isInReach = boss->GetExactDist2d(bot) <= reach;
    SpecialSpot best = {true, bot->GetPosition(), false, true};
    uint32 bestCount = isInReach ? lines.CountAt(bot->GetPositionX(), bot->GetPositionY())
                                 : std::numeric_limits<uint32>::max();
    float bestDistance = 0.0f;
    for (float x = ROOM_MIN_X; x <= ROOM_MAX_X; x += ROOM_STEP)
        for (float y = ROOM_MIN_Y; y <= ROOM_MAX_Y; y += ROOM_STEP)
        {
            if (boss->GetExactDist2d(x, y) > reach)
                continue;

            uint32 const count = lines.CountAt(x, y);
            float const distance = bot->GetExactDist2d(x, y);
            if (count > bestCount || (count == bestCount && distance >= bestDistance))
                continue;

            best.spot.Relocate(x, y, bot->GetPositionZ());
            best.hold = false;
            bestCount = count;
            bestDistance = distance;
        }

    return isInReach || !best.hold ? best : SpecialSpot();
}
}  // namespace

DungeonRules const RULES_GATE_OF_THE_SETTING_SUN = {
    .mapId = 962,
    .strategy = "mop-gss",
    .hazards = HAZARDS,
    .cones = CONES,
    .spreads = SPREADS,
    .priorityAdds = PRIORITY_ADDS,
    .specialSpot = &FindSettingSunSpot,
};
}  // namespace MopDungeonBots
