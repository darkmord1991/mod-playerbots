/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonShared.h"

// Return to Karazhan (map 1651), scripts in src/server/scripts/DC/BrokenIsles/ReturnToKarazhan. Radii: SpellRadius.dbc
// or the scripts, cone angles: spell_cone. Areas and cones reach 1.5 yd further, by the combat reach of the player. A
// bot of 255 has about 210,000 health; heroic and Mythic hit harder than the numbers here.
//
// Left to the generic AI or to the scripts on purpose:
// - AvoidAoeAction sees the persistent areas: Flame Gale (227471), Burning Blaze (228197), Sacred Ground (227789), the
//   discharges of the Curator (227289), the Energy Void (227523), the rings of Flame Wreath (228257, a bot that leaves
//   one does not set it off), the Fel Flames (229249), Charred Earth (228864) and the lit tiles of the chess board.
// - Interrupts (Heat Wave, Burning Blast, Stabilize Rift) and dispels.
// - Maiden: the script ends the stun of the bots, and her cast breaks by itself once the Bulwark is gone.
// - Mana Devourer: his loose mana goes to the nearest bots. Shade of Medivh: Ceaseless Winter stops at two stacks.
// - Viz'aduum: his portals take everybody along. The bombs (229285) fall without a warning.
// - Below a fifth of a bot's health now and then: Leftovers, Bubble Blast, Wash Away, Shared Suffering, Mighty Stomp,
//   Will Breaker, Holy Bolt.
// - Moroes' ghost traps: a used one stays where it is, a UseRule would hold a bot there for ever.
namespace MopDungeonBots
{
namespace
{
enum ReturnToKarazhanIds : uint32
{
    // Trash
    NPC_FORLORN_SPIRIT = 114626,
    NPC_FEL_BAT = 115484,
    SPELL_SOUL_LEECH = 228254,           // 2.5 s cast, 5 s channel
    SPELL_FEL_BREATH = 229622,           // 2 s cast, 3 s channel

    // Opera Hall, Westfall Story
    NPC_TOE_KNEE = 114261,
    NPC_MRRGRIA = 114260,
    NPC_SHORELINE_TIDESPEAKER = 114266,
    SPELL_BURNING_LEG_SWEEP = 227568,    // 2.75 s cast

    // Opera Hall, Beautiful Beast
    NPC_LUMINORE = 114329,
    NPC_BABBLET = 114330,
    NPC_MRS_CAULDRONS = 114522,

    // Attumen the Huntsman
    NPC_MIDNIGHT = 114264,
    SPELL_MEZAIR = 227339,               // 2 s cast

    // Moroes and four of his six guests
    NPC_MOROES = 114312,
    NPC_BARONESS_DOROTHEA = 114316,
    NPC_LADY_CATRIONA = 114317,
    NPC_BARON_RAFE = 114318,
    NPC_LADY_KEIRA = 114319,
    NPC_LORD_ROBIN = 114320,
    NPC_LORD_CRISPIN = 114321,
    NPC_WHIRLING_EDGE = 114327,
    SPELL_IRON_WHIRLWIND = 227646,       // 1 s cast, 8 s channel

    // The Curator
    NPC_CURATOR = 114247,
    NPC_VOLATILE_ENERGY = 114249,

    // Mana Devourer
    NPC_MANA_DEVOURER = 114252,

    // Shade of Medivh
    NPC_SHADE_OF_MEDIVH = 114350,
    NPC_GUARDIANS_IMAGE = 114675,
    SPELL_FROSTBITE = 227592,            // a stun, until the fire comes or for 8 s
    SPELL_INFERNO_BOLT_MARK = 228249,    // 3 s, as long as the cast

    // Chess
    NPC_CHESS_KING = 115388,
    NPC_CHESS_QUEEN = 115395,
    NPC_CHESS_BISHOP_LIGHT = 115401,
    NPC_CHESS_BISHOP_DARK = 115402,
    NPC_CHESS_KNIGHT = 115406,
    NPC_CHESS_ROOK = 115407,
    SPELL_VULNERABLE = 229495,           // 20 s on the King after the death of a piece

    // Viz'aduum the Watcher
    NPC_VIZADUUM = 114790,
    NPC_FEL_CANNON = 115274,
    NPC_SOUL_HARVESTER = 115694,
    SPELL_DISINTEGRATE = 229151,         // 1 s cast
    SPELL_CHAOTIC_SHADOWS = 229159,      // 10 s

    // Nightbane
    NPC_NIGHTBANE = 114895,
    NPC_BONECURSE = 114903,
    SPELL_CINDER_BREATH = 228785,        // 2 s cast
};

constexpr HazardRule HAZARDS[] = {
    // Lord Robin's blade lies where it fell for 18 to 30 s: 15,700 every two seconds within 6 yd. The aura belongs to a
    // creature, so the generic AI does not see it.
    {NPC_WHIRLING_EDGE, 7.5f},
    // The Fel Beam walks after its player for eight seconds: 5,000 twice a second within 4 yd.
    {NPC_FEL_CANNON, 7.0f},
    // Four stand round the first ship and burn everybody within 9 yd (SoulHarvestRadius): 34,400 each second.
    {NPC_SOUL_HARVESTER, 11.0f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // 10 yd: 34,000 at once and 109,000 in the next twelve seconds, unless somebody dispels it. He does not follow
    // while he casts, so the tank goes too.
    {NPC_TOE_KNEE, SPELL_BURNING_LEG_SWEEP, 0, 0, 12.0f},
    // 10 yd (227651): 13,400 each second for eight seconds. He walks at a quarter of his speed meanwhile.
    {NPC_BARON_RAFE, SPELL_IRON_WHIRLWIND, 0, 0, 13.0f},
    // 7 yd (228255): 13,800 twice a second for five seconds, and it heals the spirit.
    {NPC_FORLORN_SPIRIT, SPELL_SOUL_LEECH, 0, 0, 9.0f},
};

constexpr ConeRule CONES[] = {
    // Midnight charges through a cone of 35 degrees and 34 yd at a random player: 41,300, every six seconds until she
    // carries Attumen again. She keeps the facing.
    {NPC_MIDNIGHT, SPELL_MEZAIR, 0, 17.5f, 35.5f},
    // 15 degrees, 100 yd, at a random player: 45,300 and a throw of 20 yd, on the ships over the edge.
    {NPC_VIZADUUM, SPELL_DISINTEGRATE, 0, 7.5f, 100.0f},
    // 30 degrees, 30 yd, 44,300, at his tank.
    {NPC_NIGHTBANE, SPELL_CINDER_BREATH, 0, 15.0f, 31.5f, 0, ROLE_NOT_TANK},
    // SwipeTail: 45,300 and a throw, every twelve seconds and without a cast, on whoever is in the quarter behind him
    // within 15 yd and both reaches (his is 6).
    {NPC_NIGHTBANE, 0, 0, 27.0f, 22.5f, 0, ROLE_NOT_TANK, false, 180.0f},
    // 30 degrees, 60 yd (229623): 34,400 each second for three seconds.
    {NPC_FEL_BAT, SPELL_FEL_BREATH, 0, 15.0f, 61.5f, 0, ROLE_NOT_TANK},
};

constexpr SpreadRule SPREADS[] = {
    // Inferno Bolt hits everybody within 8 yd of its player: 34,400 and 51,600 in the next five seconds. If somebody is
    // frozen the bolt goes there, and this one cannot walk away.
    {SPELL_INFERNO_BOLT_MARK, 10.0f},
    {SPELL_FROSTBITE, 10.0f, false},
    // Two seconds after its end it bursts where the player stood: 45,300 within 10 yd (229161).
    {SPELL_CHAOTIC_SHADOWS, 12.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Arcane Bomb: 44,300 within 10 yd of a random player, every 14 s.
    {NPC_MANA_DEVOURER, 11.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // Westfall Story. Each of the three tidespeakers throws 44,300 at somebody every ten seconds. They stand still, and
    // cannot be attacked before Mrrgria comes.
    {NPC_MRRGRIA, 0, {NPC_SHORELINE_TIDESPEAKER, NPC_MRRGRIA, NPC_TOE_KNEE}},
    // Before that: at half of his health his gang goes away with him, and together they have more than that half.
    {NPC_TOE_KNEE, 0, {NPC_TOE_KNEE}},
    // Beautiful Beast. One servant after the other: each death heals the rest by a quarter. Mrs. Cauldrons hurts most.
    // Coggleston cannot be hurt before they are dead.
    {0, 0, {NPC_MRS_CAULDRONS, NPC_LUMINORE, NPC_BABBLET}},
    // The guests first, all together have less health than Moroes. Catriona heals him, Keira makes him half as strong
    // again, Dorothea stuns a caster, Robin throws the blades.
    {NPC_MOROES, 0, {NPC_LADY_CATRIONA, NPC_LADY_KEIRA, NPC_BARONESS_DOROTHEA, NPC_LORD_ROBIN}},
    {NPC_MOROES, 0, {NPC_BARON_RAFE, NPC_LORD_CRISPIN}},
    // Each lightning of an energy is stronger than the last one, up to 29,000 every two seconds. It is passive.
    {NPC_CURATOR, 0, {NPC_VOLATILE_ENERGY}},
    // He is gone until his three images are dead. They stand 36 yd apart.
    {.bossEntry = NPC_SHADE_OF_MEDIVH,
     .bossAura = 0,
     .addEntries = {NPC_GUARDIANS_IMAGE},
     .roles = ROLE_TANK | ROLE_DPS,
     .sameTarget = true},
    // The King takes a tenth of the damage, and all of it for 20 s after the death of a piece. All pieces are passive
    // and nobody would attack them. After three minutes his protection ends anyway.
    {NPC_CHESS_KING, SPELL_VULNERABLE, {NPC_CHESS_KING}, ROLE_TANK | ROLE_DPS},
    {.bossEntry = NPC_CHESS_KING,
     .bossAura = 0,
     .addEntries = {NPC_CHESS_BISHOP_LIGHT, NPC_CHESS_BISHOP_DARK, NPC_CHESS_KNIGHT, NPC_CHESS_ROOK},
     .roles = ROLE_TANK | ROLE_DPS,
     .sameTarget = true},
    {NPC_CHESS_KING, 0, {NPC_CHESS_QUEEN, NPC_CHESS_KING}, ROLE_TANK | ROLE_DPS},
    // Its shards add up on everybody, and Nightbane stays in the air until it is dead.
    {0, 0, {NPC_BONECURSE}},
};

constexpr IgnoreRule IGNORES[] = {
    // Passive adds have no victim, and that lures the tank away from the boss.
    {NPC_VOLATILE_ENERGY, 0, ROLE_TANK},
};
}  // namespace

DungeonRules const RULES_LEGION_RETURN_TO_KARAZHAN = {
    .mapId = 1651,
    .strategy = "legion-kara",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .ignores = IGNORES,
};
}  // namespace MopDungeonBots
