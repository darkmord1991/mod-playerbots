/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "Creature.h"
#include "MopCommonShared.h"
#include "Player.h"

// Assault on Violet Hold (map 1544), scripts in src/server/scripts/DC/BrokenIsles/VioletHoldLegion. Radii and damage:
// spell_dbc. A bot of level 235 has about 200,000 health.
//
// Left to the generic AI or to the scripts on purpose:
// - What burns on the ground is an area of the core: Malgath's and Kaahrj's Shadow Crash (201120, 201256), the beetles'
//   ooze (202487), Thal'ena's pools (202944). AvoidAoeAction sees them.
// - Shivermaw's Tail Sweep (18,428 behind him every 21 s, no cast time) and his stones (15,357, at random places).
// - Millificent's bombs hit everybody anyhow (9,181), and her chickens have so little health that the bots take them
//   first by themselves.
// - Festerface's vomit (21,500 every 45 s), Sael'orn's spray (14,000 every 27 s), Anub'esset's Impale (one player), the
//   portal keepers' slash (27,642 every 16 s) and swarm: a tenth of a bot's health and less than one in ten seconds.
// - The invaders of the portals: they come to the group, and what has the least health dies first.
namespace MopDungeonBots
{
namespace
{
enum VioletHoldLegionIds : uint32
{
    // Portal keepers
    NPC_SOUL_VORTEX = 103312,

    // Shivermaw
    NPC_SHIVERMAW = 101951,
    NPC_ICE_BLOCK = 102301,
    SPELL_FROST_BREATH = 201379,            // 3 s channel, he turns with the tank

    // Mindflayer Kaahrj
    NPC_KAAHRJ = 101950,
    NPC_FACELESS_TENDRIL = 101994,

    // Festerface
    NPC_FESTERFACE = 101995,
    NPC_CONGEALED_GOO = 102158,
    NPC_BLACK_BILE = 102169,                // heroic

    // Blood-Princess Thal'ena
    NPC_THALENA = 102431,
    NPC_CONGEALED_BLOOD = 102941,           // heroic

    // Sael'orn
    NPC_PHASE_SPIDER = 102434,
    SPELL_CREEPING_SLAUGHTER = 202306,      // on the player whom the spider hunts, 15 s
    SPELL_TOXIC_BLOOD = 210504,             // heroic, 9 s on one player

    // Fel Lord Betrug
    NPC_BETRUG = 102446,
    NPC_STASIS_CRYSTAL = 103672,
    SPELL_FEL_SLASH = 203641,               // 3 s cast
    SPELL_SEED_OF_DESTRUCTION = 210879,     // heroic, 8 s on two players
};

constexpr HazardRule HAZARDS[] = {
    // Lies 20 s where a player stood and opens as soon as somebody comes within 3 yd: 40,452 to everybody within 10 yd,
    // and two and a half times that to the one with Soul Exhaustion.
    {NPC_SOUL_VORTEX, 6.0f},
    // Heals within 12 yd of it do almost nothing (-99 %) as long as it lives, and it has 3.3 million health.
    {NPC_BLACK_BILE, 14.5f},
    // Hunts one player for 15 s at four fifths of their speed and bites for 8,600 every two seconds within 4 yd. Nobody
    // can attack it, and it stands still only while its prey looks at it.
    {NPC_PHASE_SPIDER, 7.0f, 0, false, ROLE_ALL, SPELL_CREEPING_SLAUGHTER},
};

constexpr ConeRule CONES[] = {
    // Six times 12,286 in three seconds and slower each time, 82 degrees and 30 yd.
    {NPC_SHIVERMAW, SPELL_FROST_BREATH, 0, 44.0f, 32.0f, 0, ROLE_NOT_TANK},
    // 36,600 to 42,500 every 16 s, 45 degrees, through the whole hall. At the end he turns to the tank once more, so
    // the tank stands still.
    {NPC_BETRUG, SPELL_FEL_SLASH, 0, 25.0f, 62.0f, 0, ROLE_NOT_TANK},
};

constexpr SpreadRule SPREADS[] = {
    // Five times 7,561 to everybody within 6 yd of the carrier.
    {SPELL_TOXIC_BLOOD, 8.0f},
    // 35,000 to 40,600 within 3 yd of each carrier after eight seconds, so two together take both.
    {SPELL_SEED_OF_DESTRUCTION, 6.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // 133,666 health. Breaks up to free a frozen player, who stays in it for up to 30 s otherwise.
    {NPC_SHIVERMAW, 0, {NPC_ICE_BLOCK}, ROLE_TANK | ROLE_DPS},
    // Three, 8 to 16 yd away, 94,151 health: each one hits everybody for 946 a second, 85,000 in all if they stay.
    {NPC_KAAHRJ, 0, {NPC_FACELESS_TENDRIL}},
    // Three (heroic five), 195,772 health: each one hits everybody for 1,290 every two seconds and never stops, and he
    // eats those that he reaches.
    {NPC_FESTERFACE, 0, {NPC_CONGEALED_GOO}},
    // Walks to her in seven to ten seconds, then 11,341 to everybody and a heal of 9 % for her.
    {NPC_THALENA, 0, {NPC_CONGEALED_BLOOD}},
    // Two, 250,640 health. Both must be broken within 20 s, or the prisoner loses 80 % of their health (heroic with a
    // human in the group: dies). No boss named, because he can be more than 100 yd away from the bot.
    {0, 0, {NPC_STASIS_CRYSTAL}, ROLE_TANK | ROLE_DPS, 1, false, false, true, false, 100.0f},
};

constexpr IgnoreRule IGNORES[] = {
    // Stay away from it instead of beating it down. It goes with the boss.
    {NPC_BLACK_BILE},
    // Passive, so they have no victim, and that lures a tank away from the boss.
    {NPC_FACELESS_TENDRIL, 0, ROLE_TANK},
    {NPC_CONGEALED_GOO, 0, ROLE_TANK},
    {NPC_CONGEALED_BLOOD, 0, ROLE_TANK},
};

// Nine seconds after Shivermaw has taken off, his bomb freezes every player below 82 yd: the hall lies at 78 yd, four
// places round it higher. When everybody is frozen it only costs six seconds, but a part of the group, frozen for up to
// 30 s without its healer, dies. All four places are joined to the hall by walking, 40 yd at most from near the middle.
Position const HIGH_PLACES[] = {
    {4596.65f, 4015.52f, 83.31f, 0.0f},
    {4666.0f, 4015.0f, 82.72f, 0.0f},
    {4623.7f, 4060.7f, 82.7f, 0.0f},
    {4636.9f, 3963.9f, 87.0f, 0.0f},
};
constexpr float HIGH_ENOUGH = 82.3f;
constexpr float SHIVERMAW_FLIES = 95.0f;        // he hangs at 100 yd; the highest floor lies at 92 yd
constexpr float HALL_RANGE = 110.0f;

SpecialSpot FindHighPlace(Player* bot, SpecialSpot const& last)
{
    // Also after the arrival, or the bot walks down again.
    if (last.active)
        return last;

    if (bot->GetPositionZ() >= HIGH_ENOUGH)
        return {true, bot->GetPosition()};

    Position const* best = &HIGH_PLACES[0];
    for (Position const& place : HIGH_PLACES)
        if (bot->GetExactDist2d(&place) < bot->GetExactDist2d(best))
            best = &place;

    return {true, *best};
}

// Betrug's crystals stand on the upper floors, up to 14 yd above the hall, and nobody attacks what is out of sight. Who
// sees none of them walks there until the row above takes over.
SpecialSpot FindVioletHoldLegionSpot(Player* bot, SpecialSpot const& last)
{
    if (!bot->IsInCombat())
        return {};

    Creature* hidden = nullptr;
    bool isCrystalSeen = false;
    for (Creature* creature : GetLiving(bot, std::vector<uint32>{NPC_SHIVERMAW, NPC_STASIS_CRYSTAL}, HALL_RANGE))
    {
        if (creature->GetEntry() == NPC_SHIVERMAW)
        {
            if (creature->IsInCombat() && creature->GetPositionZ() > SHIVERMAW_FLIES)
                return FindHighPlace(bot, last);
        }
        else if (!isCrystalSeen)
        {
            isCrystalSeen = bot->IsWithinLOSInMap(creature);
            hidden = creature;
        }
    }

    if (!hidden || isCrystalSeen || GetRole(bot) == ROLE_HEALER)
        return {};

    return {true, hidden->GetPosition()};
}
}  // namespace

DungeonRules const RULES_LEGION_VIOLET_HOLD_LEGION = {
    .mapId = 1544,
    .strategy = "legion-vh",
    .hazards = HAZARDS,
    .cones = CONES,
    .spreads = SPREADS,
    .priorityAdds = PRIORITY_ADDS,
    .ignores = IGNORES,
    .specialSpot = &FindVioletHoldLegionSpot,
};
}  // namespace MopDungeonBots
