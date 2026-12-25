/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <cmath>

#include "Creature.h"
#include "GameObject.h"
#include "MopCommonShared.h"
#include "Player.h"
#include "Spell.h"
#include "SpellAuraEffects.h"
#include "SpellAuras.h"

// Eye of Azshara (map 1456), scripts in src/server/scripts/DC/BrokenIsles/EyeOfAzshara. Amounts from spell_dbc for the
// normal difficulty; a player of 230 has about 90,000 health there. Areas of spells reach 1.5 yd further than their
// radius, by the combat reach of the player; circles that the scripts measure themselves do not.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees Parjesh's Quicksand (192041, 4 yd) and Serpentrix' Toxic Puddles (191856, 3 yd).
// - Lady Hatecoil: the globules. The curse of a bot bursts them on all sides (spell_eoa_curse_of_the_witch). The
//   Monsoons (99852, heroic) throw each player up once without real damage, and the one who runs from it would run for
//   30 s.
// - King Deepbeard's first Quake hits at the moment when the marks appear. His tank stays in the Ground Slam: it comes
//   down round the tank's own feet, 16.5 yd are too far for 2.5 s.
// - Wrath of Azshara: Lightning Strikes (4 yd, nothing shows them before), Crushing Depths (the script counts a bot as
//   two sharers), Raging Storms (only if nobody is within 56 yd of her), the pool (it only pushes people out).
// - The Impaling Spear: the script spares the tank and a healing bot.
// - Armorshell (196175) of the Mak'rana: who beats the shield down hurts everybody (14,000), but waiting costs more.
namespace MopDungeonBots
{
namespace
{
enum EyeOfAzsharaIds : uint32
{
    // On the way
    NPC_HATECOIL_STORMWEAVER = 91783,
    NPC_MAKRANA_SILTWALKER = 91790,
    SPELL_STORM = 196870,                    // 1.5 s cast, 12 s channel; Mystic Ssa'veh has it too
    SPELL_SPRAY_SAND = 196127,               // 1.5 s cast, 4 s channel

    // Warlord Parjesh
    NPC_PARJESH = 91784,
    NPC_HATECOIL_SHELLBREAKER = 97264,
    NPC_HATECOIL_CRESTRIDER = 97269,
    SPELL_CRASHING_WAVE = 191900,            // 2.5 s cast
    SPELL_IMPALING_SPEAR_MARK = 192094,      // 5 s on one player

    // Lady Hatecoil
    NPC_LADY_HATECOIL = 91789,
    GO_SAND_DUNE = 244690,
    SPELL_STATIC_NOVA = 193597,              // 4 s cast

    // King Deepbeard
    NPC_DEEPBEARD = 91797,
    NPC_CALL_THE_SEAS = 97844,
    NPC_QUAKE = 97916,
    SPELL_GROUND_SLAM = 193093,              // 2.5 s cast
    SPELL_GASEOUS_BUBBLES = 193018,          // 20 s on everybody
    SPELL_AFTERSHOCK_LOOK = 193167,          // 4 s on the mark of a Quake

    // Serpentrix
    NPC_SERPENTRIX = 91808,
    NPC_BLAZING_HYDRA_SPAWN = 97259,
    NPC_ARCANE_HYDRA_SPAWN = 97260,

    // Wrath of Azshara
    NPC_WRATH_OF_AZSHARA = 96028,
    NPC_MYSTIC_SSAVEH = 98173,
    NPC_MYSTIC_TORNADO = 97673,
    NPC_ARCANE_BOMB = 97691,
    NPC_TIDAL_WAVE = 97739,
    SPELL_MASSIVE_DELUGE = 192617,           // 5 s cast
    SPELL_TIDAL_WAVE_AREA = 192753,          // on the wave as long as it rolls
    SPELL_ARCANE_BOMB = 192706,              // 15 s, magic: the bomb follows its bearer
};

constexpr HazardRule HAZARDS[] = {
    // 14,805 and a throw for whoever comes within 3 yd (TornadoRadius), each player once. One beside every player, they
    // wander for 25 s.
    {NPC_MYSTIC_TORNADO, 5.0f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // 12,690 within 10 yd every 2 s, six times (196871). The caster stands still for it.
    {NPC_HATECOIL_STORMWEAVER, SPELL_STORM, 0, 0, 13.0f},
    {NPC_MYSTIC_SSAVEH, SPELL_STORM, 0, 0, 13.0f},
};

constexpr ConeRule CONES[] = {
    // 16,423 a second for 4 s in 30 yd and 30 degrees (196129). It does not turn while it channels.
    {NPC_MAKRANA_SILTWALKER, SPELL_SPRAY_SAND, 0, 18.0f, 32.0f},
    // He turns to his victim, holds the facing and runs 25 yd: 29,859 to everybody within 5 yd of the line
    // (WaveHalfWidth). On heroic the quicksand lies there afterwards. Near him 5 yd to the side is a wide angle.
    {NPC_PARJESH, SPELL_CRASHING_WAVE, 0, 75.0f, 9.0f},
    {NPC_PARJESH, SPELL_CRASHING_WAVE, 0, 34.0f, 27.0f},
    // 31,547 within 15 yd of a place 14 yd ahead of him (SlamDistance).
    {NPC_DEEPBEARD, SPELL_GROUND_SLAM, 0, 100.0f, 10.0f, 0, ROLE_NOT_TANK},
    {NPC_DEEPBEARD, SPELL_GROUND_SLAM, 0, 76.0f, 31.0f, 0, ROLE_NOT_TANK},
    // 37,638 within 15 yd of the place where her victim stood when the cast began; she faces it. Her reach is 56 yd, so
    // a tank bot stands about that far out. The first row is for a tank nearer to her.
    {NPC_WRATH_OF_AZSHARA, SPELL_MASSIVE_DELUGE, 0, 45.0f, 33.0f},
    {NPC_WRATH_OF_AZSHARA, SPELL_MASSIVE_DELUGE, 0, 24.0f, 75.0f},
    // A wall 12 yd wide that rolls straight on, 10 yd a second: 11,844, every 20 s, in the last part every 6 s.
    {NPC_TIDAL_WAVE, 0, SPELL_TIDAL_WAVE_AREA, 55.0f, 9.0f},
    {NPC_TIDAL_WAVE, 0, SPELL_TIDAL_WAVE_AREA, 28.0f, 25.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Focused Lightning hits everybody, and each of them hurts all others within 5 yd (193624, 5,123).
    {NPC_LADY_HATECOIL, 6.5f},
    // Poison Spit flies to everybody every 8 s and hits within 6 yd (191847, 8,788).
    {NPC_SERPENTRIX, 8.5f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // The Crestrider heals (197502). New ones come every 28 s and stay until they are dead.
    {NPC_PARJESH, 0, {NPC_HATECOIL_CRESTRIDER, NPC_HATECOIL_SHELLBREAKER}},
    // His other heads: what hurts them hurts him as well (202680). The Arcane one hits harder with every cast (192007).
    {NPC_SERPENTRIX, 0, {NPC_ARCANE_HYDRA_SPAWN, NPC_BLAZING_HYDRA_SPAWN}},
    // With nobody in his reach for 3 s he rampages: 8,788 twice a second. The heads must not keep the tank.
    {NPC_SERPENTRIX, 0, {NPC_SERPENTRIX}, ROLE_TANK, 1, false, false, false, false, 100.0f},
};

// The arenas lie 200 yd and more apart, so a bot is near one boss only. The nagas stand round the Wrath.
Position const PARJESH_CENTER = {-3682.64f, 4417.02f, 32.44f, 0.0f};
Position const HATECOIL_CENTER = {-3443.38f, 4590.50f, 0.0f, 0.0f};
Position const DEEPBEARD_CENTER = {-3454.89f, 4158.99f, 29.18f, 0.0f};
Position const SERPENTRIX_CENTER = {-3250.7f, 4429.4f, -2.8f, 0.0f};
Position const WRATH_CENTER = {-3487.3f, 4385.6f, -3.6f, 0.0f};
constexpr float ARENA_RADIUS = 65.0f;
constexpr float DEEPBEARD_RADIUS = 75.0f;
constexpr float SERPENTRIX_RADIUS = 110.0f;
constexpr float RITUAL_RADIUS = 130.0f;

// A circle that a bot has to leave or to stay out of.
struct Circle
{
    Position centre;
    float radius;
};

Position PointFrom(Position const& centre, float angle, float distance)
{
    return Position(centre.GetPositionX() + std::cos(angle) * distance,
                    centre.GetPositionY() + std::sin(angle) * distance, centre.GetPositionZ());
}

SpecialSpot StayHere(Player* bot) { return {true, bot->GetPosition(), false, true}; }

bool IsFree(std::vector<Circle> const& circles, Position const& spot)
{
    return std::none_of(circles.begin(), circles.end(), [&spot](Circle const& circle)
    {
        return circle.centre.GetExactDist2d(&spot) < circle.radius;
    });
}

// The nearest place outside of all circles, if the bot stands in one.
SpecialSpot FindFreeSpot(Player* bot, std::vector<Circle> const& circles, SpecialSpot const& last)
{
    if (IsFree(circles, *bot))
        return {};

    if (last.active && !last.hold && bot->isMoving() && IsFree(circles, last.spot))
        return last;

    GroundLooks looks(bot);
    for (float const distance : {4.0f, 8.0f, 12.0f, 16.0f})
        for (uint32 i = 0; i < 8; ++i)
        {
            Position spot = PointFrom(*bot, float(i) * float(M_PI) / 4.0f, distance);
            if (IsFree(circles, spot) && looks.Find(spot) && IsFree(circles, spot))
                return {true, spot};
        }

    return {};
}

// Impaling Spear: six seconds of stun with 15,049 every two seconds for a bot. One of his helpers between him and the
// marked player catches the spear instead and takes twice the damage for 14 s.
SpecialSpot FindSpearSpot(Player* bot)
{
    if (!HasSpellAura(bot, SPELL_IMPALING_SPEAR_MARK))
        return {};

    Creature* parjesh = FindEngagedBoss(bot, NPC_PARJESH);
    if (!parjesh)
        return {};

    Creature* shield = nullptr;
    for (Creature* helper : GetLiving(bot, {NPC_HATECOIL_SHELLBREAKER, NPC_HATECOIL_CRESTRIDER}, 40.0f))
        if (!shield || bot->GetExactDist2d(helper) < bot->GetExactDist2d(shield))
            shield = helper;

    if (!shield)
        return {};

    Position spot = PointFrom(*shield, parjesh->GetAngle(shield), 4.0f);
    return FindGround(bot, spot) ? SpecialSpot{true, spot} : SpecialSpot();
}

// Static Nova: 30,472 and three seconds of stun for everybody in the water. A bot within 10 yd of a sand dune is safe
// (DuneRadiusForBots). Her other spells blow the dunes away, 19 of them lie there at the start.
SpecialSpot FindDuneSpot(Player* bot)
{
    if (!FindEngagedBoss(bot, NPC_LADY_HATECOIL, SPELL_STATIC_NOVA))
        return {};

    GameObject* dune = bot->FindNearestGameObject(GO_SAND_DUNE, 60.0f, true);
    if (!dune)
        return {};

    if (bot->GetExactDist2d(dune) < 9.0f)
        return StayHere(bot);

    Position spot = PointFrom(*dune, dune->GetAngle(bot), 7.0f);
    return {true, FindGround(bot, spot) ? spot : dune->GetPosition()};
}

// Gaseous Bubbles take up 15,408; one that is left after 20 s bursts for 15,022 over everybody, up to 75,000 in all. So
// who carries one steps out of nothing, and at the end goes into the wandering water (902 four times a second within
// 3 yd) to use it up. The others leave the water and the marks where the Aftershock strikes (15,022 within 5 yd).
SpecialSpot FindDeepbeardSpot(Player* bot, SpecialSpot const& last)
{
    constexpr int32 BUBBLE_TIME_LEFT = 11000;
    constexpr float WATER_MIDDLE = 1.0f;

    if (!FindEngagedBoss(bot, NPC_DEEPBEARD))
        return {};

    if (Aura const* bubble = GetSpellAura(bot, SPELL_GASEOUS_BUBBLES))
    {
        // The tank's bubble goes with the blows.
        if (bubble->GetDuration() > BUBBLE_TIME_LEFT || GetRole(bot) == ROLE_TANK)
            return {};

        Creature* water = bot->FindNearestCreature(NPC_CALL_THE_SEAS, 30.0f);
        if (!water)
            return {};

        return bot->GetExactDist2d(water) < WATER_MIDDLE ? StayHere(bot) : SpecialSpot{true, water->GetPosition()};
    }

    std::vector<Circle> circles;
    for (Creature* place : GetLiving(bot, {NPC_QUAKE, NPC_CALL_THE_SEAS}, 25.0f))
        if (place->GetEntry() == NPC_CALL_THE_SEAS)
            circles.push_back({place->GetPosition(), 4.5f});
        else if (HasSpellAura(place, SPELL_AFTERSHOCK_LOOK))
            circles.push_back({place->GetPosition(), 6.5f});

    return FindFreeSpot(bot, circles, last);
}

// He goes down twice and comes up in another sinkhole, up to 121 yd away. The generic AI lets go of enemies that are
// further than 100 yd away, and 13 s after that he rampages.
SpecialSpot FindSerpentrixSpot(Player* bot)
{
    constexpr float FAR_AWAY = 55.0f;
    constexpr float NEAR_HIM = 15.0f;

    Creature* serpentrix = bot->FindNearestCreature(NPC_SERPENTRIX, 160.0f);
    if (!serpentrix || !serpentrix->IsInCombat() || bot->GetExactDist2d(serpentrix) < FAR_AWAY)
        return {};

    return {true, PointFrom(*serpentrix, serpentrix->GetAngle(bot), NEAR_HIM)};
}

// Arcane Bomb: 15 s after the mark it goes off, 27,284 and six seconds of stun within 10 yd (192708). It hangs over its
// bearer and is nearly as fast; once a healer has taken the mark off it stays where it is.
SpecialSpot FindBombSpot(Player* bot, SpecialSpot const& last)
{
    constexpr int32 BOMB_TIME_LEFT = 4500;
    constexpr float BOMB_RADIUS = 13.0f;

    if (HasSpellAura(bot, SPELL_ARCANE_BOMB))
        return {};

    std::vector<Circle> circles;
    for (Creature* bomb : GetLiving(bot, NPC_ARCANE_BOMB, 30.0f))
        if (Spell* fuse = bomb->GetCurrentSpell(CURRENT_GENERIC_SPELL))
            if (fuse->GetCastTimeRemaining() < BOMB_TIME_LEFT)
                circles.push_back({bomb->GetPosition(), BOMB_RADIUS});

    return circles.empty() ? SpecialSpot() : FindFreeSpot(bot, circles, last);
}

SpecialSpot FindEyeOfAzsharaSpot(Player* bot, SpecialSpot const& last)
{
    if (!bot->IsInCombat())
        return {};

    if (bot->GetExactDist2d(&PARJESH_CENTER) < ARENA_RADIUS)
        return FindSpearSpot(bot);
    if (bot->GetExactDist2d(&HATECOIL_CENTER) < ARENA_RADIUS)
        return FindDuneSpot(bot);
    if (bot->GetExactDist2d(&DEEPBEARD_CENTER) < DEEPBEARD_RADIUS)
        return FindDeepbeardSpot(bot, last);
    if (bot->GetExactDist2d(&SERPENTRIX_CENTER) < SERPENTRIX_RADIUS)
        return FindSerpentrixSpot(bot);

    return bot->GetExactDist2d(&WRATH_CENTER) < RITUAL_RADIUS ? FindBombSpot(bot, last) : SpecialSpot();
}
}  // namespace

DungeonRules const RULES_LEGION_EYE_OF_AZSHARA = {
    .mapId = 1456,
    .strategy = "legion-eoa",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .specialSpot = &FindEyeOfAzsharaSpot,
};
}  // namespace MopDungeonBots
