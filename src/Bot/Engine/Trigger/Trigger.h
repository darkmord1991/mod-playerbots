/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_TRIGGER_H
#define PLAYERBOTS_TRIGGER_H

#include "Action.h"
#include <optional>

class PlayerbotAI;
class Unit;

class Trigger : public AiNamedObject
{
public:
    Trigger(
        PlayerbotAI* botAI,
        const std::string name = "trigger",
        int32_t checkInterval = 1
    );

    virtual ~Trigger() {}

    virtual Event Check();
    virtual void ExternalEvent([[maybe_unused]] std::string const param, [[maybe_unused]] Player* owner = nullptr) {}
    virtual void ExternalEvent([[maybe_unused]] WorldPacket& packet, [[maybe_unused]] Player* owner = nullptr) {}
    virtual bool IsActive() { return false; }
    virtual bool IsBuffTrigger() { return false; }
    virtual bool IsDebuffTrigger() { return false; }
    virtual std::vector<NextAction> getHandlers() { return {}; }
    void Update() {}
    virtual void Reset() {}
    virtual Unit* GetTarget();
    virtual Value<Unit*>* GetTargetValue();
    virtual std::string const GetTargetName() { return "self target"; }

    bool needCheck(uint32 now);

    // A chat command or packet trigger with no event delivered: its check can only come back empty, so
    // Engine::ProcessTriggers skips it (bots carry well over a hundred of them and almost never receive one).
    bool IsWaitingForExternalEvent() const { return externalEventTrigger && !externalEventPending; }

    // Last check while throttled by Playerbots.DCPerf.SlowIdleTriggers (Engine::ProcessTriggers).
    uint32_t LastSlowCheck = 0;

protected:
    int32_t checkInterval;
    uint32_t lastCheckTime;
    // Set by triggers that fire only from ExternalEvent(); pending from that call until Reset().
    bool externalEventTrigger = false;
    bool externalEventPending = false;
};

class TriggerNode
{
public:
    TriggerNode(
        std::string const& name,
        std::vector<NextAction> handlers = {}
    ) :
    trigger(nullptr),
    handlers(std::move(handlers)),
    firstRelevance(this->handlers.empty() ? -1.0f : this->handlers[0].getRelevance()),
    name(name)
    {}

    Trigger* getTrigger() { return trigger; }
    void setTrigger(Trigger* trigger)
    {
        this->trigger = trigger;
        triggerLookedUp = true;
    }
    // The context was asked for this node's trigger already (see Engine::ProcessTriggers), even if it had none.
    bool IsTriggerLookedUp() const { return triggerLookedUp; }
    const std::string getName() { return name; }

    std::vector<NextAction> getHandlers()
    {
        std::vector<NextAction> result = this->handlers;

        if (trigger != nullptr)
        {
            std::vector<NextAction> extra = trigger->getHandlers();
            result.insert(result.end(), extra.begin(), extra.end());
        }

        return result;
    }

    // Kept from construction (handlers never change), so a trigger loop reads it with the node instead of the list.
    float getFirstRelevance() const { return firstRelevance; }

    // Empty until Engine::HasSurvivalAction() looked.
    std::optional<bool> SurvivalAction;

private:
    Trigger* trigger;
    bool triggerLookedUp = false;
    std::vector<NextAction> handlers;
    float const firstRelevance;
    const std::string name;
};

#endif
