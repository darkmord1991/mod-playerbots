/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <cmath>

#include "Creature.h"
#include "InstanceScript.h"
#include "MopCommonShared.h"
#include "Player.h"
#include "Playerbots.h"

// Throne of the Four Winds (map 754). Scripts in src/server/scripts/DC/ThroneOfTheFourWinds. Percentages are of a bot
// of level 190 with 140,000 health. A raid of bots alone fights one councillor after the other and stays on the
// platform in Al'Akir's third phase (instance script). A bot is never thrown off a platform: its knockback ends on the
// path mesh.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees Nezir's Ice Patches (86111, 3 % a second within 10 yd).
// - Nezir: Wind Chill cannot be avoided. Sleet Storm divides 21,000 a second among everybody on the platform.
// - Rohash: Slicing Gale (7 % for somebody every 2 s) and the Hurricane. His Tornados lost their aura in this port and
//   hurt nobody.
// - Al'Akir: Wind Burst (17 %), Lightning Strike (14 % for one, 7 % for his neighbours) and the Squall Line (4 % a
//   second for 5 s, once in 45 s) cost less than the way out of them. Nobody can stop the Acid Rain.
namespace MopDungeonBots
{
namespace
{
enum ThroneOfTheFourWindsIds : uint32
{
    DATA_TOFW_ROHASH = 4,                       // GetCreature of the instance script

    // Conclave of Wind
    NPC_TOFW_ANSHAL = 45870,
    NPC_TOFW_NEZIR = 45871,
    NPC_TOFW_RAVENOUS_CREEPER = 45812,
    NPC_TOFW_SOOTHING_BREEZE = 46246,
    SPELL_TOFW_PERMAFROST = 86082,

    // Al'Akir
    NPC_TOFW_ALAKIR = 46753,
    NPC_TOFW_ICE_STORM = 46973,
    NPC_TOFW_STORMLING = 47175,
    SPELL_TOFW_LIGHTNING_ROD_WARNING = 89668,
    SPELL_TOFW_LIGHTNING_ROD = 89666
};

constexpr HazardRule HAZARDS[] = {
    // Anshal, every 32 s for 30 s: within 10 yd nobody can attack or cast, and he and his creepers heal 20,000 a
    // second. The tank leaves it as well and takes them along.
    {NPC_TOFW_SOOTHING_BREEZE, 12.0f},
    // Al'Akir, first phase. Up to sixteen patches at a time, 3 % a second within 5 yd, and half the speed.
    {NPC_TOFW_ICE_STORM, 7.0f},
};

constexpr ConeRule CONES[] = {
    // Nezir, every 12 s at his tank: 104 degrees through the whole platform, three times 9 %.
    {NPC_TOFW_NEZIR, SPELL_TOFW_PERMAFROST, 0, 52.0f, 90.0f, 0, ROLE_ALL, true},
};

constexpr SpreadRule SPREADS[] = {
    // Al'Akir, third phase, every 20 s. After 5 s the carrier strikes everybody within 20 yd, 4 % a second for 10 s.
    {SPELL_TOFW_LIGHTNING_ROD_WARNING, 23.0f},
    {SPELL_TOFW_LIGHTNING_ROD, 23.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Five at a time. 20 s later all that still live fill 10 yd round them with spores: 401 a second from each stack,
    // and five creepers give 25 stacks in 5 s (7 % a second).
    {NPC_TOFW_ANSHAL, 0, {NPC_TOFW_RAVENOUS_CREEPER}},
    // Al'Akir, second phase, every 20 s. 2 % a second within 5 yd, and each dead one makes him take 10 % more damage
    // for 30 s: the phase has to end before the Acid Rain gets too strong.
    {NPC_TOFW_ALAKIR, 0, {NPC_TOFW_STORMLING}},
};

constexpr IgnoreRule IGNORES[] = {
    // A tank out of reach of Al'Akir gets the Electrocute (3 % in the first second, 14 % in the tenth).
    {NPC_TOFW_STORMLING, 0, ROLE_TANK},
};

// Rohash

constexpr float ROHASH_PLATFORM_RADIUS = 65.0f;
// So near to him that the way round him is short; he never moves and has no melee attack.
constexpr float ROHASH_NEAR = 6.0f;
constexpr float ROHASH_FAR = 9.0f;
// Half of the cone of 104 degrees, with a margin behind it, and before it for what it turns in the next 2 s.
constexpr float ROHASH_BLAST_BEHIND = 1.2f;
constexpr float ROHASH_BLAST_AHEAD = 2.1f;
// Where to go: a quarter of a turn and some more behind the middle of the cone.
constexpr float ROHASH_BLAST_GOAL = 1.9f;

// Wind Blast, every 60 s: a cone over the whole platform that turns to his right once in 11 s, 6 % and a throw of 47 yd
// every half second, so somebody in the open is hit six times (36 %). He casts it without a cast that could be seen,
// but he is passive then and does nothing else. The raid stands close to him all the time and goes round behind it.
SpecialSpot FindRohashSpot(Player* bot, Creature* rohash)
{
    float const distance = bot->GetExactDist2d(rohash);
    float angle = rohash->GetAngle(bot);
    bool isBound = distance > ROHASH_FAR;
    if (rohash->HasReactState(REACT_PASSIVE) && !rohash->HasUnitState(UNIT_STATE_CASTING))
    {
        // From the middle of the cone to the bot, 0 to 2 pi: the cone has passed him, up to pi, or still comes.
        float const facing = rohash->GetOrientation();
        float const passed = Position::NormalizeOrientation(angle - facing);
        if (passed < ROHASH_BLAST_BEHIND || passed > 2.0f * float(M_PI) - ROHASH_BLAST_AHEAD)
        {
            angle = facing + ROHASH_BLAST_GOAL;
            isBound = true;
        }
    }

    Position const spot(rohash->GetPositionX() + std::cos(angle) * ROHASH_NEAR,
                        rohash->GetPositionY() + std::sin(angle) * ROHASH_NEAR, rohash->GetPositionZ());
    return {true, spot, false, !isBound};
}

SpecialSpot FindThroneOfTheFourWindsSpot(Player* bot, SpecialSpot const& /*last*/)
{
    if (!bot->IsInCombat())
        return {};

    InstanceScript* instance = bot->GetInstanceScript();
    Creature* rohash = instance ? instance->GetCreature(DATA_TOFW_ROHASH) : nullptr;
    if (!rohash || !rohash->IsAlive() || !rohash->IsInCombat() ||
        bot->GetExactDist2d(rohash) > ROHASH_PLATFORM_RADIUS)
        return {};

    return FindRohashSpot(bot, rohash);
}
}  // namespace

DungeonRules const RULES_CATA_TOFW = {
    .mapId = 754,
    .strategy = "cata-tofw",
    .hazards = HAZARDS,
    .cones = CONES,
    .spreads = SPREADS,
    .priorityAdds = PRIORITY_ADDS,
    .ignores = IGNORES,
    .specialSpot = &FindThroneOfTheFourWindsSpot,
};
}  // namespace MopDungeonBots
