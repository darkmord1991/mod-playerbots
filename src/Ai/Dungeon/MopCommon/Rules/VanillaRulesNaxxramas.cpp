/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <list>
#include <vector>

#include "Creature.h"
#include "GameObject.h"
#include "InstanceScript.h"
#include "MopCommonShared.h"
#include "Player.h"
#include "Playerbots.h"

// Naxxramas of level 160 (map 2921, 10 to 40 players). Scripts in src/server/scripts/DC/Naxx40, damage in the notes for
// a player of level 160. The rooms are those of map 533, so the strategy naxx160 takes three dances from the strategy
// naxx: Grobbulus' round, Heigan's floor and Thaddius with his two helpers (see Naxx160Strategy).
//
// Left to the generic AI or to the scripts on purpose:
// - Noth: his curse is cleansed as in any other fight. He leaves for his balcony by himself.
// - Gothik: the raid stays together on the living side. After two minutes he opens the gate for such a raid.
// - Maexxna: the Web Spray holds everybody, every 40 s.
// - Patchwerk: the Hateful Strike looks for a second tank by itself. Whom the hook has pulled walks back like any
//   caster who stands too near.
// - Razuvious: the Disrupting Shout reaches 60 yd.
// - Sapphiron: Life Drain is cleansed as in any other fight.
// - Kel'Thuzad: Chains and Detonate Mana cannot be avoided.
namespace MopDungeonBots
{
namespace
{
enum NaxxramasIds : uint32
{
    DATA_NAXX_HORSEMEN = 12,                    // GetBossState of the instance script
    DATA_NAXX_SAPPHIRON = 13,
    DATA_NAXX_KELTHUZAD = 14,

    // Spider wing
    NPC_NAXX_ANUBREKHAN = 351009,
    NPC_NAXX_CRYPT_GUARD = 351082,
    NPC_NAXX_CORPSE_SCARAB = 351083,
    NPC_NAXX_SPIKES = 351108,
    SPELL_NAXX_LOCUST_SWARM = 947078,
    SPELL_NAXX_PURSUED = 947120,
    NPC_NAXX_FAERLINA = 351007,
    NPC_NAXX_FOLLOWER = 351080,
    NPC_NAXX_WORSHIPPER = 351081,
    SPELL_NAXX_FAERLINA_FRENZY = 28798,
    NPC_NAXX_MAEXXNA = 351006,
    NPC_NAXX_WEB_WRAP = 351079,
    NPC_NAXX_SPIDERLING = 351088,

    // Plague wing
    NPC_NAXX_NOTH = 351008,
    NPC_NAXX_PLAGUED_GUARDIAN = 351085,
    NPC_NAXX_PLAGUED_CHAMPION = 351086,
    NPC_NAXX_PLAGUED_WARRIOR = 351087,
    NPC_NAXX_LOATHEB = 351020,
    NPC_NAXX_SPORE = 351066,
    SPELL_NAXX_NECROTIC_AURA = 55593,

    // Abomination wing
    NPC_NAXX_PATCHWERK = 351028,
    NPC_NAXX_GROBBULUS = 351003,
    NPC_NAXX_GROBBULUS_CLOUD = 351089,
    NPC_NAXX_FALLOUT_SLIME = 351067,
    NPC_NAXX_GLUTH = 351004,
    NPC_NAXX_ZOMBIE_CHOW = 351069,
    SPELL_NAXX_MORTAL_WOUND = 25646,

    // Military wing
    NPC_NAXX_RAZUVIOUS = 351036,
    NPC_NAXX_UNDERSTUDY = 351084,
    NPC_NAXX_OBEDIENCE_CRYSTAL = 351109,
    SPELL_NAXX_FORCE_OBEDIENCE = 947121,
    SPELL_NAXX_UNDERSTUDY_TAUNT = 29060,
    SPELL_NAXX_BONE_BARRIER = 29061,
    SPELL_NAXX_BLOOD_STRIKE = 61696,
    NPC_NAXX_GOTHIK = 351035,
    NPC_NAXX_LIVING_TRAINEE = 351043,
    NPC_NAXX_LIVING_KNIGHT = 351044,
    NPC_NAXX_LIVING_RIDER = 351045,
    NPC_NAXX_SPECTRAL_TRAINEE = 351046,
    NPC_NAXX_SPECTRAL_KNIGHT = 351050,
    NPC_NAXX_SPECTRAL_HORSE = 351051,
    NPC_NAXX_SPECTRAL_RIDER = 351052,
    NPC_NAXX_MOGRAINE = 351037,
    NPC_NAXX_ZELIEK = 351038,
    NPC_NAXX_KORTHAZZ = 351039,
    NPC_NAXX_BLAUMEUX = 351040,
    NPC_NAXX_VOID_ZONE = 351118,
    SPELL_NAXX_MARK_OF_KORTHAZZ = 947122,
    SPELL_NAXX_MARK_OF_BLAUMEUX = 947123,
    SPELL_NAXX_MARK_OF_MOGRAINE = 947124,
    SPELL_NAXX_MARK_OF_ZELIEK = 947125,

    // Frostwyrm Lair
    NPC_NAXX_SAPPHIRON = 351018,
    NPC_NAXX_BLIZZARD = 351119,
    GO_NAXX_FROZEN_RUNE = 361002,
    SPELL_NAXX_ICEBOLT = 947069,
    NPC_NAXX_KELTHUZAD = 351019,
    NPC_NAXX_SOLDIER = 351073,
    NPC_NAXX_ABOMINATION = 351074,
    NPC_NAXX_SOUL_WEAVER = 351075,
    NPC_NAXX_GUARDIAN = 351076,
    NPC_NAXX_SHADOW_FISSURE = 351120,
    NPC_NAXX_SHADE_ANUBREKHAN = 351110,
    NPC_NAXX_SHADE_FAERLINA = 351111,
    NPC_NAXX_SHADE_NOTH = 351112,
    NPC_NAXX_SHADE_HEIGAN = 351113,
    NPC_NAXX_SHADE_PATCHWERK = 351114,
    NPC_NAXX_SHADE_THADDIUS = 351115,
    NPC_NAXX_SHADE_RAZUVIOUS = 351116,
    NPC_NAXX_SHADE_MOGRAINE = 351117
};

// The third mark is still harmless enough (25,000), the fourth takes 60,000 and the fifth kills.
constexpr uint8 HORSEMEN_MARKS = 3;

constexpr HazardRule HAZARDS[] = {
    // Anub'Rekhan below the floor: the spikes strike for 54,000 within 4 yd. Whom they hunt keeps ahead of them.
    {NPC_NAXX_SPIKES, 16.0f, 0, false, ROLE_ALL, SPELL_NAXX_PURSUED},
    {NPC_NAXX_SPIKES, 7.0f},
    // Grobbulus' clouds grow by 1 yd every 4 s.
    {NPC_NAXX_GROBBULUS_CLOUD, 3.0f, 0, false, ROLE_ALL, 0, 1, 0.0f, true},
    // Blaumeux. 32,000 every 2.5 s within 2 yd.
    {NPC_NAXX_VOID_ZONE, 5.0f},
    // Sapphiron. The storm drifts, 3 yd wide.
    {NPC_NAXX_BLIZZARD, 7.0f},
    // Kel'Thuzad. It bursts after 5.5 s and kills whoever stands within 4 yd.
    {NPC_NAXX_SHADOW_FISSURE, 7.0f},
};

constexpr RunOutRule RUN_OUTS[] = {
    // Anub'Rekhan. The swarm surrounds him, his tank leads him round the room meanwhile.
    {NPC_NAXX_ANUBREKHAN, SPELL_NAXX_LOCUST_SWARM, SPELL_NAXX_LOCUST_SWARM, 0, 34.0f, ROLE_NOT_TANK},
};

constexpr ConeRule CONES[] = {
    // Maexxna: Poison Shock, 44,000.
    {NPC_NAXX_MAEXXNA, 0, 0, 45.0f, 30.0f, 0, ROLE_NOT_TANK, true},
    // Patchwerk: the Meat Cleaver, 60,000, from 75 % on.
    {NPC_NAXX_PATCHWERK, 0, 0, 50.0f, 14.0f, 0, ROLE_NOT_TANK, true},
    // Grobbulus: a Fallout Slime for everybody whom his spray hits.
    {NPC_NAXX_GROBBULUS, 0, 0, 40.0f, 30.0f, 0, ROLE_NOT_TANK, true},
    // Sapphiron: Cleave in front, Tail Sweep behind. He attacks nobody while he flies.
    {NPC_NAXX_SAPPHIRON, 0, 0, 50.0f, 18.0f, 0, ROLE_NOT_TANK, true},
    {NPC_NAXX_SAPPHIRON, 0, 0, 40.0f, 30.0f, 0, ROLE_NOT_TANK, true, 180.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // The Icebolts burst within 10 yd.
    {NPC_NAXX_SAPPHIRON, 10.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    {NPC_NAXX_ANUBREKHAN, 0, {NPC_NAXX_CRYPT_GUARD, NPC_NAXX_CORPSE_SCARAB}, ROLE_DPS},
    {NPC_NAXX_ANUBREKHAN, 0, {NPC_NAXX_CRYPT_GUARD, NPC_NAXX_CORPSE_SCARAB}, ROLE_TANK, 1, false, false, false, true},
    // A Worshipper that dies takes Faerlina's frenzy with it. Without a frenzy it is worth half as much, so the damage
    // dealers leave them alone until then.
    {NPC_NAXX_FAERLINA, SPELL_NAXX_FAERLINA_FRENZY, {NPC_NAXX_WORSHIPPER}, ROLE_DPS, 1, false, false, true},
    {NPC_NAXX_FAERLINA, 0, {NPC_NAXX_FOLLOWER, NPC_NAXX_FAERLINA}, ROLE_DPS, 1, false, false, true},
    // The cocoons hang up in the web. After 20 s spiderlings come out of them.
    {NPC_NAXX_MAEXXNA, 0, {NPC_NAXX_WEB_WRAP}, ROLE_RANGED_DPS, 1, false, false, true},
    {NPC_NAXX_MAEXXNA, 0, {NPC_NAXX_SPIDERLING}, ROLE_DPS, 1, false, false, false, false, 40.0f},
    {NPC_NAXX_NOTH, 0, {NPC_NAXX_PLAGUED_CHAMPION, NPC_NAXX_PLAGUED_GUARDIAN, NPC_NAXX_PLAGUED_WARRIOR}, ROLE_DPS},
    {NPC_NAXX_NOTH, 0, {NPC_NAXX_PLAGUED_CHAMPION, NPC_NAXX_PLAGUED_GUARDIAN, NPC_NAXX_PLAGUED_WARRIOR}, ROLE_TANK, 1,
        false, false, false, true},
    // Its death helps five players near it: more critical strikes, no threat.
    {NPC_NAXX_LOATHEB, 0, {NPC_NAXX_SPORE}, ROLE_DPS, 1, false, false, true, false, 20.0f},
    {NPC_NAXX_GROBBULUS, 0, {NPC_NAXX_FALLOUT_SLIME}, ROLE_DPS, 1, false, false, false, false, 40.0f},
    // Each one that reaches Gluth gives him 5 % of his health. After Decimate nobody has much time for them.
    {NPC_NAXX_GLUTH, 0, {NPC_NAXX_ZOMBIE_CHOW}, ROLE_RANGED_DPS, 1, false, false, false, false, 45.0f},
    {NPC_NAXX_RAZUVIOUS, 0, {NPC_NAXX_RAZUVIOUS}, ROLE_DPS},
    // Only those that fight already: the others stand behind the gate.
    {NPC_NAXX_GOTHIK, 0,
        {NPC_NAXX_LIVING_RIDER, NPC_NAXX_LIVING_KNIGHT, NPC_NAXX_SPECTRAL_RIDER, NPC_NAXX_SPECTRAL_KNIGHT},
        ROLE_DPS | ROLE_TANK, 1, true},
    {NPC_NAXX_GOTHIK, 0,
        {NPC_NAXX_SPECTRAL_HORSE, NPC_NAXX_LIVING_TRAINEE, NPC_NAXX_SPECTRAL_TRAINEE}, ROLE_DPS | ROLE_TANK, 1, true},
    // The two that are tanked in turn: whoever carries three marks of one goes for the other.
    {NPC_NAXX_KORTHAZZ, 0, {NPC_NAXX_KORTHAZZ}, ROLE_DPS, 1, false, false, false, false, 80.0f,
        SPELL_NAXX_MARK_OF_KORTHAZZ, HORSEMEN_MARKS},
    {NPC_NAXX_MOGRAINE, 0, {NPC_NAXX_MOGRAINE}, ROLE_DPS, 1, false, false, false, false, 80.0f,
        SPELL_NAXX_MARK_OF_MOGRAINE, HORSEMEN_MARKS},
    {NPC_NAXX_BLAUMEUX, 0, {NPC_NAXX_BLAUMEUX}, ROLE_DPS, 1, false, false, false, false, 60.0f,
        SPELL_NAXX_MARK_OF_BLAUMEUX, HORSEMEN_MARKS},
    {NPC_NAXX_ZELIEK, 0, {NPC_NAXX_ZELIEK}, ROLE_DPS, 1, false, false, false, false, 60.0f,
        SPELL_NAXX_MARK_OF_ZELIEK, HORSEMEN_MARKS},
    // Kel'Thuzad, first phase: only what comes to the middle. The rooms wake up one after the other.
    {NPC_NAXX_KELTHUZAD, 0, {NPC_NAXX_SOUL_WEAVER, NPC_NAXX_SOLDIER, NPC_NAXX_ABOMINATION}, ROLE_RANGED_DPS, 1, true,
        false, false, false, 35.0f},
    {NPC_NAXX_KELTHUZAD, 0, {NPC_NAXX_ABOMINATION, NPC_NAXX_SOUL_WEAVER}, ROLE_MELEE_DPS | ROLE_TANK, 1, true, false,
        false, false, 25.0f},
    // Last phase. A shade falls before the next one comes; the guardians only have to be held.
    {NPC_NAXX_KELTHUZAD, 0,
        {NPC_NAXX_SHADE_FAERLINA, NPC_NAXX_SHADE_HEIGAN, NPC_NAXX_SHADE_THADDIUS, NPC_NAXX_SHADE_RAZUVIOUS},
        ROLE_DPS, 1, false, false, true},
    {NPC_NAXX_KELTHUZAD, 0,
        {NPC_NAXX_SHADE_ANUBREKHAN, NPC_NAXX_SHADE_NOTH, NPC_NAXX_SHADE_PATCHWERK, NPC_NAXX_SHADE_MOGRAINE},
        ROLE_DPS, 1, false, false, true},
    {NPC_NAXX_KELTHUZAD, 0, {NPC_NAXX_GUARDIAN}, ROLE_TANK, 1, false, false, false, true},
    {NPC_NAXX_KELTHUZAD, 0,
        {NPC_NAXX_SHADE_PATCHWERK, NPC_NAXX_SHADE_MOGRAINE, NPC_NAXX_SHADE_ANUBREKHAN, NPC_NAXX_SHADE_THADDIUS},
        ROLE_TANK, 1, false, false, false, true},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    {NPC_NAXX_LOATHEB, 0, 0, 2877.57f, -3967.00f, 274.1f, 5.0f},
    // Everybody else who fights from a distance stands together there: a spore helps five.
    {NPC_NAXX_LOATHEB, 0, 0, 2896.96f, -3980.61f, 274.1f, 6.0f, ROLE_RANGED},
    // The corner far from the gratings that the zombies come out of.
    {NPC_NAXX_GLUTH, 0, 0, 3331.48f, -3109.06f, 297.4f, 5.0f},
    // 59 yd apart: a mark reaches 55 yd.
    {NPC_NAXX_KORTHAZZ, 0, 0, 2542.90f, -3017.00f, 241.35f, 4.0f},
    {NPC_NAXX_MOGRAINE, 0, 0, 2585.90f, -2971.60f, 241.35f, 4.0f},
    {NPC_NAXX_SAPPHIRON, 0, 0, 3512.07f, -5274.06f, 137.3f, 5.0f},
    {NPC_NAXX_KELTHUZAD, 0, 0, 3709.19f, -5104.86f, 142.0f, 5.0f},
    {NPC_NAXX_GUARDIAN, 0, 0, 3746.05f, -5112.74f, 142.0f, 6.0f},
};

constexpr TankSwapRule TANK_SWAPS[] = {
    {NPC_NAXX_GLUTH, SPELL_NAXX_MORTAL_WOUND, 4},
    {NPC_NAXX_KORTHAZZ, SPELL_NAXX_MARK_OF_KORTHAZZ, HORSEMEN_MARKS},
    {NPC_NAXX_MOGRAINE, SPELL_NAXX_MARK_OF_MOGRAINE, HORSEMEN_MARKS},
};

constexpr TankSplitRule TANK_SPLITS[] = {
    {{NPC_NAXX_KORTHAZZ, NPC_NAXX_MOGRAINE}, true},
    {{NPC_NAXX_GUARDIAN}},
};

constexpr IgnoreRule IGNORES[] = {
    // Up in the web only spells and arrows reach them.
    {NPC_NAXX_WEB_WRAP, 0, ROLE_TANK | ROLE_MELEE_DPS},
    // Razuvious' students are needed alive. One that nobody steers belongs to the tanks, and he belongs to a student.
    {NPC_NAXX_UNDERSTUDY, 0, ROLE_NOT_TANK, true},
    {NPC_NAXX_RAZUVIOUS, 0, ROLE_TANK},
    // Gothik watches from his balcony until his last wave has come.
    {NPC_NAXX_GOTHIK, 0, ROLE_ALL, false, 10.0f},
    // The two casters strike whoever is near. A tank who takes that for a loose enemy lets Korth'azz go.
    {NPC_NAXX_BLAUMEUX, 0, ROLE_TANK},
    {NPC_NAXX_ZELIEK, 0, ROLE_TANK},
    // A Soldier of the Frozen Wastes bursts in the face of whoever stands next to it.
    {NPC_NAXX_SOLDIER, 0, ROLE_TANK | ROLE_MELEE_DPS},
};

constexpr HealWindowRule HEAL_WINDOWS[] = {
    // Loatheb takes it away after 15 of its 17 s. Then there are 5 s to heal before the next one.
    {SPELL_NAXX_NECROTIC_AURA, 3500},
};

constexpr SteerRule STEERS[] = {
    {NPC_NAXX_RAZUVIOUS, NPC_NAXX_OBEDIENCE_CRYSTAL, NPC_NAXX_UNDERSTUDY, SPELL_NAXX_FORCE_OBEDIENCE, 15000,
        SPELL_NAXX_UNDERSTUDY_TAUNT, 20000, SPELL_NAXX_BONE_BARRIER, 30000, SPELL_NAXX_BLOOD_STRIKE, 4000},
};

// ----- The Four Horsemen -----

constexpr float ROOM_SCAN = 150.0f;
constexpr float VOID_ZONE_SAFE = 6.0f;
// From this raid size on two stand at each post.
constexpr uint32 DOUBLE_POSTS = 20;
// Whoever is this close to one of its places holds the post.
constexpr float POST_HELD = 15.0f;
// A holy priest who has died goes on as a spirit for 15 s: alive for the game, but the casters look through him.
constexpr uint32 SPELL_SPIRIT_OF_REDEMPTION = 27827;

// Near each of the two casters somebody has to stand, or they punish the whole raid. Three places each, because
// Blaumeux throws void zones; out of reach of the mark of the other caster (55 yd).
struct CasterPost
{
    uint32 entry;
    uint32 mark;
    std::array<Position, 3> places;
};

constexpr uint8 POSTS = 2;
CasterPost const CASTER_POSTS[POSTS] = {
    {NPC_NAXX_BLAUMEUX, SPELL_NAXX_MARK_OF_BLAUMEUX,
        {{{2484.6f, -2947.1f, 241.3f}, {2487.7f, -2959.2f, 241.3f}, {2478.5f, -2953.4f, 241.3f}}}},
    {NPC_NAXX_ZELIEK, SPELL_NAXX_MARK_OF_ZELIEK,
        {{{2523.5f, -2904.5f, 241.3f}, {2528.5f, -2911.5f, 241.4f}, {2533.0f, -2919.0f, 241.5f}}}},
};

// Where somebody waits for his marks to go: behind the back of the living ones, by who they are.
Position const REST_FROM_TANKED = {2522.0f, -2950.0f, 245.6f};
Position const REST_FROM_CASTERS = {2560.0f, -2966.0f, 241.4f};

bool IsAt(Position const& left, Position const& right) { return left.GetExactDist2d(&right) < 1.0f; }

// The post that the player holds, or the one that he goes to because of three marks from the other one. -1: none.
int32 GetHeldPost(Player* player)
{
    for (int32 post = 0; post < POSTS; ++post)
        for (Position const& place : CASTER_POSTS[post].places)
            if (player->GetExactDist2d(&place) < POST_HELD)
                return post;

    for (int32 post = 0; post < POSTS; ++post)
        if (GetSpellStacks(player, CASTER_POSTS[post].mark) >= HORSEMEN_MARKS)
            return 1 - post;

    return -1;
}

// The post that the bot has to take now, at the start or because somebody has died there. -1: none. The same order for
// everybody who asks. Healers go first, two at most, for a damage dealer dies there alone within 35 s. One of them
// always stays with the tanks.
int32 GetPostToTake(Player* bot)
{
    std::vector<Player*> members = GetOtherMembers(bot);
    members.push_back(bot);
    uint32 const perPost = members.size() < DOUBLE_POSTS ? 1 : 2;
    std::erase_if(members, [](Player* member)
    {
        return !(GetRole(member) & ROLE_RANGED) || HasSpellAura(member, SPELL_SPIRIT_OF_REDEMPTION);
    });
    std::sort(members.begin(), members.end(), [](Player* left, Player* right)
    {
        return left->GetGUID() < right->GetGUID();
    });

    std::array<uint32, POSTS> held = {};
    for (Player* member : members)
        if (int32 const post = GetHeldPost(member); post >= 0)
            ++held[post];

    std::vector<int32> open;
    for (uint32 round = 0; round < perPost; ++round)
        for (int32 post = 0; post < POSTS; ++post)
            if (held[post] <= round)
                open.push_back(post);

    if (open.empty())
        return -1;

    std::vector<Player*> healers;
    std::vector<Player*> fighters;
    std::size_t healersAtPosts = 0;
    for (Player* member : members)
    {
        bool const isHealer = GetRole(member) == ROLE_HEALER;
        int32 const post = GetHeldPost(member);
        // In a crowd nobody holds the post: the raid is there for the caster himself.
        if (post >= 0 && held[post] <= perPost)
            healersAtPosts += isHealer;
        else
            (isHealer ? healers : fighters).push_back(member);
    }

    std::size_t const wanted = healersAtPosts < POSTS ? POSTS - healersAtPosts : 0;
    healers.resize(healers.empty() ? 0 : std::min(healers.size() - 1, wanted));
    healers.insert(healers.end(), fighters.begin(), fighters.end());
    for (std::size_t i = 0; i < std::min(healers.size(), open.size()); ++i)
        if (healers[i] == bot)
            return open[i];

    return -1;
}

SpecialSpot FindPostSpot(Player* bot, int32 post, SpecialSpot const& last)
{
    // Three marks: the two posts change places.
    if (GetSpellStacks(bot, CASTER_POSTS[post].mark) >= HORSEMEN_MARKS &&
        GetSpellStacks(bot, CASTER_POSTS[1 - post].mark) < HORSEMEN_MARKS)
        post = 1 - post;

    std::list<Creature*> const zones = GetLiving(bot, NPC_NAXX_VOID_ZONE, ROOM_SCAN);
    auto const isClear = [&zones](Position const& place)
    {
        return std::none_of(zones.begin(), zones.end(), [&place](Creature* zone)
        {
            return zone->GetExactDist2d(&place) < VOID_ZONE_SAFE;
        });
    };

    std::array<Position, 3> const& places = CASTER_POSTS[post].places;
    for (Position const& place : places)
        if (last.active && IsAt(last.spot, place) && isClear(place))
            return {true, place};

    auto const clear = std::find_if(places.begin(), places.end(), isClear);
    return {true, clear != places.end() ? *clear : places.front()};
}

SpecialSpot FindHorsemenSpot(Player* bot, SpecialSpot const& last)
{
    auto const isAlive = [bot](uint32 entry) { return !GetLiving(bot, entry, ROOM_SCAN).empty(); };
    bool const isBlaumeuxAlive = isAlive(NPC_NAXX_BLAUMEUX);
    bool const isZeliekAlive = isAlive(NPC_NAXX_ZELIEK);
    if (isBlaumeuxAlive && isZeliekAlive)
    {
        int32 post = GetPostToTake(bot);
        // Who has gone to a post stays with it.
        for (int32 i = 0; post < 0 && i < POSTS; ++i)
            for (Position const& place : CASTER_POSTS[i].places)
                if (last.active && IsAt(last.spot, place))
                    post = i;

        if (post >= 0)
            return FindPostSpot(bot, post, last);
    }

    // The others: the two that are tanked first, then the casters. Somebody with three marks of all that he could
    // strike goes away until they are gone.
    struct Horseman
    {
        uint32 entry;
        uint32 mark;
    };
    std::vector<Horseman> targets;
    if (isAlive(NPC_NAXX_KORTHAZZ))
        targets.push_back({NPC_NAXX_KORTHAZZ, SPELL_NAXX_MARK_OF_KORTHAZZ});
    if (isAlive(NPC_NAXX_MOGRAINE))
        targets.push_back({NPC_NAXX_MOGRAINE, SPELL_NAXX_MARK_OF_MOGRAINE});

    Position const& rest = targets.empty() ? REST_FROM_CASTERS : REST_FROM_TANKED;
    if (targets.empty())
    {
        if (isBlaumeuxAlive)
            targets.push_back({NPC_NAXX_BLAUMEUX, SPELL_NAXX_MARK_OF_BLAUMEUX});
        if (isZeliekAlive)
            targets.push_back({NPC_NAXX_ZELIEK, SPELL_NAXX_MARK_OF_ZELIEK});
    }

    uint32 const limit = last.active && IsAt(last.spot, rest) ? 1 : HORSEMEN_MARKS;
    for (Horseman const& horseman : targets)
    {
        if (GetSpellStacks(bot, horseman.mark) < limit)
            return {};

        // Whoever has one of them stays: he would take him along.
        for (Creature* creature : GetLiving(bot, horseman.entry, ROOM_SCAN))
            if (creature->GetVictim() == bot && (GetRole(bot) & ROLE_TANK))
                return {};
    }

    return targets.empty() ? SpecialSpot() : SpecialSpot{true, rest};
}

// ----- Sapphiron -----

constexpr float RUNE_SCAN = 120.0f;
// A rune protects within 6 yd of its middle.
constexpr float RUNE_KEEP = 5.0f;
constexpr float RUNE_PLACE = 3.0f;

// The breath kills whoever stands in no Frozen Rune, 8.5 s after they flare up. Players in the ice are safe.
SpecialSpot FindRuneSpot(Player* bot, SpecialSpot const& last)
{
    if (HasSpellAura(bot, SPELL_NAXX_ICEBOLT))
        return {};

    std::list<GameObject*> runes;
    bot->GetGameObjectListWithEntryInGrid(runes, GO_NAXX_FROZEN_RUNE, RUNE_SCAN);
    GameObject* nearest = nullptr;
    for (GameObject* rune : runes)
        if (!nearest || bot->GetExactDist2d(rune) < bot->GetExactDist2d(nearest))
            nearest = rune;

    if (!nearest)
        return {};

    if (last.active && nearest->GetExactDist2d(&last.spot) < RUNE_KEEP)
        return last;

    // Round the middle, not all on one point.
    float const angle = nearest->GetAngle(bot);
    float const distance = std::min(nearest->GetExactDist2d(bot), RUNE_PLACE);
    return {true, Position(nearest->GetPositionX() + distance * std::cos(angle),
        nearest->GetPositionY() + distance * std::sin(angle), nearest->GetPositionZ())};
}

// ----- Kel'Thuzad -----

Position const KELTHUZAD_MIDDLE = {3716.19f, -5106.58f, 141.9f};
// First phase: this far away from the middle a bot turns round, and this near it is back.
constexpr float MIDDLE_LEAVE = 22.0f;
constexpr float MIDDLE_BACK = 10.0f;
// Second phase: a Frost Blast reaches everybody within 11.5 yd (10 and the size of a player). Two rings with 12 yd
// between neighbours.
constexpr float INNER_RING = 19.5f;
constexpr float OUTER_RING = 31.0f;
constexpr uint32 INNER_PLACES = 10;
constexpr uint32 OUTER_PLACES = 16;
constexpr float RING_LEAVE = 5.0f;
constexpr float RING_BACK = 1.5f;
constexpr float FISSURE_SAFE = 7.0f;

Position GetPointRound(Position const& middle, float distance, float angle)
{
    return Position(middle.GetPositionX() + distance * std::cos(angle),
        middle.GetPositionY() + distance * std::sin(angle), middle.GetPositionZ());
}

SpecialSpot FindKelthuzadSpot(Player* bot, SpecialSpot const& last)
{
    std::list<Creature*> const found = GetLiving(bot, NPC_NAXX_KELTHUZAD, ROOM_SCAN);
    if (found.empty())
        return {};

    if (found.front()->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE))
    {
        if (bot->GetExactDist2d(&KELTHUZAD_MIDDLE) < (last.active ? MIDDLE_BACK : MIDDLE_LEAVE))
            return {};

        return {true, GetPointRound(KELTHUZAD_MIDDLE, MIDDLE_BACK - 3.0f, KELTHUZAD_MIDDLE.GetAngle(bot))};
    }

    if (!(GetRole(bot) & ROLE_RANGED))
        return {};

    uint32 place = 0;
    uint32 count = 1;
    for (Player* member : GetOtherMembers(bot))
        if (GetRole(member) & ROLE_RANGED)
        {
            ++count;
            place += member->GetGUID() < bot->GetGUID();
        }

    // Evenly round the whole ring: a small raid needs the room to step out of a fissure.
    place %= INNER_PLACES + OUTER_PLACES;
    bool const isInner = place < INNER_PLACES;
    uint32 const places = isInner ? std::min(count, INNER_PLACES) : std::min(count - INNER_PLACES, OUTER_PLACES);
    float const step = 2.0f * float(M_PI) / places;
    Position spot = GetPointRound(KELTHUZAD_MIDDLE, isInner ? INNER_RING : OUTER_RING,
        step * (isInner ? place : place - INNER_PLACES));

    // A fissure on the place: next to it, on the side where the bot is.
    for (Creature* fissure : GetLiving(bot, NPC_NAXX_SHADOW_FISSURE, ROOM_SCAN))
        if (fissure->GetExactDist2d(&spot) < FISSURE_SAFE)
            spot = GetPointRound(fissure->GetPosition(), FISSURE_SAFE + 1.0f, fissure->GetAngle(bot));

    if (bot->GetExactDist2d(&spot) < (last.active ? RING_BACK : RING_LEAVE))
        return {};

    return {true, spot};
}

SpecialSpot FindNaxxramasSpot(Player* bot, SpecialSpot const& last)
{
    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance || !bot->IsInCombat())
        return {};

    if (instance->GetBossState(DATA_NAXX_HORSEMEN) == IN_PROGRESS)
        return FindHorsemenSpot(bot, last);

    if (instance->GetBossState(DATA_NAXX_SAPPHIRON) == IN_PROGRESS)
        return FindRuneSpot(bot, last);

    if (instance->GetBossState(DATA_NAXX_KELTHUZAD) == IN_PROGRESS)
        return FindKelthuzadSpot(bot, last);

    return {};
}
}  // namespace

DungeonRules const RULES_NAXXRAMAS_160 = {
    .mapId = 2921,
    .strategy = "naxx160",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .tankSpots = TANK_SPOTS,
    .tankSwaps = TANK_SWAPS,
    .ignores = IGNORES,
    .tankSplits = TANK_SPLITS,
    .healWindows = HEAL_WINDOWS,
    .steers = STEERS,
    .specialSpot = &FindNaxxramasSpot,
};
}  // namespace MopDungeonBots
