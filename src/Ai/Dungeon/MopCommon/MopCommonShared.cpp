/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonShared.h"

#include <cmath>
#include <list>

#include "Creature.h"
#include "GameObject.h"
#include "Group.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "Playerbots.h"
#include "SpellAuras.h"

namespace MopDungeonBots
{
namespace
{
constexpr float BOSS_SCAN = 100.0f;
constexpr float ADD_SCAN = 60.0f;
// A bot leaves a cone this far (radians) past its edge, and counts as in it this far before the edge.
constexpr float CONE_EXIT_MARGIN = 0.35f;
constexpr float CONE_ENTER_MARGIN = 0.12f;
// The side that a turning cone moves to counts as in the cone this far ahead.
constexpr float CONE_TURN_LEAD = 0.45f;
// People who run ahead of a turning cone run this far past its edge.
constexpr float CONE_AHEAD = 1.2f;
// Outside of the blast by this much the bot still waits for its end; further away it goes on with the fight.
constexpr float RUN_OUT_WAIT = 6.0f;
constexpr float CONE_MIN_DISTANCE = 4.0f;
constexpr float HOLD_FIRE_SCAN = 15.0f;

constexpr DungeonRules const* ALL_RULES[] = {
    &RULES_SHADO_PAN_MONASTERY,    &RULES_TEMPLE_OF_JADE_SERPENT, &RULES_STORMSTOUT_BREWERY,
    &RULES_GATE_OF_THE_SETTING_SUN, &RULES_MOGUSHAN_PALACE,        &RULES_SCARLET_HALLS,
    &RULES_SCARLET_MONASTERY,      &RULES_SCHOLOMANCE,            &RULES_SIEGE_OF_NIUZAO_TEMPLE,
};

float ToRadians(float degrees) { return degrees * float(M_PI) / 180.0f; }

// From a to b, in (-pi, pi]: positive = b lies to the left of a.
float SignedAngle(float a, float b)
{
    float gap = Position::NormalizeOrientation(b - a);
    return gap > float(M_PI) ? gap - 2.0f * float(M_PI) : gap;
}

bool HasRole(Player* bot, uint8 roles) { return (roles & GetRole(bot)) != 0; }

bool IsCasting(Unit* unit, uint32 spellId) { return spellId && unit->FindCurrentSpellBySpellId(spellId); }

// The condition of a rule on its boss: it casts the spell or carries the aura; neither set = always.
bool IsConditionMet(Unit* unit, uint32 castSpell, uint32 aura)
{
    if (!castSpell && !aura)
        return true;

    return IsCasting(unit, castSpell) || (aura && unit->HasAura(aura));
}

// The nearest object of the rule; for a creature the nearest that can be clicked and carries its aura.
WorldObject* FindUseObject(Player* bot, UseRule const& rule)
{
    if (rule.isGameObject)
        return bot->FindNearestGameObject(rule.entry, rule.searchRadius);

    std::list<Creature*> found;
    bot->GetCreatureListWithEntryInGrid(found, rule.entry, rule.searchRadius);
    Creature* nearest = nullptr;
    for (Creature* creature : found)
        if (creature->IsAlive() && creature->HasNpcFlag(UNIT_NPC_FLAG_SPELLCLICK) &&
            (!rule.objectAura || creature->HasAura(rule.objectAura)) &&
            (!nearest || bot->GetExactDist(creature) < bot->GetExactDist(nearest)))
            nearest = creature;

    return nearest;
}

// The boss part of a rule: no boss set = any fight.
bool IsFightOn(Player* bot, uint32 bossEntry, uint32 castSpell, uint32 aura, uint8 minStacks = 1)
{
    if (!bossEntry)
        return bot->IsInCombat();

    return FindEngagedBoss(bot, bossEntry, castSpell, aura, minStacks) != nullptr;
}

// The rule counts for this bot: its role and the aura that it has to carry.
bool IsHazardRuleFor(Player* bot, HazardRule const& rule)
{
    return HasRole(bot, rule.roles) && (!rule.botAura || bot->GetAuraCount(rule.botAura) >= rule.botAuraStacks);
}

bool IsHazardActive(Player* bot, Creature* hazard, HazardRule const& rule)
{
    return (!rule.needAura || hazard->HasAura(rule.needAura)) &&
           (!rule.onlyWhenItsVictim || hazard->GetVictim() == bot);
}

bool IsRunOutActive(Creature* caster, RunOutRule const& rule)
{
    if (IsCasting(caster, rule.castSpell))
        return true;

    if (!rule.warnAura)
        return false;

    Aura const* aura = caster->GetAura(rule.warnAura);
    return aura && (!rule.warnMs || aura->GetDuration() <= rule.warnMs);
}

bool IsTankSpotFor(Player* bot, TankSpotRule const& rule)
{
    return HasRole(bot, rule.roles ? rule.roles : uint8(ROLE_TANK));
}

// The adds that the rule lets the bot attack.
bool IsPriorityAdd(Player* bot, Creature* add, PriorityAddRule const& rule)
{
    if (!bot->IsValidAttackTarget(add) || (rule.onlyInCombat && !add->IsInCombat()))
        return false;

    // AttackAction takes no target out of sight, and the normal choice of a target waits while there is an add.
    return bot->IsWithinLOSInMap(add) || (!rule.needsSight && bot->GetTarget() == add->GetGUID());
}
}  // namespace

DungeonRules const* GetDungeonRules(uint32 mapId)
{
    for (DungeonRules const* rules : ALL_RULES)
        if (rules->mapId == mapId)
            return rules;

    return nullptr;
}

uint8 GetRole(Player* bot)
{
    if (PlayerbotAI::IsTank(bot))
        return ROLE_TANK;
    if (PlayerbotAI::IsHeal(bot))
        return ROLE_HEALER;
    return PlayerbotAI::IsRanged(bot) ? ROLE_RANGED_DPS : ROLE_MELEE_DPS;
}

std::list<Creature*> GetLiving(Player* bot, uint32 entry, float range)
{
    std::list<Creature*> found;
    bot->GetCreatureListWithEntryInGrid(found, entry, range);
    found.remove_if([](Creature* creature) { return !creature || !creature->IsAlive(); });
    return found;
}

Creature* FindEngagedBoss(Player* bot, uint32 entry, uint32 castSpell, uint32 aura, uint8 minStacks)
{
    if (!bot->IsInCombat())
        return nullptr;

    // The boss of a rule can be a trash mob of which several are near.
    Creature* nearest = nullptr;
    for (Creature* boss : GetLiving(bot, entry, BOSS_SCAN))
        if (boss->IsInCombat() && IsConditionMet(boss, castSpell, aura) &&
            (minStacks <= 1 || boss->GetAuraCount(aura) >= minStacks) &&
            (!nearest || bot->GetExactDist(boss) < bot->GetExactDist(nearest)))
            nearest = boss;

    return nearest;
}

bool FindGround(Player* bot, Position& spot)
{
    float x = spot.GetPositionX();
    float y = spot.GetPositionY();
    float z = spot.GetPositionZ();
    if (!bot->GetMap()->CheckCollisionAndGetValidCoords(bot, bot->GetPositionX(), bot->GetPositionY(),
                                                        bot->GetPositionZ(), x, y, z))
        return false;

    // The path mesh can run down past a ledge; keep to the same floor.
    if (std::abs(z - bot->GetPositionZ()) > std::max(bot->GetExactDist2d(x, y), 1.0f))
        return false;

    spot.Relocate(x, y, z);
    return true;
}

Creature* FindTurningCaster(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || !bot->IsInCombat())
        return nullptr;

    for (ConeRule const& rule : rules->cones)
        if (rule.turn == CONE_TURN_SEEN)
            for (Creature* caster : GetLiving(bot, rule.bossEntry, BOSS_SCAN))
                if (IsConditionMet(caster, rule.castSpell, rule.aura))
                    return caster;

    return nullptr;
}

int32 GetConeTurn(Player* bot, ConeRule const& rule)
{
    if (rule.turn != CONE_TURN_SEEN)
        return rule.turn;

    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    return botAI ? botAI->GetAiObjectContext()->GetValue<int32>("mop cone turn")->Get() : 0;
}

bool IsInCone(Position const& spot, Creature* caster, ConeRule const& rule, int32 turn)
{
    if (caster->GetExactDist2d(&spot) > rule.range)
        return false;

    float const side = SignedAngle(caster->GetOrientation(), caster->GetAngle(&spot));
    float const lead = turn && (side > 0.0f) == (turn > 0) ? CONE_TURN_LEAD : CONE_ENTER_MARGIN;
    return std::abs(side) < ToRadians(rule.halfArcDeg) + lead;
}

std::vector<Player*> GetOtherMembers(Player* bot)
{
    std::vector<Player*> members;
    Group* group = bot->GetGroup();
    if (!group)
        return members;

    for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        if (Player* member = ref->GetSource())
            if (member != bot && member->IsAlive() && member->IsInWorld() && member->GetMap() == bot->GetMap())
                members.push_back(member);

    return members;
}

ObjectGuid FindHazardGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules)
        return ObjectGuid::Empty;

    Creature* deepest = nullptr;
    float deepestDepth = 0.0f;
    for (HazardRule const& rule : rules->hazards)
    {
        if (!IsHazardRuleFor(bot, rule))
            continue;

        for (Creature* hazard : GetLiving(bot, rule.entry, rule.perScale > 0.0f ? BOSS_SCAN : rule.keepRadius))
        {
            if (!IsHazardActive(bot, hazard, rule))
                continue;

            float const depth = GetHazardRadius(hazard, rule) - bot->GetExactDist(hazard);
            if (depth > deepestDepth)
            {
                deepestDepth = depth;
                deepest = hazard;
            }
        }
    }

    return deepest ? deepest->GetGUID() : ObjectGuid::Empty;
}

float GetHazardRadius(Creature* hazard, HazardRule const& rule)
{
    return rule.keepRadius + rule.perScale * hazard->GetObjectScale();
}

// Of several rows for one entry the one with the widest circle counts.
HazardRule const* FindHazardRule(Player* bot, Creature* hazard)
{
    HazardRule const* widest = nullptr;
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (HazardRule const& rule : rules->hazards)
            if (rule.entry == hazard->GetEntry() && IsHazardRuleFor(bot, rule) && IsHazardActive(bot, hazard, rule) &&
                (!widest || GetHazardRadius(hazard, rule) > GetHazardRadius(hazard, *widest)))
                widest = &rule;

    return widest;
}

std::vector<Position> CollectOtherHazards(Player* bot, Creature* except, HazardRule const& rule)
{
    std::vector<Position> centres;
    for (Creature* hazard : GetLiving(bot, except->GetEntry(), GetHazardRadius(except, rule) * 3.0f))
        if (hazard != except && (!rule.needAura || hazard->HasAura(rule.needAura)))
            centres.push_back(hazard->GetPosition());

    return centres;
}

bool IsTargetHazard(Player* bot)
{
    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    Unit* target = botAI ? botAI->GetAiObjectContext()->GetValue<Unit*>("current target")->Get() : nullptr;
    Creature* hazard = target ? target->ToCreature() : nullptr;
    HazardRule const* rule = hazard ? FindHazardRule(bot, hazard) : nullptr;
    if (!rule)
        return false;

    float const radius = GetHazardRadius(hazard, *rule);
    return radius > bot->GetMeleeRange(hazard) && bot->GetExactDist(hazard) < radius + RUN_OUT_WAIT;
}

ObjectGuid FindRunOutGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || !bot->IsInCombat())
        return ObjectGuid::Empty;

    for (RunOutRule const& rule : rules->runOuts)
    {
        if (!HasRole(bot, rule.roles))
            continue;

        // Several trash casters of one entry can be in the fight: the nearest active one counts.
        Creature* nearest = nullptr;
        for (Creature* caster : GetLiving(bot, rule.bossEntry, rule.safeRadius + RUN_OUT_WAIT))
            if (IsRunOutActive(caster, rule) && (!nearest || bot->GetExactDist(caster) < bot->GetExactDist(nearest)))
                nearest = caster;

        if (nearest)
            return nearest->GetGUID();
    }

    return ObjectGuid::Empty;
}

RunOutRule const* FindRunOutRule(Player* bot, Creature* caster)
{
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (RunOutRule const& rule : rules->runOuts)
            if (rule.bossEntry == caster->GetEntry() && HasRole(bot, rule.roles) && IsRunOutActive(caster, rule))
                return &rule;

    return nullptr;
}

ObjectGuid FindConeGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || !bot->IsInCombat())
        return ObjectGuid::Empty;

    for (ConeRule const& rule : rules->cones)
        if (HasRole(bot, rule.roles))
            for (Creature* caster : GetLiving(bot, rule.bossEntry, rule.range))
                if (IsConditionMet(caster, rule.castSpell, rule.aura) &&
                    IsInCone(*bot, caster, rule, GetConeTurn(bot, rule)))
                    return caster->GetGUID();

    return ObjectGuid::Empty;
}

ConeRule const* FindConeRule(Player* bot, Creature* caster)
{
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (ConeRule const& rule : rules->cones)
            if (rule.bossEntry == caster->GetEntry() && HasRole(bot, rule.roles) &&
                IsConditionMet(caster, rule.castSpell, rule.aura) &&
                IsInCone(*bot, caster, rule, GetConeTurn(bot, rule)))
                return &rule;

    return nullptr;
}

Position GetConeExit(Player* bot, Creature* caster, ConeRule const& rule, int32 turn, bool otherSide)
{
    float const facing = caster->GetOrientation();
    float const side = SignedAngle(facing, caster->GetAngle(bot));
    // The nearer edge; for a turning cone the edge that it leaves behind, unless the bot still stands in front of it.
    bool left = side > 0.0f;
    bool const isAhead = turn && std::abs(side) > ToRadians(rule.halfArcDeg) && left == (turn > 0);
    if (turn && !isAhead)
        left = turn < 0;
    if (otherSide)
        left = !left;

    bool const runsAhead = turn && left == (turn > 0);
    float const offset = ToRadians(rule.halfArcDeg) + (runsAhead ? CONE_AHEAD : CONE_EXIT_MARGIN);
    float const angle = facing + (left ? offset : -offset);
    float const distance = std::max(bot->GetExactDist2d(caster), CONE_MIN_DISTANCE);
    return Position(caster->GetPositionX() + std::cos(angle) * distance,
                    caster->GetPositionY() + std::sin(angle) * distance, bot->GetPositionZ());
}

ObjectGuid FindSafeZoneAnchorGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules)
        return ObjectGuid::Empty;

    for (SafeZoneRule const& rule : rules->safeZones)
        if (HasRole(bot, rule.roles) && IsFightOn(bot, rule.bossEntry, rule.castSpell, rule.aura))
            if (Creature* anchor = bot->FindNearestCreature(rule.anchorEntry, BOSS_SCAN))
                return anchor->GetGUID();

    return ObjectGuid::Empty;
}

SafeZoneRule const* FindSafeZoneRule(Player* bot, Creature* anchor)
{
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (SafeZoneRule const& rule : rules->safeZones)
            if (rule.anchorEntry == anchor->GetEntry() && HasRole(bot, rule.roles))
                return &rule;

    return nullptr;
}

float GetSpreadDistance(Player* bot, Player* partner)
{
    float distance = 0.0f;
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (SpreadRule const& rule : rules->spreads)
        {
            // A tank that carries it stays where it is, or the boss would lose it.
            bool const hasToLeave = rule.carrierMoves && bot->HasAura(rule.aura) && GetRole(bot) != ROLE_TANK;
            bool const isLeft = partner->HasAura(rule.aura) && (!rule.carrierMoves || GetRole(partner) == ROLE_TANK);
            if (hasToLeave || isLeft)
                distance = std::max(distance, rule.minDistance);
        }

    return distance;
}

ObjectGuid FindSpreadPartnerGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || rules->spreads.empty())
        return ObjectGuid::Empty;

    Player* nearest = nullptr;
    for (Player* member : GetOtherMembers(bot))
        if (bot->GetExactDist(member) < GetSpreadDistance(bot, member) &&
            (!nearest || bot->GetExactDist(member) < bot->GetExactDist(nearest)))
            nearest = member;

    return nearest ? nearest->GetGUID() : ObjectGuid::Empty;
}

float GetLooseDistance(Player* bot)
{
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (LooseGroupRule const& rule : rules->looseGroups)
            if (HasRole(bot, rule.roles) && IsFightOn(bot, rule.bossEntry, 0, 0))
                return rule.minDistance;

    return 0.0f;
}

ObjectGuid FindLoosePartnerGuid(Player* bot)
{
    float const distance = GetLooseDistance(bot);
    if (distance <= 0.0f)
        return ObjectGuid::Empty;

    for (Player* member : GetOtherMembers(bot))
        if (member->GetGUID() < bot->GetGUID() && bot->GetExactDist(member) < distance &&
            GetLooseDistance(member) > 0.0f)
            return member->GetGUID();

    return ObjectGuid::Empty;
}

ObjectGuid FindPriorityAddGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules)
        return ObjectGuid::Empty;

    for (PriorityAddRule const& rule : rules->priorityAdds)
    {
        if (!HasRole(bot, rule.roles) || !IsFightOn(bot, rule.bossEntry, 0, rule.bossAura, rule.minStacks))
            continue;

        for (uint32 entry : rule.addEntries)
        {
            if (!entry)
                continue;

            Creature* best = nullptr;
            for (Creature* add : GetLiving(bot, entry, ADD_SCAN))
                if ((!best || bot->GetExactDist(add) < bot->GetExactDist(best)) && IsPriorityAdd(bot, add, rule))
                    best = add;

            if (best)
                return best->GetGUID();
        }
    }

    return ObjectGuid::Empty;
}

ObjectGuid FindHoldFireGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || rules->holdFires.empty())
        return ObjectGuid::Empty;

    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    Unit* target = botAI ? botAI->GetAiObjectContext()->GetValue<Unit*>("current target")->Get() : nullptr;
    if (!target)
        return ObjectGuid::Empty;

    for (HoldFireRule const& rule : rules->holdFires)
        if (rule.entry == target->GetEntry() && HasRole(bot, rule.roles) && target->HasAura(rule.aura))
            return target->GetGUID();

    return ObjectGuid::Empty;
}

bool IsHoldFireUnitNear(Player* bot)
{
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (HoldFireRule const& rule : rules->holdFires)
            if (HasRole(bot, rule.roles))
                for (Creature* unit : GetLiving(bot, rule.entry, HOLD_FIRE_SCAN))
                    if (unit->HasAura(rule.aura))
                        return true;

    return false;
}

TankSpotRule const* FindTankSpotRule(Player* bot, Creature* boss)
{
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (TankSpotRule const& rule : rules->tankSpots)
            if (rule.bossEntry == boss->GetEntry() && IsTankSpotFor(bot, rule) &&
                IsConditionMet(boss, rule.castSpell, rule.aura))
                return &rule;

    return nullptr;
}

ObjectGuid FindTankSpotBossGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || rules->tankSpots.empty())
        return ObjectGuid::Empty;

    for (TankSpotRule const& rule : rules->tankSpots)
    {
        if (!IsTankSpotFor(bot, rule))
            continue;

        Creature* boss = FindEngagedBoss(bot, rule.bossEntry, rule.castSpell, rule.aura);
        if (!boss)
            continue;

        if (rule.roles || (boss->GetVictim() == bot && bot->GetExactDist2d(rule.x, rule.y) > rule.radius))
            return boss->GetGUID();
    }

    return ObjectGuid::Empty;
}

ObjectGuid FindUseGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || rules->uses.empty() || bot->GetVehicle())
        return ObjectGuid::Empty;

    for (UseRule const& rule : rules->uses)
    {
        if (!HasRole(bot, rule.roles) || (rule.missingAura && bot->HasAura(rule.missingAura)) ||
            !IsFightOn(bot, rule.bossEntry, 0, rule.bossAura))
            continue;

        WorldObject* object = FindUseObject(bot, rule);
        if (!object)
            continue;

        // With a limit, the nearest members that still lack the aura go.
        if (rule.users)
        {
            uint8 nearer = 0;
            for (Player* member : GetOtherMembers(bot))
                if (HasRole(member, rule.roles) && !(rule.missingAura && member->HasAura(rule.missingAura)) &&
                    member->GetExactDist(object) < bot->GetExactDist(object))
                    ++nearer;

            if (nearer >= rule.users)
                continue;
        }

        return object->GetGUID();
    }

    return ObjectGuid::Empty;
}

SpecialSpot FindSpecialSpot(Player* bot, SpecialSpot const& last)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    return rules && rules->specialSpot && bot->IsAlive() && !bot->GetVehicle() ? rules->specialSpot(bot, last)
                                                                               : SpecialSpot();
}
}  // namespace MopDungeonBots
