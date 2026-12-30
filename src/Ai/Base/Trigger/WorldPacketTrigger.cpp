/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "WorldPacketTrigger.h"
#include "Playerbots.h"

void WorldPacketTrigger::ExternalEvent(WorldPacket& revData, Player* eventOwner)
{
    packet = revData;
    _ownerGuid = eventOwner ? eventOwner->GetGUID() : ObjectGuid::Empty;
    externalEventPending = true;
}

Event WorldPacketTrigger::Check()
{
    if (!externalEventPending)
        return Event();

    return Event(getName(), packet, _ownerGuid);
}

void WorldPacketTrigger::Reset() { externalEventPending = false; }
