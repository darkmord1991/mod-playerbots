/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonActions.h"

#include <algorithm>
#include <cmath>

#include "Creature.h"
#include "GameObject.h"
#include "LastMovementValue.h"
#include "MopCommonShared.h"
#include "ObjectAccessor.h"
#include "Pet.h"
#include "Playerbots.h"
#include "Timer.h"
#include "UnitAI.h"

using namespace MopDungeonBots;

namespace
{
constexpr float USE_DISTANCE = 4.0f;
// A steered creature that gets free in less time than this leaves the boss to the others.
constexpr int32 STEER_LAST_TAUNT_MS = 3000;
constexpr uint32 LOOSE_STEP_PAUSE_MS = 8000;
constexpr float FLIGHT_LAST_STEP = 0.5f;

std::string GetTauntSpell(Player* bot)
{
    switch (bot->getClass())
    {
        case CLASS_WARRIOR:
            return "taunt";
        case CLASS_PALADIN:
            return "hand of reckoning";
        case CLASS_DRUID:
            return "growl";
        case CLASS_DEATH_KNIGHT:
            return "dark command";
        default:
            return {};
    }
}
}  // namespace

bool MopMovementAction::WalkTo(Position const& spot)
{
    return MoveTo(bot->GetMapId(), spot.GetPositionX(), spot.GetPositionY(), spot.GetPositionZ(), false, false, false,
                  false, MovementPriority::MOVEMENT_FORCED, true, false);
}

bool MopMovementAction::FlyTo(Position const& spot)
{
    UpdateMovementState();
    if (!IsMovingAllowed() ||
        !IsMoveAccepted(spot.GetPositionX(), spot.GetPositionY(), spot.GetPositionZ(),
                        MovementPriority::MOVEMENT_FORCED))
        return false;

    // MovePoint looks for a way over the path mesh even with generatePath = false. Under a lift the mesh lies on the floor
    // far below, and that way led down through the platform. A path of three points or more is taken as it is, also after
    // a stop: with two points left the core would search again, so the last two lie close together.
    G3D::Vector3 const from(bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ());
    G3D::Vector3 const to(spot.GetPositionX(), spot.GetPositionY(), spot.GetPositionZ());
    G3D::Vector3 const way = to - from;
    float const distance = way.length();
    if (distance < 2.0f * FLIGHT_LAST_STEP)
        return false;

    MotionMaster* motion = bot->GetMotionMaster();
    motion->Clear();
    motion->MovePointByPath(0, {from, to - way * (FLIGHT_LAST_STEP / distance), to});
    AI_VALUE(LastMovement&, "last movement")
        .Set(bot->GetMapId(), spot.GetPositionX(), spot.GetPositionY(), spot.GetPositionZ(), bot->GetOrientation(),
             MovementPriority::MOVEMENT_FORCED);
    return true;
}

bool MopMovementAction::WalkToAndUse(WorldObject* target)
{
    if (bot->GetDistance(target) > USE_DISTANCE)
    {
        // Up to it, not into it.
        float const angle = target->GetAngle(bot);
        float const distance = target->GetObjectSize() + bot->GetObjectSize() + USE_DISTANCE - 1.0f;
        return WalkTo(Position(target->GetPositionX() + std::cos(angle) * distance,
                               target->GetPositionY() + std::sin(angle) * distance, target->GetPositionZ()));
    }

    bot->InterruptNonMeleeSpells(false);
    if (Creature* creature = target->ToCreature())
        creature->HandleSpellClick(bot);
    else if (GameObject* object = target->ToGameObject())
        object->Use(bot);

    return true;
}

bool MopAvoidHazardAction::Execute(Event /*event*/)
{
    Creature* hazard = botAI->GetCreature(AI_VALUE(ObjectGuid, "mop hazard"));
    HazardRule const* rule = hazard ? FindHazardRule(bot, hazard) : nullptr;
    if (!rule)
        return false;

    Position const centre = hazard->GetPosition();
    float const radius = GetHazardRadius(hazard, *rule);
    std::vector<Position> const others = CollectOtherHazards(bot, hazard, *rule);
    // StepOutOfArea keeps melee in reach of their target. If no such spot exists, leave the hazard anyway.
    return StepOutOfArea(centre, radius, others) || EscapeFrom(centre, radius, others) ||
           EscapeFrom(centre, radius, {});
}

bool MopRunOutAction::Execute(Event /*event*/)
{
    Creature* caster = botAI->GetCreature(AI_VALUE(ObjectGuid, "mop run out caster"));
    RunOutRule const* rule = caster ? FindRunOutRule(bot, caster) : nullptr;
    return rule && EscapeFrom(caster->GetPosition(), rule->safeRadius, {});
}

bool MopLeaveConeAction::Execute(Event /*event*/)
{
    Creature* caster = botAI->GetCreature(AI_VALUE(ObjectGuid, "mop cone caster"));
    ConeRule const* rule = caster ? FindConeRule(bot, caster) : nullptr;
    if (!rule || !IsMovingAllowed() || IsWaitingForLastMove(MovementPriority::MOVEMENT_FORCED))
        return false;

    // The other side when a wall stands in the way; past the end of the cone when both sides are blocked.
    int32 const turn = GetConeTurn(bot, *rule);
    for (bool const otherSide : {false, true})
    {
        Position spot = GetConeExit(bot, caster, *rule, turn, otherSide);
        if (FindGround(bot, spot) && !IsInCone(spot, caster, *rule, turn))
            return WalkTo(spot);
    }

    return EscapeFrom(caster->GetPosition(), rule->range, {});
}

bool MopEnterSafeZoneAction::Execute(Event /*event*/)
{
    Creature* anchor = botAI->GetCreature(AI_VALUE(ObjectGuid, "mop safe zone anchor"));
    SafeZoneRule const* rule = anchor ? FindSafeZoneRule(bot, anchor) : nullptr;
    if (!rule || bot->GetExactDist2d(anchor) <= rule->holdRadius)
        return false;

    // Bots stand round the anchor, not all on one point.
    float const angle = anchor->GetAngle(bot);
    float const distance = std::min(rule->spotDistance, rule->holdRadius);
    return WalkTo(Position(anchor->GetPositionX() + std::cos(angle) * distance,
                           anchor->GetPositionY() + std::sin(angle) * distance, anchor->GetPositionZ()));
}

bool MopSpreadAction::Execute(Event /*event*/)
{
    Player* partner = botAI->GetPlayer(AI_VALUE(ObjectGuid, "mop spread partner"));
    float const distance = partner ? GetSpreadDistance(bot, partner) : 0.0f;
    if (distance <= 0.0f)
        return false;

    std::vector<Position> others;
    for (Player* member : GetOtherMembers(bot))
        if (member != partner)
            others.push_back(member->GetPosition());

    // StepOutOfArea keeps melee and the tank in reach of their target.
    Position const centre = partner->GetPosition();
    return StepOutOfArea(centre, distance, others) || EscapeFrom(centre, distance, others) ||
           EscapeFrom(centre, distance, {});
}

bool MopLooseGroupAction::Execute(Event /*event*/)
{
    Player* partner = botAI->GetPlayer(AI_VALUE(ObjectGuid, "mop loose partner"));
    float const distance = GetLooseDistance(bot);
    if (!partner || distance <= 0.0f || !IsMovingAllowed() ||
        IsWaitingForLastMove(MovementPriority::MOVEMENT_FORCED))
        return false;

    // Healers have no target of their own: they stay near the tank.
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target)
        target = AI_VALUE(Unit*, "main tank");

    Position spot;
    if (FindLooseSpot(bot, target, spot))
        return WalkTo(spot);

    // It is too narrow for everybody: a step away from the nearest one, but not again and again.
    uint32 const now = getMSTime();
    if (_lastStep && getMSTimeDiff(_lastStep, now) < LOOSE_STEP_PAUSE_MS)
        return false;

    if (!EscapeFrom(partner->GetPosition(), distance, {}))
        return false;

    _lastStep = now;
    return true;
}

bool MopSpecialSpotAction::Execute(Event /*event*/)
{
    SpecialSpot const special = AI_VALUE(SpecialSpot, "mop special spot");
    if (!special.active || special.hold)
        return false;

    return special.straight ? FlyTo(special.spot) : WalkTo(special.spot);
}

bool MopTankSpotAction::Execute(Event /*event*/)
{
    Creature* boss = botAI->GetCreature(AI_VALUE(ObjectGuid, "mop tank spot boss"));
    TankSpotRule const* rule = boss ? FindTankSpotRule(bot, boss) : nullptr;
    return rule && WalkTo(Position(rule->x, rule->y, rule->z));
}

bool MopUseObjectAction::Execute(Event /*event*/)
{
    ObjectGuid const guid = AI_VALUE(ObjectGuid, "mop use object");
    Creature* creature = guid.IsAnyTypeCreature() ? botAI->GetCreature(guid) : nullptr;
    GameObject* object = guid.IsGameObject() ? botAI->GetGameObject(guid) : nullptr;
    WorldObject* target = creature ? static_cast<WorldObject*>(creature) : object;
    return target && WalkToAndUse(target);
}

bool MopSteerAction::Execute(Event /*event*/)
{
    Creature* creature = botAI->GetCreature(AI_VALUE(ObjectGuid, "mop steer"));
    SteerRule const* rule = creature ? FindSteerRule(bot, creature) : nullptr;
    if (!rule)
        return false;

    if (creature->GetEntry() == rule->clickEntry)
    {
        // The value is a look old: a second click would break the spell of the first one.
        if (IsSteering(bot))
            return true;

        // Nor does the spell begin while he walks.
        if (bot->GetDistance(creature) <= USE_DISTANCE && bot->isMoving())
            bot->StopMoving();

        return WalkToAndUse(creature);
    }

    Creature* boss = FindEngagedBoss(bot, rule->bossEntry);
    Aura const* control = creature->GetAura(rule->controlAura);
    if (!boss || !control)
        return true;

    if (creature->GetVictim() != boss ||
        creature->GetMotionMaster()->GetMotionSlotType(MOTION_SLOT_ACTIVE) == NULL_MOTION_TYPE)
    {
        creature->GetMotionMaster()->Clear();
        creature->GetMotionMaster()->MoveChase(boss);
        creature->GetAI()->AttackStart(boss);
    }

    if (!creature->IsWithinMeleeRange(boss))
        return true;

    auto const use = [creature](Unit* target, uint32 spell, uint32 cooldownMs)
    {
        if (creature->GetSpellHistory()->HasCooldown(spell))
            return;

        creature->CastSpell(target, spell, true);
        creature->GetSpellHistory()->AddCooldown(spell, 0, Milliseconds(cooldownMs));
    };

    // Not while another one holds him behind his shield, nor just before this one gets free.
    Unit* victim = boss->GetVictim();
    bool const isHeld = victim && victim->GetEntry() == rule->steeredEntry && victim->HasAura(rule->shield);
    if (!isHeld && control->GetDuration() > STEER_LAST_TAUNT_MS &&
        !creature->GetSpellHistory()->HasCooldown(rule->taunt))
    {
        use(creature, rule->shield, rule->shieldCooldownMs);
        use(boss, rule->taunt, rule->tauntCooldownMs);
    }

    use(boss, rule->strike, rule->strikeCooldownMs);
    return true;
}

bool MopAttackPriorityAddAction::Execute(Event /*event*/)
{
    Unit* add = botAI->GetUnit(AI_VALUE(ObjectGuid, "mop priority add"));
    if (!add || AI_VALUE(Unit*, "current target") == add)
        return false;

    return Attack(add);
}

bool MopTankSwapAction::Execute(Event /*event*/)
{
    Unit* boss = botAI->GetUnit(AI_VALUE(ObjectGuid, "mop tank swap boss"));
    if (!boss)
        return false;

    std::string const taunt = GetTauntSpell(bot);
    if (!taunt.empty() && botAI->CanCastSpell(taunt, boss) && botAI->CastSpell(taunt, boss))
        return true;

    // Out of reach or on cooldown: at least go for the boss.
    return AI_VALUE(Unit*, "current target") != boss && Attack(boss);
}

bool MopControlAddAction::Execute(Event /*event*/)
{
    Creature* add = botAI->GetCreature(AI_VALUE(ObjectGuid, "mop control add"));
    uint32 const spell = add ? GetControlSpell(bot, add) : 0;
    if (!spell)
        return false;

    if (bot->isMoving())
        bot->StopMoving();

    return botAI->CastSpell(spell, add);
}

bool MopHoldFireAction::Execute(Event /*event*/)
{
    if (bot->GetVictim())
        bot->AttackStop();

    if (Pet* pet = bot->GetPet())
        if (pet->GetVictim())
        {
            pet->AttackStop();
            pet->GetMotionMaster()->MoveFollow(bot, PET_FOLLOW_DIST, PET_FOLLOW_ANGLE);
        }

    // Casts, channels and auto shots at an enemy; heals go on.
    for (CurrentSpellTypes const type : {CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL, CURRENT_AUTOREPEAT_SPELL})
        if (Spell* spell = bot->GetCurrentSpell(type))
            if (Unit* target = spell->m_targets.GetUnitTarget())
                if (bot->IsValidAttackTarget(target))
                    bot->InterruptSpell(type);

    return false;
}
