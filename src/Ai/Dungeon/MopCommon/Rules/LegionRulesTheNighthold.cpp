/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <vector>

#include "Creature.h"
#include "EncounterHelpers.h"
#include "GameObject.h"
#include "InstanceScript.h"
#include "MopCommonShared.h"
#include "Player.h"
#include "Playerbots.h"
#include "WorldSession.h"

// The Nighthold (map 1530). Scripts in src/server/scripts/DC/BrokenIsles/TheNighthold. Percentages are of a bot of
// level 255 with 200,000 health. Most blows are capped for bots by the scripts (SpareBot). The circles that the scripts
// measure with GetFighters reach 1.5 yd further, by the combat reach of the player.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees Gul'dan's pools of hellfire (206581), the embers (221605) and the Well of Souls (206939): the
//   only real ground effects in this raid. All other circles lie under a helper creature (12999) and need a row.
// - Skorpyron: Shockwave costs 5 % (7 % heroic), less than the way behind a shard. The Arcane Tethers of bots end after
//   12 s, and a tank who walks out of them leads him to the end of his leash (36 yd from the middle).
// - Anomaly: the script takes the rift for bots. Time bombs, Temporal Orbs: small.
// - Trilliax: the beam passes everybody once (12 %). Slices, feast and scrubbers are played by the script.
// - Aluriel: Annihilate gives a bot tank 7 % a blow, 4 % with somebody in front of him. Mark of Frost
//   hurts neighbours by 1,387; the two who carry it have to touch, so nobody walks away. Who leaves the Frozen Tempest
//   freezes.
// - Etraeus: novas, ejections and Absolute Zero. The star signs (heroic) are paired by the script for bots.
// - Tel'arn: the rings of the sun (10 %), spores, Call of Night, the last explosion of Controlled Chaos (30 yd, 15 %).
// - Krosus: the script lets a bot within 12 yd catch the pitch.
// - Tichondrius: the swarms, the brands (10 %), Ring of Shadows (1 % a second), Burning Soul, the essences.
// - Elisande: the rings (12 % once), the star, the beam, Ablating Explosion, the bursts and the fields.
// - Gul'dan: bots get out of the Bonds by themselves. Fel Scythe: alone a tank loses 30 % every 40 s, with others 13 %
//   every 10 s, so nobody stands with him. Hand and obelisk (17 and 10 %) show the same mark as Krosus' harmless one.
//   Black Harvest and the souls are played by the script.
// - Torm's cone (25 %, he dies in a few seconds) and Jarin's brand.
namespace MopDungeonBots
{
namespace
{
constexpr uint32 NIGHTHOLD_MAP = 1530;

enum NightholdIds : uint32
{
    // The boss states of the instance script, as far as FindNightholdSpot needs them
    ENCOUNTER_NIGHTHOLD_KROSUS             = 6,
    ENCOUNTER_NIGHTHOLD_TICHONDRIUS        = 7,
    ENCOUNTER_NIGHTHOLD_ELISANDE           = 8,

    // Lies under every circle of the scripts; the look on it tells which one it is.
    NPC_NIGHTHOLD_MARK                     = 12999,

    // Trash
    NPC_NIGHTHOLD_FULMINANT                = 111081,
    SPELL_FULMINANT_FULMINATE              = 221164,
    SPELL_SLUDGE_POOL_LOOK                 = 41290,

    // Skorpyron
    NPC_SKORPYRON                          = 102263,
    NPC_SKORPYRON_SCORPID                  = 103217,
    NPC_SKORPYRON_VOLATILE_SCORPID         = 103224,
    SPELL_SKORPYRON_FOCUSED_BLAST          = 204471,
    SPELL_SKORPYRON_VULNERABLE             = 204459,

    // Chronomatic Anomaly
    NPC_ANOMALY                            = 104415,
    NPC_ANOMALY_WANING_PARTICLE            = 104676,
    NPC_ANOMALY_FRAGMENTED_PARTICLE        = 114671,
    SPELL_ANOMALY_CHRONOMETRIC_PARTICLES   = 206607,

    // Trilliax
    NPC_TRILLIAX                           = 104288,
    SPELL_TRILLIAX_ARCANE_SLASH            = 206641,
    SPELL_TRILLIAX_POOL_LOOK               = 175047,

    // Aluriel
    NPC_ALURIEL                            = 104881,
    NPC_ALURIEL_ICY_ENCHANTMENT            = 107237,
    NPC_ALURIEL_FIERY_ENCHANTMENT          = 107285,
    NPC_ALURIEL_ARCANE_ENCHANTMENT         = 107287,
    NPC_ALURIEL_ARCANE_ORB                 = 107510,
    SPELL_ALURIEL_ANNIHILATED              = 215458,
    SPELL_ALURIEL_FROST_GROUND_LOOK        = 212734,
    SPELL_ALURIEL_FIRE_GROUND_LOOK         = 213276,
    SPELL_ALURIEL_ARCANE_GROUND_LOOK       = 213328,
    SPELL_ALURIEL_ARCANE_ORB_LOOK          = 213519,

    // Etraeus
    NPC_ETRAEUS                            = 103758,
    NPC_ETRAEUS_THING                      = 104880,
    NPC_ETRAEUS_VOIDLING                   = 104688,
    SPELL_ETRAEUS_GRAVITATIONAL_PULL       = 205984,
    SPELL_ETRAEUS_FELBURST                 = 206388,
    SPELL_ETRAEUS_FELFLAME_LOOK            = 169040,

    // Tel'arn
    NPC_TELARN                             = 104528,
    NPC_TELARN_SOLARIST                    = 109038,
    NPC_TELARN_NATURALIST                  = 109041,
    NPC_TELARN_PARASITIC_LASHER            = 109075,
    NPC_TELARN_PLASMA_SPHERE               = 109804,
    SPELL_TELARN_RECURSIVE_STRIKES         = 218503,
    SPELL_TELARN_CONTROLLED_CHAOS_1        = 218463,
    SPELL_TELARN_CONTROLLED_CHAOS_2        = 218466,

    // Krosus
    NPC_KROSUS                             = 101002,
    NPC_KROSUS_BURNING_EMBER               = 104262,
    DATA_KROSUS_WALKWAY_1                  = 300,       // GetGameObject: the first of the four sections of the bridge
    SPELL_KROSUS_SEARING_BRAND             = 206677,
    SPELL_KROSUS_SLAM                      = 205862,
    SPELL_KROSUS_FEL_BEAM                  = 205370,
    SPELL_KROSUS_DARK_ZONE_LOOK            = 64469,
    SPELL_KROSUS_ORB_OF_DESTRUCTION        = 205344,

    // Tichondrius
    NPC_TICHONDRIUS                        = 103685,
    NPC_TICHONDRIUS_TAINTED_BLOOD          = 108934,
    NPC_TICHONDRIUS_FEL_SPIRE              = 108625,
    NPC_TICHONDRIUS_CARRION_NIGHTMARE      = 108739,
    NPC_TICHONDRIUS_BLOODFANG              = 104326,
    NPC_TICHONDRIUS_SPELLGUARD             = 108591,
    NPC_TICHONDRIUS_WATCHER                = 108593,
    SPELL_TICHONDRIUS_FEAST_OF_BLOOD       = 208230,
    SPELL_TICHONDRIUS_ECHOES_OF_THE_VOID   = 213531,
    SPELL_TICHONDRIUS_CARRION_NIGHTMARE    = 215988,
    SPELL_TICHONDRIUS_NETHER_ZONE_LOOK     = 216026,

    // Elisande
    NPC_ELISANDE                           = 106643,
    NPC_ELISANDE_RECURSIVE_ELEMENTAL       = 105299,
    NPC_ELISANDE_EXPEDIENT_ELEMENTAL       = 105301,
    SPELL_ELISANDE_ABLATION                = 209615,
    SPELL_ELISANDE_ABLATED                 = 211887,
    SPELL_ELISANDE_SINGULARITY_LOOK        = 209500,
    SPELL_ELISANDE_EPOCHERIC_ORB_MARK      = 213956,

    // Gul'dan
    NPC_GULDAN                             = 104154,
    NPC_GULDAN_KURAZMAL                    = 104537,
    NPC_GULDAN_EYE                         = 105630,
    NPC_GULDAN_EMPOWERED_EYE               = 106545,
    NPC_GULDAN_DREADLORD_1                 = 105295,
    NPC_GULDAN_DREADLORD_2                 = 107232,
    NPC_GULDAN_DREADLORD_3                 = 107233,
    SPELL_GULDAN_SHATTER_ESSENCE           = 206675,
    SPELL_GULDAN_FEL_EFFLUX                = 206514,
    SPELL_GULDAN_EYE_TARGET                = 221728,
    SPELL_GULDAN_FLAMES_WARNING            = 221606,
    SPELL_GULDAN_FLAMES_BURNING            = 221603,
    SPELL_GULDAN_STORM_1                   = 167819,
    SPELL_GULDAN_STORM_2                   = 167935,
    SPELL_GULDAN_STORM_3                   = 177380
};

constexpr HazardRule HAZARDS[] = {
    // The Putrid Sludges before Trilliax. 6,144 a second within 3 yd for 20 s.
    {NPC_NIGHTHOLD_MARK, 5.0f, SPELL_SLUDGE_POOL_LOOK},
    // Trilliax. 6,144 a second within 4 yd for 90 s, up to ten of them.
    {NPC_NIGHTHOLD_MARK, 6.0f, SPELL_TRILLIAX_POOL_LOOK},
    // Aluriel. 5,033 a second within 5 yd, and they stay until she brings them to life.
    {NPC_NIGHTHOLD_MARK, 7.0f, SPELL_ALURIEL_FROST_GROUND_LOOK},
    {NPC_NIGHTHOLD_MARK, 7.0f, SPELL_ALURIEL_FIRE_GROUND_LOOK},
    {NPC_NIGHTHOLD_MARK, 7.0f, SPELL_ALURIEL_ARCANE_GROUND_LOOK},
    // It drifts through the hall. 5 % a second within 8 yd.
    {NPC_ALURIEL_ARCANE_ORB, 10.0f, SPELL_ALURIEL_ARCANE_ORB_LOOK},
    // Etraeus. 5,448 a second within 3 yd for five minutes, up to eight of them.
    {NPC_NIGHTHOLD_MARK, 5.0f, SPELL_ETRAEUS_FELFLAME_LOOK},
    // Tichondrius. 3 % a second within 4 yd for 30 s.
    {NPC_NIGHTHOLD_MARK, 6.0f, SPELL_TICHONDRIUS_NETHER_ZONE_LOOK},
    // Elisande. 8 yd, 6 to 8 % a second; it shrinks with every blow and is gone after ten. The melee share them and
    // close it in a second or two, a lone caster would take all ten.
    {NPC_NIGHTHOLD_MARK, 10.0f, SPELL_ELISANDE_SINGULARITY_LOOK, false, ROLE_RANGED},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Trash before the Anomaly. 47,730 within 15 yd after 5 s.
    {NPC_NIGHTHOLD_FULMINANT, SPELL_FULMINANT_FULMINATE, 0, 0, 17.0f, ROLE_NOT_TANK},

    // Tel'arn. Three explosions of 3 s each at the place of a far fighter, 10 % within 10, 20 and 30 yd.
    {NPC_NIGHTHOLD_MARK, SPELL_TELARN_CONTROLLED_CHAOS_1, 0, 0, 12.0f, ROLE_NOT_TANK},
    {NPC_NIGHTHOLD_MARK, SPELL_TELARN_CONTROLLED_CHAOS_2, 0, 0, 22.0f, ROLE_NOT_TANK},

    // Gul'dan. 35 % of the tank's health every 40 s, only if he is still within 10 yd, and both bodies count (20 yd).
    {NPC_GULDAN_KURAZMAL, SPELL_GULDAN_SHATTER_ESSENCE, 0, 0, 21.0f, ROLE_TANK},
    // Third phase, every 60 to 94 s: 10, 20 and 30 yd, 2 s each, 22 % together. The fourth one (38 yd) leaves nothing
    // but the rim of the platform.
    {NPC_GULDAN, SPELL_GULDAN_STORM_1, 0, 0, 12.5f},
    {NPC_GULDAN, SPELL_GULDAN_STORM_2, 0, 0, 22.5f},
    {NPC_GULDAN, SPELL_GULDAN_STORM_3, 0, 0, 32.5f},
};

constexpr ConeRule CONES[] = {
    // All three are lines, so near the caster the arc has to be wider: the first row is for the melee.
    // Skorpyron. 7 yd to each side after 4 s: 14 %, heroic 19 %, every 33 s.
    {NPC_SKORPYRON, SPELL_SKORPYRON_FOCUSED_BLAST, 0, 36.0f, 14.0f},
    {NPC_SKORPYRON, SPELL_SKORPYRON_FOCUSED_BLAST, 0, 20.0f, 60.0f},
    // Gul'dan. 5 yd to each side, twelve times 2 % in 6 s.
    {NPC_GULDAN, SPELL_GULDAN_FEL_EFFLUX, 0, 60.0f, 8.0f},
    {NPC_GULDAN, SPELL_GULDAN_FEL_EFFLUX, 0, 20.0f, 65.0f},
    // Tichondrius' night. 4.5 yd to each side through the whole hall: 16 %, heroic 23 %, every 8 s. Nobody is near it.
    {NPC_TICHONDRIUS_CARRION_NIGHTMARE, SPELL_TICHONDRIUS_CARRION_NIGHTMARE, 0, 10.0f, 100.0f},
};

constexpr SpreadRule SPREADS[] = {
    // Etraeus' tank lifts off and comes down again after 10 s: 10 % of everybody within 5 yd.
    {SPELL_ETRAEUS_GRAVITATIONAL_PULL, 8.0f},
    // Gul'dan. Up to four eyes, 2 % a second from each for 8 s on everybody within 8 yd of its target.
    {SPELL_GULDAN_EYE_TARGET, 10.0f},
    // 3 % a second within 8 yd, up to three carriers; it warns for 3 s and burns for 3 s.
    {SPELL_GULDAN_FLAMES_WARNING, 10.0f},
    {SPELL_GULDAN_FLAMES_BURNING, 10.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Burst of Time: 7,512 (heroic 10,739) within 6 yd of three to five players every 4 or 5 s, without a cap. In a
    // group everybody takes all of them.
    {NPC_ANOMALY, 8.0f, ROLE_RANGED},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Skorpyron. Without his shell he takes twice the damage for 15 s; otherwise the scorpids first.
    {NPC_SKORPYRON, SPELL_SKORPYRON_VULNERABLE, {NPC_SKORPYRON}},
    {NPC_SKORPYRON, 0, {NPC_SKORPYRON_VOLATILE_SCORPID, NPC_SKORPYRON_SCORPID}},

    // Anomaly. Each particle hits the whole raid every 5 s, 20 % harder each time, and stands there until somebody
    // kills it. The big one leaves the rift that ends Power Overwhelming.
    {NPC_ANOMALY, 0, {NPC_ANOMALY_WANING_PARTICLE, NPC_ANOMALY_FRAGMENTED_PARTICLE}},

    // Aluriel. Each hits the whole raid every 3 s, and they stay when the phase is over. Heroic: the arcane ones
    // explode after 30 s.
    {NPC_ALURIEL, 0, {NPC_ALURIEL_ARCANE_ENCHANTMENT, NPC_ALURIEL_FIERY_ENCHANTMENT, NPC_ALURIEL_ICY_ENCHANTMENT}},

    {NPC_ETRAEUS, 0, {NPC_ETRAEUS_VOIDLING, NPC_ETRAEUS_THING}},

    // Tel'arn. It hunts one player.
    {NPC_TELARN, 0, {NPC_TELARN_PARASITIC_LASHER}},

    // Krosus. 12,582 for somebody every 4 s, until it dies. The melee stay with him (FindKrosusSpot).
    {NPC_KROSUS, 0, {NPC_KROSUS_BURNING_EMBER}, ROLE_RANGED_DPS},

    // Tichondrius. The bloods strike whom he has bitten and heal themselves with it. The others come with the night.
    {NPC_TICHONDRIUS, 0,
        {NPC_TICHONDRIUS_TAINTED_BLOOD, NPC_TICHONDRIUS_BLOODFANG, NPC_TICHONDRIUS_WATCHER,
         NPC_TICHONDRIUS_SPELLGUARD}},

    // Elisande. The first hits everybody for 5,473 every 4.5 s, the second its victim for 13,656 every 4 s, both 5 %
    // harder each time.
    {NPC_ELISANDE, 0, {NPC_ELISANDE_EXPEDIENT_ELEMENTAL, NPC_ELISANDE_RECURSIVE_ELEMENTAL}},

    // Gul'dan. An eye with full energy (after 40 s) makes a second one.
    {NPC_GULDAN, 0, {NPC_GULDAN_EMPOWERED_EYE, NPC_GULDAN_EYE}},
    // Heroic
    {NPC_GULDAN, 0, {NPC_GULDAN_DREADLORD_1, NPC_GULDAN_DREADLORD_2, NPC_GULDAN_DREADLORD_3}},
};

// The same numbers as in the scripts (RelieveTank), which give the boss to the other tank as well. The rows keep the
// first tank from taunting him back.
constexpr TankSwapRule TANK_SWAPS[] = {
    // 1,444 every 2 s for each stack, 120 s; the ninth bursts.
    {NPC_ANOMALY, SPELL_ANOMALY_CHRONOMETRIC_PARTICLES, 4},
    // 35 % more damage for each stack, 30 s.
    {NPC_TRILLIAX, SPELL_TRILLIAX_ARCANE_SLASH, 2},
    // Annihilate leaves it for 90 s: her swings hit him 25 % harder, a player 75 %.
    {NPC_ALURIEL, SPELL_ALURIEL_ANNIHILATED},
    // He is in the air for 10 s.
    {NPC_ETRAEUS, SPELL_ETRAEUS_GRAVITATIONAL_PULL},
    // Third phase. It burns harder with each stack.
    {NPC_ETRAEUS, SPELL_ETRAEUS_FELBURST, 8},
    // 15 % more from the next one for each stack, 10 s.
    {NPC_TELARN, SPELL_TELARN_RECURSIVE_STRIKES, 5},
    // 2,744 a second for each stack, 18 s, every 4 s.
    {NPC_KROSUS, SPELL_KROSUS_SEARING_BRAND, 3},
    // 15 % more physical damage for each stack, 30 s.
    {NPC_TICHONDRIUS, SPELL_TICHONDRIUS_FEAST_OF_BLOOD, 2},
    // 1,844 a second for each stack, 10 s.
    {NPC_ELISANDE, SPELL_ELISANDE_ABLATION, 3},
    // Third pass. It stays for ten minutes.
    {NPC_ELISANDE, SPELL_ELISANDE_ABLATED, 4},
};

constexpr IgnoreRule IGNORES[] = {
    // They stand still or hunt one player whatever a tank does, and have no victim that a tank could free: they would
    // draw him and the boss across the hall.
    {NPC_ANOMALY_WANING_PARTICLE, 0, ROLE_TANK},
    {NPC_ANOMALY_FRAGMENTED_PARTICLE, 0, ROLE_TANK},
    {NPC_TELARN_PARASITIC_LASHER, 0, ROLE_TANK},
    {NPC_TICHONDRIUS_TAINTED_BLOOD, 0, ROLE_TANK},
    {NPC_GULDAN_EYE, 0, ROLE_TANK},
    {NPC_GULDAN_EMPOWERED_EYE, 0, ROLE_TANK},
    // It burns down by itself and bursts where it dies.
    {NPC_TELARN_PLASMA_SPHERE},
    // Krosus smashes the bridge if nobody stands before him. The embers lie up to 90 yd behind the melee.
    {NPC_KROSUS_BURNING_EMBER, 0, ROLE_TANK | ROLE_MELEE_DPS},
};

constexpr TankSplitRule TANK_SPLITS[] = {
    // From the second phase on he is two or three bodies that share their health.
    {{NPC_TELARN, NPC_TELARN_SOLARIST, NPC_TELARN_NATURALIST}},
};

// Krosus

// The bridge as in boss_krosus_dc.cpp (BridgeStart, BridgeAngle, OnBridge). Every place is so many yards along it from
// the sea (depth) and to the left of its middle (side).
constexpr float KROSUS_BRIDGE_X = -123.65f;
constexpr float KROSUS_BRIDGE_Y = 2778.91f;
constexpr float KROSUS_BRIDGE_Z = 3.17f;
constexpr float KROSUS_BRIDGE_ANGLE = float(M_PI) / 6.0f;
constexpr float KROSUS_BRIDGE_HALF_WIDTH = 11.0f;
// Whoever has fallen into the sea comes back at 122 yd.
constexpr float KROSUS_BRIDGE_END = 135.0f;

struct KrosusSection
{
    float Edge;     // where it begins
    float Melee;    // under his fists, within his reach, and as near to the next section as both allow
};

constexpr KrosusSection KROSUS_SECTIONS[] = {{0.0f, 24.5f}, {47.0f, 55.0f}, {76.0f, 85.0f}, {103.0f, 113.5f}};

constexpr float KROSUS_MELEE_SIDE = 3.5f;
// The beam takes 21.2 yd of one side and 0.8 yd of the other.
constexpr float KROSUS_BEAM_SAFE_SIDE = 2.0f;
constexpr float KROSUS_BEAM_GOAL_SIDE = 5.0f;
// WarnOfBeam lays its marks exactly here, one every 14 yd; those of the pitch look the same and lie anywhere.
constexpr float KROSUS_BEAM_MARK_SIDE = 10.2f;
constexpr float KROSUS_BEAM_MARK_SCAN = 28.0f;
constexpr float KROSUS_EDGE_MARGIN = 3.0f;
constexpr float KROSUS_EDGE_GOAL = 6.0f;
constexpr float KROSUS_ORB_DEPTH = 115.0f;
constexpr float KROSUS_ARRIVED = 1.0f;

float GetBridgeDepth(Position const& place)
{
    return (place.GetPositionX() - KROSUS_BRIDGE_X) * std::cos(KROSUS_BRIDGE_ANGLE) +
           (place.GetPositionY() - KROSUS_BRIDGE_Y) * std::sin(KROSUS_BRIDGE_ANGLE);
}

float GetBridgeSide(Position const& place)
{
    return (place.GetPositionY() - KROSUS_BRIDGE_Y) * std::cos(KROSUS_BRIDGE_ANGLE) -
           (place.GetPositionX() - KROSUS_BRIDGE_X) * std::sin(KROSUS_BRIDGE_ANGLE);
}

Position GetBridgePlace(float depth, float side)
{
    float const x = std::cos(KROSUS_BRIDGE_ANGLE);
    float const y = std::sin(KROSUS_BRIDGE_ANGLE);
    return Position(KROSUS_BRIDGE_X + depth * x - side * y, KROSUS_BRIDGE_Y + depth * y + side * x, KROSUS_BRIDGE_Z);
}

// The half that he burns with this cast: 1 left, -1 right, 0 none.
int32 GetBurningHalf(Player* bot, Creature* krosus)
{
    if (!IsCasting(krosus, SPELL_KROSUS_FEL_BEAM))
        return 0;

    int32 balance = 0;
    for (Creature* mark : GetLiving(bot, NPC_NIGHTHOLD_MARK, KROSUS_BEAM_MARK_SCAN))
    {
        float const side = GetBridgeSide(mark->GetPosition());
        if (std::abs(std::abs(side) - KROSUS_BEAM_MARK_SIDE) < 0.2f && HasSpellAura(mark, SPELL_KROSUS_DARK_ZONE_LOOK))
            balance += side > 0.0f ? 1 : -1;
    }

    return balance > 0 ? 1 : balance < 0 ? -1 : 0;
}

// The section that the raid has to stand on: the foremost one, or the next one while he casts the Slam that breaks it
// (it is cracked after the second one). A person who is still on a broken section after a second falls into the sea
// and loses half of the health, a bot is set on the next section. Nothing if the bridge cannot be found.
std::optional<uint32> GetKrosusSection(Player* bot, Creature* krosus, bool& isBreaking)
{
    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance)
        return std::nullopt;

    uint32 const count = uint32(std::size(KROSUS_SECTIONS));
    for (uint32 section = 0; section < count; ++section)
    {
        GameObject* bridge = instance->GetGameObject(DATA_KROSUS_WALKWAY_1 + section);
        if (!bridge)
            return std::nullopt;

        GameObjectDestructibleState const state = bridge->GetDestructibleState();
        if (state == GO_DESTRUCTIBLE_DESTROYED)
            continue;

        // With the last section the fight is lost.
        isBreaking = section + 1 < count && state == GO_DESTRUCTIBLE_DAMAGED && IsCasting(krosus, SPELL_KROSUS_SLAM);
        return section + (isBreaking ? 1 : 0);
    }

    return std::nullopt;
}

// He stands in the sea and looks along the bridge, so the generic step behind him would lead into the water. The tanks
// and the melee stand under his fists all the time: caught fists cost the raid 12 % instead of up to 30 %. Everybody
// leaves the half that burns (25 % after 4 s, heroic 3 s) and the section that breaks. The orb hits everybody after 5 s
// for up to 25 %, less for every yard, so its carrier runs to the land.
SpecialSpot FindKrosusSpot(Player* bot)
{
    Creature* krosus = FindEngagedBoss(bot, NPC_KROSUS);
    if (!krosus)
        return {};

    float const depth = GetBridgeDepth(bot->GetPosition());
    float const side = GetBridgeSide(bot->GetPosition());
    if (depth > KROSUS_BRIDGE_END || std::abs(side) > 2.0f * KROSUS_BRIDGE_HALF_WIDTH ||
        std::abs(bot->GetPositionZ() - KROSUS_BRIDGE_Z) > 4.0f)
        return {};

    bool isBreaking = false;
    std::optional<uint32> const section = GetKrosusSection(bot, krosus, isBreaking);
    if (!section)
        return {};

    int32 const burning = GetBurningHalf(bot, krosus);
    float const edge = KROSUS_SECTIONS[*section].Edge;
    float goalDepth = depth;
    float goalSide = side;
    bool isBound = isBreaking || burning;
    if (GetRole(bot) & (ROLE_TANK | ROLE_MELEE_DPS))
    {
        // Nine places on each side, less than a yard apart
        uint32 const number = bot->GetGUID().GetCounter();
        goalDepth = KROSUS_SECTIONS[*section].Melee - 0.7f * float(number / 2 % 3);
        goalSide = (number % 2 ? 1.0f : -1.0f) * (KROSUS_MELEE_SIDE + 0.8f * float(number / 6 % 3));
        if (burning)
            goalSide = -float(burning) * std::abs(goalSide);
        isBound = true;
    }
    else
    {
        if (HasSpellAura(bot, SPELL_KROSUS_ORB_OF_DESTRUCTION))
        {
            goalDepth = std::max(depth, KROSUS_ORB_DEPTH);
            isBound = true;
        }
        else if (*section && depth < edge + KROSUS_EDGE_MARGIN)
        {
            goalDepth = edge + KROSUS_EDGE_GOAL;
            isBound = true;
        }

        if (burning && side * float(burning) > -KROSUS_BEAM_SAFE_SIDE)
            goalSide = -float(burning) * KROSUS_BEAM_GOAL_SIDE;
    }

    if (!isBound)
        return {};

    // Straight on: a path would lead along sections that are no more, or down to the sea.
    Position const goal =
        GetBridgePlace(goalDepth, std::clamp(goalSide, -KROSUS_BRIDGE_HALF_WIDTH, KROSUS_BRIDGE_HALF_WIDTH));
    return {true, goal, true, bot->GetExactDist2d(&goal) < KROSUS_ARRIVED};
}

// Tichondrius

constexpr float TICHONDRIUS_SPIRE_SCAN = 60.0f;

// Echoes of the Void: 18 % in 8 s, heroic 25 %, every 65 s. A spire on the line between him and a player keeps them off
// (IsBehind: 10 yd behind it, 2.5 yd to each side). The melee stay with him.
SpecialSpot FindTichondriusSpot(Player* bot)
{
    if (!(GetRole(bot) & ROLE_RANGED))
        return {};

    Creature* tichondrius = FindEngagedBoss(bot, NPC_TICHONDRIUS, SPELL_TICHONDRIUS_ECHOES_OF_THE_VOID);
    if (!tichondrius)
        return {};

    Creature* nearest = nullptr;
    for (Creature* spire : GetLiving(bot, NPC_TICHONDRIUS_FEL_SPIRE, TICHONDRIUS_SPIRE_SCAN))
        if (!nearest || bot->GetExactDist2d(spire) < bot->GetExactDist2d(nearest))
            nearest = spire;

    if (!nearest)
        return {};

    // Not all on one point
    uint32 const number = bot->GetGUID().GetCounter();
    float const behind = 3.0f + 1.5f * float(number % 3);
    float const aside = 1.2f * (float(number / 3 % 3) - 1.0f);
    float const angle = tichondrius->GetAngle(nearest);
    Position const spot(nearest->GetPositionX() + std::cos(angle) * behind - std::sin(angle) * aside,
                        nearest->GetPositionY() + std::sin(angle) * behind + std::cos(angle) * aside,
                        nearest->GetPositionZ());
    return {true, spot, false, bot->GetExactDist2d(&spot) < 1.0f};
}

// Elisande

// The marks lie up to 35 yd from the middle of the hall, all round it.
constexpr float ELISANDE_ORB_SCAN = 75.0f;
constexpr float ELISANDE_ORB_LONGEST_WAY = 45.0f;
// EpochericCatchRadius 3
constexpr float ELISANDE_ORB_ARRIVED = 1.5f;
constexpr float ELISANDE_ORB_CAUGHT = 4.0f;
constexpr float ELISANDE_SINGULARITY_REACH = 9.5f;

// Second pass, and as echoes once more in the third: two to four Epocheric Orbs come down after 15 s, 25 to 35 yd from
// the middle. One that nobody catches costs the whole raid 8 %. The script lets a bot within 12 yd catch it, but the
// raid stands round the middle. So the nearest healer or caster goes to each of them; he pays the 8 % alone.
SpecialSpot FindElisandeSpot(Player* bot, SpecialSpot const& last)
{
    if (!(GetRole(bot) & ROLE_RANGED))
        return {};

    std::vector<Position> goals;
    std::vector<Position> singularities;
    for (Creature* mark : GetLiving(bot, NPC_NIGHTHOLD_MARK, ELISANDE_ORB_SCAN))
    {
        if (HasSpellAura(mark, SPELL_ELISANDE_EPOCHERIC_ORB_MARK))
            goals.push_back(mark->GetPosition());
        else if (HasSpellAura(mark, SPELL_ELISANDE_SINGULARITY_LOOK))
            singularities.push_back(mark->GetPosition());
    }

    // Ten blows of a singularity are worse than the orb.
    std::erase_if(goals, [&](Position const& goal)
    {
        return bot->GetExactDist2d(&goal) > ELISANDE_ORB_LONGEST_WAY ||
               std::any_of(singularities.begin(), singularities.end(), [&goal](Position const& singularity)
               {
                   return goal.GetExactDist2d(&singularity) < ELISANDE_SINGULARITY_REACH;
               });
    });
    if (goals.empty())
        return {};

    auto const goTo = [bot](Position const& goal) -> SpecialSpot
    {
        return {true, goal, false, bot->GetExactDist2d(&goal) < ELISANDE_ORB_ARRIVED};
    };

    // Who has set out for one goes on to it.
    if (last.active)
        for (Position const& goal : goals)
            if (last.spot.GetExactDist2d(&goal) < 0.5f)
                return goTo(goal);

    std::vector<Player*> const members = GetOtherMembers(bot);
    Position const* nearest = nullptr;
    for (Position const& goal : goals)
    {
        float const distance = bot->GetExactDist2d(&goal);
        bool const isTaken = std::any_of(members.begin(), members.end(), [&](Player* member)
        {
            float const theirs = member->GetExactDist2d(&goal);
            if (!member->GetSession()->IsBot())
                return theirs < ELISANDE_ORB_CAUGHT;

            return theirs < distance && (GetRole(member) & ROLE_RANGED);
        });
        if (!isTaken && (!nearest || distance < bot->GetExactDist2d(nearest)))
            nearest = &goal;
    }

    return nearest ? goTo(*nearest) : SpecialSpot();
}

SpecialSpot FindNightholdSpot(Player* bot, SpecialSpot const& last)
{
    if (!bot->IsInCombat())
        return {};

    std::optional<uint32> const encounter = EncounterHelpers::GetBossInProgress(bot, NIGHTHOLD_MAP);
    if (!encounter)
        return {};

    switch (*encounter)
    {
        case ENCOUNTER_NIGHTHOLD_KROSUS:
            return FindKrosusSpot(bot);
        case ENCOUNTER_NIGHTHOLD_TICHONDRIUS:
            return FindTichondriusSpot(bot);
        case ENCOUNTER_NIGHTHOLD_ELISANDE:
            return FindElisandeSpot(bot, last);
        default:
            return {};
    }
}
}  // namespace

DungeonRules const RULES_LEGION_THE_NIGHTHOLD = {
    .mapId = NIGHTHOLD_MAP,
    .strategy = "legion-nh",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSwaps = TANK_SWAPS,
    .ignores = IGNORES,
    .tankSplits = TANK_SPLITS,
    .specialSpot = &FindNightholdSpot,
};
}  // namespace MopDungeonBots
