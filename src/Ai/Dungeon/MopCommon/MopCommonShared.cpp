/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonShared.h"

#include <algorithm>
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
#include "SpellMgr.h"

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
constexpr uint8 SKULL_ICON = 7;
// A loose group: how far from the edge of the target a place may lie, and how many of them are looked at closely.
constexpr float LOOSE_REACH = 28.0f;
constexpr uint8 LOOSE_LOOKS = 12;

constexpr DungeonRules const* ALL_RULES[] = {
    &RULES_SHADO_PAN_MONASTERY,    &RULES_TEMPLE_OF_JADE_SERPENT, &RULES_STORMSTOUT_BREWERY,
    &RULES_GATE_OF_THE_SETTING_SUN, &RULES_MOGUSHAN_PALACE,        &RULES_SCARLET_HALLS,
    &RULES_SCARLET_MONASTERY,      &RULES_SCHOLOMANCE,            &RULES_SIEGE_OF_NIUZAO_TEMPLE,
    &RULES_TERRACE_OF_ENDLESS_SPRING, &RULES_MOGUSHAN_VAULTS,     &RULES_HEART_OF_FEAR,
    &RULES_THRONE_OF_THUNDER,
    &RULES_SIEGE_OF_ORGRIMMAR,
    // Broken Isles
    &RULES_LEGION_EYE_OF_AZSHARA, &RULES_LEGION_VAULT_OF_THE_WARDENS, &RULES_LEGION_DARKHEART_THICKET,
    &RULES_LEGION_BLACK_ROOK_HOLD, &RULES_LEGION_NELTHARIONS_LAIR, &RULES_LEGION_HALLS_OF_VALOR,
    &RULES_LEGION_MAW_OF_SOULS, &RULES_LEGION_COURT_OF_STARS, &RULES_LEGION_THE_ARCWAY,
    &RULES_LEGION_VIOLET_HOLD_LEGION, &RULES_LEGION_RETURN_TO_KARAZHAN, &RULES_LEGION_CATHEDRAL_OF_ETERNAL_NIGHT,
    &RULES_LEGION_SEAT_OF_THE_TRIUMVIRATE, &RULES_LEGION_EMERALD_NIGHTMARE, &RULES_LEGION_TRIAL_OF_VALOR,
    &RULES_LEGION_THE_NIGHTHOLD, &RULES_LEGION_TOMB_OF_SARGERAS, &RULES_LEGION_ANTORUS,
    // Cataclysm raids
    &RULES_CATA_TOFW, &RULES_CATA_BOT, &RULES_CATA_BWD,
    // Level 160
    &RULES_NAXXRAMAS_160,
};

float ToRadians(float degrees) { return degrees * float(M_PI) / 180.0f; }

// From a to b, in (-pi, pi]: positive = b lies to the left of a.
float SignedAngle(float a, float b)
{
    float gap = Position::NormalizeOrientation(b - a);
    return gap > float(M_PI) ? gap - 2.0f * float(M_PI) : gap;
}

bool HasRole(Player* bot, uint8 roles) { return (roles & GetRole(bot)) != 0; }

// The condition of a rule on its boss: it casts the spell or carries the aura; neither set = always.
bool IsConditionMet(Unit* unit, uint32 castSpell, uint32 aura)
{
    if (!castSpell && !aura)
        return true;

    return IsCasting(unit, castSpell) || (aura && HasSpellAura(unit, aura));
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
            (!rule.objectAura || HasSpellAura(creature, rule.objectAura)) &&
            (!nearest || bot->GetExactDist(creature) < bot->GetExactDist(nearest)))
            nearest = creature;

    return nearest;
}

// The boss part of a rule: no boss set = any fight.
bool IsFightOn(Player* bot, uint32 bossEntry, uint32 castSpell, uint32 aura)
{
    if (!bossEntry)
        return bot->IsInCombat();

    return FindEngagedBoss(bot, bossEntry, castSpell, aura) != nullptr;
}

// The rule counts for this bot: its role and the aura that it has to carry.
bool IsHazardRuleFor(Player* bot, HazardRule const& rule)
{
    return HasRole(bot, rule.roles) && (!rule.botAura || GetSpellStacks(bot, rule.botAura) >= rule.botAuraStacks);
}

bool IsHazardActive(Player* bot, Creature* hazard, HazardRule const& rule)
{
    return (!rule.needAura || HasSpellAura(hazard, rule.needAura)) &&
           (!rule.onlyWhenItsVictim || hazard->GetVictim() == bot);
}

bool IsRunOutActive(Creature* caster, RunOutRule const& rule)
{
    if (IsCasting(caster, rule.castSpell))
        return true;

    if (!rule.warnAura)
        return false;

    Aura const* aura = GetSpellAura(caster, rule.warnAura);
    return aura && (!rule.warnMs || aura->GetDuration() <= rule.warnMs);
}

bool IsTankSpotFor(Player* bot, TankSpotRule const& rule)
{
    return HasRole(bot, rule.roles ? rule.roles : uint8(ROLE_TANK));
}

// Somebody holds the unit with the spell of a ControlRule.
bool IsControlled(Player* bot, Unit* unit)
{
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (ControlRule const& rule : rules->controls)
            if (rule.addEntry == unit->GetEntry() && HasSpellAura(unit, rule.spell))
                return true;

    return false;
}

bool IsSpared(Player* bot, Creature* caster, ConeRule const& rule)
{
    // A cone that is always on harms nobody while its boss attacks nobody.
    Unit* victim = caster->GetVictim();
    return rule.spareVictim && (victim == bot || (!victim && !rule.castSpell && !rule.aura));
}

// The direction of the middle of the cone.
float GetConeFacing(Creature* caster, ConeRule const& rule)
{
    return Position::NormalizeOrientation(caster->GetOrientation() + ToRadians(rule.facingDeg));
}

// Of these creatures the nearest of the entry that is in the fight and meets the condition of the rule.
Creature* PickEngagedBoss(Player* bot, std::list<Creature*> const& creatures, uint32 entry, uint32 castSpell,
                          uint32 aura, uint8 minStacks)
{
    // The boss of a rule can be a trash mob of which several are near.
    Creature* nearest = nullptr;
    for (Creature* boss : creatures)
        if (boss->GetEntry() == entry && boss->IsInCombat() && IsConditionMet(boss, castSpell, aura) &&
            (minStacks <= 1 || GetSpellStacks(boss, aura) >= minStacks) &&
            (!nearest || bot->GetExactDist(boss) < bot->GetExactDist(nearest)))
            nearest = boss;

    return nearest;
}

bool HasEntry(TankSplitRule const& rule, Unit* unit)
{
    return std::find(rule.entries.begin(), rule.entries.end(), unit->GetEntry()) != rule.entries.end();
}

uint32 CountHeld(Player* tank, TankSplitRule const& rule, std::vector<Unit*> const& attackers)
{
    auto const isHeld = [&](Unit* unit) { return HasEntry(rule, unit) && unit->GetVictim() == tank; };
    return uint32(std::count_if(attackers.begin(), attackers.end(), isHeld));
}

// Of the bosses that the tanks share out: does this tank have to take the unit, or keep it?
bool IsShareOf(Player* bot, Unit* unit, TankSplitRule const& rule, std::vector<Unit*> const& attackers)
{
    Player* holder = unit->GetVictim() ? unit->GetVictim()->ToPlayer() : nullptr;
    if (holder == bot)
        return true;

    // The tank bot with the fewest, the first by guid among equals.
    uint32 const own = CountHeld(bot, rule, attackers);
    if (holder && PlayerbotAI::IsTank(holder))
    {
        uint32 const held = CountHeld(holder, rule, attackers);
        if (held < 2 || (!rule.apart && holder->IsWithinMeleeRange(unit)))
            return false;

        // Not back what a tank swap has just taken off this bot, and nothing that only turns the numbers around
        if (rule.apart && (own + 1 >= held || unit->GetGUID() == FindTankSwapHeldBossGuid(bot)))
            return false;
    }

    for (Player* member : GetOtherMembers(bot))
    {
        if (member == holder || !PlayerbotAI::IsTank(member) || !GET_PLAYERBOT_AI(member))
            continue;

        uint32 const others = CountHeld(member, rule, attackers);
        if (others < own || (others == own && member->GetGUID() < bot->GetGUID()))
            return false;
    }

    return true;
}

// The creature with the skull mark, if the bot can attack it: the leader wants it dead first.
Creature* FindMarkedAdd(Player* bot)
{
    Group* group = bot->GetGroup();
    if (!group || !(GetRole(bot) & ROLE_DPS))
        return nullptr;

    Creature* marked = ObjectAccessor::GetCreature(*bot, group->GetTargetIcon(SKULL_ICON));
    return marked && marked->IsAlive() && marked->IsInCombat() && bot->GetExactDist(marked) < ADD_SCAN &&
                   bot->IsValidAttackTarget(marked) && bot->IsWithinLOSInMap(marked)
               ? marked
               : nullptr;
}

bool IsBetterAdd(Player* bot, Creature* add, Creature* best, PriorityAddRule const& rule)
{
    if (!rule.sameTarget)
        return bot->GetExactDist(add) < bot->GetExactDist(best);

    return add->GetHealth() != best->GetHealth() ? add->GetHealth() < best->GetHealth()
                                                 : add->GetGUID() < best->GetGUID();
}

// The adds that the rule lets the bot attack.
bool IsPriorityAdd(Player* bot, Creature* add, PriorityAddRule const& rule)
{
    if (!bot->IsValidAttackTarget(add) || (rule.onlyInCombat && !add->IsInCombat()) || IsControlled(bot, add))
        return false;

    // A creature that cannot reach its victim takes no damage and heals itself.
    if (add->IsEvadingAttacks())
        return false;

    // AttackAction takes no target out of sight, and the normal choice of a target waits while there is an add.
    return bot->IsWithinLOSInMap(add) || (!rule.needsSight && bot->GetTarget() == add->GetGUID());
}
}  // namespace

Aura* GetSpellAura(Unit* unit, uint32 spellId)
{
    uint32 const version = sSpellMgr->GetSpellIdForDifficulty(spellId, unit);
    if (Aura* aura = unit->GetAura(version))
        return aura;

    return version != spellId ? unit->GetAura(spellId) : nullptr;
}

bool HasSpellAura(Unit* unit, uint32 spellId) { return GetSpellAura(unit, spellId) != nullptr; }

uint32 GetSpellStacks(Unit* unit, uint32 spellId)
{
    uint32 const version = sSpellMgr->GetSpellIdForDifficulty(spellId, unit);
    uint32 const stacks = unit->GetAuraCount(version);
    return stacks || version == spellId ? stacks : unit->GetAuraCount(spellId);
}

bool IsCasting(Unit* unit, uint32 spellId)
{
    if (!spellId)
        return false;

    uint32 const version = sSpellMgr->GetSpellIdForDifficulty(spellId, unit);
    return unit->FindCurrentSpellBySpellId(version) ||
           (version != spellId && unit->FindCurrentSpellBySpellId(spellId));
}

DungeonRules const* GetDungeonRules(uint32 mapId)
{
    for (DungeonRules const* rules : ALL_RULES)
        if (rules->mapId == mapId)
            return rules;

    return nullptr;
}

DungeonRules const* GetDungeonRules(std::string const& strategy)
{
    for (DungeonRules const* rules : ALL_RULES)
        if (strategy == rules->strategy)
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

std::list<Creature*> GetLiving(Player* bot, std::vector<uint32> const& entries, float range)
{
    std::list<Creature*> found;
    if (entries.empty())
        return found;

    bot->GetCreatureListWithEntryInGrid(found, entries, range);
    found.remove_if([](Creature* creature) { return !creature || !creature->IsAlive(); });
    return found;
}

Creature* FindEngagedBoss(Player* bot, uint32 entry, uint32 castSpell, uint32 aura, uint8 minStacks)
{
    if (!bot->IsInCombat())
        return nullptr;

    return PickEngagedBoss(bot, GetLiving(bot, entry, BOSS_SCAN), entry, castSpell, aura, minStacks);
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

    float const side = SignedAngle(GetConeFacing(caster, rule), caster->GetAngle(&spot));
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
            if (member != bot && member->IsAlive() && member->IsInWorld() && member->FindMap() == bot->GetMap())
                members.push_back(member);

    return members;
}

ObjectGuid FindHazardGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules)
        return ObjectGuid::Empty;

    std::vector<HazardRule const*> rows;
    std::vector<uint32> entries;
    float range = 0.0f;
    for (HazardRule const& rule : rules->hazards)
        if (IsHazardRuleFor(bot, rule))
        {
            rows.push_back(&rule);
            entries.push_back(rule.entry);
            range = std::max(range, rule.perScale > 0.0f || rule.byReach ? BOSS_SCAN : rule.keepRadius);
        }

    Creature* deepest = nullptr;
    float deepestDepth = 0.0f;
    for (Creature* hazard : GetLiving(bot, entries, range))
        for (HazardRule const* rule : rows)
        {
            if (rule->entry != hazard->GetEntry() || !IsHazardActive(bot, hazard, *rule))
                continue;

            float const depth = GetHazardRadius(hazard, *rule) - bot->GetExactDist(hazard);
            if (depth > deepestDepth)
            {
                deepestDepth = depth;
                deepest = hazard;
            }
        }

    return deepest ? deepest->GetGUID() : ObjectGuid::Empty;
}

float GetHazardRadius(Creature* hazard, HazardRule const& rule)
{
    return rule.keepRadius + rule.perScale * hazard->GetObjectScale() +
           (rule.byReach ? hazard->GetCombatReach() : 0.0f);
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
        if (hazard != except && (!rule.needAura || HasSpellAura(hazard, rule.needAura)))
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

    uint8 const role = GetRole(bot);
    std::vector<uint32> entries;
    float range = 0.0f;
    for (ConeRule const& rule : rules->cones)
        if (rule.roles & role)
        {
            entries.push_back(rule.bossEntry);
            range = std::max(range, rule.range);
        }

    std::list<Creature*> const casters = GetLiving(bot, entries, range);
    for (ConeRule const& rule : rules->cones)
        if (rule.roles & role)
            for (Creature* caster : casters)
                if (caster->GetEntry() == rule.bossEntry && !IsSpared(bot, caster, rule) &&
                    IsConditionMet(caster, rule.castSpell, rule.aura) &&
                    IsInCone(*bot, caster, rule, GetConeTurn(bot, rule)))
                    return caster->GetGUID();

    return ObjectGuid::Empty;
}

ConeRule const* FindConeRule(Player* bot, Creature* caster)
{
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (ConeRule const& rule : rules->cones)
            if (rule.bossEntry == caster->GetEntry() && HasRole(bot, rule.roles) && !IsSpared(bot, caster, rule) &&
                IsConditionMet(caster, rule.castSpell, rule.aura) &&
                IsInCone(*bot, caster, rule, GetConeTurn(bot, rule)))
                return &rule;

    return nullptr;
}

Position GetConeExit(Player* bot, Creature* caster, ConeRule const& rule, int32 turn, bool otherSide)
{
    float const facing = GetConeFacing(caster, rule);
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
            bool const hasToLeave = rule.carrierMoves && HasSpellAura(bot, rule.aura) && GetRole(bot) != ROLE_TANK;
            bool const isLeft =
                HasSpellAura(partner, rule.aura) && (!rule.carrierMoves || GetRole(partner) == ROLE_TANK);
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

bool FindLooseSpot(Player* bot, Unit* target, Position& spot)
{
    float const distance = GetLooseDistance(bot);
    if (distance <= 0.0f)
        return false;

    std::vector<Position> others;
    for (Player* member : GetOtherMembers(bot))
        if (member->GetGUID() < bot->GetGUID() && GetLooseDistance(member) > 0.0f)
            others.push_back(member->GetPosition());

    auto const isClear = [&others, distance](Position const& place)
    {
        return std::none_of(others.begin(), others.end(), [&place, distance](Position const& other)
        {
            return other.GetExactDist2d(&place) < distance;
        });
    };

    uint8 looks = 0;
    for (float const step : {0.5f, 1.0f, 1.5f, 2.0f, 3.0f})
        for (uint8 i = 0; i < 12; ++i)
        {
            float const angle = bot->GetOrientation() + float(M_PI) * i / 6.0f;
            Position place(bot->GetPositionX() + std::cos(angle) * distance * step,
                           bot->GetPositionY() + std::sin(angle) * distance * step, bot->GetPositionZ());
            if (!isClear(place) ||
                (target && target->GetExactDist2d(&place) > LOOSE_REACH + target->GetCombatReach()))
                continue;

            if (++looks > LOOSE_LOOKS)
                return false;

            // A wall can cut it short.
            if (FindGround(bot, place) && isClear(place))
            {
                spot = place;
                return true;
            }
        }

    return false;
}

ObjectGuid FindPriorityAddGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || rules->priorityAdds.empty())
        return ObjectGuid::Empty;

    if (Creature* marked = FindMarkedAdd(bot))
        return marked->GetGUID();

    if (!bot->IsInCombat())
        return ObjectGuid::Empty;

    uint8 const role = GetRole(bot);
    std::vector<uint32> entries;
    for (PriorityAddRule const& rule : rules->priorityAdds)
        if (rule.roles & role)
        {
            entries.push_back(rule.bossEntry);
            entries.insert(entries.end(), rule.addEntries.begin(), rule.addEntries.end());
        }
    std::erase(entries, 0u);

    std::list<Creature*> const creatures = GetLiving(bot, entries, BOSS_SCAN);
    for (PriorityAddRule const& rule : rules->priorityAdds)
    {
        if (!(rule.roles & role) ||
            (rule.bossEntry &&
             !PickEngagedBoss(bot, creatures, rule.bossEntry, 0, rule.bossAura, rule.minStacks)) ||
            (rule.ownAura && GetSpellStacks(bot, rule.ownAura) >= rule.ownStacks))
            continue;

        if (rule.offTankOnly)
            if (Creature* boss = PickEngagedBoss(bot, creatures, rule.bossEntry, 0, 0, 1))
                if (boss->GetVictim() == bot)
                    continue;

        for (uint32 entry : rule.addEntries)
        {
            if (!entry)
                continue;

            Creature* best = nullptr;
            for (Creature* add : creatures)
                if (add->GetEntry() == entry && bot->IsWithinDist(add, rule.range, false) &&
                    (!best || IsBetterAdd(bot, add, best, rule)) && IsPriorityAdd(bot, add, rule))
                    best = add;

            if (best)
                return best->GetGUID();
        }
    }

    return ObjectGuid::Empty;
}

uint32 GetControlSpell(Player* bot, Creature* add)
{
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (ControlRule const& rule : rules->controls)
            if (rule.addEntry == add->GetEntry())
                return rule.spell;

    return 0;
}

ObjectGuid FindControlAddGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || rules->controls.empty() || !bot->IsInCombat())
        return ObjectGuid::Empty;

    std::vector<Player*> const members = GetOtherMembers(bot);
    for (ControlRule const& rule : rules->controls)
    {
        if (!HasRole(bot, rule.roles) || IsCasting(bot, rule.spell) || !FindEngagedBoss(bot, rule.bossEntry) ||
            (rule.whileEntry && GetLiving(bot, rule.whileEntry, ADD_SCAN).empty()))
            continue;

        // A spell under way counts like a held add
        uint32 held = 0;
        for (Player* member : members)
            if (IsCasting(member, rule.spell))
                ++held;

        Creature* best = nullptr;
        for (Creature* add : GetLiving(bot, rule.addEntry, ADD_SCAN))
        {
            if (HasSpellAura(add, rule.spell))
            {
                ++held;
                continue;
            }

            bool const isAttacked = std::any_of(members.begin(), members.end(), [add](Player* member)
            {
                return member->GetTarget() == add->GetGUID();
            });
            if (!isAttacked && add->IsInCombat() && bot->GetExactDist(add) < rule.range &&
                bot->IsValidAttackTarget(add) && bot->IsWithinLOSInMap(add) &&
                (!best || bot->GetExactDist(add) < bot->GetExactDist(best)))
                best = add;
        }

        if (!best || held >= rule.maxHeld)
            continue;

        // One bot at a time does it: the first by guid that can reach this add
        bool const isMyTurn = std::none_of(members.begin(), members.end(), [&](Player* member)
        {
            return member->GetGUID() < bot->GetGUID() && HasRole(member, rule.roles) && GET_PLAYERBOT_AI(member) &&
                !member->HasUnitState(UNIT_STATE_LOST_CONTROL) && member->GetExactDist(best) < rule.range &&
                member->IsWithinLOSInMap(best);
        });
        if (isMyTurn)
            return best->GetGUID();
    }

    return ObjectGuid::Empty;
}

ObjectGuid FindHoldFireGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || (rules->holdFires.empty() && rules->controls.empty()))
        return ObjectGuid::Empty;

    PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
    Unit* target = botAI ? botAI->GetAiObjectContext()->GetValue<Unit*>("current target")->Get() : nullptr;
    if (!target)
        return ObjectGuid::Empty;

    for (HoldFireRule const& rule : rules->holdFires)
        if (rule.entry == target->GetEntry() && HasRole(bot, rule.roles) && HasSpellAura(target, rule.aura))
            return target->GetGUID();

    return IsControlled(bot, target) ? target->GetGUID() : ObjectGuid::Empty;
}

bool IsHoldFireUnitNear(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules)
        return false;

    for (HoldFireRule const& rule : rules->holdFires)
        if (HasRole(bot, rule.roles))
            for (Creature* unit : GetLiving(bot, rule.entry, HOLD_FIRE_SCAN))
                if (HasSpellAura(unit, rule.aura))
                    return true;

    for (ControlRule const& rule : rules->controls)
        for (Creature* unit : GetLiving(bot, rule.addEntry, HOLD_FIRE_SCAN))
            if (HasSpellAura(unit, rule.spell))
                return true;

    for (IgnoreRule const& rule : rules->ignores)
        if (rule.holdArea && HasRole(bot, rule.roles))
            for (Creature* unit : GetLiving(bot, rule.entry, HOLD_FIRE_SCAN))
                if (!rule.needAura || HasSpellAura(unit, rule.needAura))
                    return true;

    return false;
}

bool IsIgnored(Player* bot, Unit* attacker, std::vector<Unit*> const& attackers)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules)
        return false;

    for (IgnoreRule const& rule : rules->ignores)
        if (rule.entry == attacker->GetEntry() && HasRole(bot, rule.roles) &&
            (!rule.needAura || HasSpellAura(attacker, rule.needAura)) &&
            std::abs(attacker->GetPositionZ() - bot->GetPositionZ()) >= rule.heightGap)
            return true;

    if (HasRole(bot, ROLE_TANK))
        for (TankSplitRule const& rule : rules->tankSplits)
            if (HasEntry(rule, attacker))
                return !IsShareOf(bot, attacker, rule, attackers);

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

    // Who holds two bosses stays with the first one, or he would walk to and fro between their places.
    bool isAtPlace = false;
    for (TankSpotRule const& rule : rules->tankSpots)
    {
        if (!IsTankSpotFor(bot, rule) || (isAtPlace && !rule.roles))
            continue;

        Creature* boss = FindEngagedBoss(bot, rule.bossEntry, rule.castSpell, rule.aura);
        if (!boss)
            continue;

        if (rule.roles)
            return boss->GetGUID();

        if (boss->GetVictim() != bot)
            continue;

        if (bot->GetExactDist2d(rule.x, rule.y) > rule.radius)
            return boss->GetGUID();

        isAtPlace = true;
    }

    return ObjectGuid::Empty;
}

ObjectGuid FindTankSwapBossGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || (rules->tankSwaps.empty() && rules->tankSplits.empty()) || !HasRole(bot, ROLE_TANK) ||
        !bot->IsAlive())
        return ObjectGuid::Empty;

    for (TankSwapRule const& rule : rules->tankSwaps)
    {
        uint32 const own = GetSpellStacks(bot, rule.aura);
        if (own >= rule.stacks)
            continue;

        Creature* boss = FindEngagedBoss(bot, rule.bossEntry);
        Player* holder = boss && boss->GetVictim() ? boss->GetVictim()->ToPlayer() : nullptr;
        if (holder && holder != bot && PlayerbotAI::IsTank(holder) && GetSpellStacks(holder, rule.aura) >= rule.stacks)
            return boss->GetGUID();
    }

    // One tank must not hold two of these together: one of them has to come over.
    for (TankSplitRule const& rule : rules->tankSplits)
    {
        if (!rule.apart)
            continue;

        std::vector<Unit*> bosses;
        for (uint32 const entry : rule.entries)
            if (entry)
                for (Creature* boss : GetLiving(bot, entry, BOSS_SCAN))
                    if (boss->IsInCombat())
                        bosses.push_back(boss);

        for (Unit* boss : bosses)
        {
            Player* holder = boss->GetVictim() ? boss->GetVictim()->ToPlayer() : nullptr;
            if (holder && holder != bot && PlayerbotAI::IsTank(holder) && CountHeld(holder, rule, bosses) > 1 &&
                bot->IsValidAttackTarget(boss) && IsShareOf(bot, boss, rule, bosses))
                return boss->GetGUID();
        }
    }

    return ObjectGuid::Empty;
}

ObjectGuid FindTankSwapHeldBossGuid(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || rules->tankSwaps.empty() || !HasRole(bot, ROLE_TANK))
        return ObjectGuid::Empty;

    for (TankSwapRule const& rule : rules->tankSwaps)
        if (uint32 const own = GetSpellStacks(bot, rule.aura))
            if (Creature* boss = FindEngagedBoss(bot, rule.bossEntry))
                if (Player* holder = boss->GetVictim() ? boss->GetVictim()->ToPlayer() : nullptr)
                    if (holder != bot && PlayerbotAI::IsTank(holder) && GetSpellStacks(holder, rule.aura) < own)
                        return boss->GetGUID();

    return ObjectGuid::Empty;
}

bool IsDispelForbidden(Player* bot)
{
    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || rules->keepAuras.empty() || !bot->IsInCombat())
        return false;

    std::vector<Player*> members = GetOtherMembers(bot);
    members.push_back(bot);
    for (KeepAuraRule const& rule : rules->keepAuras)
        for (Player* carrier : members)
        {
            if (!HasSpellAura(carrier, rule.aura))
                continue;

            int64 const gathered = std::count_if(members.begin(), members.end(), [carrier, &rule](Player* member)
            {
                return member->GetExactDist2d(carrier) <= rule.radius;
            });
            if (gathered < rule.members)
                return true;
        }

    return false;
}

bool IsHealingHeld(Player* bot)
{
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (HealWindowRule const& rule : rules->healWindows)
            if (Aura const* aura = GetSpellAura(bot, rule.aura))
                if (aura->GetDuration() > rule.remainingMs)
                    return true;

    return false;
}

SteerRule const* FindSteerRule(Player* bot, Creature* creature)
{
    if (DungeonRules const* rules = GetDungeonRules(bot->GetMapId()))
        for (SteerRule const& rule : rules->steers)
            if (rule.steeredEntry == creature->GetEntry() || rule.clickEntry == creature->GetEntry())
                return &rule;

    return nullptr;
}

bool IsSteering(Player* bot)
{
    Creature* steered = bot->GetCharm() ? bot->GetCharm()->ToCreature() : nullptr;
    return steered && FindSteerRule(bot, steered);
}

ObjectGuid FindSteerGuid(Player* bot)
{
    if (IsSteering(bot))
        return bot->GetCharm()->GetGUID();

    DungeonRules const* rules = GetDungeonRules(bot->GetMapId());
    if (!rules || rules->steers.empty() || !bot->IsInCombat() || !HasRole(bot, ROLE_TANK | ROLE_RANGED))
        return ObjectGuid::Empty;

    for (SteerRule const& rule : rules->steers)
    {
        Creature* boss = FindEngagedBoss(bot, rule.bossEntry);
        if (!boss)
            continue;

        // Somebody has just taken one: the next one waits.
        std::list<Creature*> free = GetLiving(bot, rule.steeredEntry, BOSS_SCAN);
        bool const isTooEarly = std::any_of(free.begin(), free.end(), [&rule](Creature* creature)
        {
            Aura const* control = creature->GetAura(rule.controlAura);
            return control && control->GetMaxDuration() - control->GetDuration() < rule.pauseMs;
        });
        free.remove_if([](Creature* creature) { return creature->IsCharmed(); });
        if (isTooEarly || free.empty())
            continue;

        // One bot at a time goes: tanks, damage dealers, healers, and whom the boss strikes only if nobody else can.
        auto const rank = [boss](Player* player)
        {
            uint8 const role = GetRole(player);
            uint8 const place = role == ROLE_TANK ? 0 : role == ROLE_RANGED_DPS ? 1 : 2;
            return std::pair(uint8(place + (boss->GetVictim() == player ? 3 : 0)), player->GetGUID());
        };
        auto const own = rank(bot);
        std::vector<Player*> const members = GetOtherMembers(bot);
        bool const isMyTurn = std::none_of(members.begin(), members.end(), [&](Player* member)
        {
            return HasRole(member, ROLE_TANK | ROLE_RANGED) && GET_PLAYERBOT_AI(member) && !member->GetCharmGUID() &&
                   !member->HasUnitState(UNIT_STATE_LOST_CONTROL) && rank(member) < own;
        });
        if (!isMyTurn)
            continue;

        if (Creature* object = bot->FindNearestCreature(rule.clickEntry, BOSS_SCAN))
            return object->GetGUID();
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
        if (!HasRole(bot, rule.roles) || (rule.missingAura && HasSpellAura(bot, rule.missingAura)) ||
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
                if (HasRole(member, rule.roles) && !(rule.missingAura && HasSpellAura(member, rule.missingAura)) &&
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
