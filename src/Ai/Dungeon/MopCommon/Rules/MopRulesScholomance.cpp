/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>

#include "Creature.h"
#include "MopCommonShared.h"
#include "Player.h"

// Scholomance of Mists of Pandaria (1007). Ids and numbers from src/server/scripts/DC/Pandaria/ScholomanceMoP and
// Spell.csv. Covered by the module itself: Frigid Grasp (57860, pulse 111239, 3.5 yd) and the Dark Blaze patches
// (111628, 3 yd). Covered by our scripts: bots get Bone Armor without a click (Rattlegore, ArmBot), the ice wall takes
// only 15 percent from a bot, and a bot leaves Gandling's side room by itself after 35 seconds.
namespace MopDungeonBots
{
namespace
{
enum ScholomanceIds : uint32
{
    // Instructor Chillheart
    NPC_INSTRUCTOR_CHILLHEART = 58633,
    NPC_CHILLHEART_PHYLACTERY = 58664,
    SPELL_ICE_WRATH = 111610,
    NPC_ICE_WALL = 68291,
    SPELL_ICE_WALL_VISUAL = 122443,  // on it while it moves

    // The way to Jandice Barov
    NPC_CANDLESTICK_MAGE = 59467,

    // Jandice Barov
    NPC_JANDICE_BAROV = 59184,
    NPC_GRAVITY_FLUX = 67272,
    SPELL_WONDROUS_RAPIDITY = 114062,
    SPELL_WHIRL_OF_ILLUSION = 114048,

    // Rattlegore
    NPC_RATTLEGORE = 59153,
    NPC_SOULFLAME = 59316,
    SPELL_SOULFLAME = 114007,

    // Lilian Voss
    NPC_LILIAN_VOSS = 59200,
    SPELL_DARK_BLAZE = 111585,

    // Darkmaster Gandling
    NPC_DARKMASTER_GANDLING = 59080,
    NPC_FAILED_STUDENT = 59078,
};

constexpr HazardRule HAZARDS[] = {
    // Gravity Flux: throws whoever comes within 3 yd (FluxRange) for 30 seconds.
    {NPC_GRAVITY_FLUX, 5.0f},
    // Two of the six Soulflames burn at a time: 2.7 yd (SoulflameRange) plus their growing size, up to about 8 yd.
    {NPC_SOULFLAME, 9.5f, SPELL_SOULFLAME},
};

constexpr ConeRule CONES[] = {
    // Wondrous Rapidity: 1.5 seconds of cast and six of channel, 114061 hits in 15 yd, target type 104 = 52 degrees to
    // each side; she does not turn (DisableRotate).
    {NPC_JANDICE_BAROV, SPELL_WONDROUS_RAPIDITY, 0, 52.0f, 16.0f},
};

constexpr SpreadRule SPREADS[] = {
    // Ice Wrath: 111616 hits the player who has it and everyone within 2 yd, each second for ten seconds.
    {SPELL_ICE_WRATH, 4.0f},
    // Dark Blaze: eight seconds on everybody, each second a burning patch of 3 yd (111628, 20 seconds) at the feet.
    {SPELL_DARK_BLAZE, 8.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Shadow Shiv (111775) hits within 8 yd of the player she jumps at.
    {NPC_LILIAN_VOSS, 8.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // The candles beside a mage call skeletons without end while he lives. Only a mage that fights already.
    {0, 0, {NPC_CANDLESTICK_MAGE}, ROLE_DPS, 1, true},
    // Chillheart lies down at the end and only her phylactery can end the fight. It cannot be attacked before that, so
    // the row needs no boss.
    {0, 0, {NPC_CHILLHEART_PHYLACTERY}, ROLE_TANK | ROLE_DPS},
    // She hides among 14 copies (59220) that carry the same aura, and only the first hit on her ends the damage to all
    // (113775). Her own entry tells her from the copies.
    {NPC_JANDICE_BAROV, SPELL_WHIRL_OF_ILLUSION, {NPC_JANDICE_BAROV}, ROLE_TANK | ROLE_DPS},
    // His students first. He himself stands here too, because the test subjects who beat a pupil in a closed side room
    // count as attackers of the group, and nobody in the hall can reach them. A pupil in such a room does not see him.
    {NPC_DARKMASTER_GANDLING, 0, {NPC_FAILED_STUDENT, NPC_DARKMASTER_GANDLING}, ROLE_TANK | ROLE_DPS, 1, false, true},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    // The ice wall comes from y -5 at 0.57 yd a second and stops at y 26 (WallStopY): fight north of that.
    {NPC_INSTRUCTOR_CHILLHEART, 0, 0, 200.6f, 38.0f, 119.3f, 5.0f},
    // The middle of the hall: 18 yd from the four nearest Soulflames (x 246 and 277, y 80 and 100).
    {NPC_RATTLEGORE, 0, 0, 261.4f, 90.0f, 113.7f, 5.0f},
};

// Chillheart's ice wall goes north through the whole hall (x 178 to 225): stay in front of it.
SpecialSpot FindScholomanceSpot(Player* bot, SpecialSpot const& /*last*/)
{
    constexpr float WALL_NEAR = 5.0f;
    constexpr float WALL_LEAD = 11.0f;

    if (!FindEngagedBoss(bot, NPC_INSTRUCTOR_CHILLHEART))
        return {};

    Creature* wall = bot->FindNearestCreature(NPC_ICE_WALL, 100.0f);
    if (!wall || !HasSpellAura(wall, SPELL_ICE_WALL_VISUAL) || bot->GetPositionY() > wall->GetPositionY() + WALL_NEAR)
        return {};

    return {true, Position(std::clamp(bot->GetPositionX(), 180.0f, 223.0f), wall->GetPositionY() + WALL_LEAD, 119.3f)};
}
}  // namespace

DungeonRules const RULES_SCHOLOMANCE = {
    .mapId = 1007,
    .strategy = "mop-scholo",
    .hazards = HAZARDS,
    .cones = CONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSpots = TANK_SPOTS,
    .specialSpot = &FindScholomanceSpot,
};
}  // namespace MopDungeonBots
