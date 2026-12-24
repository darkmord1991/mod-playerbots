/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <cmath>

#include "Creature.h"
#include "GameTime.h"
#include "MopCommonShared.h"
#include "Player.h"

// Stormstout Brewery (map 961), scripts in src/server/scripts/DC/Pandaria/StormstoutBrewery. Radii: SpellRadius.dbc,
// cone angles: Spell::SelectImplicitConeTargets.
//
// Left to the generic AI on purpose:
// - The pools of the Fizzy Brew Alementals (59482 with 116168, 5 yd): AvoidAoeAction sees them.
// - Yan-Zhu's Brew Bolt (115652) only comes when nobody stands in melee reach of him.
// - His Wall of Suds and the Yeasty and Sudsy Alementals: nothing summons them in our port.
namespace MopDungeonBots
{
namespace
{
enum StormstoutBreweryIds : uint32
{
    // Ook-Ook
    NPC_OOK_OOK = 56637,
    NPC_ROLLING_BARREL = 56682,
    SPELL_GROUND_POUND = 106807,             // 1.5 s cast, 3 s channel, 106808 hits and stuns every second

    // Hoptallus
    NPC_HOPTALLUS = 56717,
    NPC_EXPLOSIVE_HOPPER = 56718,
    SPELL_FURLWIND = 112992,                 // 2.5 s cast, 10 s
    SPELL_CARROT_BREATH = 112944,            // 3 s cast, 15 s, 112945 hits twice a second
    SPELL_BLINKING_EXPLOSION_FUSE = 114290,  // on a Hopper that casts Explosive Brew (114291, 5 s)

    // Yan-Zhu the Uncasked and Uncle Gao's waves before him
    NPC_YAN_ZHU = 59479,
    NPC_BUBBLING_ALEMENTAL = 59521,
    NPC_BUBBLE_SHIELD = 65522,
    SPELL_BUBBLE_SHIELD_YAN_ZHU = 106563,    // -10 % damage taken for each living shield
    SPELL_BUBBLE_SHIELD_ALEMENTAL = 128708,  // -15 %
    SPELL_BLOAT = 106546,                    // 30 s on one player
    SPELL_BLACKOUT_BREW = 106851,            // a stack more each second of standing, ten knock the player out
    SPELL_CARBONATION = 115003,              // 20 s on him: silence and damage for everybody on the floor
    NPC_FIZZY_BUBBLE = 59799,
    SPELL_FIZZY_BUBBLES = 114459,            // the clicker flies for 20 s
};

constexpr HazardRule HAZARDS[] = {
    // Brew Explosion (106648) reaches 4 yd: 50,000 and 10 % more damage taken. The barrel goes off about 5.5 yd from
    // a player.
    {NPC_ROLLING_BARREL, 6.0f},
    // Explosive Brew reaches 10 yd, 30,000 and a stun. The tank holds still, the Hoppers run after it anyway.
    {NPC_EXPLOSIVE_HOPPER, 11.0f, SPELL_BLINKING_EXPLOSION_FUSE, false, ROLE_NOT_TANK},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Furlwind: 112993 has 8 yd. He walks after his target at 30 % speed meanwhile.
    {NPC_HOPTALLUS, SPELL_FURLWIND, SPELL_FURLWIND, 0, 12.0f},
};

constexpr ConeRule CONES[] = {
    // Ground Pound: 104 degrees in all, 30 yd. He turns to his victim when the cast begins and then keeps the
    // facing, so the tank gets out as well.
    {NPC_OOK_OOK, SPELL_GROUND_POUND, SPELL_GROUND_POUND, 52.0f, 30.0f},
    // Carrot Breath: 60 degrees in all, 30 yd. He follows a carrot that circles round him to either side, about 32
    // degrees a second. During the cast he still looks at the tank, so only the aura counts.
    {NPC_HOPTALLUS, 0, SPELL_CARROT_BREATH, 30.0f, 30.0f, CONE_TURN_SEEN},
};

constexpr SafeZoneRule SAFE_ZONES[] = {
    // Further out than about 13 yd nobody is faster than the breath: everybody comes near during the cast.
    {NPC_HOPTALLUS, SPELL_CARROT_BREATH, SPELL_CARROT_BREATH, NPC_HOPTALLUS, 10.0f, 11.0f, ROLE_ALL, 8.0f},
};

constexpr SpreadRule SPREADS[] = {
    // Bloat: Gushing Brew (106560) sprays 8 yd out of the player's front and back, 20,000 twice a second. The
    // stalkers that spray are friendly, the generic AI does not see them.
    {SPELL_BLOAT, 10.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // A Hopper lights its fuse 3-5 s after it joins the fight.
    {NPC_HOPTALLUS, 0, {NPC_EXPLOSIVE_HOPPER}},
    // The shields float 8 yd above Yan-Zhu and 3 yd above an alemental: out of reach for melee.
    {NPC_YAN_ZHU, SPELL_BUBBLE_SHIELD_YAN_ZHU, {NPC_BUBBLE_SHIELD}, ROLE_RANGED_DPS},
    {NPC_BUBBLING_ALEMENTAL, SPELL_BUBBLE_SHIELD_ALEMENTAL, {NPC_BUBBLE_SHIELD}, ROLE_RANGED_DPS},
};

constexpr UseRule USES[] = {
    // Six bubbles stand round Yan-Zhu when Carbonation begins. FindStormstoutSpot takes the rider up.
    {NPC_YAN_ZHU, SPELL_CARBONATION, NPC_FIZZY_BUBBLE, false, SPELL_FIZZY_BUBBLES, 30.0f},
    // A click on a barrel sends it at Ook-Ook: 50,000 and 10 % more damage taken. Only one that rolls past anyway.
    {NPC_OOK_OOK, 0, NPC_ROLLING_BARREL, false, 0, 9.0f, 1, ROLE_RANGED_DPS},
};

// Yan-Zhu's tasting room.
Position const TASTING_ROOM = {-703.4f, 1162.4f, 166.2f, 0.0f};
constexpr float TASTING_ROOM_RADIUS = 40.0f;
// Carbonation spares who floats more than 4.9 yd above him (CarbonationSafeHeight).
constexpr float BUBBLE_HEIGHT = 6.0f;
constexpr uint32 BREW_STACKS_START = 6;
constexpr uint32 BREW_STACKS_STOP = 2;
constexpr float BREW_STEP = 7.0f;

// Up on a Fizzy Bubble while Carbonation lasts, and down again.
SpecialSpot FindBubbleSpot(Player* bot)
{
    if (bot->GetExactDist2d(&TASTING_ROOM) > TASTING_ROOM_RADIUS ||
        bot->GetPositionZ() < TASTING_ROOM.GetPositionZ() - 3.0f)
        return {};

    float const x = bot->GetPositionX();
    float const y = bot->GetPositionY();
    Creature* yanZhu = FindEngagedBoss(bot, NPC_YAN_ZHU);
    if (yanZhu && HasSpellAura(yanZhu, SPELL_CARBONATION) && HasSpellAura(bot, SPELL_FIZZY_BUBBLES))
        return {true, Position(x, y, yanZhu->GetPositionZ() + BUBBLE_HEIGHT), true};

    float const ground = bot->GetMapHeight(x, y, bot->GetPositionZ());
    if (ground > INVALID_HEIGHT && bot->GetPositionZ() > ground + 2.0f)
        return {true, Position(x, y, ground), true};

    return {};
}

// Blackout Brew: walk in short steps round the target until most stacks are gone (each step takes about one). Stout
// Brew Alementals cast it too.
SpecialSpot FindBrewSpot(Player* bot, SpecialSpot const& last)
{
    uint32 const stacks = GetSpellStacks(bot, SPELL_BLACKOUT_BREW);
    if (stacks <= BREW_STACKS_STOP || (stacks < BREW_STACKS_START && !last.active))
        return {};

    // The step that runs now goes on.
    if (bot->isMoving() || !bot->IsStopped())
        return {true, bot->GetPosition(), false, true};

    Unit* centre = bot->GetVictim();
    if (!centre)
        centre = FindEngagedBoss(bot, NPC_YAN_ZHU);

    float const radius = centre ? std::clamp(bot->GetExactDist2d(centre), 4.0f, 20.0f) : BREW_STEP;
    float const base = centre ? centre->GetAngle(bot) : bot->GetOrientation();
    // To and fro, so that nobody goes all the way round.
    float const side = (GameTime::GetGameTime().count() / 4) % 2 ? 1.0f : -1.0f;
    for (float const direction : {side, -side})
    {
        float const angle = base + direction * std::min(BREW_STEP / radius, 1.5f);
        Position spot = bot->GetPosition();
        if (centre)
            spot.Relocate(centre->GetPositionX() + std::cos(angle) * radius,
                          centre->GetPositionY() + std::sin(angle) * radius);
        else
            spot.Relocate(bot->GetPositionX() + std::cos(angle) * radius,
                          bot->GetPositionY() + std::sin(angle) * radius);

        if (FindGround(bot, spot) && bot->GetExactDist2d(&spot) > 2.0f)
            return {true, spot};
    }

    return {};
}

SpecialSpot FindStormstoutSpot(Player* bot, SpecialSpot const& last)
{
    SpecialSpot const bubble = FindBubbleSpot(bot);
    return bubble.active ? bubble : FindBrewSpot(bot, last);
}
}  // namespace

DungeonRules const RULES_STORMSTOUT_BREWERY = {
    .mapId = 961,
    .strategy = "mop-ssb",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .safeZones = SAFE_ZONES,
    .spreads = SPREADS,
    .priorityAdds = PRIORITY_ADDS,
    .uses = USES,
    .specialSpot = &FindStormstoutSpot,
};
}  // namespace MopDungeonBots
