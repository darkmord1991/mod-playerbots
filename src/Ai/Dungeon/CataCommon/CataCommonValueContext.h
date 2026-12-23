/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_CATACOMMONVALUECONTEXT_H
#define PLAYERBOTS_CATACOMMONVALUECONTEXT_H

#include "CataCommonShared.h"
#include "NamedObjectContext.h"
#include "ObjectGuid.h"
#include "Player.h"
#include "Value.h"

class CataHazardValue : public CalculatedValue<ObjectGuid>
{
public:
    CataHazardValue(PlayerbotAI* botAI) : CalculatedValue<ObjectGuid>(botAI, "cata hazard", 250) {}

protected:
    ObjectGuid Calculate() override { return CataDungeonBots::FindHazardGuid(bot); }
};

class CataRunOutBossValue : public CalculatedValue<ObjectGuid>
{
public:
    CataRunOutBossValue(PlayerbotAI* botAI) : CalculatedValue<ObjectGuid>(botAI, "cata run out boss", 250) {}

protected:
    ObjectGuid Calculate() override { return CataDungeonBots::FindRunOutBossGuid(bot); }
};

class CataSafeZoneAnchorValue : public CalculatedValue<ObjectGuid>
{
public:
    CataSafeZoneAnchorValue(PlayerbotAI* botAI) : CalculatedValue<ObjectGuid>(botAI, "cata safe zone anchor", 250) {}

protected:
    ObjectGuid Calculate() override { return CataDungeonBots::FindSafeZoneAnchorGuid(bot); }
};

class CataPriorityAddValue : public CalculatedValue<ObjectGuid>
{
public:
    CataPriorityAddValue(PlayerbotAI* botAI) : CalculatedValue<ObjectGuid>(botAI, "cata priority add", 500) {}

protected:
    ObjectGuid Calculate() override { return CataDungeonBots::FindPriorityAddGuid(bot); }
};

class CataDragBossValue : public CalculatedValue<ObjectGuid>
{
public:
    CataDragBossValue(PlayerbotAI* botAI) : CalculatedValue<ObjectGuid>(botAI, "cata drag boss", 250) {}

protected:
    ObjectGuid Calculate() override { return CataDungeonBots::FindDragBossGuid(bot); }
};

class CataDungeonCommonValueContext : public NamedObjectContext<UntypedValue>
{
public:
    CataDungeonCommonValueContext()
    {
        creators["cata hazard"] = &CataDungeonCommonValueContext::hazard;
        creators["cata run out boss"] = &CataDungeonCommonValueContext::run_out_boss;
        creators["cata safe zone anchor"] = &CataDungeonCommonValueContext::safe_zone_anchor;
        creators["cata priority add"] = &CataDungeonCommonValueContext::priority_add;
        creators["cata drag boss"] = &CataDungeonCommonValueContext::drag_boss;
    }

private:
    static UntypedValue* hazard(PlayerbotAI* botAI) { return new CataHazardValue(botAI); }
    static UntypedValue* run_out_boss(PlayerbotAI* botAI) { return new CataRunOutBossValue(botAI); }
    static UntypedValue* safe_zone_anchor(PlayerbotAI* botAI) { return new CataSafeZoneAnchorValue(botAI); }
    static UntypedValue* priority_add(PlayerbotAI* botAI) { return new CataPriorityAddValue(botAI); }
    static UntypedValue* drag_boss(PlayerbotAI* botAI) { return new CataDragBossValue(botAI); }
};

#endif
