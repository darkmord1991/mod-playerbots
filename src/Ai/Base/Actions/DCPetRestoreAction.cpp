/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCPetRestoreAction.h"
#include "Event.h"
#include "Playerbots.h"

uint32 DCPetRestoreAction::GetSpellId()
{
    return AI_VALUE2(uint32, "spell id", spell);
}

bool DCPetRestoreAction::isPossible()
{
    if (CastBuffSpellAction::isPossible())
        return true;

    // A bot that does not know the spell yet is no failure.
    if (uint32 const spellId = GetSpellId())
        DCPetMonitor::NoteRefused(bot, _kind, spellId);

    return false;
}

bool DCPetRestoreAction::Execute(Event event)
{
    bool const started = CastBuffSpellAction::Execute(event);
    if (started)
        DCPetMonitor::NoteStarted(bot, _kind, GetSpellId());
    else
        DCPetMonitor::NoteRefused(bot, _kind, GetSpellId());

    return started;
}
