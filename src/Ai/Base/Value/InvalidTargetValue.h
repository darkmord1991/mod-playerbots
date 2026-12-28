/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_INVALIDTARGETVALUE_H
#define PLAYERBOTS_INVALIDTARGETVALUE_H

#include "NamedObjectContext.h"
#include "ObjectGuid.h"
#include "Value.h"

class PlayerbotAI;
class Unit;

class InvalidTargetValue : public BoolCalculatedValue, public Qualified
{
public:
    InvalidTargetValue(PlayerbotAI* botAI, std::string const name = "invalid target") : BoolCalculatedValue(botAI, name)
    {
    }

    bool Calculate() override;

private:
    // DarkChaos: the bot has had this target for a while and no fight began.
    bool IsOutOfReach(Unit* target);

    ObjectGuid waitedFor;
    uint32 waitedMs{0};
    uint32 waitedAt{0};
};

#endif
