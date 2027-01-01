/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "Engine.h"
#include "Action.h"
#include "BotUpdateClock.h"
#include "Event.h"
#include "MapTickStats.h"
#include "PerfMonitor.h"
#include "Playerbots.h"
#include "Queue.h"
#include "Strategy.h"
#include "Timer.h"

#include <optional>

Engine::Engine(PlayerbotAI* botAI, AiObjectContext* factory) : PlayerbotAIAware(botAI), aiObjectContext(factory)
{
    lastRelevance = 0.0f;
    testMode = false;
}

bool ActionExecutionListeners::Before(Action* action, Event event)
{
    bool result = true;
    for (std::list<ActionExecutionListener*>::iterator i = listeners.begin(); i != listeners.end(); i++)
    {
        result &= (*i)->Before(action, event);
    }

    return result;
}

void ActionExecutionListeners::After(Action* action, bool executed, Event event)
{
    for (std::list<ActionExecutionListener*>::iterator i = listeners.begin(); i != listeners.end(); i++)
    {
        (*i)->After(action, executed, event);
    }
}

bool ActionExecutionListeners::OverrideResult(Action* action, bool executed, Event event)
{
    bool result = executed;
    for (std::list<ActionExecutionListener*>::iterator i = listeners.begin(); i != listeners.end(); i++)
    {
        result = (*i)->OverrideResult(action, result, event);
    }

    return result;
}

bool ActionExecutionListeners::AllowExecution(Action* action, Event event)
{
    bool result = true;
    for (std::list<ActionExecutionListener*>::iterator i = listeners.begin(); i != listeners.end(); i++)
    {
        result &= (*i)->AllowExecution(action, event);
    }

    return result;
}

ActionExecutionListeners::~ActionExecutionListeners()
{
    for (std::list<ActionExecutionListener*>::iterator i = listeners.begin(); i != listeners.end(); i++)
    {
        delete *i;
    }

    listeners.clear();
}

Engine::~Engine(void)
{
    Reset();

    // for (std::map<std::string, Strategy*>::iterator i = strategies.begin(); i != strategies.end(); i++)
    // {
    //     Strategy* strategy = i->second;
    //     if (strategy)
    //     {
    //         delete strategy;
    //     }
    // }

    strategies.clear();
}

void Engine::ClearQueue()
{
    ActionNode* action = nullptr;

    while ((action = queue.Pop()) != nullptr)
    {
        delete action;
    }
}

void Engine::Reset()
{
    ClearQueue();

    strategyTypeMask = 0;

    for (TriggerNode* trigger : triggers)
    {
        delete trigger;
    }

    triggers.clear();
    _steadyTriggers.clear();
    _steadyTriggersBuilt = false;

    for (Multiplier* multiplier : multipliers)
    {
        delete multiplier;
    }

    multipliers.clear();

    actionNodeFactories.creators.clear();

    hasTargetExclusions = false;
}

void Engine::Init()
{
    Reset();

    for (std::map<std::string, Strategy*>::iterator i = strategies.begin(); i != strategies.end(); i++)
    {
        Strategy* strategy = i->second;
        strategyTypeMask |= strategy->GetType();
        hasTargetExclusions |= strategy->HasTargetExclusions();
        strategy->InitMultipliers(multipliers);
        strategy->InitTriggers(triggers);
        for (auto &iter : strategy->actionNodeFactories.creators)
        {
            actionNodeFactories.creators[iter.first] = iter.second;
        }
    }

    if (testMode)
    {
        if (FILE* file = fopen("test.log", "w"))
        {
            fprintf(file, "\n");
            fclose(file);
        }
    }
}

void Engine::InitKeepCommands()
{
    std::list<ActionBasket*> const commands = queue.TakeCommands();

    Init();

    for (ActionBasket* command : commands)
        queue.Push(command);
}

bool Engine::DoNextAction(Unit* /*unit*/, uint32 /*depth*/, bool minimal)
{
    LogAction("--- AI Tick ---");

    if (sPlayerbotAIConfig.LogValuesPerTick)
        LogValues();

    bool actionExecuted = false;
    ActionBasket* basket = nullptr;
    time_t currentTime = time(nullptr);

    if (!minimal)
        botAI->forceRebuff.RollBuffPendingCycle();

    // Update triggers and push default actions
    ProcessTriggers(minimal);
    PushDefaultActions();

    uint32 iterations = 0;
    uint32 iterationsPerTick = queue.Size() * (minimal ? 2 : sPlayerbotAIConfig.IterationsPerTick);

    while (++iterations <= iterationsPerTick)
    {
        basket = queue.Peek();
        if (!basket)
            break;

        float relevance = basket->getRelevance();  // for reference
        bool skipPrerequisites = basket->isSkipPrerequisites();

        if (minimal && (relevance < 100))
        {
            ActionNode* const peekedNode = basket->getAction();
            Action* const peekedAction = peekedNode ? peekedNode->getAction() : nullptr;
            if (!peekedAction || !peekedAction->IsSurvivalAction())
            {
                delete queue.Pop();
                continue;
            }
        }

        Event event = basket->getEvent();
        ActionNode* actionNode = queue.Pop();  // NOTE: Pop() deletes basket
        Action* action = InitializeAction(actionNode);

        // DarkChaos: names the action for the path line of the map summary (DC.Perf.MapSummary.Paths), from its
        // usefulness check to its execution; the name is only copied while that line is on.
        std::optional<DarkChaos::PathCallSite> pathSite;
        if (action && DarkChaos::PathCallSite::IsActive())
            pathSite.emplace("A:", action->getName());

        if (!action)
        {
            LogAction("A:%s - UNKNOWN", actionNode->getName().c_str());
        }
        else if (action->isUseful())
        {
            // Apply multipliers early to avoid unnecessary iterations. Survival actions must not
            // be vetoed by combat waits or other relevance multipliers.
            if (action->IsSurvivalAction())
            {
                action->setRelevance(relevance);
            }
            else
            {
                for (Multiplier* multiplier : multipliers)
                {
                    float value;
                    {
                        PerfMonitorScope scope(multiplier->GetPerfData());
                        value = multiplier->GetValue(action);
                    }

                    relevance *= value;
                    action->setRelevance(relevance);

                    if (relevance <= 0)
                    {
                        if (value <= 0)
                            multiplier->NoteBlock();

                        LogAction("Multiplier %s made action %s useless", multiplier->getName().c_str(),
                                  action->getName().c_str());
                        break;
                    }
                }
            }

            if (action->isPossible() && relevance > 0)
            {
                if (!skipPrerequisites)
                {
                    LogAction("A:%s - PREREQ", action->getName().c_str());

                    if (MultiplyAndPush(actionNode->getPrerequisites(), relevance + 0.002f, false, event, "prereq"))
                    {
                        PushAgain(actionNode, relevance + 0.001f, event);
                        continue;
                    }
                }

                // start() takes the name by value: copying it costs even while the monitor is off.
                PerfMonitorOperation* pmo =
                    PerfMonitor::IsEnabled()
                        ? sPerfMonitor.start(PERF_MON_ACTION, action->getName(), &aiObjectContext->performanceStack)
                        : nullptr;
                actionExecuted = ListenAndExecute(action, event);
                if (pmo)
                    pmo->finish();

                if (actionExecuted)
                {
                    LogAction("A:%s - OK", action->getName().c_str());
                    MultiplyAndPush(actionNode->getContinuers(), relevance, false, event, "cont");
                    lastRelevance = relevance;
                    delete actionNode;  // Safe memory management
                    break;
                }
                else
                {
                    LogAction("A:%s - FAILED", action->getName().c_str());
                    MultiplyAndPush(actionNode->getAlternatives(), relevance + 0.003f, false, event, "alt");
                }
            }
            else
            {
                LogAction("A:%s - IMPOSSIBLE", action->getName().c_str());
                MultiplyAndPush(actionNode->getAlternatives(), relevance + 0.003f, false, event, "alt");
            }
        }
        else
        {
            LogAction("A:%s - USELESS", action->getName().c_str());
            lastRelevance = relevance;
        }

        delete actionNode;  // Always delete after processing the action node
    }

    if (time(nullptr) - currentTime > 1)
    {
        LogAction("Execution time exceeded 1 second");
    }

    if (!actionExecuted)
        LogAction("no actions executed");

    queue.RemoveExpired();

    return actionExecuted;
}

ActionNode* Engine::CreateActionNode(std::string const& name)
{
    ActionNode* node = actionNodeFactories.GetContextObject(name, botAI);
    if (node)
        return node;

    return new ActionNode(name,
                          /*P*/ {},
                          /*A*/ {},
                          /*C*/ {});
}

bool Engine::MultiplyAndPush(
    std::vector<NextAction> const& actions,
    float forceRelevance,
    bool skipPrerequisites,
    Event const& event,
    char const* pushType
)
{
    bool pushed = false;

    for (NextAction const& nextAction : actions)
    {
        ActionNode* action = this->CreateActionNode(nextAction.getName());

        this->InitializeAction(action);

        float k = nextAction.getRelevance();

        if (forceRelevance > 0.0f)
        {
            k = forceRelevance;
        }

        if (k > 0)
        {
            this->LogAction("PUSH:%s - %f (%s)", action->getName().c_str(), k, pushType);
            queue.Push(new ActionBasket(action, k, skipPrerequisites, event));
            pushed = true;

            continue;
        }

        delete action;

    }

    return pushed;
}

ActionResult Engine::ExecuteAction(std::string const name, Event event, std::string const qualifier)
{
    bool result = false;

    ActionNode* actionNode = CreateActionNode(name);
    if (!actionNode)
        return ACTION_RESULT_UNKNOWN;

    Action* action = InitializeAction(actionNode);
    if (!action)
    {
        delete actionNode;
        return ACTION_RESULT_UNKNOWN;
    }

    if (!qualifier.empty())
    {
        if (Qualified* q = dynamic_cast<Qualified*>(action))
            q->Qualify(qualifier);
    }

    if (!action->isUseful())
    {
        delete actionNode;
        return ACTION_RESULT_USELESS;
    }

    if (!action->isPossible())
    {
        delete actionNode;
        return ACTION_RESULT_IMPOSSIBLE;
    }

    action->SetVerbose(true);
    result = ListenAndExecute(action, event);
    // Triggers use the same cached action.
    action->SetVerbose(false);

    MultiplyAndPush(action->getContinuers(), 0.0f, false, event, "default");

    delete actionNode;

    return result ? ACTION_RESULT_OK : ACTION_RESULT_FAILED;
}

void Engine::addStrategy(std::string const name, bool init)
{
    removeStrategy(name, init);

    if (Strategy* strategy = aiObjectContext->GetStrategy(name))
    {
        std::set<std::string> siblings = aiObjectContext->GetSiblingStrategy(name);
        for (std::set<std::string>::iterator i = siblings.begin(); i != siblings.end(); i++)
            removeStrategy(*i, init);

        LogAction("S:+%s", strategy->getName().c_str());
        strategies[strategy->getName()] = strategy;
    }
    if (init)
        InitKeepCommands();
}

void Engine::addStrategies(std::string first, ...)
{
    addStrategy(first, false);

    va_list vl;
    va_start(vl, first);

    char const* cur;
    do
    {
        cur = va_arg(vl, char const*);
        if (cur)
            addStrategy(cur, false);
    } while (cur);

    InitKeepCommands();

    va_end(vl);
}

void Engine::addStrategiesNoInit(std::string first, ...)
{
    addStrategy(first, false);

    va_list vl;
    va_start(vl, first);

    char const* cur;
    do
    {
        cur = va_arg(vl, char const*);
        if (cur)
            addStrategy(cur, false);
    } while (cur);

    va_end(vl);
}

bool Engine::removeStrategy(std::string const name, bool init)
{
    std::map<std::string, Strategy*>::iterator i = strategies.find(name);
    if (i == strategies.end())
        return false;

    LogAction("S:-%s", name.c_str());
    strategies.erase(i);
    if (init)
        InitKeepCommands();

    return true;
}

void Engine::removeAllStrategies()
{
    strategies.clear();
    InitKeepCommands();
}

void Engine::toggleStrategy(std::string const name)
{
    if (!removeStrategy(name))
        addStrategy(name);
}

bool Engine::HasStrategy(std::string const name) { return strategies.find(name) != strategies.end(); }

Strategy* Engine::GetStrategy(std::string const name)
{
    std::map<std::string, Strategy*>::iterator i = strategies.find(name);
    return i != strategies.end() ? i->second : nullptr;
}

// The handlers of a node and the actions behind their names never change, so each node is asked once.
bool Engine::HasSurvivalAction(TriggerNode* node)
{
    if (!node->SurvivalAction.has_value())
    {
        bool found = false;
        for (NextAction const& nextAction : node->getHandlers())
        {
            Action* action = aiObjectContext->GetAction(nextAction.getName());
            if (action && action->IsSurvivalAction())
            {
                found = true;
                break;
            }
        }

        node->SurvivalAction = found;
    }

    return *node->SurvivalAction;
}

void Engine::ProcessTriggers(bool minimal)
{
    // Few triggers fire in one pass: a short list searched in order costs less than hashing every trigger checked.
    std::vector<std::pair<Trigger*, Event>> fires;
    auto const findFire = [&fires](Trigger* trigger)
    {
        for (auto& fire : fires)
            if (fire.first == trigger)
                return &fire.second;

        return static_cast<Event*>(nullptr);
    };
    uint32 const now = BotUpdateClock::NowMs();
    // Out of combat, a bot that only the activity rotation keeps going checks its low-relevance triggers once a second
    // (PerfMon at 3,000 bots: 12.4% of bot AI time went to such checks). Ported from SquidBots (Zyth45/mod-playerbots
    // f62580cd).
    Player* const self = botAI ? botAI->GetBot() : nullptr;
    bool const slowIdle = sPlayerbotAIConfig.DCSlowIdleTriggers && self && !self->IsInCombat() &&
                          botAI->GetState() == BOT_STATE_NON_COMBAT && !botAI->IsForcedActive();
    // start() takes the trigger's name by value: copying it for every check costs even while the monitor is off.
    bool const perfMon = PerfMonitor::IsEnabled();
    // Checks one trigger. If it fires, it goes to the list.
    auto const checkTrigger = [&](TriggerNode* node, Trigger* trigger, float firstRelevance)
    {
        // A chat command or packet trigger with no event delivered would check empty: skip it, setting only the
        // slow-idle stamp its check would have set (needCheck is always true for these every-tick triggers).
        if (trigger->IsWaitingForExternalEvent())
        {
            if (!minimal && slowIdle && firstRelevance < 100 &&
                (!trigger->LastSlowCheck || getMSTimeDiff(trigger->LastSlowCheck, now) >= IN_MILLISECONDS))
                trigger->LastSlowCheck = now;

            return;
        }

        if (findFire(trigger))
            return;

        if (testMode || trigger->needCheck(now))
        {
            if (minimal && firstRelevance < 100 &&
                (firstRelevance < ACTION_EMERGENCY || !HasSurvivalAction(node)))
                return;

            if (slowIdle && firstRelevance < 100)
            {
                if (trigger->LastSlowCheck && getMSTimeDiff(trigger->LastSlowCheck, now) < IN_MILLISECONDS)
                    return;

                trigger->LastSlowCheck = now;
            }

            PerfMonitorOperation* pmo =
                perfMon ? sPerfMonitor.start(PERF_MON_TRIGGER, trigger->getName(), &aiObjectContext->performanceStack)
                        : nullptr;
            // DarkChaos: names the trigger for the path line of the map summary (DC.Perf.MapSummary.Paths)
            std::optional<DarkChaos::PathCallSite> pathSite;
            if (DarkChaos::PathCallSite::IsActive())
                pathSite.emplace("T:", trigger->getName());

            Event event = trigger->Check();
            pathSite.reset();
            if (pmo)
                pmo->finish();

            if (!event)
                return;

            if (trigger->IsBuffTrigger() && !trigger->IsDebuffTrigger())
                botAI->forceRebuff.NoteBuffProposed();

            fires.emplace_back(trigger, event);
            LogAction("T:%s", trigger->getName().c_str());
        }
    };

    // Most of a bot's triggers only wait for a chat command or a packet, and almost never get one. A pass looks at
    // them only when an event came since the last pass that did, else it takes the short list. A pass over all
    // triggers clears every event in this engine.
    if (_steadyTriggersBuilt && !_externalEventCame)
    {
        for (SteadyTrigger const& steady : _steadyTriggers)
            checkTrigger(steady.node, steady.trigger, steady.firstRelevance);

        if (!fires.empty())
            for (SteadyTrigger const& steady : _steadyTriggers)
                if (Event const* fired = findFire(steady.trigger))
                    MultiplyAndPush(steady.node->getHandlers(), 0.0f, false, *fired, "trigger");

        for (SteadyTrigger const& steady : _steadyTriggers)
            if (!steady.trigger->IsWaitingForExternalEvent())
                steady.trigger->Reset();

        return;
    }

    _externalEventCame = false;
    for (TriggerNode* node : triggers)
    {
        if (!node)
            continue;

        Trigger* trigger = node->getTrigger();
        // A name with no trigger keeps having none (the context stores its first answer, a missing one too, and its
        // creators are fixed at startup), so ask once, not every pass: strategies that name a trigger nobody
        // registered ("high threat", "location stuck", "tank aoe", ...) did a locked name lookup per bot per tick.
        if (!trigger && !node->IsTriggerLookedUp())
        {
            trigger = aiObjectContext->GetTrigger(node->getName());
            node->setTrigger(trigger);
        }

        if (trigger)
            checkTrigger(node, trigger, node->getFirstRelevance());
    }

    if (!fires.empty())
    {
        for (TriggerNode* node : triggers)
        {
            if (Event const* fired = findFire(node->getTrigger()))
                MultiplyAndPush(node->getHandlers(), 0.0f, false, *fired, "trigger");
        }
    }

    // Reset() of a trigger waiting for an external event would only clear the flag that is already clear.
    for (TriggerNode* node : triggers)
    {
        if (Trigger* trigger = node->getTrigger(); trigger && !trigger->IsWaitingForExternalEvent())
            trigger->Reset();
    }

    if (_steadyTriggersBuilt)
        return;

    // The loop above cleared all events, so every chat command and packet trigger waits now. One below relevance 100
    // stays in the short list: the slow-idle rule sets its stamp.
    for (TriggerNode* node : triggers)
    {
        Trigger* trigger = node->getTrigger();
        if (trigger && (!trigger->IsWaitingForExternalEvent() || node->getFirstRelevance() < 100))
            _steadyTriggers.push_back({node, trigger, node->getFirstRelevance()});
    }

    _steadyTriggers.shrink_to_fit();
    _steadyTriggersBuilt = true;
}

void Engine::PushDefaultActions()
{
    for (std::map<std::string, Strategy*>::iterator i = strategies.begin(); i != strategies.end(); i++)
    {
        Strategy* strategy = i->second;
        Event emptyEvent;
        MultiplyAndPush(strategy->getDefaultActions(), 0.0f, false, emptyEvent, "default");
    }
}

std::string const Engine::ListStrategies()
{
    std::string s = "Strategies: ";

    if (strategies.empty())
        return s;

    for (std::map<std::string, Strategy*>::iterator i = strategies.begin(); i != strategies.end(); i++)
    {
        s.append(i->first);
        s.append(", ");
    }

    return s.substr(0, s.length() - 2);
}

std::vector<std::string> Engine::GetStrategies()
{
    std::vector<std::string> result;
    for (std::map<std::string, Strategy*>::iterator i = strategies.begin(); i != strategies.end(); i++)
    {
        result.push_back(i->first);
    }

    return result;
}

void Engine::PushAgain(ActionNode* actionNode, float relevance, Event event)
{
    std::vector<NextAction> nextAction = { NextAction(actionNode->getName(), relevance) };

    MultiplyAndPush(nextAction, relevance, true, event, "again");

    delete actionNode;
}

bool Engine::ContainsStrategy(StrategyType type)
{
    for (std::map<std::string, Strategy*>::iterator i = strategies.begin(); i != strategies.end(); i++)
    {
        if (i->second->GetType() & type)
            return true;
    }
    return false;
}

Action* Engine::InitializeAction(ActionNode* actionNode)
{
    Action* action = actionNode->getAction();
    if (!action)
    {
        action = aiObjectContext->GetAction(actionNode->getName());
        actionNode->setAction(action);
    }

    if (action)
    {
        action->SetReaction(false);
        // Clear duration leftovers so ListenAndExecute doesn't re-apply a stale delay
        action->ResetDuration();
    }

    return action;
}

bool Engine::ListenAndExecute(Action* action, Event event)
{
    bool actionExecuted = false;

    // The sender of a chat command can log out while the command waits in the queue.
    if (event.HasOwner() && !event.getOwner())
        return false;

    if (action == nullptr)
    {
        LOG_ERROR("playerbots", "Action is nullptr");

        return actionExecuted;
    }

    if (actionExecutionListeners.Before(action, event))
    {
        actionExecuted = actionExecutionListeners.AllowExecution(action, event) ? action->Execute(event) : true;
    }

    if (botAI->HasStrategy("debug", BOT_STATE_NON_COMBAT))
    {
        std::ostringstream out;
        out << "do: ";
        out << action->getName();

        if (actionExecuted)
            out << " 1 (";
        else
            out << " 0 (";

        out << action->getRelevance() << ")";

        if (!event.GetSource().empty())
            out << " [" << event.GetSource() << "]";

        botAI->TellMasterNoFacing(out);
    }

    actionExecuted = actionExecutionListeners.OverrideResult(action, actionExecuted, event);
    actionExecutionListeners.After(action, actionExecuted, event);

    if (actionExecuted && action->GetDuration() > 0)
        botAI->SetActionDuration(action);

    return actionExecuted;
}

void Engine::LogAction(char const* format, ...)
{
    Player* bot = botAI->GetBot();
    if (!testMode && !botAI->ShouldTraceLog())
        return;

    char buf[1024];

    va_list ap;
    va_start(ap, format);
    vsnprintf(buf, sizeof(buf), format, ap);
    va_end(ap);

    lastAction += "|";
    lastAction += buf;
    if (lastAction.size() > 512)
    {
        lastAction = lastAction.substr(512);
        size_t pos = lastAction.find("|");
        lastAction = (pos == std::string::npos ? "" : lastAction.substr(pos));
    }

    if (testMode)
    {
        if (FILE* file = fopen("test.log", "a"))
        {
            fprintf(file, "'%s'", buf);
            fprintf(file, "\n");
            fclose(file);
        }
    }
    else
    {
        LOG_DEBUG("playerbots", "{} {}", bot->GetName().c_str(), buf);
    }
}

std::string const Engine::ResolveStrategyName(std::string const name)
{
    if (HasStrategy(name))
        return name;

    Strategy* strategy = aiObjectContext->GetStrategy(name);
    return strategy ? strategy->getName() : name;
}

void Engine::ChangeStrategy(std::string const names)
{
    std::vector<std::string> splitted = split(names, ',');
    for (std::vector<std::string>::iterator i = splitted.begin(); i != splitted.end(); i++)
    {
        char const* name = i->c_str();
        switch (name[0])
        {
            case '+':
                addStrategy(name + 1);
                break;
            case '-':
                removeStrategy(ResolveStrategyName(name + 1));
                break;
            case '~':
                toggleStrategy(ResolveStrategyName(name + 1));
                break;
            case '?':
                botAI->TellMaster(ListStrategies());
                break;
        }
    }
}

void Engine::LogValues()
{
    if (testMode)
        return;

    Player* bot = botAI->GetBot();
    if (!botAI->ShouldTraceLog())
        return;

    std::string const text = botAI->GetAiObjectContext()->FormatValues();
    LOG_DEBUG("playerbots", "Values for {}: {}", bot->GetName().c_str(), text.c_str());
}
