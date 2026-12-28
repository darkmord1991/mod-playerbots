/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCPETRESTOREACTION_H
#define PLAYERBOTS_DCPETRESTOREACTION_H

#include "DCPetMonitor.h"
#include "GenericSpellActions.h"

// A cast that brings back the pet of the bot. The same as a buff cast, but the pet monitor sees how it ends.
class DCPetRestoreAction : public CastBuffSpellAction
{
public:
    DCPetRestoreAction(PlayerbotAI* botAI, std::string const spell, DCPetMonitor::Restore kind)
        : CastBuffSpellAction(botAI, spell), _kind(kind) {}

    bool isPossible() override;
    bool Execute(Event event) override;

private:
    uint32 GetSpellId();

    DCPetMonitor::Restore _kind;
};

#endif
