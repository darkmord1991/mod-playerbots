/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "ChatCommandTrigger.h"
#include "Playerbots.h"

ChatCommandTrigger::ChatCommandTrigger(PlayerbotAI* botAI, std::string const command)
    : Trigger(botAI, command), owner(nullptr)
{
    externalEventTrigger = true;
}

void ChatCommandTrigger::ExternalEvent(std::string const paramName, Player* eventPlayer)
{
    param = paramName;
    owner = eventPlayer;
    externalEventPending = true;
}

Event ChatCommandTrigger::Check()
{
    if (!externalEventPending)
        return Event();

    return Event(getName(), param, owner);
}

void ChatCommandTrigger::Reset() { externalEventPending = false; }
