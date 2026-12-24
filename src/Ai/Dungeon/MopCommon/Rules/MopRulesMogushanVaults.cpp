/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <cmath>
#include <list>
#include <vector>

#include "Creature.h"
#include "Map.h"
#include "MopCommonShared.h"
#include "Player.h"
#include "SpellAuras.h"
#include "WorldSession.h"

// Mogu'shan Vaults (map 1008), scripts in src/server/scripts/DC/Pandaria/MogushanVaults. Radii: SpellRadius.dbc. A
// circle that a script draws (GetFighters) ends 1.5 yd further out, at the player's combat reach.
//
// Left to the generic AI on purpose:
// - Feng's burning patches (60438, 2 yd) and Zian's shadow pools (60731 while it is a pool, 10 yd): NOT_SELECTABLE
//   creatures whose aura triggers a damage spell every second, so AvoidAoeAction leaves them.
// - The Stone Guard's overload and Jade Shards, Feng's Spirit Bolts, the Voodoo Dolls, Titan Gas: nobody gets out.
// - The combo of Jan-xi and Qin-xi and the Energizing Smash take 10 and 20 % of a bot's health at most (SpareBot). A
//   row for them would only keep melee away from the bosses.
// - Elegon's Energy Cascade: half damage for bots, 19,000 to 21,000 on one random player.
// - Energy Charges of Elegon: each one that dies costs everybody 7,400 to 8,100. One that arrives only starts the next
//   part, which comes anyway, so nobody hunts them.
// - Cowardice (Meng) throws back a tenth of a bot's health a second at most: no hold fire rule. Nor for the Shield of
//   Darkness (Zian): all bots together set it off once, 67,000 to 70,000. Ten seconds without damage cost more.
namespace MopDungeonBots
{
namespace
{
enum MogushanVaultsIds : uint32
{
    // The Stone Guard
    NPC_JASPER_GUARDIAN = 59915,
    NPC_JADE_GUARDIAN = 60043,
    NPC_AMETHYST_GUARDIAN = 60047,
    NPC_COBALT_GUARDIAN = 60051,
    SPELL_JASPER_TRUE_FORM = 115828,         // a guardian that is awake carries its own of these four
    SPELL_JADE_TRUE_FORM = 115827,
    SPELL_AMETHYST_TRUE_FORM = 115829,
    SPELL_COBALT_TRUE_FORM = 115771,
    SPELL_JASPER_CHAINS = 130395,
    NPC_COBALT_MINE = 65803,
    NPC_TRIGGER = 12999,                     // WORLD_TRIGGER, whatever SummonTrigger makes
    SPELL_AMETHYST_POOL_VISUAL = 89284,

    // Feng the Accursed
    NPC_FENG = 2360009,
    NPC_LIGHTNING_FIST = 60241,
    NPC_SOUL_FRAGMENT = 60781,               // heroic
    SPELL_SPIRIT_OF_THE_STAFF = 115742,      // the arcane part
    SPELL_LIGHTNING_LASH = 131788,
    SPELL_FLAMING_SPEAR = 116942,
    SPELL_ARCANE_SHOCK = 131790,
    SPELL_SHADOWBURN = 131792,
    SPELL_LIGHTNING_FISTS = 116157,          // 1.5 s cast
    SPELL_EPICENTER = 116018,                // 2 s cast, 8 s channel
    SPELL_WILDFIRE_SPARK = 116784,
    SPELL_ARCANE_VELOCITY = 116364,          // 8 s channel
    SPELL_ARCANE_RESONANCE = 116417,
    SPELL_BARRIER_EFFECT = 115856,           // the Nullification Barrier covers this player

    // Gara'jal the Spiritbinder
    NPC_GARAJAL = 60143,
    NPC_SPIRIT_TOTEM = 60240,
    NPC_SHADOWY_MINION_SPIRIT = 60184,       // the half in the spirit world
    NPC_SEVERER_OF_SOULS = 62003,
    SPELL_VOODOO_DOLL = 122151,
    SPELL_CROSSED_OVER = 116161,
    SPELL_BANISHMENT = 116272,
    SPELL_FRAIL_SOUL = 117723,               // heroic: the next totem kills

    // The Spirit Kings
    NPC_ZIAN = 60701,
    NPC_MENG = 60708,
    NPC_QIANG = 60709,
    NPC_SUBETAI = 60710,
    NPC_FLANKING_MOGU = 60847,
    NPC_PINNING_ARROW = 60958,
    NPC_UNDYING_SHADOW = 60731,
    SPELL_INACTIVE = 118205,                 // a king that waits or has yielded; he stays in the fight
    SPELL_ANNIHILATE = 117948,
    SPELL_VOLLEY_1 = 118094,
    SPELL_VOLLEY_2 = 118105,
    SPELL_VOLLEY_3 = 118106,
    SPELL_PILLAGE = 118049,
    SPELL_SLEIGHT_OF_HAND = 118162,          // heroic
    SPELL_MADDENING_SHOUT = 117708,
    SPELL_UNDYING_SHADOW = 117514,           // it follows somebody; not while it is a pool

    // Elegon
    NPC_ELEGON = 60410,
    NPC_EMPYREAL_FOCUS = 60776,
    NPC_CELESTIAL_PROTECTOR = 60793,
    NPC_COSMIC_SPARK = 62618,
    SPELL_DRAW_POWER_DEBUFF = 119387,        // 10 % more damage taken for each stack
    SPELL_PHASE_SHIFTED = 118921,            // the floor goes out, the foci open
    SPELL_OVERLOADED = 117204,               // a stack for each focus that is gone

    // Will of the Emperor
    NPC_EMPERORS_RAGE = 60396,
    NPC_EMPERORS_STRENGTH = 60397,
    NPC_EMPERORS_COURAGE = 60398,
    NPC_TITAN_SPARK = 60480,                 // heroic
};

constexpr HazardRule HAZARDS[] = {
    // It goes off when somebody is within 3 yd: 39,000 to 41,000 and a root of 6 s within 7 yd (npc_cobalt_mine).
    {NPC_COBALT_MINE, 6.0f},
    // Amethyst Pool: 13,766 a second within 6 yd for 80 s (PoolRadius). Its aura names a spell of 100 yd, so the
    // generic AoE avoidance skips it.
    {NPC_TRIGGER, 8.5f, SPELL_AMETHYST_POOL_VISUAL},
    // Lightning Fist: 57,359 and a stun of 3 s within 4 yd, 9.5 yd a second straight on (npc_lightning_fist).
    {NPC_LIGHTNING_FIST, 6.5f, 0, false, ROLE_NOT_TANK},
    // A totem that breaks kills a bearer of Frail Soul within 6 yd. A tank must not be taken to the other side either
    // (npc_spirit_totem).
    {NPC_SPIRIT_TOTEM, 9.0f, 0, false, ROLE_ALL, SPELL_FRAIL_SOUL},
    {NPC_SPIRIT_TOTEM, 9.0f, 0, false, ROLE_TANK},
    // 117529: 6,710 to 7,055 a second within 10 yd. It can be selected, so the generic AoE avoidance does not see it.
    {NPC_UNDYING_SHADOW, 12.0f, SPELL_UNDYING_SHADOW, false, ROLE_NOT_TANK},
    // It bursts 4 yd from the player it hunts and where it dies, 8 yd wide (116805), a quarter of 172,077 for a bot.
    // It walks 3.3 yd a second.
    {NPC_TITAN_SPARK, 11.0f, 0, false, ROLE_NOT_TANK},
};

constexpr RunOutRule RUN_OUTS[] = {
    // 118048, 118050, 118856: half damage and 50 % more damage taken for 15 s within 8 yd. Also after he has yielded.
    {NPC_SUBETAI, SPELL_PILLAGE, 0, 0, 10.5f},
};

constexpr ConeRule CONES[] = {
    // The fist starts straight ahead of Feng (116200), then runs its lane. His victim stays, or he turns.
    {NPC_FENG, SPELL_LIGHTNING_FISTS, 0, 18.0f, 22.0f, 0, ROLE_ALL, true},
    {NPC_LIGHTNING_FIST, 0, 0, 16.0f, 20.0f, 0, ROLE_NOT_TANK},
    // 344,153 (heroic 573,588) in 104 degrees, 20 yd, 3 s (2.5 s) cast. He keeps his facing, so the tank gets out too.
    {NPC_QIANG, SPELL_ANNIHILATE, 0, 52.0f, 22.0f},
    // Three casts of 1 s, one after the other in the same direction: 104, 45 and 30 degrees (VolleyArc), 30 % of a
    // bot's health at most. Who leaves the arc of the second one at once is only hit by the first.
    {NPC_SUBETAI, SPELL_VOLLEY_1, 0, 22.5f, 60.0f},
    {NPC_SUBETAI, SPELL_VOLLEY_2, 0, 22.5f, 60.0f},
    {NPC_SUBETAI, SPELL_VOLLEY_3, 0, 15.0f, 60.0f},
};

constexpr SpreadRule SPREADS[] = {
    // 6,883 a second for everybody within 6 yd of the bearer, times the number of people there, for 15 s
    // (spell_mogu_arcane_resonance).
    {SPELL_ARCANE_RESONANCE, 8.0f},
    // After 5 s four burning patches within 3 yd of the bearer, 21,000 to 25,000 a second (116793, 2 yd).
    {SPELL_WILDFIRE_SPARK, 8.0f},
};

constexpr LooseGroupRule LOOSE_GROUPS[] = {
    // Every 15 s somebody gets Arcane Resonance: the first second counts everybody within 6 yd.
    {NPC_FENG, 8.0f},
    // Spiritual Grasp: 9,911 to 12,114 for everybody within 3 yd of its target, up to eight every 5 to 8 s.
    {NPC_GARAJAL, 5.0f},
    // Shadow Blast: 117633, 8 yd round its target, 22,000 to 24,000 every 5 to 6 s.
    {NPC_ZIAN, 10.0f},
};

constexpr PriorityAddRule PRIORITY_ADDS[] = {
    // The guardians share their health, and one that sleeps takes a tenth of the damage (115745). So the first that is
    // awake (UpdateForm).
    {NPC_JASPER_GUARDIAN, SPELL_JASPER_TRUE_FORM, {NPC_JASPER_GUARDIAN}},
    {NPC_JADE_GUARDIAN, SPELL_JADE_TRUE_FORM, {NPC_JADE_GUARDIAN}},
    {NPC_AMETHYST_GUARDIAN, SPELL_AMETHYST_TRUE_FORM, {NPC_AMETHYST_GUARDIAN}},
    {NPC_COBALT_GUARDIAN, SPELL_COBALT_TRUE_FORM, {NPC_COBALT_GUARDIAN}},
    // Each one that reaches the shield heals Feng for 10 % (25 players: 5 %).
    {NPC_FENG, 0, {NPC_SOUL_FRAGMENT}},
    // Who has crossed over sees the minions that hurt the living; the banished tank has to kill its Severer.
    {NPC_GARAJAL, 0, {NPC_SHADOWY_MINION_SPIRIT, NPC_SEVERER_OF_SOULS}},
    {NPC_GARAJAL, 0, {NPC_SEVERER_OF_SOULS}, ROLE_TANK},
    // Pinned Down: stunned and 6,700 to 7,100 a second until the arrow breaks, 30 s at most (npc_pinning_arrow).
    {0, 0, {NPC_PINNING_ARROW}},
    // It runs 8 yd a second, faster than people on foot, so it has to die. Then it is a pool for 30 s.
    {0, 0, {NPC_UNDYING_SHADOW}, ROLE_RANGED_DPS},
    // The floor is out: six foci bring it back, and a Cosmic Spark comes every 5 s. Melee stand at the foci.
    {NPC_ELEGON, SPELL_PHASE_SHIFTED, {NPC_COSMIC_SPARK, NPC_EMPYREAL_FOCUS}, ROLE_RANGED_DPS},
    {NPC_ELEGON, SPELL_PHASE_SHIFTED, {NPC_EMPYREAL_FOCUS}, ROLE_MELEE_DPS},
    // Every 30 s one Protector. Then only Elegon: a spark at the rim finds no path to people on the floor, evades and
    // heals itself, and the charges are not worth a blow.
    {NPC_ELEGON, 0, {NPC_CELESTIAL_PROTECTOR, NPC_ELEGON}},
    // The machine that runs the fight is not in combat, so these rows name no boss.
    {0, 0, {NPC_TITAN_SPARK}, ROLE_RANGED_DPS},
    {0, 0, {NPC_EMPERORS_RAGE, NPC_EMPERORS_COURAGE, NPC_EMPERORS_STRENGTH}},
};

constexpr HoldFireRule HOLD_FIRES[] = {
    // Who hits him in these 8 s deals and heals half as much for 30 s (118163).
    {NPC_SUBETAI, SPELL_SLEIGHT_OF_HAND},
};

constexpr TankSpotRule TANK_SPOTS[] = {
    // For Arcane Velocity the raid stands round him (FindVelocitySpot). His statues are 30 yd from the middle, where
    // the floor ends (Spirits).
    {NPC_FENG, 0, SPELL_SPIRIT_OF_THE_STAFF, 4041.98f, 1341.86f, 466.39f, 8.0f},
};

constexpr TankSwapRule TANK_SWAPS[] = {
    // One strike every 12.5 s, 20 s long: 6,700 to 7,100 every 2 s for each stack (heroic 11,200 to 11,800).
    {NPC_FENG, SPELL_LIGHTNING_LASH, 2},
    {NPC_FENG, SPELL_FLAMING_SPEAR, 2},
    {NPC_FENG, SPELL_ARCANE_SHOCK, 2},
    {NPC_FENG, SPELL_SHADOWBURN, 2},
};

bool IsBot(Player* player) { return player->GetSession()->IsBot(); }

bool IsRanged(Player* bot) { return (GetRole(bot) & ROLE_RANGED) != 0; }

// From a to b, in (-pi, pi]: positive = b lies to the left of a.
float SignedAngle(float a, float b)
{
    float const gap = Position::NormalizeOrientation(b - a);
    return gap > float(M_PI) ? gap - 2.0f * float(M_PI) : gap;
}

Position PointFrom(Position const& centre, float angle, float distance)
{
    return Position(centre.GetPositionX() + std::cos(angle) * distance,
                    centre.GetPositionY() + std::sin(angle) * distance, centre.GetPositionZ());
}

SpecialSpot StayHere(Player* bot) { return {true, bot->GetPosition(), false, true}; }

// Up to that player, not into them.
SpecialSpot GoTo(Player* bot, Position const& place, float distance)
{
    return {true, PointFrom(place, place.GetAngle(bot), distance)};
}

// The step that the bot makes now.
bool IsOnTheWay(Player* bot, SpecialSpot const& last)
{
    return last.active && !last.hold && bot->isMoving() && bot->GetExactDist2d(&last.spot) > 2.0f;
}

// ---- The Stone Guard ----

// Jasper Chains: more than 10 yd apart (measured between the bodies) each of the two takes 8,030 a second and 15 %
// more every time, 265,000 until the chains break. Side by side they cost nothing. The aura does not say who the
// partner is, but both get it in the same moment.
SpecialSpot FindChainSpot(Player* bot, SpecialSpot const& last)
{
    Aura const* chains = GetSpellAura(bot, SPELL_JASPER_CHAINS);
    if (!chains)
        return {};

    for (Player* member : GetOtherMembers(bot))
    {
        Aura const* other = GetSpellAura(member, SPELL_JASPER_CHAINS);
        if (!other || other->GetApplyTime() != chains->GetApplyTime())
            continue;

        // One of the two walks: a bot to a human, ranged to melee.
        if (IsBot(member) &&
            (IsRanged(bot) != IsRanged(member) ? !IsRanged(bot) : bot->GetGUID() < member->GetGUID()))
            return {};

        if (bot->GetExactDist2d(member) > (last.active ? 5.0f : 9.0f))
            return GoTo(bot, *member, 3.0f);

        return {};
    }

    return {};
}

// ---- Feng ----

// The floor reaches 31 yd from the middle.
Position const FENG_ROOM = {4041.98f, 1341.86f, 466.39f, 0.0f};
constexpr float FENG_FLOOR = 30.0f;

// Epicenter: eight blows of 22,400 to 23,500, less with every yard and nothing from 60 yd on. Everybody runs to the
// other side of the room.
SpecialSpot FindEpicenterSpot(Player* bot, Creature* feng)
{
    bool const isInTheMiddle = feng->GetExactDist2d(&FENG_ROOM) < 6.0f;
    float const away = isInTheMiddle ? feng->GetAngle(bot) : feng->GetAngle(&FENG_ROOM);
    // Seven places on an arc, 5 yd apart.
    float const place = isInTheMiddle ? 0.0f : 0.17f * (float(bot->GetGUID().GetCounter() % 7) - 3.0f);
    Position const spot = PointFrom(FENG_ROOM, away + place, FENG_FLOOR - 1.0f);
    return bot->GetExactDist2d(&spot) < 3.0f ? StayHere(bot) : SpecialSpot{true, spot};
}

// Arcane Velocity: eight blows of 8,950 to 9,400, 4.7 % more with every yard: 171,000 at 28 yd, 98,000 at 7 yd. But
// somebody carries Arcane Resonance all the time, so people come near in two rings (25 players: three) with 8 yd
// between them, and not in a heap.
SpecialSpot FindVelocitySpot(Player* bot, Creature* feng, SpecialSpot const& last)
{
    Unit* tank = feng->GetVictim();
    if (!tank || tank == bot)
        return {};

    // He stands still while he channels: the place stays the same.
    if (last.active)
        return last.hold || bot->GetExactDist2d(&last.spot) < 1.5f ? StayHere(bot) : last;

    // Round him to the left, beginning at the tank; everybody keeps the turn that they have now.
    float const start = feng->GetAngle(tank);
    float const own = Position::NormalizeOrientation(feng->GetAngle(bot) - start);
    uint32 slot = 1;
    uint32 slots = 2;
    for (Player* member : GetOtherMembers(bot))
    {
        if (member == tank)
            continue;

        ++slots;
        if (Position::NormalizeOrientation(feng->GetAngle(member) - start) < own)
            ++slot;
    }

    bool const isLarge = slots > 12;
    float distance = isLarge ? 8.5f : 7.0f;
    if (slot % 2)
        distance = isLarge ? 16.5f : 14.0f;
    else if (isLarge && slot % 4 == 2)
        distance = 24.5f;

    Position const spot = PointFrom(*feng, start + 2.0f * float(M_PI) * float(slot) / float(slots), distance);
    if (spot.GetExactDist2d(&FENG_ROOM) > FENG_FLOOR)
        return {true, PointFrom(FENG_ROOM, FENG_ROOM.GetAngle(&spot), FENG_FLOOR)};

    return {true, spot};
}

SpecialSpot FindFengSpot(Player* bot, SpecialSpot const& last)
{
    Creature* feng = FindEngagedBoss(bot, NPC_FENG);
    // The barrier covers every bot for 6 s, wherever it stands, but not every time (BarrierCooldown).
    if (!feng || HasSpellAura(bot, SPELL_BARRIER_EFFECT))
        return {};

    if (IsCasting(feng, SPELL_EPICENTER))
        return FindEpicenterSpot(bot, feng);

    return IsCasting(feng, SPELL_ARCANE_VELOCITY) ? FindVelocitySpot(bot, feng, last) : SpecialSpot();
}

// ---- Gara'jal ----

Position const GARAJAL_ROOM = {4277.08f, 1341.35f, 454.55f, 0.0f};

bool CanCrossOver(Player* player)
{
    return GetRole(player) != ROLE_TANK && !HasSpellAura(player, SPELL_VOODOO_DOLL) &&
           !HasSpellAura(player, SPELL_CROSSED_OVER) && !HasSpellAura(player, SPELL_BANISHMENT) &&
           !HasSpellAura(player, SPELL_FRAIL_SOUL);
}

// With a human in the fight a totem only takes those who stand within 6 yd when it breaks (npc_spirit_totem). Nobody
// over there = nobody kills the minions, and up to eight of them hurt the living. One healer and the first damage
// dealers wait beside it, it breaks by itself after 25 s.
SpecialSpot FindTotemSpot(Player* bot)
{
    if (!CanCrossOver(bot))
        return {};

    std::vector<Player*> const members = GetOtherMembers(bot);
    if (std::all_of(members.begin(), members.end(), [](Player* member) { return IsBot(member); }))
        return {};

    std::list<Creature*> const totems = GetLiving(bot, NPC_SPIRIT_TOTEM, 60.0f);
    if (totems.empty() || !FindEngagedBoss(bot, NPC_GARAJAL))
        return {};

    std::vector<Player*> goers = {bot};
    for (Player* member : members)
        if (IsBot(member) && CanCrossOver(member))
            goers.push_back(member);

    std::sort(goers.begin(), goers.end(), [](Player* a, Player* b) { return a->GetGUID() < b->GetGUID(); });
    auto const isHealer = [](Player* player) { return GetRole(player) == ROLE_HEALER; };
    auto const healer = std::find_if(goers.begin(), goers.end(), isHealer);
    Player* const firstHealer = healer != goers.end() ? *healer : nullptr;
    auto const order = [&](Player* player)
    {
        if (player == firstHealer)
            return 0;

        // Ranged go on with the fight from there.
        return GetRole(player) == ROLE_RANGED_DPS ? 1 : isHealer(player) ? 3 : 2;
    };
    std::stable_sort(goers.begin(), goers.end(), [&](Player* a, Player* b) { return order(a) < order(b); });

    auto const place = std::find(goers.begin(), goers.end(), bot) - goers.begin();
    int32 const places = bot->GetMap()->Is25ManRaid() ? 5 : 3;
    if (place >= places)
        return {};

    // More than 5 yd between them, for Spiritual Grasp.
    float const angle = 2.0f * float(M_PI) * float(place) / float(places);
    Position const spot = PointFrom(totems.front()->GetPosition(), angle, 4.5f);
    return bot->GetExactDist2d(&spot) > 1.5f ? SpecialSpot{true, spot} : StayHere(bot);
}

// ---- The Spirit Kings ----

// The floor reaches 30 yd in every direction and further in most.
Position const KINGS_ROOM = {4226.0f, 1593.0f, 438.85f, 0.0f};
constexpr float KINGS_FLOOR = 32.0f;

bool IsFighting(Creature* king) { return king && !HasSpellAura(king, SPELL_INACTIVE); }

Creature* FindFightingKing(Player* bot)
{
    for (uint32 entry : {NPC_QIANG, NPC_SUBETAI, NPC_MENG, NPC_ZIAN})
        if (Creature* king = FindEngagedBoss(bot, entry); IsFighting(king) && king->GetVictim())
            return king;

    return nullptr;
}

// Flanking Mogu: six side by side, 5 yd apart, wait for 2 s and then run 78 yd straight across the hall. Each strikes
// 5 yd ahead of itself once a second (117918), 112,000 to 118,000 (heroic twice that).
struct FlankLanes
{
    std::vector<Position> mogu;

    bool Covers(Position const& spot) const
    {
        for (Position const& one : mogu)
        {
            float const dx = spot.GetPositionX() - one.GetPositionX();
            float const dy = spot.GetPositionY() - one.GetPositionY();
            float const cosine = std::cos(one.GetOrientation());
            float const sine = std::sin(one.GetOrientation());
            if (dx * cosine + dy * sine > -2.0f && std::abs(dy * cosine - dx * sine) < 5.0f)
                return true;
        }

        return false;
    }
};

SpecialSpot FindFlankSpot(Player* bot, SpecialSpot const& last)
{
    FlankLanes lanes;
    for (Creature* mogu : GetLiving(bot, NPC_FLANKING_MOGU, 100.0f))
        lanes.mogu.push_back(mogu->GetPosition());

    if (lanes.mogu.empty())
        return {};

    Creature* king = FindFightingKing(bot);
    // Nobody follows the king into their way.
    if (!lanes.Covers(*bot))
        return king && king->GetVictim() != bot && lanes.Covers(*king) ? StayHere(bot) : SpecialSpot();

    if (IsOnTheWay(bot, last) && !lanes.Covers(last.spot))
        return last;

    // The nearest free place, rather on the king's side: the raid has to stay together for his Massive Attack.
    SpecialSpot best;
    float bestCost = 0.0f;
    GroundLooks looks(bot);
    for (float distance = 5.0f; distance <= 35.0f; distance += 5.0f)
        for (uint32 i = 0; i < 12; ++i)
        {
            Position spot = PointFrom(*bot, float(i) * float(M_PI) / 6.0f, distance);
            if (spot.GetExactDist2d(&KINGS_ROOM) > KINGS_FLOOR || lanes.Covers(spot))
                continue;

            float const cost = distance + (king ? 0.4f * king->GetExactDist2d(&spot) : 0.0f);
            if ((best.active && cost >= bestCost) || !looks.Find(spot) || lanes.Covers(spot))
                continue;

            best = {true, spot};
            bestCost = cost;
        }

    return best;
}

// Maddening Shout: 14,500 to 15,300 every 3 s, up to seven times, for everybody. It ends at a blow for whoever has two
// others (25 players: four) within 8 yd (LookAround). Everybody goes to the king's tank.
SpecialSpot FindShoutSpot(Player* bot, SpecialSpot const& last)
{
    Creature* king = FindFightingKing(bot);
    Player* meeting = king ? king->GetVictim()->ToPlayer() : nullptr;
    if (!meeting)
    {
        meeting = bot;
        for (Player* member : GetOtherMembers(bot))
            if (member->GetGUID() < meeting->GetGUID())
                meeting = member;
    }

    if (meeting == bot || bot->GetExactDist2d(meeting) <= (last.active ? 4.0f : 6.0f))
        return {};

    return GoTo(bot, *meeting, 3.0f);
}

SpecialSpot FindKingsSpot(Player* bot, SpecialSpot const& last)
{
    if (SpecialSpot const flank = FindFlankSpot(bot, last); flank.active)
        return flank;

    // Out of Annihilate first (the cone row).
    Creature* qiang = FindEngagedBoss(bot, NPC_QIANG);
    if (qiang && IsCasting(qiang, SPELL_ANNIHILATE))
        return {};

    if (HasSpellAura(bot, SPELL_MADDENING_SHOUT))
        return FindShoutSpot(bot, last);

    // Massive Attack every 5 s: 183,548 (heroic 252,000; 25 players 459,000 and 642,000), shared by all bots within
    // 12 yd (spell_massive_attacks).
    if (IsFighting(qiang) && qiang->GetVictim() != bot && bot->GetExactDist2d(qiang) > (last.active ? 9.0f : 12.0f))
        return GoTo(bot, *qiang, 8.0f);

    return {};
}

// ---- Elegon ----

// The floor of energy (gameobject 213526, 42.7 yd) is not in the path mesh, the rim round it is. No bot finds a way on
// that floor or onto it, so these are straight lines on one height.
Position const ELEGON_PLACE = {4023.15f, 1907.60f, 358.95f, 0.0f};
constexpr float ELEGON_FLOOR = 42.7f;
constexpr float ELEGON_RIM = 46.0f;
// His combat reach is 24 yd, melee hit him from 26.8 yd.
constexpr float ELEGON_MELEE = 23.0f;
constexpr float ELEGON_RANGED = 28.0f;
// Celestial Breath: 104 degrees towards his victim. The others stand to the left of it, all in reach of the healers.
constexpr float FLANK_BEGIN = 0.97f;
constexpr float FLANK_END = 1.8f;
// A straight line of 0.5 rad on the rim stays 44.5 yd away from the middle.
constexpr float RIM_STEP = 0.5f;

// A human, or the first of the group: the raid goes where they go.
Player* FindLead(Player* bot)
{
    Player* lead = bot;
    for (Player* member : GetOtherMembers(bot))
        if (IsBot(member) != IsBot(lead) ? IsBot(lead) : member->GetGUID() < lead->GetGUID())
            lead = member;

    return lead;
}

// The floor is out: everybody goes round the rim, together from focus to focus.
SpecialSpot FindRimSpot(Player* bot, Creature* elegon, SpecialSpot const& last)
{
    std::list<Creature*> foci = GetLiving(bot, NPC_EMPYREAL_FOCUS, 100.0f);
    auto const isShut = [](Creature* focus) { return focus->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE); };
    if (!std::all_of(foci.begin(), foci.end(), isShut))
        foci.remove_if(isShut);
    else if (foci.empty() || HasSpellAura(elegon, SPELL_OVERLOADED))
        return StayHere(bot);  // All six are gone, the floor comes back in 6 s.

    if (IsOnTheWay(bot, last))
        return last;

    float const leadAngle = ELEGON_PLACE.GetAngle(FindLead(bot));
    auto const isNearer = [leadAngle](Creature* a, Creature* b)
    {
        return std::abs(SignedAngle(leadAngle, ELEGON_PLACE.GetAngle(a))) <
               std::abs(SignedAngle(leadAngle, ELEGON_PLACE.GetAngle(b)));
    };
    Creature* focus = *std::min_element(foci.begin(), foci.end(), isNearer);

    float const own = ELEGON_PLACE.GetAngle(bot);
    float const gap = SignedAngle(own, ELEGON_PLACE.GetAngle(focus));
    // Melee within 3 yd of it, the others 5 to 11 yd away.
    float const offset = IsRanged(bot) ? 0.1f + 0.05f * float(bot->GetGUID().GetCounter() % 4) : 0.06f;
    if (std::abs(gap) <= offset && bot->GetExactDist2d(&ELEGON_PLACE) > ELEGON_FLOOR + 1.0f)
        return StayHere(bot);

    float const step = std::clamp(std::abs(gap) - 0.8f * offset, 0.0f, RIM_STEP);
    return {true, PointFrom(ELEGON_PLACE, own + std::copysign(step, gap), ELEGON_RIM), true};
}

// The floor is there. Off it or beyond 36 yd people burn in the last part (118313, 11,000 to 12,000 twice a second),
// and with nobody in melee range he pulls everybody in (CheckMelee).
SpecialSpot FindFloorSpot(Player* bot, Creature* elegon, SpecialSpot const& last)
{
    bool const isMelee = !IsRanged(bot);
    float const reach = isMelee ? 26.0f : 33.0f;
    Unit* victim = elegon->GetVictim();
    float const own = ELEGON_PLACE.GetAngle(bot);
    float const distance = bot->GetExactDist2d(&ELEGON_PLACE);
    if (victim == bot)
        return distance > reach ? SpecialSpot{true, PointFrom(ELEGON_PLACE, own, ELEGON_MELEE), true} : SpecialSpot();

    // To a Protector.
    Unit* target = bot->GetVictim();
    if (target && target != elegon && target->IsAlive() && target->GetExactDist2d(&ELEGON_PLACE) < ELEGON_FLOOR)
    {
        if (isMelee ? bot->IsWithinMeleeRange(target) : bot->GetExactDist2d(target) < 30.0f)
            return {};

        Position spot = PointFrom(*target, target->GetAngle(bot), isMelee ? 3.0f : 24.0f);
        spot.m_positionZ = ELEGON_PLACE.GetPositionZ();
        return {true, spot, true};
    }

    float const front = victim ? ELEGON_PLACE.GetAngle(victim) : elegon->GetOrientation();
    auto const isOnFlank = [front](float angle)
    {
        float const side = SignedAngle(front, angle);
        return side > FLANK_BEGIN && side < FLANK_END;
    };
    if (isOnFlank(own) && distance < reach)
        return {};

    if (IsOnTheWay(bot, last) && isOnFlank(ELEGON_PLACE.GetAngle(&last.spot)))
        return last;

    float const side = 1.1f + 0.08f * float(bot->GetGUID().GetCounter() % 8);
    return {true, PointFrom(ELEGON_PLACE, front + side, isMelee ? ELEGON_MELEE : ELEGON_RANGED), true};
}

SpecialSpot FindElegonSpot(Player* bot, SpecialSpot const& last)
{
    Creature* elegon = FindEngagedBoss(bot, NPC_ELEGON);
    if (!elegon)
        return {};

    return HasSpellAura(elegon, SPELL_PHASE_SHIFTED) ? FindRimSpot(bot, elegon, last)
                                                     : FindFloorSpot(bot, elegon, last);
}

// After the fight nobody on the floor finds a way to follow the others: back to the rim.
SpecialSpot FindWayOffFloor(Player* bot)
{
    if (bot->GetExactDist2d(&ELEGON_PLACE) > ELEGON_FLOOR + 1.0f ||
        std::abs(bot->GetPositionZ() - ELEGON_PLACE.GetPositionZ()) > 5.0f)
        return {};

    // A bot can drop out of the fight while it goes on.
    std::list<Creature*> const elegon = GetLiving(bot, NPC_ELEGON, 60.0f);
    if (!elegon.empty() && elegon.front()->IsInCombat())
        return {};

    return {true, PointFrom(ELEGON_PLACE, ELEGON_PLACE.GetAngle(bot), ELEGON_RIM), true};
}

SpecialSpot FindMogushanVaultsSpot(Player* bot, SpecialSpot const& last)
{
    if (!bot->IsInCombat())
        return FindWayOffFloor(bot);

    if (bot->GetExactDist2d(&FENG_ROOM) < 55.0f)
        return FindFengSpot(bot, last);
    if (bot->GetExactDist2d(&GARAJAL_ROOM) < 50.0f)
        return FindTotemSpot(bot);
    if (bot->GetExactDist2d(&KINGS_ROOM) < 50.0f)
        return FindKingsSpot(bot, last);
    if (bot->GetExactDist2d(&ELEGON_PLACE) < 80.0f)
        return FindElegonSpot(bot, last);

    return FindChainSpot(bot, last);
}
}  // namespace

DungeonRules const RULES_MOGUSHAN_VAULTS = {
    .mapId = 1008,
    .strategy = "mop-msv",
    .hazards = HAZARDS,
    .runOuts = RUN_OUTS,
    .cones = CONES,
    .spreads = SPREADS,
    .looseGroups = LOOSE_GROUPS,
    .priorityAdds = PRIORITY_ADDS,
    .holdFires = HOLD_FIRES,
    .tankSpots = TANK_SPOTS,
    .tankSwaps = TANK_SWAPS,
    .specialSpot = &FindMogushanVaultsSpot,
};
}  // namespace MopDungeonBots
