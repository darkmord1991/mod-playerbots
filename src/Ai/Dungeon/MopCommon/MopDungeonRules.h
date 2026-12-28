/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_MOPDUNGEONRULES_H
#define PLAYERBOTS_MOPDUNGEONRULES_H

#include <array>
#include <span>
#include <string>

#include "Define.h"
#include "Position.h"

class Player;

// Rule tables for the DarkChaos Mists of Pandaria dungeon ports. One file per dungeon in Rules/ holds the rows; the
// strategies `mop-*` share the triggers and actions of MopCommon and read the rows of the bot's map. The ids come from
// src/server/scripts/DC/Pandaria/<Dungeon>; keep them in step.
namespace MopDungeonBots
{
enum RoleMask : uint8
{
    ROLE_TANK = 0x1,
    ROLE_HEALER = 0x2,
    ROLE_MELEE_DPS = 0x4,
    ROLE_RANGED_DPS = 0x8,

    ROLE_DPS = ROLE_MELEE_DPS | ROLE_RANGED_DPS,
    ROLE_RANGED = ROLE_HEALER | ROLE_RANGED_DPS,
    ROLE_NOT_TANK = ROLE_HEALER | ROLE_DPS,
    ROLE_ALL = ROLE_TANK | ROLE_NOT_TANK,
};

// In every rule: a spell or aura id of 0 means "not checked", and bossEntry 0 means "in any fight on this map".

// A creature to keep away from that the generic AoE avoidance does not see (a scripted explosion, an add that hunts one
// player). needAura: only while the creature carries it. onlyWhenItsVictim: only the player it attacks runs. botAura:
// only a bot that carries this aura in botAuraStacks or more runs (a mark, a chase). perScale: the creature grows; the
// radius is keepRadius plus this much for each point of its scale. byReach: its combat reach grows instead, and the
// radius is keepRadius plus that.
struct HazardRule
{
    uint32 entry;
    float keepRadius;
    uint32 needAura = 0;
    bool onlyWhenItsVictim = false;
    uint8 roles = ROLE_ALL;
    uint32 botAura = 0;
    uint8 botAuraStacks = 1;
    float perScale = 0.0f;
    bool byReach = false;
};

// A spell round the caster that people run out of: while it casts or channels castSpell, or while warnAura on it has
// warnMs or less to run (warnMs 0: the whole time it carries the aura).
struct RunOutRule
{
    uint32 bossEntry;
    uint32 castSpell;
    uint32 warnAura;
    int32 warnMs;
    float safeRadius;
    uint8 roles = ROLE_ALL;
};

// A cone or a line in front of the caster, while it casts or channels castSpell or carries aura. People stand out of
// the arc or further away than range. turn: the caster sweeps the cone round: 1 = to its left (the angle grows),
// -1 = to its right, CONE_TURN_SEEN = to a random side, the bots watch it. People in the arc go to the side that the
// cone comes from, people in front of it run ahead of it. spareVictim: whom the caster attacks stays, for a frontal
// attack that never ends; the second tank leaves like the others. facingDeg: where the middle of the cone is, from the
// caster's front to its left (180 = behind it); an attack to two sides needs two rows.
constexpr int8 CONE_TURN_SEEN = 2;

struct ConeRule
{
    uint32 bossEntry;
    uint32 castSpell;
    uint32 aura;
    float halfArcDeg;
    float range;
    int8 turn = 0;
    uint8 roles = ROLE_ALL;
    bool spareVictim = false;
    float facingDeg = 0.0f;
};

// Everyone stands within holdRadius of the nearest living anchor creature while the boss fights (and casts castSpell or
// carries aura, if one is set). A bot goes back when it is further than leaveRadius from it, to spotDistance from its
// middle.
struct SafeZoneRule
{
    uint32 bossEntry;
    uint32 castSpell;
    uint32 aura;
    uint32 anchorEntry;
    float holdRadius;
    float leaveRadius;
    uint8 roles = ROLE_ALL;
    float spotDistance = 1.5f;
};

// While a player carries aura, that player and the rest of the group stay minDistance apart. carrierMoves: the carrier
// walks away (a tank stays, the others leave it); otherwise the others walk away from the carrier.
struct SpreadRule
{
    uint32 aura;
    float minDistance;
    bool carrierMoves = true;
};

// These roles stand minDistance apart from each other during the whole fight.
struct LooseGroupRule
{
    uint32 bossEntry;
    float minDistance;
    uint8 roles = ROLE_RANGED;
};

// While the boss fights (and carries bossAura, if set, in minStacks or more), these roles attack the adds first, in the
// order of the row. Adds out of sight do not count, but a bot that attacks one already goes after it; with needsSight
// it drops that one as well (a shut door). onlyInCombat: only adds that are in the fight already, not those of the next
// pack. sameTarget: all bots hit the same one, the add with the least health; otherwise each takes the nearest.
// offTankOnly: not the tank whom bossEntry attacks; he would pull the boss along. range: only adds this near, for those
// that stand between packs not pulled yet. ownAura: not for a bot that carries this aura in ownStacks or more (the mark
// of that enemy, which makes everybody near it turn to another one for a while).
struct PriorityAddRule
{
    uint32 bossEntry;
    uint32 bossAura;
    std::array<uint32, 4> addEntries;
    uint8 roles = ROLE_DPS;
    uint8 minStacks = 1;
    bool onlyInCombat = false;
    bool needsSight = false;
    bool sameTarget = false;
    bool offTankOnly = false;
    float range = 60.0f;
    uint32 ownAura = 0;
    uint8 ownStacks = 1;
};

// Nobody of these roles hits the unit while it carries aura (reflection, a shield that heals it, a punished stance).
struct HoldFireRule
{
    uint32 entry;
    uint32 aura;
    uint8 roles = ROLE_ALL;
};

// The tank that has the boss holds it at this spot (away from a hazard, or in the middle of the room). The tank moves
// when it is further than radius from the spot. With roles set, everybody of these roles goes there instead, whoever
// the boss attacks, and stays there.
struct TankSpotRule
{
    uint32 bossEntry;
    uint32 castSpell;
    uint32 aura;
    float x;
    float y;
    float z;
    float radius;
    uint8 roles = 0;
};

// During the fight, a bot that lacks missingAura uses the nearest of these: a creature with a spell click or a
// gameobject. users: how many bots do it at the same time (0 = everyone). objectAura: only a creature that carries it
// (the one that is lit).
struct UseRule
{
    uint32 bossEntry;
    uint32 bossAura;
    uint32 entry;
    bool isGameObject;
    uint32 missingAura;
    float searchRadius;
    uint8 users = 0;
    uint8 roles = ROLE_ALL;
    uint32 objectAura = 0;
};

// Raids: the tank that has the boss carries aura in stacks or more, and a second tank that carries less of it taunts
// the boss away.
struct TankSwapRule
{
    uint32 bossEntry;
    uint32 aura;
    uint8 stacks = 1;
};

// Bots hold up to maxHeld of the adds at a time with spell, a control effect of the encounter that any player can cast
// and that a blow breaks. They choose adds that nobody attacks, and everybody leaves a held one alone. whileEntry: only
// as long as one of these lives.
struct ControlRule
{
    uint32 bossEntry;
    uint32 addEntry;
    uint32 spell;
    uint8 maxHeld;
    uint32 whileEntry = 0;
    float range = 38.0f;
    uint8 roles = ROLE_RANGED_DPS;
};

// These roles never choose the creature as a target (a passive add that lures the tank away, one whose death hurts
// everybody), only while it carries needAura if one is set. holdArea: no area attacks beside it either. heightGap: only
// while it is this far above or below the bot, on another floor.
struct IgnoreRule
{
    uint32 entry;
    uint32 needAura = 0;
    uint8 roles = ROLE_ALL;
    bool holdArea = false;
    float heightGap = 0.0f;
};

// Several bosses at the same time that the tanks share out. A tank bot leaves alone what another tank holds; the one
// with the fewest takes what no tank holds, and what a tank with more than one of them cannot reach. apart: one tank
// must not hold two of them at all, although it reaches both.
struct TankSplitRule
{
    std::array<uint32, 8> entries;
    bool apart = false;
};

// Nobody dispels anything while a member carries the aura and fewer than this many (with him) stand within the radius:
// its end does the harm, and that is divided among those who are near.
struct KeepAuraRule
{
    uint32 aura;
    float radius;
    uint8 members;
};

// No heal works on whoever carries the aura. The healers wait with every spell but shields until it has remainingMs or
// less to run, so that the heals land when it ends.
struct HealWindowRule
{
    uint32 aura;
    int32 remainingMs;
};

// Creatures of the encounter that players steer. During the fight a bot clicks the nearest clickEntry, which gives him
// a free steeredEntry for as long as controlAura lasts; he does nothing else in that time. He sends it at the boss,
// lets it taunt him under its shield and strike. Every such creature gets a bot, a tank without the boss first and then
// those who fight from a distance. The next one starts pauseMs after the one before: they must not all get free
// together.
struct SteerRule
{
    uint32 bossEntry;
    uint32 clickEntry;
    uint32 steeredEntry;
    uint32 controlAura;
    int32 pauseMs;
    uint32 taunt;
    uint32 tauntCooldownMs;
    uint32 shield;
    uint32 shieldCooldownMs;
    uint32 strike;
    uint32 strikeCooldownMs;
};

// Where a mechanic that fits no row sends the bot now. straight: a line through the air instead of a path. hold: no new
// step; the bot stays, or ends the step that runs, and nothing else moves it.
struct SpecialSpot
{
    bool active = false;
    Position spot = {};
    bool straight = false;
    bool hold = false;
};

// last: the answer of the look before.
using SpecialSpotFinder = SpecialSpot (*)(Player* bot, SpecialSpot const& last);

struct DungeonRules
{
    uint32 mapId;
    char const* strategy;
    std::span<HazardRule const> hazards = {};
    std::span<RunOutRule const> runOuts = {};
    std::span<ConeRule const> cones = {};
    std::span<SafeZoneRule const> safeZones = {};
    std::span<SpreadRule const> spreads = {};
    std::span<LooseGroupRule const> looseGroups = {};
    std::span<PriorityAddRule const> priorityAdds = {};
    std::span<HoldFireRule const> holdFires = {};
    std::span<TankSpotRule const> tankSpots = {};
    std::span<UseRule const> uses = {};
    std::span<TankSwapRule const> tankSwaps = {};
    std::span<ControlRule const> controls = {};
    std::span<IgnoreRule const> ignores = {};
    std::span<TankSplitRule const> tankSplits = {};
    std::span<KeepAuraRule const> keepAuras = {};
    std::span<HealWindowRule const> healWindows = {};
    std::span<SteerRule const> steers = {};
    SpecialSpotFinder specialSpot = nullptr;
};

// One per dungeon, each defined in its own file in Rules/.
extern DungeonRules const RULES_SHADO_PAN_MONASTERY;       // 959, mop-spm
extern DungeonRules const RULES_TEMPLE_OF_JADE_SERPENT;    // 960, mop-tjs
extern DungeonRules const RULES_STORMSTOUT_BREWERY;        // 961, mop-ssb
extern DungeonRules const RULES_GATE_OF_THE_SETTING_SUN;   // 962, mop-gss
extern DungeonRules const RULES_MOGUSHAN_PALACE;           // 994, mop-mgp
extern DungeonRules const RULES_SCARLET_HALLS;             // 1001, mop-sh
extern DungeonRules const RULES_SCARLET_MONASTERY;         // 1004, mop-sm
extern DungeonRules const RULES_SCHOLOMANCE;               // 1007, mop-scholo
extern DungeonRules const RULES_SIEGE_OF_NIUZAO_TEMPLE;    // 1011, mop-snt
extern DungeonRules const RULES_TERRACE_OF_ENDLESS_SPRING; // 996, mop-tes
extern DungeonRules const RULES_MOGUSHAN_VAULTS;           // 1008, mop-msv
extern DungeonRules const RULES_HEART_OF_FEAR;             // 1009, mop-hof
extern DungeonRules const RULES_THRONE_OF_THUNDER;         // 1098, mop-tot
extern DungeonRules const RULES_SIEGE_OF_ORGRIMMAR;        // 1136, mop-soo

// Broken Isles, files LegionRules*.cpp.
extern DungeonRules const RULES_LEGION_EYE_OF_AZSHARA;                  // 1456, legion-eoa
extern DungeonRules const RULES_LEGION_VAULT_OF_THE_WARDENS;            // 1493, legion-votw
extern DungeonRules const RULES_LEGION_DARKHEART_THICKET;               // 1466, legion-dht
extern DungeonRules const RULES_LEGION_BLACK_ROOK_HOLD;                 // 1501, legion-brh
extern DungeonRules const RULES_LEGION_NELTHARIONS_LAIR;                // 1458, legion-nl
extern DungeonRules const RULES_LEGION_HALLS_OF_VALOR;                  // 1477, legion-hov
extern DungeonRules const RULES_LEGION_MAW_OF_SOULS;                    // 1492, legion-mos
extern DungeonRules const RULES_LEGION_COURT_OF_STARS;                  // 1571, legion-cos
extern DungeonRules const RULES_LEGION_THE_ARCWAY;                      // 1516, legion-arc
extern DungeonRules const RULES_LEGION_VIOLET_HOLD_LEGION;              // 1544, legion-vh
extern DungeonRules const RULES_LEGION_RETURN_TO_KARAZHAN;              // 1651, legion-kara
extern DungeonRules const RULES_LEGION_CATHEDRAL_OF_ETERNAL_NIGHT;      // 1677, legion-coen
extern DungeonRules const RULES_LEGION_SEAT_OF_THE_TRIUMVIRATE;         // 1753, legion-seat
extern DungeonRules const RULES_LEGION_EMERALD_NIGHTMARE;               // 1520, legion-en
extern DungeonRules const RULES_LEGION_TRIAL_OF_VALOR;                  // 1648, legion-tov
extern DungeonRules const RULES_LEGION_THE_NIGHTHOLD;                   // 1530, legion-nh
extern DungeonRules const RULES_LEGION_TOMB_OF_SARGERAS;                // 1676, legion-tos
extern DungeonRules const RULES_LEGION_ANTORUS;                         // 1712, legion-ant

// Cataclysm raids, files CataRules*.cpp.
extern DungeonRules const RULES_CATA_TOFW;                              // 754, cata-tofw
extern DungeonRules const RULES_CATA_BOT;                               // 671, cata-bot
extern DungeonRules const RULES_CATA_BWD;                               // 669, cata-bwd

// Naxxramas of level 160, strategy class Naxx160Strategy in Ai/Raid/Naxx.
extern DungeonRules const RULES_NAXXRAMAS_160;                          // 2921, naxx160

DungeonRules const* GetDungeonRules(uint32 mapId);
DungeonRules const* GetDungeonRules(std::string const& strategy);
}  // namespace MopDungeonBots

#endif
