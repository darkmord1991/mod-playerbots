/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <cmath>
#include <iterator>
#include <list>
#include <utility>
#include <vector>

#include "Creature.h"
#include "Group.h"
#include "InstanceScript.h"
#include "MopCommonShared.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Playerbots.h"
#include "SpellInfo.h"
#include "SpellMgr.h"

// Blackwing Descent (map 669). Scripts in src/server/scripts/DC/BlackwingDescent. Percentages are of a bot of level 190
// with 140,000 health. For a raid of bots alone the scripts ask Finkle for his mixture, strike the bell, use the orb,
// throw the hooks at Magmaw, strike the shields of Atramedes, and bring the raid onto Nefarian's platform. Bots count
// as flying there, because it is a lift without a path mesh.
//
// Left to the generic AI or to the scripts on purpose:
// - Magmaw: Lava Spew (12 % three times, for everybody) and Magma Spit have no way out.
// - Omnotron Defense System: the Power Generators would help the raid, but nothing in this port lights them.
// - Maloriak: Arcane Storm (52 % for everybody) and the release of Aberrations are casts to interrupt. The Magma Jets
//   hit 3 yd in a line. The Prime Subjects are for the second tank, they have 7.5 million health.
// - Chimaeron: the Massacre leaves everybody at 1 health if Finkle's machine runs; the rest is up to the healers.
// - Atramedes: the discs of the Sonar Pulse make 6 of 100 sound a second. The flame that follows a player while he
//   flies does no damage in this port. The script strikes a shield for the raid when somebody has 80.
// - Nefarian: the bone warriors have 35 million health, hit weakly and leave after 10 s in this port. Electrocute (53 %
//   for everybody at every tenth of his health) cannot be avoided.
namespace MopDungeonBots
{
namespace
{
enum BlackwingDescentIds : uint32
{
    DATA_BWD_MAGMAW = 0,                        // GetBossState of the instance script
    DATA_BWD_ATRAMEDES = 3,
    DATA_BWD_MALORIAK = 4,
    DATA_BWD_NEFARIANS_END = 5,

    // Trash
    NPC_BWD_CHAINWIELDER = 42649,
    NPC_BWD_SPIRIT_OF_ANGERFORGE = 43119,
    NPC_BWD_SPIRIT_OF_THAURISSAN = 43126,
    NPC_BWD_SPIRIT_OF_IRONSTAR = 43127,
    NPC_BWD_SPIRIT_OF_BURNINGEYE = 43130,
    SPELL_BWD_OVERHEAD_SMASH = 79580,
    SPELL_BWD_WHIRLWIND = 80652,

    // Magmaw
    NPC_BWD_MAGMAW = 41570,
    NPC_BWD_EXPOSED_HEAD = 42347,
    NPC_BWD_PILLAR_OF_FLAME = 41843,
    NPC_BWD_LAVA_PARASITE_1 = 41806,
    NPC_BWD_LAVA_PARASITE_2 = 42321,
    NPC_BWD_ROOM_STALKER = 47196,
    SPELL_BWD_LIGHT_SHOW = 87949,

    // Omnotron Defense System
    NPC_BWD_ARCANOTRON = 42166,
    NPC_BWD_MAGMATRON = 42178,
    NPC_BWD_ELECTRON = 42179,
    NPC_BWD_TOXITRON = 42180,
    NPC_BWD_POISON_BOMB = 42897,
    SPELL_BWD_POWER_CONVERSION = 79729,
    SPELL_BWD_BARRIER = 79582,
    SPELL_BWD_UNSTABLE_SHIELD = 79900,
    SPELL_BWD_POISON_SOAKED_SHELL = 79835,
    SPELL_BWD_LIGHTNING_CONDUCTOR = 79888,

    // Maloriak
    NPC_BWD_MALORIAK = 41378,
    NPC_BWD_ABERRATION = 41440,
    NPC_BWD_PRIME_SUBJECT = 41841,
    NPC_BWD_FLASH_FREEZE = 41576,
    NPC_BWD_ABSOLUTE_ZERO = 41961,
    SPELL_BWD_FIRE_IMBUED = 78896,
    SPELL_BWD_SCORCHING_BLAST = 77679,

    // Chimaeron
    NPC_BWD_CHIMAERON = 43296,
    SPELL_BWD_BREAK = 82881,

    // Atramedes
    NPC_BWD_ATRAMEDES = 41442,
    SPELL_BWD_SONIC_BREATH = 78098,

    // Nefarian and Onyxia
    NPC_BWD_NEFARIAN = 41376,
    NPC_BWD_ONYXIA = 41270,
    NPC_BWD_BONE_WARRIOR = 41918,
    NPC_BWD_CHROMATIC_PROTOTYPE = 41948,
    NPC_BWD_SHADOWBLAZE_FLASHPOINT = 42595,
    NPC_BWD_SHADOWBLAZE = 42596,
    SPELL_BWD_NEFARIAN_IN_THE_AIR = 81582
};

constexpr HazardRule HAZARDS[] = {
    // Magmaw, 2 s before the pillar burns: 53 % every half second within 5 yd.
    {NPC_BWD_PILLAR_OF_FLAME, 8.0f},
    // Toxitron. It walks to one player and bursts there for 54 % within 6 yd.
    {NPC_BWD_POISON_BOMB, 12.0f, 0, true},
    // Maloriak, second phase. The orbs drift to the players: 36 % and a throw within 5 yd.
    {NPC_BWD_ABSOLUTE_ZERO, 8.0f},
    // Nefarian, third phase. The fire spreads from the middle, 5 yd every 4 s: 25 % a second within 4 yd.
    {NPC_BWD_SHADOWBLAZE_FLASHPOINT, 7.0f},
    {NPC_BWD_SHADOWBLAZE, 7.0f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // The eastern dwarves in front of Atramedes, every 35 s for 5 s: 43 % a second within 4 yd. Burningeye starts with
    // it and leaves it to the others when he dies. It is half as fast then, so its tank gets away as well.
    {NPC_BWD_SPIRIT_OF_BURNINGEYE, SPELL_BWD_WHIRLWIND, SPELL_BWD_WHIRLWIND, 0, 9.0f},
    {NPC_BWD_SPIRIT_OF_ANGERFORGE, SPELL_BWD_WHIRLWIND, SPELL_BWD_WHIRLWIND, 0, 9.0f},
    {NPC_BWD_SPIRIT_OF_THAURISSAN, SPELL_BWD_WHIRLWIND, SPELL_BWD_WHIRLWIND, 0, 9.0f},
    {NPC_BWD_SPIRIT_OF_IRONSTAR, SPELL_BWD_WHIRLWIND, SPELL_BWD_WHIRLWIND, 0, 9.0f},
};

constexpr ConeRule CONES[] = {
    // Every 30 s at a random player, 3 s cast: 54 % and a stun of 2 s, 24 degrees and 20 yd.
    {NPC_BWD_CHAINWIELDER, SPELL_BWD_OVERHEAD_SMASH, 0, 20.0f, 24.0f},
    // Atramedes, every 42 s: 14 % and 20 of 100 sound a second for 6 s, 24 degrees through the whole hall, and it
    // follows one player. At 100 sound he throws 18 % twice a second at everybody.
    {NPC_BWD_ATRAMEDES, SPELL_BWD_SONIC_BREATH, 0, 20.0f, 100.0f, CONE_TURN_SEEN},
};

constexpr SpreadRule SPREADS[] = {
    // Electron, 10 s on one player: 14 % every 2 s for everybody within 8 yd.
    {SPELL_BWD_LIGHTNING_CONDUCTOR, 10.5f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Blue phase: Flash Freeze takes 43 % and stuns for 30 s within 5 yd, and the ice that breaks takes 36 % again.
    {NPC_BWD_MALORIAK, 7.0f},
    // Each bomb from the air takes 14 % within 6 yd, every 3 s for half a minute.
    {NPC_BWD_ATRAMEDES, 8.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Only while hooks hold him down, 30 s at a time: his head takes far more damage then.
    {NPC_BWD_MAGMAW, 0, {NPC_BWD_EXPOSED_HEAD}},
    // Several from each pillar, 70,000 health each. They infect whom they hit.
    {NPC_BWD_MAGMAW, 0, {NPC_BWD_LAVA_PARASITE_1, NPC_BWD_LAVA_PARASITE_2}, ROLE_RANGED_DPS},
    {NPC_BWD_TOXITRON, 0, {NPC_BWD_POISON_BOMB}, ROLE_RANGED_DPS},
    // Only from afar: the ice bursts within 5 yd.
    {NPC_BWD_MALORIAK, 0, {NPC_BWD_FLASH_FREEZE}, ROLE_RANGED_DPS},
    // Three at a time, up to eighteen. Each makes the others beside it 20 % stronger.
    {NPC_BWD_MALORIAK, 0, {NPC_BWD_ABERRATION}},
    // At 100 charges Onyxia kills everybody (seven times a bot's health), and each tenth that Nefarian loses gives her
    // 17 of them. So nobody touches him while she lives.
    {NPC_BWD_ONYXIA, 0, {NPC_BWD_ONYXIA}},
    // Each takes the nearest one, that is the one on its own pillar: see FindPillarSpot.
    {NPC_BWD_NEFARIAN, 0, {NPC_BWD_CHROMATIC_PROTOTYPE}, ROLE_TANK | ROLE_DPS},
};

constexpr HoldFireRule HOLD_FIRES[] = {
    // Broken, the Barrier of 300,000 costs everybody 54 %. It lasts for 10 s. The others punish each blow; at present
    // nothing happens, because their spells lost the fields for that in this port.
    {NPC_BWD_MAGMATRON, SPELL_BWD_BARRIER, ROLE_DPS},
    {NPC_BWD_ELECTRON, SPELL_BWD_UNSTABLE_SHIELD, ROLE_DPS},
    {NPC_BWD_TOXITRON, SPELL_BWD_POISON_SOAKED_SHELL, ROLE_DPS},
    {NPC_BWD_ARCANOTRON, SPELL_BWD_POWER_CONVERSION, ROLE_DPS},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    // At two ends of the platform, so that the raid between them stands behind both: their breath takes 25 % (75 % as
    // long as it ticks three times) in 104 degrees and 60 yd.
    {NPC_BWD_ONYXIA, 0, 0, -107.2f, -190.6f, 6.6f, 6.0f},
    {NPC_BWD_NEFARIAN, 0, 0, -107.2f, -258.6f, 6.6f, 6.0f},
};

constexpr TankSwapRule TANK_SWAPS[] = {
    // Every 15 s for 60 s: 26 % more damage and 14 % less healing from each.
    {NPC_BWD_CHIMAERON, SPELL_BWD_BREAK, 2},
};

constexpr IgnoreRule IGNORES[] = {
    // Each golem is awake for 90 s and the next one wakes 45 s after it. They share their health: on to the other one.
    {NPC_BWD_MAGMATRON, SPELL_BWD_BARRIER, ROLE_DPS, true},
    {NPC_BWD_ELECTRON, SPELL_BWD_UNSTABLE_SHIELD, ROLE_DPS, true},
    {NPC_BWD_TOXITRON, SPELL_BWD_POISON_SOAKED_SHELL, ROLE_DPS, true},
    {NPC_BWD_ARCANOTRON, SPELL_BWD_POWER_CONVERSION, ROLE_DPS, true},
    {NPC_BWD_PRIME_SUBJECT, 0, ROLE_DPS},
    // In the air for 31 s.
    {NPC_BWD_ATRAMEDES, 0, ROLE_TANK | ROLE_MELEE_DPS, false, 12.0f},
    // Second phase, 28 yd above the platform. Each tenth of his health that he loses costs everybody 53 %.
    {NPC_BWD_NEFARIAN, 0, ROLE_ALL, false, 12.0f},
    {NPC_BWD_BONE_WARRIOR},
};

constexpr TankSplitRule TANK_SPLITS[] = {
    {{NPC_BWD_ARCANOTRON, NPC_BWD_MAGMATRON, NPC_BWD_ELECTRON, NPC_BWD_TOXITRON}},
    {{NPC_BWD_ONYXIA, NPC_BWD_NEFARIAN}, true},
};

SpecialSpot StayInPlace(Player* bot)
{
    return {true, bot->GetPosition(), false, true};
}

Position GetPointAt(Position const& centre, float distance, float angle)
{
    return Position(centre.GetPositionX() + std::cos(angle) * distance,
                    centre.GetPositionY() + std::sin(angle) * distance, centre.GetPositionZ());
}

// How far the spot lies beside the direction that the unit looks in, to its left; -pi to pi.
float GetSideAngle(Unit* unit, Position const& spot)
{
    float const angle = Position::NormalizeOrientation(unit->GetAngle(&spot) - unit->GetOrientation());
    return angle > float(M_PI) ? angle - 2.0f * float(M_PI) : angle;
}

// Magmaw

struct CrashSide
{
    Position Lit;       // the stalker that is lit only for this side
    Position Safe;      // 9 degrees and more outside of the blow
};

CrashSide const CRASH_SIDES[] = {
    {{-304.2f, -90.2f, 214.2f}, {-338.0f, -30.0f, 211.6f}},
    {{-337.4f, -43.7f, 212.1f}, {-291.0f, -66.0f, 213.5f}},
};
constexpr float CRASH_SCAN = 90.0f;
constexpr float CRASH_GATHERED = 4.0f;

// Only with a player in the raid: a raid of bots alone gets the hooks instead (see above). 96 s after the pull and
// every 95 s: 68 % and a stun of 3 s in 104 degrees from the edge of the pit. For 6 s before, a part of the ground is
// lit. The tank stays; out of his reach Magmaw gets a Molten Tantrum.
SpecialSpot FindMagmawSpot(Player* bot)
{
    if (GetRole(bot) == ROLE_TANK)
        return {};

    for (Creature* stalker : GetLiving(bot, NPC_BWD_ROOM_STALKER, CRASH_SCAN))
        for (CrashSide const& side : CRASH_SIDES)
            if (stalker->GetExactDist2d(&side.Lit) < 1.0f && HasSpellAura(stalker, SPELL_BWD_LIGHT_SHOW))
            {
                if (bot->GetExactDist2d(&side.Safe) < CRASH_GATHERED)
                    return StayInPlace(bot);

                return {true, side.Safe};
            }

    return {};
}

// Maloriak

constexpr float BLAST_INSIDE = 0.14f;           // of the 12 degrees to each side
constexpr float BLAST_OUTSIDE = 0.30f;
constexpr float BLAST_RANGED_BEHIND = 3.0f;
constexpr float BLAST_DEPTH = 9.0f;

// Red phase of 40 s: Scorching Blast at his tank about 20 s after its start and 17 s later, 400,000 in 24 degrees. If
// spell_custom_attr divides it among all who are hit, everybody stands in one line with the tank (29 % for each of
// ten); without that row it kills whom it hits, and only the tank stays there.
SpecialSpot FindMaloriakSpot(Player* bot, Creature* maloriak)
{
    Unit* holder = maloriak->GetVictim();
    if (!holder || holder == bot || GetRole(bot) == ROLE_TANK || !HasSpellAura(maloriak, SPELL_BWD_FIRE_IMBUED))
        return {};

    SpellInfo const* blast = sSpellMgr->GetSpellInfo(SPELL_BWD_SCORCHING_BLAST);
    bool const isShared = blast && blast->HasAttribute(SPELL_ATTR0_CU_SHARE_DAMAGE);
    float const middle = maloriak->GetAngle(holder);
    float const distance = bot->GetExactDist2d(maloriak);
    float side = Position::NormalizeOrientation(maloriak->GetAngle(bot) - middle);
    if (side > float(M_PI))
        side -= 2.0f * float(M_PI);

    if (isShared)
    {
        float const holderDistance = holder->GetExactDist2d(maloriak);
        if (std::abs(side) < BLAST_INSIDE && distance < holderDistance + BLAST_DEPTH)
            return StayInPlace(bot);

        float const behind = (GetRole(bot) & ROLE_RANGED) ? BLAST_RANGED_BEHIND : 0.0f;
        return {true, GetPointAt(maloriak->GetPosition(), holderDistance + behind, middle)};
    }

    if (std::abs(side) > BLAST_OUTSIDE)
        return {};

    return {true, GetPointAt(maloriak->GetPosition(), distance,
                             middle + (side < 0.0f ? -1.0f : 1.0f) * (BLAST_OUTSIDE + 0.1f))};
}

// Atramedes

Position const HALL_MIDDLE = {130.0f, -225.5f, 75.5f};
constexpr float AIR_HEIGHT = 12.0f;             // he hangs 38 yd above the hall
constexpr float AIR_PLACE_DISTANCE = 12.0f;
constexpr float AIR_PLACE_SLACK = 2.0f;

// He flies for 31 s and drops a bomb on every player every 3 s: 14 % and 20 of 100 sound for all within 6 yd. Those who
// stand together below him get the bombs of all of them, and at 100 sound Devastation hits everybody twice a second. So
// each has a place of its own, on rings round the middle of the hall: 1, 6, 12 and 18 places, all 12 yd apart. The dead
// keep theirs, or everybody would change places with each death.
SpecialSpot FindAtramedesSpot(Player* bot, Creature* atramedes)
{
    Group* group = bot->GetGroup();
    if (!group || atramedes->GetPositionZ() - bot->GetPositionZ() < AIR_HEIGHT)
        return {};

    // The healers in the middle, from where they reach everybody.
    std::vector<std::pair<bool, ObjectGuid>> members;
    for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        if (Player* member = ref->GetSource())
            members.emplace_back(GetRole(member) != ROLE_HEALER, member->GetGUID());

    std::sort(members.begin(), members.end());
    auto const own = std::find_if(members.begin(), members.end(), [bot](std::pair<bool, ObjectGuid> const& member)
    {
        return member.second == bot->GetGUID();
    });

    uint32 place = std::distance(members.begin(), own);
    Position spot = HALL_MIDDLE;
    if (place)
    {
        uint32 ring = 1;
        for (--place; place >= ring * 6; ++ring)
            place -= ring * 6;

        spot = GetPointAt(HALL_MIDDLE, ring * AIR_PLACE_DISTANCE, 2.0f * float(M_PI) * place / (ring * 6));
    }

    if (bot->GetExactDist2d(&spot) < AIR_PLACE_SLACK)
        return StayInPlace(bot);

    return {true, spot};
}

// Nefarian

// The platform is a lift, and the raid counts as flying on it: every way there is a straight line at this height. The
// instance script puts back who gets further than 45 yd from the middle.
Position const PLATFORM_MIDDLE = {-107.2f, -224.6f, 6.8f};
constexpr float PLATFORM_RADIUS = 38.0f;
constexpr float PLATFORM_SCAN = 150.0f;

constexpr float PILLAR_MAX_DISTANCE = 44.0f;
constexpr float PILLAR_MAX_Z = 22.0f;
constexpr float PILLAR_SPOT = 3.5f;             // from the prototype to the middle of the platform

constexpr float ONYXIA_BACK_HOLD = 0.38f;       // of the 27 degrees to each side of her tail
constexpr float ONYXIA_CASTER_MIN = 10.0f;
constexpr float ONYXIA_CASTER_MAX = 34.0f;
constexpr float ONYXIA_CASTER_SLACK = 6.0f;
constexpr float NEFARIAN_FRONT = 1.08f;         // half of 104 degrees and a margin
constexpr float NEFARIAN_FRONT_EXIT = 1.3f;

Position ClampToPlatform(Position const& spot)
{
    float const distance = PLATFORM_MIDDLE.GetExactDist2d(&spot);
    if (distance <= PLATFORM_RADIUS)
        return Position(spot.GetPositionX(), spot.GetPositionY(), PLATFORM_MIDDLE.GetPositionZ());

    return GetPointAt(PLATFORM_MIDDLE, PLATFORM_RADIUS, PLATFORM_MIDDLE.GetAngle(&spot));
}

// The place of the bot among all living members: first the tanks, then the healers, then the others.
std::size_t GetRaidIndex(Player* bot)
{
    std::vector<Player*> members = GetOtherMembers(bot);
    members.push_back(bot);
    std::sort(members.begin(), members.end(), [](Player* left, Player* right)
    {
        return std::make_pair(GetRole(left), left->GetGUID()) < std::make_pair(GetRole(right), right->GetGUID());
    });
    return std::distance(members.begin(), std::find(members.begin(), members.end(), bot));
}

// Second phase, at most 150 s. Three prototypes (1.5 million health) stand on pillars 40 yd from the middle, and each
// casts Blast Nova every 13 s: 4 s, and then 29 % for everybody every 2 s for half a minute, until somebody interrupts
// it. So a third of the raid goes to each of them.
SpecialSpot FindPillarSpot(Player* bot, std::vector<Creature*> const& prototypes)
{
    Creature* own = prototypes[GetRaidIndex(bot) % prototypes.size()];
    if (!own->IsAlive())
    {
        // Its own is dead: on to the nearest one.
        own = nullptr;
        for (Creature* prototype : prototypes)
            if (prototype->IsAlive() && (!own || bot->GetExactDist2d(prototype) < bot->GetExactDist2d(own)))
                own = prototype;
    }

    if (!own)
        return {};

    // They come flying from the walls of the room and jump down.
    if (own->GetExactDist2d(&PLATFORM_MIDDLE) > PILLAR_MAX_DISTANCE || own->GetPositionZ() > PILLAR_MAX_Z)
        return StayInPlace(bot);

    Position const spot = GetPointAt(own->GetPosition(), PILLAR_SPOT, own->GetAngle(&PLATFORM_MIDDLE));
    if (bot->GetExactDist(&spot) < 1.5f)
        return StayInPlace(bot);

    return {true, spot, true};
}

// First phase. In front of Onyxia are her claws and her breath (25 % and more in 104 degrees), so the raid stands
// behind her. Every 22 s she strikes to both sides as well, five times 17 % outside of 54 degrees behind her. Those
// strikes do no damage at present, because the script waits for a hook that the core does not have; the place is right
// for both.
SpecialSpot FindOnyxiaSpot(Player* bot, Creature* onyxia)
{
    float const back = Position::NormalizeOrientation(onyxia->GetOrientation() + float(M_PI));
    float const distance = bot->GetExactDist2d(onyxia);
    float reach = bot->GetMeleeRange(onyxia) - 1.0f;
    bool isPlaced = distance <= reach + 1.0f;
    if (GetRole(bot) & ROLE_RANGED)
    {
        // Behind her where the middle of the platform is nearest: from there healers reach the tanks at both ends.
        float const toMiddle = onyxia->GetExactDist2d(&PLATFORM_MIDDLE) *
                               std::cos(onyxia->GetAngle(&PLATFORM_MIDDLE) - back);
        reach = std::clamp(toMiddle, ONYXIA_CASTER_MIN, ONYXIA_CASTER_MAX);
        isPlaced = std::abs(distance - reach) < ONYXIA_CASTER_SLACK;
    }

    if (isPlaced && std::abs(GetSideAngle(onyxia, *bot)) > float(M_PI) - ONYXIA_BACK_HOLD)
        return StayInPlace(bot);

    Position const spot = ClampToPlatform(GetPointAt(onyxia->GetPosition(), reach, back));
    if (bot->GetExactDist(&spot) < 1.5f)
        return StayInPlace(bot);

    return {true, spot, true};
}

// Third phase: out of Nefarian's front, to the nearer side that is still on the platform.
SpecialSpot FindNefarianSpot(Player* bot, Creature* nefarian)
{
    float const side = GetSideAngle(nefarian, *bot);
    if (std::abs(side) > NEFARIAN_FRONT)
        return {};

    float const nearSide = side < 0.0f ? -1.0f : 1.0f;
    float const distance = bot->GetExactDist2d(nefarian);
    for (float const turn : {nearSide, -nearSide})
    {
        Position const spot = ClampToPlatform(GetPointAt(
            nefarian->GetPosition(), distance, nefarian->GetOrientation() + turn * NEFARIAN_FRONT_EXIT));
        if (std::abs(GetSideAngle(nefarian, spot)) > NEFARIAN_FRONT)
            return {true, spot, true};
    }

    return {};
}

SpecialSpot FindPlatformSpot(Player* bot, Creature* nefarian)
{
    // With the dead ones, or everybody would change places when the first one dies.
    std::list<Creature*> found;
    bot->GetCreatureListWithEntryInGrid(found, NPC_BWD_CHROMATIC_PROTOTYPE, PLATFORM_SCAN);
    if (!found.empty() && HasSpellAura(nefarian, SPELL_BWD_NEFARIAN_IN_THE_AIR))
    {
        std::vector<Creature*> prototypes(found.begin(), found.end());
        std::sort(prototypes.begin(), prototypes.end(), [](Creature* left, Creature* right)
        {
            return left->GetGUID() < right->GetGUID();
        });
        return FindPillarSpot(bot, prototypes);
    }

    std::list<Creature*> const onyxias = GetLiving(bot, NPC_BWD_ONYXIA, PLATFORM_SCAN);
    Creature* onyxia = onyxias.empty() ? nullptr : onyxias.front();
    if (nefarian->GetVictim() == bot || (onyxia && onyxia->GetVictim() == bot))
        return {};

    if (onyxia)
        return FindOnyxiaSpot(bot, onyxia);

    return FindNefarianSpot(bot, nefarian);
}

SpecialSpot FindBlackwingDescentSpot(Player* bot, SpecialSpot const& /*last*/)
{
    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance || !bot->IsInCombat())
        return {};

    if (instance->GetBossState(DATA_BWD_MAGMAW) == IN_PROGRESS)
        return FindMagmawSpot(bot);

    if (instance->GetBossState(DATA_BWD_ATRAMEDES) == IN_PROGRESS)
    {
        Creature* atramedes = FindEngagedBoss(bot, NPC_BWD_ATRAMEDES);
        return atramedes ? FindAtramedesSpot(bot, atramedes) : SpecialSpot();
    }

    if (instance->GetBossState(DATA_BWD_MALORIAK) == IN_PROGRESS)
    {
        Creature* maloriak = FindEngagedBoss(bot, NPC_BWD_MALORIAK);
        return maloriak ? FindMaloriakSpot(bot, maloriak) : SpecialSpot();
    }

    if (instance->GetBossState(DATA_BWD_NEFARIANS_END) != IN_PROGRESS ||
        bot->GetExactDist2d(&PLATFORM_MIDDLE) > PLATFORM_RADIUS + 10.0f)
        return {};

    // He flies above the platform while Onyxia fights, and is not in the fight himself yet.
    std::list<Creature*> const nefarians = GetLiving(bot, NPC_BWD_NEFARIAN, PLATFORM_SCAN);
    return nefarians.empty() ? SpecialSpot() : FindPlatformSpot(bot, nefarians.front());
}
}  // namespace

DungeonRules const RULES_CATA_BWD = {
    .mapId = 669,
    .strategy = "cata-bwd",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .holdFires = HOLD_FIRES,
    .tankSpots = TANK_SPOTS,
    .tankSwaps = TANK_SWAPS,
    .ignores = IGNORES,
    .tankSplits = TANK_SPLITS,
    .specialSpot = &FindBlackwingDescentSpot,
};
}  // namespace MopDungeonBots
