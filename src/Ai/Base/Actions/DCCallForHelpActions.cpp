/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 *
 * DarkChaos addition, see DCCallForHelpActions.h.
 */

#include "DCCallForHelpActions.h"

#include "Creature.h"
#include "DCHelpRequests.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "Playerbots.h"
#include "Timer.h"

namespace
{
    constexpr float ENGAGE_DISTANCE = 30.0f;    // a helper this close, in line of sight, attacks
    constexpr float APPROACH_DISTANCE = 15.0f;  // otherwise it walks this close first
    constexpr float FLEE_STEP = 20.0f;          // each flee move ends this far from where the bot stands
    constexpr uint32 FLEE_RETRY_MS = 10 * IN_MILLISECONDS;  // a bot that found no flee move fights this long first
    constexpr uint8 FLEE_MAX_FAILURES = 3;                  // after this many failed flees from one creature,
    constexpr uint32 FLEE_GIVE_UP_MS = 2 * MINUTE * IN_MILLISECONDS;  // the bot fights it this long first
    constexpr float FLEE_PROGRESS_DISTANCE = 40.0f;                   // a run must get this far from its anchor
    constexpr uint32 FLEE_PROGRESS_MS = MINUTE * IN_MILLISECONDS;     // within this time, else the bot gives up
    constexpr uint32 FLEE_RUN_BREAK_MS = 30 * IN_MILLISECONDS;        // a flee after a longer pause is a new run
}

bool DCHopelessAttackerTrigger::IsActive()
{
    return DCHelpRequests::CanFlee(bot) && DCHelpRequests::FindHopelessAttacker(botAI, bot);
}

bool DCHeavyAttackerTrigger::IsActive()
{
    return DCHelpRequests::CanCall(bot) && DCHelpRequests::FindHeavyAttacker(botAI, bot);
}

bool DCHelpRequestNearbyTrigger::IsActive()
{
    ObjectGuid target;
    return DCHelpRequests::CanHelp(bot) && DCHelpRequests::Find(bot, target, false);
}

bool DCCallForHelpAction::Execute(Event /*event*/)
{
    bool eliteOrRare = false;
    Creature* attacker = DCHelpRequests::FindHeavyAttacker(botAI, bot, &eliteOrRare);
    if (!attacker)
        return false;

    DCHelpRequests::Post(bot, attacker->GetGUID(), eliteOrRare);
    return true;
}

bool DCCallForHelpAction::isUseful()
{
    return DCHelpRequests::CanCall(bot);
}

bool DCFleeHopelessAttackerAction::Execute(Event /*event*/)
{
    Creature* attacker = DCHelpRequests::FindHopelessAttacker(botAI, bot);
    if (!attacker)
        return false;

    Unit* const oldTarget = AI_VALUE(Unit*, "current target");
    uint32 const now = getMSTime();

    if (IsFleeStalled(now))
    {
        _runLastMs = 0;  // the next flee starts a new run from where the bot is then
        _fleeFailures = FLEE_MAX_FAILURES;
        _fleeFailedFrom = attacker->GetGUID();
        _fleeFailedMs = now;
        context->GetValue<Unit*>("current target")->Set(oldTarget ? oldTarget : attacker);
        LOG_DEBUG("playerbots",
                  "[DCFlee] {} does not get away from {} (level {}) at map {} ({:.0f},{:.0f},{:.0f}), fights on",
                  bot->GetName(), attacker->GetName(), attacker->GetLevel(), bot->GetMapId(), bot->GetPositionX(),
                  bot->GetPositionY(), bot->GetPositionZ());
        return false;
    }

    if (bot->GetVictim())
        bot->AttackStop();

    if (bot->IsNonMeleeSpellCast(false))
        bot->InterruptNonMeleeSpells(false);

    context->GetValue<Unit*>("current target")->Set(nullptr);
    if (MoveAway(attacker, FLEE_STEP))
    {
        _fleeFailures = 0;
        return true;
    }

    // Walls, cliffs or a missing path block all flee directions. A bot that does not fight only waits for the
    // creature to kill it, so it gets its target back and fights on. The constants above set the pause.
    bool const sameFight = attacker->GetGUID() == _fleeFailedFrom && _fleeFailedMs &&
                           getMSTimeDiff(_fleeFailedMs, now) < FLEE_GIVE_UP_MS;
    if (!sameFight)
        _fleeFailures = 0;

    if (_fleeFailures < FLEE_MAX_FAILURES)
        ++_fleeFailures;

    _fleeFailedFrom = attacker->GetGUID();
    _fleeFailedMs = now;
    context->GetValue<Unit*>("current target")->Set(oldTarget ? oldTarget : attacker);
    LOG_DEBUG("playerbots",
              "[DCFlee] {} finds no flee move from {} (level {}) at map {} ({:.0f},{:.0f},{:.0f}), try {} of {}",
              bot->GetName(), attacker->GetName(), attacker->GetLevel(), bot->GetMapId(), bot->GetPositionX(),
              bot->GetPositionY(), bot->GetPositionZ(), _fleeFailures, FLEE_MAX_FAILURES);
    return false;
}

bool DCFleeHopelessAttackerAction::IsFleeStalled(uint32 now)
{
    bool const sameRun = _runLastMs && getMSTimeDiff(_runLastMs, now) < FLEE_RUN_BREAK_MS;
    _runLastMs = now;

    if (sameRun && bot->GetExactDist(_runAnchor) < FLEE_PROGRESS_DISTANCE)
        return getMSTimeDiff(_runAnchorMs, now) >= FLEE_PROGRESS_MS;

    _runAnchor = bot->GetPosition();
    _runAnchorMs = now;
    return false;
}

bool DCFleeHopelessAttackerAction::isUseful()
{
    if (!DCHelpRequests::CanFlee(bot) || !IsMovingAllowed())
        return false;

    if (!_fleeFailedMs)
        return true;

    uint32 const sinceFailure = getMSTimeDiff(_fleeFailedMs, getMSTime());
    if (sinceFailure < FLEE_RETRY_MS)
        return false;

    if (_fleeFailures < FLEE_MAX_FAILURES || sinceFailure >= FLEE_GIVE_UP_MS)
        return true;

    // The bot gave up on this creature. Another hopeless attacker gets its own tries.
    Creature const* attacker = DCHelpRequests::FindHopelessAttacker(botAI, bot);
    return attacker && attacker->GetGUID() != _fleeFailedFrom;
}

bool DCHelpNearbyBotAction::Execute(Event /*event*/)
{
    ObjectGuid targetGuid;
    if (!DCHelpRequests::Find(bot, targetGuid, true))
        return false;

    Creature* target = ObjectAccessor::GetCreature(*bot, targetGuid);
    if (!target || !target->IsInWorld() || !target->IsAlive() || !bot->InSamePhase(target) ||
        !bot->IsValidAttackTarget(target))
        return false;

    if (bot->GetExactDist(target) > ENGAGE_DISTANCE || !bot->IsWithinLOSInMap(target))
        return MoveNear(target, APPROACH_DISTANCE);

    return Attack(target);
}

bool DCHelpNearbyBotAction::isUseful()
{
    return DCHelpRequests::CanHelp(bot);
}
