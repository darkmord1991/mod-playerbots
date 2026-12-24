/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <cmath>

#include "Creature.h"
#include "Map.h"
#include "MopCommonShared.h"
#include "Player.h"

// Terrace of Endless Spring (map 996), scripts in src/server/scripts/DC/Pandaria/TerraceOfEndlessSpring. Radii:
// SpellRadius.dbc, cone angles: Spell::SelectImplicitConeTargets.
//
// Left to the generic AI or to the scripts on purpose:
// - Defiled Ground (60906 with 117989, 5 yd): AvoidAoeAction sees it.
// - Lightning Storm (rings round Regail): only if he is not the first to die. The script takes at most 35 % of a bot.
// - The Sunbeam: the script cleans bots with twelve stacks of Dread Shadows from afar. Nobody may gather in it, or
//   the Nightmares hit everybody.
// - Lei Shi's Get Away: the bots just go on, 4 % of her health end it.
// - The shrines of the Sha of Fear: a normal fight, and the script brings bots back.
// - Waterspout, Huddle in Terror and the carried light of the Dread Expanse: the script spares bots.
namespace MopDungeonBots
{
namespace
{
enum TerraceOfEndlessSpringIds : uint32
{
    // Protectors of the Endless
    NPC_KAOLAN = 2360583,
    NPC_REGAIL = 60585,
    NPC_ASANI = 60586,
    NPC_CORRUPTING_WATERS = 60621,
    NPC_MINION_OF_FEAR = 60885,         // heroic
    NPC_COALESCED_CORRUPTION = 60886,
    SPELL_TOUCH_OF_SHA = 117519,        // for good, only the death of the Corrupted Waters takes it off
    SPELL_LIGHTNING_PRISON = 111850,    // the mark, 3 s
    SPELL_PRISON_STUN = 117436,         // 8 s
    SPELL_CORRUPTED_ESSENCE = 118191,   // the tenth stack goes off

    // Tsulong
    NPC_TSULONG = 62442,
    NPC_UNSTABLE_SHA = 62919,
    NPC_EMBODIED_TERROR = 62969,
    NPC_FRIGHT_SPAWN = 62977,
    NPC_DARK_OF_NIGHT = 63346,          // heroic
    SPELL_SHA_ACTIVE = 122438,          // on him by night
    SPELL_SHADOW_BREATH = 122752,

    // Lei Shi
    NPC_LEI_SHI = 62983,
    NPC_ANIMATED_PROTECTOR = 62995,
    SPELL_SPRAY = 123121,
    SPELL_PROTECT = 123250,             // she is immune until one Protector dies

    // Sha of Fear
    NPC_SHA_OF_FEAR = 60999,
    NPC_DREAD_SPAWN = 61003,            // heroic
    NPC_TERROR_SPAWN = 61034,
    SPELL_BREATH_OF_FEAR = 119414,
    SPELL_OMINOUS_CACKLE_CLOUD = 129147,
    SPELL_EMERGE = 120458,
    SPELL_IMPLACABLE_STRIKE = 120672,
    SPELL_NAKED_AND_AFRAID = 120669,
};

constexpr HazardRule HAZARDS[] = {
    // Expelled Corruption (117955): 30 yd for 30 s, 8 % of a bot's health every 1.5 s nearly everywhere in it. Kaolan
    // comes along when his tank leaves. Only when he is the last one.
    {NPC_COALESCED_CORRUPTION, 30.0f},
    // Its death gives a stack of Corrupted Essence to the nearest players: with eight, let others be the nearest.
    {NPC_MINION_OF_FEAR, 15.0f, 0, false, ROLE_NOT_TANK, SPELL_CORRUPTED_ESSENCE, 8},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Emerge: 12 yd round the place where he comes up, 4 s cast. Nobody can hit him meanwhile.
    {NPC_SHA_OF_FEAR, SPELL_EMERGE, 0, 0, 14.0f},
};

constexpr ConeRule CONES[] = {
    // Shadow Breath: 104 degrees in all, 60 yd, 56,000 and 100 % more shadow damage taken. It has no cast time, so
    // only his tank is in front of him all night. The second tank would have nothing to take over with.
    {NPC_TSULONG, 0, SPELL_SHA_ACTIVE, 52.0f, 62.0f, 0, ROLE_ALL, true},
    // Implacable Strike: 104 degrees, 40 yd, 3.5 s cast. His tank stands too far out (reach 32) to get round in time.
    {NPC_SHA_OF_FEAR, SPELL_IMPLACABLE_STRIKE, 0, 52.0f, 42.0f, 0, ROLE_NOT_TANK},
};

constexpr SpreadRule SPREADS[] = {
    // Lightning Prison (117398): 12,600 a second (heroic 26,000) to the prisoner and all within 7 yd. The marked ones
    // walk away, later the others leave the stunned one.
    {SPELL_LIGHTNING_PRISON, 10.0f},
    {SPELL_PRISON_STUN, 9.0f, false},
    // Spray also hits all within 3.5 yd of its target, and each stack makes the next one worse.
    {SPELL_SPRAY, 5.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Lightning Prison, 7 yd.
    {NPC_REGAIL, 8.0f},
    // Water Bolt (117163), 3 yd.
    {NPC_ASANI, 5.0f},
    // Nightmares (122777), 7 yd, on a third of the raid every 15 s, with a fear.
    {NPC_TSULONG, 8.0f},
    // Spray from the hidden Lei Shi, 3.5 yd round a random player.
    {NPC_LEI_SHI, 5.0f},
    // Penetrating Bolt (119086), 4 yd. The places behind the light are 5 yd apart.
    {NPC_SHA_OF_FEAR, 4.5f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Both are passive and on no threat list, so nobody would attack them. Five Minions at a Protector wipe the raid;
    // the waters make the Protectors half again as fast.
    {0, 0, {NPC_MINION_OF_FEAR, NPC_CORRUPTING_WATERS}},
    // A death heals the others to full, so the raid kills one at a time. The casters first: their bolts are most of
    // the damage, Regail never gets to his storm, and Asani's waters take the Touch of Sha off.
    {NPC_KAOLAN, 0, {NPC_REGAIL, NPC_ASANI}},
    // Tsulong's adds: the Sunbeam in danger, 1.2 million damage to him by day, then what he is fed with.
    {0, 0, {NPC_DARK_OF_NIGHT, NPC_UNSTABLE_SHA, NPC_EMBODIED_TERROR, NPC_FRIGHT_SPAWN}},
    // One death ends it, so all hit the same one.
    {NPC_LEI_SHI, SPELL_PROTECT, {NPC_ANIMATED_PROTECTOR}, ROLE_DPS, 1, false, false, true},
    // Passive adds have no victim, and that lures tanks away from the boss.
    {NPC_TSULONG, SPELL_SHA_ACTIVE, {NPC_TSULONG}, ROLE_TANK},
    {NPC_SHA_OF_FEAR, 0, {NPC_SHA_OF_FEAR}, ROLE_TANK},
    // A Dread Spawn kills who carries the light. Terror Spawns block swings from the front (119083).
    {NPC_SHA_OF_FEAR, 0, {NPC_DREAD_SPAWN, NPC_TERROR_SPAWN}, ROLE_RANGED_DPS},
    {NPC_SHA_OF_FEAR, 0, {NPC_DREAD_SPAWN}, ROLE_MELEE_DPS},
};

constexpr TankSwapRule TANK_SWAPS[] = {
    // 30 s; the next breath comes after 25-30 s.
    {NPC_TSULONG, SPELL_SHADOW_BREATH, 1},
    // 16 % more damage a stack, a stack every 2 s, gone 10 s after the last one.
    {NPC_LEI_SHI, SPELL_SPRAY, 6},
    // On his victim every 31 s.
    {NPC_SHA_OF_FEAR, SPELL_NAKED_AND_AFRAID, 1},
};

// The arenas lie about 139 yd apart, so a bot is near one boss only.
constexpr float ARENA_RADIUS = 69.0f;

// The Corrupted Waters always appear in the middle of the lower arena (spell_target_position of 117227). When they die,
// the Touch of Sha goes from everybody within 15 yd.
Position const WATERS = {-1017.86f, -3049.28f, 12.82f, 0.0f};
constexpr float WATERS_LEAVE = 13.0f;
constexpr float WATERS_SPOT = 10.0f;

// Lei Shi's pool. Heroic: Scary Fog further out than 21 yd, 10 % more damage taken a stack.
Position const POOL = {-1017.93f, -2911.3f, 19.9f, 0.0f};
constexpr float FOG_LEAVE = 20.0f;
constexpr float FOG_SPOT = 17.0f;

// The light in front of the Sha of Fear, looking away from him. A player within 3 yd of it holds him fast and is safe
// from his breath, like everybody in the 60 degrees behind it.
Position const LIGHT = {-1017.835f, -2771.984f, 38.654f, 4.718f};
constexpr float LIGHT_CLEARANCE = 4.5f;
constexpr float SHELTER_FIRST_ROW = 10.0f;
constexpr float SHELTER_GAP = 5.0f;
constexpr float SHELTER_SLOPE = 0.51f;  // tan of 27 degrees
// He breathes at 100 energy, 33 s after the last time.
constexpr uint32 SHELTER_ENERGY = 75;
// He fights on the terrace at 38 and in the Dread Expanse at -279.
constexpr float TERRACE_MIN_Z = 0.0f;

Position GetSpotTowards(Player* bot, Position const& centre, float distance)
{
    float const angle = centre.GetAngle(bot);
    return Position(centre.GetPositionX() + std::cos(angle) * distance,
                    centre.GetPositionY() + std::sin(angle) * distance, bot->GetPositionZ());
}

// Who carries the Touch of Sha waits near the place of the Corrupted Waters. They die too fast to walk up to them then.
SpecialSpot FindProtectorsSpot(Player* bot)
{
    if (GetRole(bot) == ROLE_TANK || !HasSpellAura(bot, SPELL_TOUCH_OF_SHA) ||
        bot->GetExactDist2d(&WATERS) < WATERS_LEAVE)
        return {};

    // Asani summons them once one of his brothers is dead.
    bool const areComing = FindEngagedBoss(bot, NPC_ASANI) &&
                           (!FindEngagedBoss(bot, NPC_REGAIL) || !FindEngagedBoss(bot, NPC_KAOLAN));
    if (!areComing && GetLiving(bot, NPC_CORRUPTING_WATERS, ARENA_RADIUS).empty())
        return {};

    Position spot = GetSpotTowards(bot, WATERS, WATERS_SPOT);
    return FindGround(bot, spot) ? SpecialSpot{true, spot} : SpecialSpot();
}

// Heroic: out of the fog. Only healers and ranged damage dealers stand that far out.
SpecialSpot FindLeiShiSpot(Player* bot)
{
    if (!bot->GetMap()->IsHeroic() || !(GetRole(bot) & ROLE_RANGED) || bot->GetExactDist2d(&POOL) < FOG_LEAVE ||
        !FindEngagedBoss(bot, NPC_LEI_SHI))
        return {};

    Position spot = GetSpotTowards(bot, POOL, FOG_SPOT);
    return FindGround(bot, spot) ? SpecialSpot{true, spot} : SpecialSpot();
}

bool IsMeleeRole(Player* player) { return (GetRole(player) & (ROLE_TANK | ROLE_MELEE_DPS)) != 0; }

// Places in a row behind the light: the middle one, and as many to each side as the arc has room for.
int32 CountPlaces(float row) { return 2 * int32(row * SHELTER_SLOPE / SHELTER_GAP) + 1; }

// The bot's own place behind the light. Rows from 10 yd on, 5 yd apart, melee in front: nine of them still reach the
// Sha from there.
Position GetShelterPlace(Player* bot, Unit* holder)
{
    bool const isMelee = IsMeleeRole(bot);
    int32 rank = 0;
    for (Player* member : GetOtherMembers(bot))
    {
        if (member == holder || member->GetExactDist2d(&LIGHT) > ARENA_RADIUS)
            continue;

        bool const isMemberMelee = IsMeleeRole(member);
        if (isMemberMelee != isMelee ? isMemberMelee : member->GetGUID() < bot->GetGUID())
            ++rank;
    }

    float row = SHELTER_FIRST_ROW;
    for (; rank >= CountPlaces(row); row += SHELTER_GAP)
        rank -= CountPlaces(row);

    float const side = float((rank + 1) / 2) * (rank % 2 ? SHELTER_GAP : -SHELTER_GAP);
    float const forwardX = std::cos(LIGHT.GetOrientation());
    float const forwardY = std::sin(LIGHT.GetOrientation());
    return Position(LIGHT.GetPositionX() + forwardX * row - forwardY * side,
                    LIGHT.GetPositionY() + forwardY * row + forwardX * side, LIGHT.GetPositionZ());
}

// The tank in the light, and everybody behind it when the Breath of Fear comes.
SpecialSpot FindShaOfFearSpot(Player* bot)
{
    Creature* sha = FindEngagedBoss(bot, NPC_SHA_OF_FEAR);
    if (!sha || sha->GetPositionZ() < TERRACE_MIN_Z || HasSpellAura(bot, SPELL_OMINOUS_CACKLE_CLOUD))
        return {};

    Unit* holder = sha->GetVictim();
    if (holder == bot && GetRole(bot) == ROLE_TANK)
        return {true, LIGHT};

    // Another player at the light would hold the Sha instead of the tank.
    if (bot->GetExactDist2d(&LIGHT) < LIGHT_CLEARANCE || sha->GetPower(POWER_ENERGY) >= SHELTER_ENERGY ||
        IsCasting(sha, SPELL_BREATH_OF_FEAR))
        return {true, GetShelterPlace(bot, holder)};

    return {};
}

SpecialSpot FindTerraceSpot(Player* bot, SpecialSpot const& /*last*/)
{
    if (!bot->IsInCombat())
        return {};

    if (bot->GetExactDist2d(&LIGHT) < ARENA_RADIUS)
        return FindShaOfFearSpot(bot);
    if (bot->GetExactDist2d(&POOL) < ARENA_RADIUS)
        return FindLeiShiSpot(bot);
    if (bot->GetExactDist2d(&WATERS) > ARENA_RADIUS)
        return {};

    return FindProtectorsSpot(bot);
}
}  // namespace

DungeonRules const RULES_TERRACE_OF_ENDLESS_SPRING = {
    .mapId = 996,
    .strategy = "mop-tes",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSwaps = TANK_SWAPS,
    .specialSpot = &FindTerraceSpot,
};
}  // namespace MopDungeonBots
