/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <cmath>

#include "Creature.h"
#include "MopCommonShared.h"
#include "Player.h"

// Darkheart Thicket (map 1466), scripts in src/server/scripts/DC/BrokenIsles/DarkheartThicket. Amounts from spell_dbc
// for the normal difficulty; a player of 236 has about 93,500 health there. Areas of spells reach 1.5 yd further than
// their radius, by the combat reach of the player; circles that the scripts measure themselves do not.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees the dynamic objects: Glaidalis' Nightfall (4 yd, on mythic also its trail, 3 yd) and Dresaron's
//   Falling Rocks (8 yd).
// - Interrupts: Tormenting Eye, Despair, Shadow Bolt, Maddening Roar, Unnerving Screech, Propelling Charge.
// - Glaidalis' leap goes to whoever is farthest away; his Grievous Tear ends above 90 % health, that is the healer's.
// - Oakheart's grip holds the tank for 5 s, Shattered Earth hits everybody.
// - Dresaron's 105 eggs lie 3 to 4 yd apart and his wind pushes everybody over them. Never more than five whelplings
//   live at once (eight on mythic), so a way round the eggs gains nothing, and neither does killing them first.
// - The fire of the Shade falls 1.5 s after its sign, and the sign is only a missile: no creature, no object.
namespace MopDungeonBots
{
namespace
{
enum DarkheartThicketIds : uint32
{
    // On the way
    NPC_CRAZED_RAZORBEAK = 95766,
    NPC_DREADSOUL_RUINER = 95771,
    NPC_BLOODTAINTED_FURY = 100531,
    NPC_VILE_MUSHROOM = 100960,
    NPC_MYTHANA = 101641,
    NPC_ROOT_BURST_STALKER = 101958,
    NPC_BLOODTAINTED_FURY_MYTHIC = 113398,
    SPELL_PROPELLING_CHARGE = 200768,        // 2 s cast
    SPELL_NIGHTMARE_TOXIN = 200684,          // 6 s, poison
    SPELL_BLOOD_ASSAULT = 201226,            // 2 s cast
    SPELL_CURSE_OF_ISOLATION = 201839,       // 12 s, curse

    // Archdruid Glaidalis
    NPC_GLAIDALIS = 96512,
    NPC_NIGHTMARE_ABOMINATION = 102962,
    SPELL_PRIMAL_RAMPAGE = 198379,           // 2 s cast

    // Oakheart
    NPC_OAKHEART = 103344,
    NPC_STRANGLING_ROOTS = 100991,
    SPELL_NIGHTMARE_BREATH = 204667,         // 1.5 s cast

    // Dresaron
    NPC_DRESARON = 99200,
    SPELL_BREATH_OF_CORRUPTION = 191325,     // 2 s cast, 2 s channel

    // Shade of Xavius
    SPELL_WAKING_NIGHTMARE = 200243,         // 20 s
    SPELL_GROWING_PARANOIA = 200289,         // 20 s
};

constexpr HazardRule HAZARDS[] = {
    // Three seconds after it has grown it bursts when somebody is within 6 yd, else after 29 s: 26,934 within 8 yd.
    {NPC_VILE_MUSHROOM, 10.0f},
    // The place where roots come up 3 s later: 17,956 and a throw within 7 yd (201123).
    {NPC_ROOT_BURST_STALKER, 9.5f},
    // Strangling Roots break out under three players. After 3.5 s they seize everybody who is still there: rooted, with
    // 2,693 a second, until they are cut down or 25 s are over (2 yd, RootsRadius 2.25).
    {NPC_STRANGLING_ROOTS, 4.0f},
};

constexpr ConeRule CONES[] = {
    // Strips that the scripts measure from the caster (PlayersAhead, from 1 yd behind it): near him the way out leads
    // behind him, farther off it is a step to the side.
    // He strikes, looks at his victim for 2 s and charges 40 yd, 4 yd to each side: 29,926 and a throw.
    {NPC_GLAIDALIS, SPELL_PRIMAL_RAMPAGE, 0, 100.0f, 5.0f},
    {NPC_GLAIDALIS, SPELL_PRIMAL_RAMPAGE, 0, 60.0f, 10.0f},
    {NPC_GLAIDALIS, SPELL_PRIMAL_RAMPAGE, 0, 26.0f, 20.0f},
    {NPC_GLAIDALIS, SPELL_PRIMAL_RAMPAGE, 0, 13.0f, 42.0f},
    // 21,547 and 2 s of stun, 25 yd, 2 yd to each side.
    {NPC_CRAZED_RAZORBEAK, SPELL_PROPELLING_CHARGE, 0, 45.0f, 6.0f},
    {NPC_CRAZED_RAZORBEAK, SPELL_PROPELLING_CHARGE, 0, 17.0f, 13.0f},
    {NPC_CRAZED_RAZORBEAK, SPELL_PROPELLING_CHARGE, 0, 9.0f, 27.0f},
    // 11,971 that heal it and a throw of 15 yd, 30 yd, 4 yd to each side.
    {NPC_BLOODTAINTED_FURY, SPELL_BLOOD_ASSAULT, 0, 100.0f, 5.0f},
    {NPC_BLOODTAINTED_FURY, SPELL_BLOOD_ASSAULT, 0, 60.0f, 10.0f},
    {NPC_BLOODTAINTED_FURY, SPELL_BLOOD_ASSAULT, 0, 20.0f, 32.0f},
    {NPC_BLOODTAINTED_FURY_MYTHIC, SPELL_BLOOD_ASSAULT, 0, 100.0f, 5.0f},
    {NPC_BLOODTAINTED_FURY_MYTHIC, SPELL_BLOOD_ASSAULT, 0, 60.0f, 10.0f},
    {NPC_BLOODTAINTED_FURY_MYTHIC, SPELL_BLOOD_ASSAULT, 0, 20.0f, 32.0f},
    // At his victim: 14,365 and three times 6,301 in 25 yd and 60 degrees. His reach is 12 yd, 30 degrees are 7 yd for
    // the tank.
    {NPC_OAKHEART, SPELL_NIGHTMARE_BREATH, 0, 33.0f, 28.0f},
    // At a random player: twice 23,086 in 15 yd and 80 degrees. His reach is 12 yd, so melee stands in it.
    {NPC_DRESARON, SPELL_BREATH_OF_CORRUPTION, 0, 43.0f, 18.0f},
};

constexpr SpreadRule SPREADS[] = {
    // After 4 s of growth whoever is within 7.5 yd of the paranoid player gets 14,365 and runs in fear with them.
    {SPELL_GROWING_PARANOIA, 9.0f},
    // If nobody cures it, it bursts after 6 s: 12,238 within 8 yd.
    {SPELL_NIGHTMARE_TOXIN, 10.0f},
    // Burns everybody within 6 yd of the cursed player, 1,796 every 2 s.
    {SPELL_CURSE_OF_ISOLATION, 8.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // After the grip the blow lands on whoever stands farthest away: 17,956 for everybody within 8 yd (ThrowRadius).
    {NPC_OAKHEART, 9.0f},
    // Blood Bomb: 20,948 that heal it within 8 yd of a random player, nothing shows it before.
    {NPC_BLOODTAINTED_FURY, 10.0f},
    // Star Shower: 21,547 within 3 yd of the places where three players stood a second ago.
    {NPC_DREADSOUL_RUINER, 5.5f},
    {NPC_MYTHANA, 5.5f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // A hundredth of his health. Who is held by them cannot leave the breath.
    {NPC_OAKHEART, 0, {NPC_STRANGLING_ROOTS}},
    // Mythic: runs after one player and leaves pools of 11,971 behind that go with its death. A few blows are enough.
    {NPC_GLAIDALIS, 0, {NPC_NIGHTMARE_ABOMINATION}},
};

// Waking Nightmare, from the Nightmare Bolt and from a paranoia that nobody has disturbed: whoever has no ally within
// 10 yd (5 yd for people) is silenced and cannot strike. The way leads to the nearest one who is not paranoid.
SpecialSpot FindDarkheartThicketSpot(Player* bot, SpecialSpot const& /*last*/)
{
    constexpr float ALLY_NEAR = 8.5f;
    constexpr float NEXT_TO_ALLY = 5.0f;

    if (!bot->IsInCombat() || !HasSpellAura(bot, SPELL_WAKING_NIGHTMARE))
        return {};

    Player* ally = nullptr;
    for (Player* member : GetOtherMembers(bot))
        if (!HasSpellAura(member, SPELL_GROWING_PARANOIA) &&
            (!ally || bot->GetExactDist(member) < bot->GetExactDist(ally)))
            ally = member;

    if (!ally || bot->GetExactDist(ally) < ALLY_NEAR)
        return {};

    float const angle = ally->GetAngle(bot);
    Position spot(ally->GetPositionX() + std::cos(angle) * NEXT_TO_ALLY,
                  ally->GetPositionY() + std::sin(angle) * NEXT_TO_ALLY, ally->GetPositionZ());
    return {true, FindGround(bot, spot) ? spot : ally->GetPosition()};
}
}  // namespace

DungeonRules const RULES_LEGION_DARKHEART_THICKET = {
    .mapId = 1466,
    .strategy = "legion-dht",
    .hazards = HAZARDS,
    .cones = CONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .specialSpot = &FindDarkheartThicketSpot,
};
}  // namespace MopDungeonBots
