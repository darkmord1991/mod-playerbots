/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "Creature.h"
#include "MopCommonShared.h"
#include "Player.h"

// Neltharion's Lair (map 1458), scripts in src/server/scripts/DC/BrokenIsles/NeltharionsLair. Amounts from spell_dbc
// for the normal difficulty; a player of 244 has about 97,600 health there. Areas of spells reach 1.5 yd further than
// their radius, by the combat reach of the player.
//
// The cones of this lair (target type 104) have no row in spell_cone, so the core makes them 104 degrees wide; Legion
// has 60. With the rows added, 54 degrees in CONES can become 33.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees the dynamic objects: Choking Dust of the skitters (5 yd), Toxic Retch and Rancid Maw of Naraxas
//   (3 and 4 yd), what Lurkers and Crawlers leave behind.
// - Interrupts: Stone Bolt, Impaling Shard, Stone Shatter, Stone Gaze, Bound.
// - Fracture, Ember Swipe and Avalanche are out after 0.5 to 1.1 s: too short for a step.
// - Shatter, Bellow of the Deeps and Putrid Skies hit everybody. Sunder and Molten Crash are for the tank's healer.
// - Magma Wave: for the script a bot is shielded wherever it stands, as long as one crystal is left.
// - The Molten Charskin hunts bots only through the tank. A crystal would stun it, but be gone for the wave.
namespace MopDungeonBots
{
namespace
{
enum NeltharionsLairIds : uint32
{
    // On the way
    NPC_VILESHARD_HULK = 91000,
    NPC_UNDERSTONE_DRUMMER = 92610,
    NPC_VILESHARD_CHUNK = 101438,
    SPELL_PIERCING_SHARDS = 226296,          // 2.25 s cast
    SPELL_CRUSH = 226287,                    // 2.6 s cast

    // Rokmora
    NPC_ROKMORA = 91003,
    NPC_BLIGHTSHARD_SKITTER = 97720,
    SPELL_RAZOR_SHARDS = 188169,             // 3.8 s cast
    SPELL_CHOKING_DUST = 192799,
    SPELL_CRYSTALLINE_GROUND = 198024,       // on him for 10 s

    // Ularogg Cragshaper
    NPC_ULAROGG = 91004,
    NPC_BELLOWING_IDOL = 98081,
    NPC_MOUNTAIN_IDOL = 100818,
    NPC_HELPER = 105811,
    SPELL_STANCE_OF_THE_MOUNTAIN = 198510,   // on him, up to 50 s
    SPELL_STRIKE_HANDS = 216292,             // on the helper, 3 s

    // Naraxas
    NPC_NARAXAS = 91005,
    NPC_WORMSPEAKER_DEVOUT = 101075,
    SPELL_SPIKED_TONGUE = 199176,            // 6 s cast

    // Dargrul the Underking
    NPC_DARGRUL = 91007,
    NPC_MOLTEN_CHARSKIN = 101476,
    NPC_LAVA_GEYSER = 108926,
    SPELL_LANDSLIDE = 200700,                // 1.2 s cast
};

constexpr HazardRule HAZARDS[] = {
    // Strike of the Mountain: 1.5 s after the hands have come up they throw everybody within 5.5 yd: 43,918.
    {NPC_HELPER, 7.0f, SPELL_STRIKE_HANDS},
    // Heroic and mythic: 18,544 a second within 11.5 yd, for the rest of the fight. The generic AI leaves it as well,
    // but would send the bot from one of them into the next.
    {NPC_LAVA_GEYSER, 12.5f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // 14,834 within 11.5 yd of him, for the tank too.
    {NPC_VILESHARD_CHUNK, SPELL_CRUSH, 0, 0, 13.0f, ROLE_ALL},
    // At the end of the cast she eats the one she fought at its beginning: 21,633 a second, a bot for 3 s, and hits a
    // sixth harder from then on. The tongue misses beyond 33 yd (15 yd from her edge). 6 s are
    // enough for the way; meanwhile she spits 6,181 at everybody once or twice.
    {NPC_NARAXAS, SPELL_SPIKED_TONGUE, 0, 0, 36.0f, ROLE_TANK},
};

constexpr ConeRule CONES[] = {
    // At his victim: 27,814 as far as the hall goes. 3.8 s are enough for the tank as well.
    {NPC_ROKMORA, SPELL_RAZOR_SHARDS, 0, 33.0f, 60.0f},
    // 21,633 and 3,124 a second for 10 s, 45 yd.
    {NPC_VILESHARD_HULK, SPELL_PIERCING_SHARDS, 0, 33.0f, 47.0f},
    // Twelve bursts in a line before him, from 5 to 60 yd, 4.5 yd to each side: 18,543 and a throw, once. Near him the
    // way out is a wide turn, farther off a step to the side.
    {NPC_DARGRUL, SPELL_LANDSLIDE, 0, 60.0f, 7.0f},
    {NPC_DARGRUL, SPELL_LANDSLIDE, 0, 34.0f, 13.0f},
    {NPC_DARGRUL, SPELL_LANDSLIDE, 0, 20.0f, 24.0f},
    {NPC_DARGRUL, SPELL_LANDSLIDE, 0, 11.0f, 45.0f},
    {NPC_DARGRUL, SPELL_LANDSLIDE, 0, 6.0f, 66.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Crystal Spikes: 24,724 within 6.5 yd of the place where a random player stood 1.4 s ago; nothing shows it before.
    {NPC_DARGRUL, 8.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // One breaks off him every 5 s. Heroic and mythic: up to three that are alive at the next Shatter burst with 15,452
    // each over everybody, less if they are wounded.
    {NPC_ROKMORA, 0, {NPC_BLIGHTSHARD_SKITTER}},
    // In the stance he sits in one of three idols (five on heroic) and takes no damage until that one is broken or 40 s
    // are over. Nobody can see which: all hit the same one.
    {NPC_ULAROGG, SPELL_STANCE_OF_THE_MOUNTAIN, {NPC_MOUNTAIN_IDOL}, ROLE_TANK | ROLE_DPS, 1, false, false, true},
    // Two every 32 s, each stays for three minutes and throws a rock every 3 s, 2,009 within 10 yd.
    {NPC_ULAROGG, 0, {NPC_BELLOWING_IDOL}},
    // Two every 64 s walk to her and kneel; 5 s later she eats them and hits a sixth harder, up to twenty times.
    {NPC_NARAXAS, 0, {NPC_WORMSPEAKER_DEVOUT}},
    // It burns everybody while it walks (1,545 every 2 s); on heroic it grows by 3 % every second.
    {NPC_DARGRUL, 0, {NPC_MOLTEN_CHARSKIN}},
    // Calls a Drudge every 6 s, until two are there.
    {NPC_UNDERSTONE_DRUMMER, 0, {NPC_UNDERSTONE_DRUMMER}},
};

// Crystalline Ground (heroic and mythic): for 10 s every step hurts, 3,090 each half second. So the bots stay where
// they are. Out of the shards they go all the same (the cone rows work while a bot holds its spot), and out of the
// dust, which takes 4,637 a second.
SpecialSpot FindNeltharionsLairSpot(Player* bot, SpecialSpot const& /*last*/)
{
    if (!FindEngagedBoss(bot, NPC_ROKMORA, 0, SPELL_CRYSTALLINE_GROUND) || HasSpellAura(bot, SPELL_CHOKING_DUST))
        return {};

    return {true, bot->GetPosition(), false, true};
}
}  // namespace

DungeonRules const RULES_LEGION_NELTHARIONS_LAIR = {
    .mapId = 1458,
    .strategy = "legion-nl",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .specialSpot = &FindNeltharionsLairSpot,
};
}  // namespace MopDungeonBots
