/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "Creature.h"
#include "MopCommonShared.h"
#include "Player.h"

// Vault of the Wardens (map 1493), scripts in src/server/scripts/DC/BrokenIsles/VaultOfTheWardens. Amounts from
// spell_dbc for the normal difficulty; a player of 232 has about 91,400 health there. Areas of spells reach 1.5 yd
// further than their radius, by the combat reach of the player; circles that the scripts measure themselves do not.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees the dynamic objects: Tirathon's Furious Blast and Furious Flames (3 yd), Ash'golm's Volcano
//   (2 yd), Glazer's Lingering Gaze (4 yd), Cordana's Deepening Shadows (3 to 14 yd), the Foul Mother's love (4 yd),
//   webs, pitch, Grimhorn's Anguished Souls.
// - Interrupts: Furious Blast (191823) when Dark Energies does not shield him, Sap Soul (200905), Sear (195332).
// - What flies faster than a bot runs: the glaives of Glayvianna (15 yd/s), Glazer's Pulse (12 yd/s), Cordana's
//   Moonglaive (20 yd/s) and fel glaives (8 yd/s, on heroic too the script hits nobody twice within 1.5 s).
// - Tirathon's Swoop strikes in the moment when he turns. Glayvianna's Fel Seeds fly for 2 s without a trace.
// - The lenses, the countermeasures and the statues are gossip creatures, which the engine cannot click. They work by
//   themselves: after 3 s, after 5 s and after 5 s with bots alone.
// - Veiled creatures take a quarter of the damage for up to 3 s: waiting would not be shorter.
// - An imp of the Foul Mother explodes after 4 s below a quarter of its health (194682): it is dead before that.
namespace MopDungeonBots
{
namespace
{
enum VaultOfTheWardensIds : uint32
{
    // On the way
    NPC_FOUL_MOTHER = 98533,
    NPC_FELSWORN_MYRMIDON = 98954,
    NPC_FEL_INFUSED_FURY = 99956,
    NPC_AREA_FEL_SEED = 5900002,
    NPC_AREA_RAZORS = 5900004,
    SPELL_DEAFENING_SCREECH = 191735,        // 2 s cast
    SPELL_FEL_GAZE = 196796,                 // 2 s cast, 5 s channel

    // Tirathon Saltheril
    NPC_TIRATHON = 95885,
    NPC_TIRATHON_HATRED = 96241,
    SPELL_HATRED = 190830,                   // 2 s cast, then a channel of 8 s

    // Inquisitor Tormentorum
    NPC_TORMENTORUM = 96015,
    NPC_FELGUARD_ANNIHILATOR = 99644,
    NPC_SHADOWMOON_TECHNICIAN = 99645,
    NPC_FACELESS_VOIDCASTER = 99651,
    NPC_VOID_TOUCHED_JUGGERNAUT = 99655,
    NPC_DERANGED_MINDFLAYER = 99657,
    NPC_ENORMOUS_STONE_QUILEN = 99675,
    NPC_MOGUSHAN_SECRET_KEEPER = 99676,
    NPC_LINGERING_CORRUPTION = 99678,
    NPC_SHADOWMOON_WARLOCK = 99704,
    SPELL_CORRUPTED_TOUCH = 206019,          // 10 s on one player

    // Ash'golm
    NPC_ASHGOLM = 95886,
    NPC_EMBER = 99233,
    NPC_AREA_LAVA = 5900005,

    // Glazer
    NPC_GLAZER = 95887,
    NPC_LENS = 98082,
    SPELL_BEAM = 201042,                     // from him to the mark or to the first lens
    SPELL_LENS_BEAM = 193373,

    // Cordana Felsong
    NPC_CORDANA = 95888,
    NPC_CREEPING_DOOM = 100336,
    NPC_AVATAR_OF_VENGEANCE = 100351,
    NPC_AVATAR_OF_SHADOW = 104293,
    NPC_AREA_SHADOWS = 5900007,
    SPELL_ELUNES_LIGHT = 192656,             // on the player who carries it
    SPELL_VEILED_IN_SHADOW = 192750,
};

constexpr HazardRule HAZARDS[] = {
    // 3,082 a second and three quarters of all blows miss within 4 yd of her (210202). Her reach is 6 yd, so melee
    // stands outside of it.
    {NPC_FOUL_MOTHER, 5.0f},
    // A seed of Glayvianna goes off when somebody comes within 3 yd (12,278 within 5 yd), else after 30 s.
    {NPC_AREA_FEL_SEED, 4.5f},
    // Razors of a Broodmother: 6 s of root and 9,484 for whoever comes within 4 yd, each player once, for 15 s.
    {NPC_AREA_RAZORS, 5.5f},
    // 13,155 a second within 5 yd of the mark that Tirathon's Hatred follows. It walks 3.5 yd a second.
    {NPC_TIRATHON_HATRED, 7.0f},
    // The first who steps into lava takes it along: 4,742 every 3 s for 9 s, up to four stacks. The pools of a wreath
    // are 2.5 yd wide and lie 5 yd round its middle, those of a fissure are 3.5 yd wide.
    {NPC_AREA_LAVA, 4.5f},
};

constexpr ConeRule CONES[] = {
    // Strips that the scripts measure from the caster: near him a step to the side is a wide angle.
    // 16,664 and 3 s of silence up to 60 yd ahead, 2.5 yd to each side (191743).
    {NPC_FELSWORN_MYRMIDON, SPELL_DEAFENING_SCREECH, 0, 40.0f, 6.0f},
    {NPC_FELSWORN_MYRMIDON, SPELL_DEAFENING_SCREECH, 0, 15.0f, 15.0f},
    {NPC_FELSWORN_MYRMIDON, SPELL_DEAFENING_SCREECH, 0, 7.0f, 60.0f},
    // 9,244 a second and a push of 8 yd, 40 yd ahead, 2 yd to each side. It is rooted meanwhile.
    {NPC_FEL_INFUSED_FURY, SPELL_FEL_GAZE, 0, 38.0f, 6.0f},
    {NPC_FEL_INFUSED_FURY, SPELL_FEL_GAZE, 0, 14.0f, 15.0f},
    {NPC_FEL_INFUSED_FURY, SPELL_FEL_GAZE, 0, 6.0f, 42.0f},
    // 10,524 a second between him and the mark, 2 yd to each side. He is rooted and turns with the mark.
    {NPC_TIRATHON, SPELL_HATRED, 0, 35.0f, 6.0f},
    {NPC_TIRATHON, SPELL_HATRED, 0, 14.0f, 15.0f},
    {NPC_TIRATHON, SPELL_HATRED, 0, 6.0f, 50.0f},
    // 4,742 a second for 3 s, 1.5 yd to each side of the beam. His reach is 14.5 yd, so melee stands far out. Nobody
    // loses anything by walking: he takes 98 % less until the beam comes back to him.
    {NPC_GLAZER, SPELL_BEAM, 0, 20.0f, 10.0f},
    {NPC_GLAZER, SPELL_BEAM, 0, 9.0f, 50.0f},
    {NPC_LENS, SPELL_LENS_BEAM, 0, 20.0f, 10.0f},
    {NPC_LENS, SPELL_LENS_BEAM, 0, 7.0f, 50.0f},
};

constexpr SpreadRule SPREADS[] = {
    // At its end, dispelled or not, 17,102 for everybody within 8 yd of the bearer. Up to three at a time.
    {SPELL_CORRUPTED_TOUCH, 9.5f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // At 71 % and at 41 % three prisoners come out of one of four blocks; those who cast come first.
    {NPC_TORMENTORUM, 0, {NPC_SHADOWMOON_WARLOCK, NPC_SHADOWMOON_TECHNICIAN, NPC_FELGUARD_ANNIHILATOR}},
    {NPC_TORMENTORUM, 0, {NPC_FACELESS_VOIDCASTER, NPC_DERANGED_MINDFLAYER, NPC_VOID_TOUCHED_JUGGERNAUT}},
    {NPC_TORMENTORUM, 0, {NPC_MOGUSHAN_SECRET_KEEPER, NPC_ENORMOUS_STONE_QUILEN, NPC_LINGERING_CORRUPTION}},
    // An ember has a fiftieth of his health, stays where it is and burns somebody every 4 s (195332). One that comes to
    // lie in lava bursts for 11,401 over everybody.
    {NPC_ASHGOLM, 0, {NPC_EMBER}},
    // The Avatar of Shadow keeps the light that finds her; as long as an Avatar of Vengeance lives she takes 98 % less.
    {NPC_CORDANA, 0, {NPC_AVATAR_OF_SHADOW, NPC_AVATAR_OF_VENGEANCE}},
};

Position const CORDANA_CENTER = {4049.91f, -297.43f, -281.42f, 0.0f};
constexpr float CORDANA_ROOM = 60.0f;

SpecialSpot StayHere(Player* bot) { return {true, bot->GetPosition(), false, true}; }

// How far before a wall of ghosts a bot begins to look for the way through.
constexpr float WALL_LOOK_AHEAD = 32.0f;

struct GhostWall
{
    float distance = WALL_LOOK_AHEAD;  // to the bot, along its way
    float facing = 0.0f;
    std::vector<float> sides;          // how far each ghost walks past the bot, to the left and to the right
};

// Creeping Doom (heroic and mythic): a wall of ghosts, 2.5 yd apart, walks 58 yd through the room at 4 yd a second. Who
// touches one gets 28,504 and a throw, with everybody within 5 yd. Five ghosts are missing in the wall: that is the way
// through. The walls come from two or more sides, the nearest one counts.
SpecialSpot FindGapInWall(Player* bot)
{
    constexpr float JUST_PASSED = -2.5f;
    constexpr float FREE_SIDE = 4.0f;
    constexpr float WIDE_GAP = 11.0f;
    constexpr float STAY_WITHIN = 14.0f;

    std::array<GhostWall, 4> walls;
    for (Creature* ghost : GetLiving(bot, NPC_CREEPING_DOOM, 70.0f))
    {
        float const facing = ghost->GetOrientation();
        float const x = bot->GetPositionX() - ghost->GetPositionX();
        float const y = bot->GetPositionY() - ghost->GetPositionY();
        float const ahead = x * std::cos(facing) + y * std::sin(facing);
        if (ahead < JUST_PASSED || ahead > WALL_LOOK_AHEAD)
            continue;

        GhostWall& wall = walls[std::size_t(std::lround(facing / (0.5f * float(M_PI)))) % walls.size()];
        wall.facing = facing;
        wall.distance = std::min(wall.distance, ahead);
        wall.sides.push_back(x * std::sin(facing) - y * std::cos(facing));
    }

    GhostWall& next = *std::min_element(walls.begin(), walls.end(), [](GhostWall const& left, GhostWall const& right)
    {
        return left.distance < right.distance;
    });
    if (next.sides.empty())
        return {};

    std::sort(next.sides.begin(), next.sides.end());
    if (std::none_of(next.sides.begin(), next.sides.end(), [](float side) { return std::fabs(side) < FREE_SIDE; }))
        return next.distance < STAY_WITHIN ? StayHere(bot) : SpecialSpot();

    bool found = false;
    float middle = 0.0f;
    for (std::size_t i = 1; i < next.sides.size(); ++i)
        if (next.sides[i] - next.sides[i - 1] > WIDE_GAP)
        {
            float const between = 0.5f * (next.sides[i] + next.sides[i - 1]);
            if (!found || std::fabs(between) < std::fabs(middle))
                middle = between;
            found = true;
        }

    if (!found)
        return {};

    // To the left of the way the ghosts look.
    float const left = next.facing + 0.5f * float(M_PI);
    Position spot(bot->GetPositionX() + std::cos(left) * middle, bot->GetPositionY() + std::sin(left) * middle,
                  bot->GetPositionZ());
    return FindGround(bot, spot) ? SpecialSpot{true, spot} : SpecialSpot();
}

// Whoever carries Elune's Light is not hurt by the Deepening Shadows (12,327 a second for the others) and drives them
// back by 3.5 yd a second. And while she is veiled and people are in the group, the light within 15 yd of her is what
// finds her.
SpecialSpot FindLightSpot(Player* bot, Creature* cordana)
{
    constexpr float IN_THE_MIDDLE = 1.2f;
    constexpr float NEAR_HER = 10.0f;

    if (!HasSpellAura(bot, SPELL_ELUNES_LIGHT) || GetRole(bot) == ROLE_TANK)
        return {};

    if (HasSpellAura(cordana, SPELL_VEILED_IN_SHADOW))
        return bot->GetExactDist2d(cordana) < NEAR_HER ? SpecialSpot() : SpecialSpot{true, cordana->GetPosition()};

    Creature* shadows = bot->FindNearestCreature(NPC_AREA_SHADOWS, 45.0f);
    if (!shadows)
        return {};

    return bot->GetExactDist2d(shadows) < IN_THE_MIDDLE ? StayHere(bot) : SpecialSpot{true, shadows->GetPosition()};
}

SpecialSpot FindVaultOfTheWardensSpot(Player* bot, SpecialSpot const& /*last*/)
{
    if (!bot->IsInCombat() || bot->GetExactDist(&CORDANA_CENTER) > CORDANA_ROOM)
        return {};

    Creature* cordana = FindEngagedBoss(bot, NPC_CORDANA);
    if (!cordana)
        return {};

    SpecialSpot const gap = FindGapInWall(bot);
    return gap.active ? gap : FindLightSpot(bot, cordana);
}
}  // namespace

DungeonRules const RULES_LEGION_VAULT_OF_THE_WARDENS = {
    .mapId = 1493,
    .strategy = "legion-votw",
    .hazards = HAZARDS,
    .cones = CONES,
    .spreads = SPREADS,
    .priorityAdds = PRIORITY_ADDS,
    .specialSpot = &FindVaultOfTheWardensSpot,
};
}  // namespace MopDungeonBots
