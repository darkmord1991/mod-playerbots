/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonShared.h"
#include "Player.h"

#include <cmath>

// The Arcway (map 1516), scripts in src/server/scripts/DC/BrokenIsles/TheArcway. Radii and cones: spell_dbc and
// spell_cone. A bot of level 245 has about 200,000 health. The scripts let no single hit take more than a part of a
// bot's health (5 to 25 %, UpdateField and SpareBot); what hits every second or in a heap adds up all the same.
//
// Left to the generic AI or to the scripts on purpose:
// - Everything that burns on the ground is an area of the core: Ivanyr's Nether Link (196806), Corstilax' orb (220500),
//   Xakal's wake (220441), Nal'tira's venom (200036), the oozes' puddles (193942). AvoidAoeAction sees them.
// - Corstilax' Quarantine: a bot nearby breaks it after three seconds without a click. His pools of energy make a bot
//   faster, and Cleansing Force stuns only those who stand within 15 yd at its end.
// - Nal'tira's Tangled Web tears by itself after seven seconds, 36,000 for each of the two.
// - Xakal's felbats land at the group and have 130,000 health. His Wicked Slam hits everybody.
// - Vandros' chrono shards (16,000 within 10 yd, but up to three at once: bots would run about all the time), his bombs
//   and rings (10,000). After the Banish in Time the script brings bots back.
namespace MopDungeonBots
{
namespace
{
enum TheArcwayIds : uint32
{
    // Ivanyr
    SPELL_VOLATILE_MAGIC = 196562,          // 6 s on two players

    // Corstilax
    NPC_CORSTILAX = 98205,
    NPC_SUPPRESSION_PROTOCOL = 99628,
    SPELL_CLEANSING_FORCE = 196115,         // 2 s cast, 8 s channel, the blow comes at the end

    // General Xakal
    NPC_XAKAL = 98206,
    NPC_FISSURE = 100342,
    SPELL_SHADOW_SLASH = 212030,            // 2 s cast, he keeps the facing

    // Nal'tira
    NPC_NALTIRA = 98207,
    NPC_VICIOUS_MANAFANG = 110966,
    SPELL_BLINK_STRIKES = 199811,           // 2.5 s channel, she keeps the facing

    // Advisor Vandros
    SPELL_UNSTABLE_MANA = 220871,           // 8 s on one player
};

constexpr HazardRule HAZARDS[] = {
    // Hunts one player with 6 yd a second, a little slower than they run, and strikes everybody within 6 yd of it once
    // a second, five times: 16,800, a sixth more each time.
    {NPC_SUPPRESSION_PROTOCOL, 8.5f},
    // Waits up to a minute for somebody within 4.5 yd, then 45,000 and a throw within 6 yd. Up to five lie about.
    {NPC_FISSURE, 8.0f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // 45,000 within 15 yd at the end of the channel, and a stun of four seconds for whoever took a pool. Melee stay
    // until the last seconds of the channel.
    {NPC_CORSTILAX, 0, SPELL_CLEANSING_FORCE, 3500, 17.5f},
};

constexpr ConeRule CONES[] = {
    // A wave 8 yd wide runs from him through the whole hall: 33,000, and the ground behind it burns 20 s with 8,300 a
    // second. The rows go by angles, so the line is cut into three pieces: 5.5 yd to each side.
    {NPC_XAKAL, SPELL_SHADOW_SLASH, 0, 70.0f, 9.0f},
    {NPC_XAKAL, SPELL_SHADOW_SLASH, 0, 35.0f, 19.0f},
    {NPC_XAKAL, SPELL_SHADOW_SLASH, 0, 17.0f, 62.0f},
    // She stands 3 yd from a player and strikes five times ahead of her, 60 degrees and 6 yd: 19,000 (a bot: 8 % of its
    // health) each time. Out of there in one step.
    {NPC_NALTIRA, SPELL_BLINK_STRIKES, 0, 30.0f, 9.0f},
};

constexpr SpreadRule SPREADS[] = {
    // Two players burst after six seconds: 21,000 within 8 yd of each, so a heap takes both.
    {SPELL_VOLATILE_MAGIC, 10.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Heroic: leaps at one player far off, holds them fast and eats 55,000 in 20 seconds, but lets go as soon as it has
    // lost 30 % of its health (182,000).
    {NPC_NALTIRA, 0, {NPC_VICIOUS_MANAFANG}},
};

// Vandros' Unstable Mana strikes eight times, once a second, where its carrier was a second before: 24,000 within 5 yd,
// a twentieth of a bot's health at most. Who stands still takes them all, and so do the neighbours. The carrier runs a
// quarter faster (220871) and goes round in a circle, away from the others, and none of them hits.
Position const VANDROS_PLACE = {3369.45f, 4805.58f, 587.88f, 0.0f};
constexpr float CIRCLE_RADIUS = 16.0f;
constexpr float CIRCLE_STEP = 0.8f;             // 13 yd
constexpr float CIRCLE_NEXT = 3.0f;

SpecialSpot FindTheArcwaySpot(Player* bot, SpecialSpot const& last)
{
    if (!bot->IsInCombat() || !HasSpellAura(bot, SPELL_UNSTABLE_MANA))
        return {};

    if (last.active && bot->GetExactDist2d(&last.spot) > CIRCLE_NEXT)
        return last;

    float const angle = VANDROS_PLACE.GetAngle(bot) + CIRCLE_STEP;
    for (float const radius : {CIRCLE_RADIUS, CIRCLE_RADIUS / 2.0f})
    {
        Position spot(VANDROS_PLACE.GetPositionX() + radius * std::cos(angle),
                      VANDROS_PLACE.GetPositionY() + radius * std::sin(angle), bot->GetPositionZ());
        if (FindGround(bot, spot))
            return {true, spot};
    }

    return {};
}
}  // namespace

DungeonRules const RULES_LEGION_THE_ARCWAY = {
    .mapId = 1516,
    .strategy = "legion-arc",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .priorityAdds = PRIORITY_ADDS,
    .specialSpot = &FindTheArcwaySpot,
};
}  // namespace MopDungeonBots
