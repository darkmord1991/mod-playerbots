/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "Creature.h"
#include "MopCommonShared.h"
#include "Player.h"

// Halls of Valor (map 1477), scripts in src/server/scripts/DC/BrokenIsles/HallsOfValor. Radii and cones: spell_dbc and
// spell_cone. A bot of level 245 has about 200,000 health. The circles that the scripts measure themselves
// (IsWithinDist2d) reach 1.5 yd further, by the combat reach of the player.
//
// Left to the generic AI or to the scripts on purpose:
// - Infernal Flames of Skovald (193704) and the Crackling Storms of the drakes (100956): AvoidAoeAction sees them.
// - Ragnarok and the Aegis: the script gives the Aegis to a bot, and the waves hurt bots a quarter as much.
// - The four kings step forward by themselves; Hyrja comes down when both defenders have given up.
// - Storm Breath of Hymdall's drakes: about 25,000 to who stands in the lane; it crosses the room in six seconds.
// - Sanctify (Olmyr, Hyrja) and the Glowing Fragments: balls of 2 yd, 11,000 and 22,000, too fast to step aside.
// - Expel Light (14,000 within 8 yd), Arcing Bolt, the howls that interrupt, Scent of Blood (a quarter to a bot).
// - Hyrja beside one defender grows 50 % stronger at most, so nobody has to pull her to the other.
namespace MopDungeonBots
{
namespace
{
enum HallsOfValorIds : uint32
{
    // Hymdall
    NPC_HYMDALL = 94960,
    NPC_DANCING_BLADE = 97960,

    // Hyrja and her defender Solsten
    NPC_HYRJA = 95833,
    NPC_SOLSTEN = 97219,
    SPELL_SHIELD_OF_LIGHT = 192018,         // 2 s cast, she keeps the facing
    SPELL_EYE_OF_THE_STORM = 200901,        // 4 s cast, 9 s channel

    // Fenryr
    NPC_FENRYR_FIRST_MEETING = 95674,
    NPC_FENRYR = 99868,
    NPC_EBONCLAW_WORG = 99922,              // heroic

    // The kings and Skovald
    NPC_HONORED_ANCESTOR = 101326,
    NPC_SKOVALD = 95675,
    SPELL_AEGIS_LOOK = 193769,              // on him while he holds the shield, 9 s

    // Odyn
    NPC_ODYN = 95676,
    NPC_SPEAR_OF_LIGHT = 100575,
    NPC_STORMFORGED_OBLITERATOR = 102019,   // heroic
    SPELL_RADIANT_TEMPEST = 198263,         // 8 s cast
    SPELL_BRAND_WHITE = 197963,
    SPELL_BRAND_RED = 197964,
    SPELL_BRAND_YELLOW = 197965,
    SPELL_BRAND_BLUE = 197966,
    SPELL_BRAND_GREEN = 197967,
};

constexpr HazardRule HAZARDS[] = {
    // Whirls 30 seconds where it has landed, a new one every 11 s: 11,336 every two seconds within 6 yd. The script
    // sends a bot out, the row keeps it from walking back in.
    {NPC_DANCING_BLADE, 8.0f},
    // Stands until Odyn shatters it (40 to 56 s): 4,984 every two seconds within 5 yd (SpearRange).
    {NPC_SPEAR_OF_LIGHT, 7.5f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // 30 yd (TempestRange), 40,573 and a knock back. The script sends the bots out too, but melee would run back.
    {NPC_ODYN, SPELL_RADIANT_TEMPEST, 0, 0, 33.0f},
};

constexpr ConeRule CONES[] = {
    // 25 degrees in all (spell_cone), through the whole room, 42,657 and a hard knock back. It is meant for the tank.
    {NPC_HYRJA, SPELL_SHIELD_OF_LIGHT, 0, 12.5f, 60.0f, 0, ROLE_NOT_TANK},
    // Behind his shield nothing hurts him except from behind (isInBack with 144 degrees), and his flames fall only on
    // people in front of him: 5,457 every half second for 20 s. He stands still. The ranged ones would need the whole
    // time for the way round.
    {NPC_SKOVALD, 0, SPELL_AEGIS_LOOK, 108.0f, 12.0f, 0, ROLE_TANK | ROLE_MELEE_DPS},
};

constexpr SafeZoneRule SAFE_ZONES[] = {
    // Every 1.5 seconds 8,809 to everybody who is not near: a bot is spared within 25 yd (EyeRangeBot). Melee are.
    {NPC_HYRJA, SPELL_EYE_OF_THE_STORM, 0, NPC_HYRJA, 20.0f, 23.0f, ROLE_RANGED, 17.0f},
    {NPC_SOLSTEN, SPELL_EYE_OF_THE_STORM, 0, NPC_SOLSTEN, 20.0f, 23.0f, ROLE_RANGED, 17.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Ravenous Leap jumps to every player in turn: 6,311 within 10 yd and a bleeding of 8,000 in 12 s that adds up.
    // Five in a heap take 70,000 each, five apart 14,000.
    {NPC_FENRYR_FIRST_MEETING, 11.5f},
    {NPC_FENRYR, 11.5f},
    // Felblaze Rush (193660): 25,052 within 10 yd of a random player every 10 to 26 seconds.
    {NPC_SKOVALD, 11.5f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Passive and on no threat list, so nobody would attack it: it walks 25 yd to its king and heals him by a tenth.
    {0, 0, {NPC_HONORED_ANCESTOR}},
    // Three every 36 seconds, and each one within 10 yd makes the others 15 % stronger, again and again.
    {NPC_FENRYR, 0, {NPC_EBONCLAW_WORG}},
    // Its Surge (22,671 to everybody) comes faster each time.
    {NPC_ODYN, 0, {NPC_STORMFORGED_OBLITERATOR}},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    // He starts 31 yd from the middle of his room and evades at 36 (RoomRange), so nobody may draw him to the west.
    // The spot lies between two lanes of the drakes (LaneX 3502 and 3534). The radius leaves room to go round a blade.
    {NPC_HYMDALL, 0, 0, 3518.5f, 529.1f, 616.7f, 15.0f},
};

// Odyn's Runic Brand: whoever reaches the rune of the same colour within 12 seconds is healed to full and does half as
// much damage again for 30 s. The script sends the bots, but it does not stop them from walking back to him.
struct Rune
{
    uint32 brand;
    Position place;
};

Rune const RUNES[] = {
    {SPELL_BRAND_WHITE, {2437.7f, 497.5f, 749.0f, 0.0f}},
    {SPELL_BRAND_RED, {2403.4f, 509.3f, 749.0f, 0.0f}},
    {SPELL_BRAND_YELLOW, {2403.4f, 548.1f, 749.0f, 0.0f}},
    {SPELL_BRAND_BLUE, {2437.7f, 559.9f, 749.0f, 0.0f}},
    {SPELL_BRAND_GREEN, {2461.4f, 528.7f, 749.0f, 0.0f}},
};

Position const ODYNS_HALL = {2441.64f, 528.51f, 748.99f, 0.0f};
constexpr float ODYNS_HALL_RADIUS = 61.0f;

SpecialSpot FindHallsOfValorSpot(Player* bot, SpecialSpot const& /*last*/)
{
    if (!bot->IsInCombat() || bot->GetExactDist2d(&ODYNS_HALL) > ODYNS_HALL_RADIUS)
        return {};

    for (Rune const& rune : RUNES)
        if (HasSpellAura(bot, rune.brand))
            return {true, rune.place};

    return {};
}
}  // namespace

DungeonRules const RULES_LEGION_HALLS_OF_VALOR = {
    .mapId = 1477,
    .strategy = "legion-hov",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .safeZones = SAFE_ZONES,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSpots = TANK_SPOTS,
    .specialSpot = &FindHallsOfValorSpot,
};
}  // namespace MopDungeonBots
