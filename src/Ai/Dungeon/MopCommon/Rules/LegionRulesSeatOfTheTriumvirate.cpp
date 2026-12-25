/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonShared.h"

// Seat of the Triumvirate (map 1753), scripts in src/server/scripts/DC/BrokenIsles/SeatOfTheTriumvirate. Radii:
// SpellRadius.dbc or the scripts, cone angles: spell_cone. Areas and cones reach 1.5 yd further, by the combat reach of
// the player. A bot of 255 has about 210,000 health; heroic and Mythic hit harder than the numbers here.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees the persistent areas: Decimate (244579) and the pools of the Coalesced Voids (244732).
// - Zuraal: Umbra Shift. Whoever he runs after takes about a third of its health in ten seconds, and he is faster than
//   a bot, so running away is no help. The phase is over when the five Aberrations are dead. Null Palm has a dozen
//   small impacts of 8,700 round its player.
// - Saprish: he comes by himself when bots are alone. Damage on a pet is damage on him, so any target is right.
// - Nezhar: the script spares bots his ring of void. Fear and Entropic Force reach everybody anywhere.
// - L'ura: Fragment of Despair (marker 123008) has to hit somebody, 34,400 within 4 yd. If nobody stands there and a
//   human is in the dungeon, everybody takes 46,500. A bot that stays where it is does the right thing.
// - The other spells of the enemies take less than a tenth of a bot's health.
namespace MopDungeonBots
{
namespace
{
enum SeatOfTheTriumvirateIds : uint32
{
    // Trash before Viceroy Nezhar
    NPC_GRAND_SHADOW_WEAVER = 122423,
    NPC_UNSTABLE_DARK_MATTER = 124964,

    // Zuraal the Ascended
    NPC_ZURAAL = 122313,
    NPC_DARK_ABERRATION = 122482,
    NPC_COALESCED_VOID = 122716,

    // Saprish
    NPC_DARKFANG = 122319,
    NPC_VOID_TRAP = 124427,
    SPELL_RAVAGING_DARKNESS = 245802,    // 1.5 s cast, 6 s channel

    // Viceroy Nezhar
    NPC_NEZHAR = 122056,
    NPC_UMBRAL_TENTACLE = 122827,
    NPC_SHADOWGUARD_VOIDTENDER = 125615,

    // L'ura
    NPC_LURA = 124729,
    NPC_GREATER_RIFT_WARDEN = 124745,
    NPC_REMNANT_OF_ANGUISH = 123054,
    SPELL_BACKLASH = 247816,             // 12 s
};

constexpr HazardRule HAZARDS[] = {
    // Three to six round the place of the tank, every 16 s. A trap holds whoever comes within 3 yd and both reaches,
    // and all of them burst together for 17,200 each within 5 yd. No aura on a player, so the generic AI does not see
    // them.
    {NPC_VOID_TRAP, 7.0f},
    // Lies for 25 s where a Waning Void died: 8,600 within 6 yd, for a bot every third second. Up to five lie at the
    // portal where the wardens are fought.
    {NPC_REMNANT_OF_ANGUISH, 7.5f},
};

constexpr ConeRule CONES[] = {
    // 90 degrees, 12 yd (245803): 8,600 each second for six seconds. Every eleven seconds he appears beside a random
    // player, turns to it and stands there; each hit makes Saprish stronger.
    {NPC_DARKFANG, SPELL_RAVAGING_DARKNESS, 0, 45.0f, 13.5f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Each collapses every 5.5 s and costs everybody 23,100, up to four times. It is passive.
    {NPC_GRAND_SHADOW_WEAVER, 0, {NPC_UNSTABLE_DARK_MATTER}},
    // The death of the fifth Aberration ends Umbra Shift: he is stunned for 20 s and takes three times the damage. A
    // Coalesced Void that creeps to him costs everybody 17,200; there are four, with a human eight. They are passive.
    {NPC_ZURAAL, 0, {NPC_DARK_ABERRATION, NPC_COALESCED_VOID}},
    // Mythic: as long as one of the two Voidtenders lives he cannot be hurt, and after ten seconds he hits everybody
    // for 46,500. The three tentacles put 6,900 a second on somebody and take away healing.
    {NPC_NEZHAR, 0, {NPC_SHADOWGUARD_VOIDTENDER, NPC_UMBRAL_TENTACLE}},
    // She takes three times the damage for twelve seconds.
    {NPC_LURA, SPELL_BACKLASH, {NPC_LURA}},
    // The shroud lasts until the wardens beside the portals are dead, first one, then two. Waning Voids can wait: each
    // of them leaves a Remnant.
    {NPC_LURA, 0, {NPC_GREATER_RIFT_WARDEN}, ROLE_TANK | ROLE_DPS},
};

constexpr IgnoreRule IGNORES[] = {
    // Passive adds have no victim, and that lures the tank away from the boss.
    {NPC_COALESCED_VOID, 0, ROLE_TANK},
    {NPC_SHADOWGUARD_VOIDTENDER, 0, ROLE_TANK},
};
}  // namespace

DungeonRules const RULES_LEGION_SEAT_OF_THE_TRIUMVIRATE = {
    .mapId = 1753,
    .strategy = "legion-seat",
    .hazards = HAZARDS,
    .cones = CONES,
    .priorityAdds = PRIORITY_ADDS,
    .ignores = IGNORES,
};
}  // namespace MopDungeonBots
