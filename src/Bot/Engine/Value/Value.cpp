/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "Value.h"
#include "ObjectAccessor.h"
#include "PerfMonitor.h"
#include "Playerbots.h"
#include "Timer.h"

namespace
{
    // Unit values keep the GUID and find the unit again at every read: a stored pointer outlives a despawned creature
    // or a player who logged out, and reading it (even IsInWorld) crashed the server. Players are found anywhere, as a
    // group leader or master can be on another map. Ported from SquidBots (Zyth45/mod-playerbots 5768f458).
    Unit* FindValueUnit(PlayerbotAI* botAI, ObjectGuid guid)
    {
        if (!guid)
            return nullptr;

        if (guid.IsPlayer())
            return ObjectAccessor::FindPlayer(guid);

        return botAI->GetUnit(guid);
    }
}

UnitCalculatedValue::UnitCalculatedValue(PlayerbotAI* botAI, std::string const name, int32 checkInterval)
    : CalculatedValue<Unit*>(botAI, name, checkInterval)
{
}

std::string const UnitCalculatedValue::Format()
{
    Unit* unit = Calculate();
    return unit ? unit->GetName() : "<none>";
}

std::string const UnitManualSetValue::Format()
{
    Unit* unit = Get();
    return unit ? unit->GetName() : "<none>";
}

std::string const Uint8CalculatedValue::Format()
{
    std::ostringstream out;
    out << Calculate();
    return out.str();
}

std::string const Uint32CalculatedValue::Format()
{
    std::ostringstream out;
    out << Calculate();
    return out.str();
}

std::string const FloatCalculatedValue::Format()
{
    std::ostringstream out;
    out << Calculate();
    return out.str();
}

CDPairCalculatedValue::CDPairCalculatedValue(PlayerbotAI* botAI, std::string const name, int32 checkInterval)
    : CalculatedValue<CreatureData const*>(botAI, name, checkInterval)
{
    // lastCheckTime = getMSTime() - checkInterval / 2;
}

std::string const CDPairCalculatedValue::Format()
{
    CreatureData const* creatureData = Calculate();
    if (creatureData)
    {
        CreatureTemplate const* bmTemplate = sObjectMgr->GetCreatureTemplate(creatureData->id);
        return bmTemplate ? bmTemplate->Name : "<none>";
    }

    return "<none>";
}

CDPairListCalculatedValue::CDPairListCalculatedValue(PlayerbotAI* botAI, std::string const name, int32 checkInterval)
    : CalculatedValue<std::vector<CreatureData const*>>(botAI, name, checkInterval)
{
    // lastCheckTime = time(nullptr) - checkInterval / 2;
}

std::string const CDPairListCalculatedValue::Format()
{
    std::ostringstream out;
    out << "{";
    std::vector<CreatureData const*> cdPairs = Calculate();
    for (CreatureData const* cdPair : cdPairs)
    {
        out << cdPair->id << ",";
    }

    out << "}";
    return out.str();
}

ObjectGuidCalculatedValue::ObjectGuidCalculatedValue(PlayerbotAI* botAI, std::string const name, int32 checkInterval)
    : CalculatedValue<ObjectGuid>(botAI, name, checkInterval)
{
    // lastCheckTime = time(nullptr) - checkInterval / 2;
}

std::string const ObjectGuidCalculatedValue::Format()
{
    ObjectGuid guid = Calculate();
    return guid ? std::to_string(guid.GetRawValue()) : "<none>";
}

ObjectGuidListCalculatedValue::ObjectGuidListCalculatedValue(PlayerbotAI* botAI, std::string const name,
                                                             int32 checkInterval)
    : CalculatedValue<GuidVector>(botAI, name, checkInterval)
{
}

std::string const ObjectGuidListCalculatedValue::Format()
{
    std::ostringstream out;
    out << "{";

    GuidVector guids = Calculate();
    for (GuidVector::iterator i = guids.begin(); i != guids.end(); ++i)
    {
        ObjectGuid guid = *i;
        out << guid.GetRawValue() << ",";
    }
    out << "}";

    return out.str();
}

Unit* UnitCalculatedValue::Get()
{
    // start() takes the name by value: copying it costs even while the monitor is off.
    bool const perfMon = PerfMonitor::IsEnabled();
    if (checkInterval < 2)
    {
        PerfMonitorOperation* pmo = perfMon ? sPerfMonitor.start(PERF_MON_VALUE, this->getName(),
                                                                 this->context ? &this->context->performanceStack
                                                                               : nullptr)
                                            : nullptr;
        value = Calculate();
        if (pmo)
            pmo->finish();
    }
    else
    {
        // getMSTime() wraps every ~49.7 days: keep uint32 so the compare wraps with it.
        uint32 const now = BotUpdateClock::NowMs();
        if (!lastCheckTime || now - lastCheckTime >= checkInterval)
        {
            lastCheckTime = now;
            PerfMonitorOperation* pmo = perfMon ? sPerfMonitor.start(PERF_MON_VALUE, this->getName(),
                                                                     this->context ? &this->context->performanceStack
                                                                                   : nullptr)
                                                : nullptr;
            value = Calculate();
            if (pmo)
                pmo->finish();
            _guid = value ? value->GetGUID() : ObjectGuid::Empty;
        }
        else
            value = FindValueUnit(botAI, _guid);
    }
    // Prevent crashing by InWorld check
    if (value && value->IsInWorld())
        return value;
    return nullptr;
}

void UnitCalculatedValue::Set(Unit* val)
{
    value = val;
    _guid = val ? val->GetGUID() : ObjectGuid::Empty;
}

Unit* UnitCalculatedValue::LazyGet()
{
    if (!lastCheckTime)
        return Get();

    return value = FindValueUnit(botAI, _guid);
}

Unit*& UnitCalculatedValue::RefGet()
{
    Get();
    return value;
}

Unit* UnitManualSetValue::Get()
{
    value = FindValueUnit(botAI, _guid);
    if (value && value->IsInWorld())
        return value;
    return nullptr;
}

void UnitManualSetValue::Set(Unit* val)
{
    value = val;
    _guid = val ? val->GetGUID() : ObjectGuid::Empty;
}

void UnitManualSetValue::Reset()
{
    ManualSetValue<Unit*>::Reset();
    _guid = defaultValue ? defaultValue->GetGUID() : ObjectGuid::Empty;
}

std::string const DisperseDistanceValue::Save() { return std::to_string(value); }

bool DisperseDistanceValue::Load(std::string const text)
{
    value = atof(text.c_str());
    return true;
}
