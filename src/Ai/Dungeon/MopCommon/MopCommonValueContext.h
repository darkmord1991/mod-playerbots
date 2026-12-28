/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_MOPCOMMONVALUECONTEXT_H
#define PLAYERBOTS_MOPCOMMONVALUECONTEXT_H

#include "Creature.h"
#include "MopCommonShared.h"
#include "NamedObjectContext.h"
#include "Player.h"
#include "Value.h"

// A unit found by one of the Find* functions of MopCommonShared, looked up again every checkInterval ms.
class MopGuidValue : public CalculatedValue<ObjectGuid>
{
public:
    using Finder = ObjectGuid (*)(Player*);

    MopGuidValue(PlayerbotAI* botAI, std::string const name, Finder finder, int32 checkInterval = 250)
        : CalculatedValue<ObjectGuid>(botAI, name, checkInterval), _finder(finder)
    {
    }

protected:
    ObjectGuid Calculate() override { return _finder(bot); }

private:
    Finder _finder;
};

// The side that a caster turns its cone to, read from two looks at it: 1 left, -1 right, 0 not known yet.
class MopConeTurnValue : public CalculatedValue<int32>
{
public:
    MopConeTurnValue(PlayerbotAI* botAI) : CalculatedValue<int32>(botAI, "mop cone turn", 100) {}

protected:
    int32 Calculate() override;

private:
    ObjectGuid _caster;
    float _orientation = 0.0f;
    uint32 _lookTime = 0;
    int32 _turn = 0;
};

class MopSpecialSpotValue : public CalculatedValue<MopDungeonBots::SpecialSpot>
{
public:
    MopSpecialSpotValue(PlayerbotAI* botAI)
        : CalculatedValue<MopDungeonBots::SpecialSpot>(botAI, "mop special spot", 250)
    {
    }

protected:
    MopDungeonBots::SpecialSpot Calculate() override
    {
        _last = MopDungeonBots::FindSpecialSpot(bot, _last);
        return _last;
    }

private:
    MopDungeonBots::SpecialSpot _last;
};

class MopDungeonCommonValueContext : public NamedObjectContext<UntypedValue>
{
public:
    MopDungeonCommonValueContext()
    {
        creators["mop hazard"] = &MopDungeonCommonValueContext::hazard;
        creators["mop run out caster"] = &MopDungeonCommonValueContext::run_out_caster;
        creators["mop cone caster"] = &MopDungeonCommonValueContext::cone_caster;
        creators["mop safe zone anchor"] = &MopDungeonCommonValueContext::safe_zone_anchor;
        creators["mop spread partner"] = &MopDungeonCommonValueContext::spread_partner;
        creators["mop cone turn"] = &MopDungeonCommonValueContext::cone_turn;
        creators["mop special spot"] = &MopDungeonCommonValueContext::special_spot;
        creators["mop loose partner"] = &MopDungeonCommonValueContext::loose_partner;
        creators["mop tank spot boss"] = &MopDungeonCommonValueContext::tank_spot_boss;
        creators["mop use object"] = &MopDungeonCommonValueContext::use_object;
        creators["mop priority add"] = &MopDungeonCommonValueContext::priority_add;
        creators["mop tank swap boss"] = &MopDungeonCommonValueContext::tank_swap_boss;
        creators["mop control add"] = &MopDungeonCommonValueContext::control_add;
        creators["mop hold fire"] = &MopDungeonCommonValueContext::hold_fire;
        creators["mop steer"] = &MopDungeonCommonValueContext::steer;
    }

private:
    static UntypedValue* hazard(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop hazard", &MopDungeonBots::FindHazardGuid);
    }
    static UntypedValue* run_out_caster(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop run out caster", &MopDungeonBots::FindRunOutGuid);
    }
    static UntypedValue* cone_caster(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop cone caster", &MopDungeonBots::FindConeGuid);
    }
    static UntypedValue* cone_turn(PlayerbotAI* botAI) { return new MopConeTurnValue(botAI); }
    static UntypedValue* special_spot(PlayerbotAI* botAI) { return new MopSpecialSpotValue(botAI); }
    static UntypedValue* safe_zone_anchor(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop safe zone anchor", &MopDungeonBots::FindSafeZoneAnchorGuid);
    }
    static UntypedValue* spread_partner(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop spread partner", &MopDungeonBots::FindSpreadPartnerGuid);
    }
    static UntypedValue* loose_partner(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop loose partner", &MopDungeonBots::FindLoosePartnerGuid, 500);
    }
    static UntypedValue* tank_spot_boss(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop tank spot boss", &MopDungeonBots::FindTankSpotBossGuid);
    }
    static UntypedValue* use_object(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop use object", &MopDungeonBots::FindUseGuid, 500);
    }
    static UntypedValue* priority_add(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop priority add", &MopDungeonBots::FindPriorityAddGuid, 500);
    }
    static UntypedValue* tank_swap_boss(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop tank swap boss", &MopDungeonBots::FindTankSwapBossGuid, 500);
    }
    static UntypedValue* control_add(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop control add", &MopDungeonBots::FindControlAddGuid, 500);
    }
    static UntypedValue* hold_fire(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop hold fire", &MopDungeonBots::FindHoldFireGuid, 100);
    }
    static UntypedValue* steer(PlayerbotAI* botAI)
    {
        return new MopGuidValue(botAI, "mop steer", &MopDungeonBots::FindSteerGuid, 500);
    }
};

#endif
