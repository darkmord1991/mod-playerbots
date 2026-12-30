/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_AIOBJECTCONTEXT_H
#define PLAYERBOTS_AIOBJECTCONTEXT_H

#include "Common.h"
#include "DynamicObject.h"
#include "NamedObjectContext.h"
#include "PlayerbotAIAware.h"
#include "Strategy.h"
#include "Trigger.h"
#include "Value.h"
#include <algorithm>
#include <array>
#include <sstream>
#include <string>

class PlayerbotAI;

typedef Strategy* (*StrategyCreator)(PlayerbotAI* botAI);
typedef Action* (*ActionCreator)(PlayerbotAI* botAI);
typedef Trigger* (*TriggerCreator)(PlayerbotAI* botAI);
typedef UntypedValue* (*ValueCreator)(PlayerbotAI* botAI);

class AiObjectContext : public PlayerbotAIAware
{
public:
    static BoolCalculatedValue* custom_glyphs(PlayerbotAI* botAI); // Added for cutom glyphs
    AiObjectContext(PlayerbotAI* botAI,
                    SharedNamedObjectContextList<Strategy>& sharedStrategyContext = sharedStrategyContexts,
                    SharedNamedObjectContextList<Action>& sharedActionContext = sharedActionContexts,
                    SharedNamedObjectContextList<Trigger>& sharedTriggerContext = sharedTriggerContexts,
                    SharedNamedObjectContextList<UntypedValue>& sharedValueContext = sharedValueContexts);
    virtual ~AiObjectContext() {}

    virtual Strategy* GetStrategy(std::string const name);
    virtual std::set<std::string> GetSiblingStrategy(std::string const name);
    // Names are taken as std::string_view and looked up in place: a literal name no longer builds a std::string on
    // every lookup (the bot value lookups were ~3% of map-thread time at 5,000 bots).
    virtual Trigger* GetTrigger(std::string_view name);
    virtual Action* GetAction(std::string_view name);
    virtual UntypedValue* GetUntypedValue(std::string_view name);

    template <class T>
    Value<T>* GetValue(std::string_view name)
    {
        UntypedValue* value = GetUntypedValue(name);
        return value ? value->AsValue<T>() : nullptr;
    }

    template <class T>
    Value<T>* GetValue(std::string_view name, std::string_view param)
    {
        constexpr std::string_view SEPARATOR = "::";
        size_t const size = name.size() + SEPARATOR.size() + param.size();

        // Almost every key fits here, so the lookup allocates nothing.
        std::array<char, 96> buffer;
        if (size <= buffer.size())
        {
            char* end = std::copy(name.begin(), name.end(), buffer.data());
            end = std::copy(SEPARATOR.begin(), SEPARATOR.end(), end);
            std::copy(param.begin(), param.end(), end);
            return GetValue<T>(std::string_view(buffer.data(), size));
        }

        std::string key;
        key.reserve(size);
        key.append(name).append(SEPARATOR).append(param);
        return GetValue<T>(std::string_view(key));
    }

    template <class T>
    Value<T>* GetValue(std::string_view name, int32 param)
    {
        std::string const number = std::to_string(param);
        return GetValue<T>(name, std::string_view(number));
    }

    std::set<std::string> GetValues();
    // Deletes the item values made for one item id, name or spell ("item usage::1234"). They calculate again on each
    // read, so they keep no data, but without this the bot keeps one object per item until logout. World thread only.
    uint32 ReleaseItemValues();
    // Drops cached values and what the actions remember of the old layer. World thread only.
    void HandleLayerChange();
    std::set<std::string> GetSupportedStrategies();
    std::set<std::string> GetSupportedActions();
    std::string const FormatValues();

    std::vector<std::string> Save();
    void Load(std::vector<std::string> data);

    std::vector<std::string> performanceStack;

    static void BuildAllSharedContexts();

    static void BuildSharedContexts();
    static void BuildSharedStrategyContexts(SharedNamedObjectContextList<Strategy>& strategyContexts);
    static void BuildSharedActionContexts(SharedNamedObjectContextList<Action>& actionContexts);
    static void BuildSharedTriggerContexts(SharedNamedObjectContextList<Trigger>& triggerContexts);
    static void BuildSharedValueContexts(SharedNamedObjectContextList<UntypedValue>& valueContexts);

protected:
    NamedObjectContextList<Strategy> strategyContexts;
    NamedObjectContextList<Action> actionContexts;
    NamedObjectContextList<Trigger> triggerContexts;
    NamedObjectContextList<UntypedValue> valueContexts;

private:
    static SharedNamedObjectContextList<Strategy> sharedStrategyContexts;
    static SharedNamedObjectContextList<Action> sharedActionContexts;
    static SharedNamedObjectContextList<Trigger> sharedTriggerContexts;
    static SharedNamedObjectContextList<UntypedValue> sharedValueContexts;
};

#endif
