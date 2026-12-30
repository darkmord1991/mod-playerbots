/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCBotStable.h"
#include "Config.h"
#include "DBCStores.h"
#include "DCSpawnEntries.h"
#include "ObjectMgr.h"
#include "PetDefines.h"
#include "Player.h"
#include "PlayerbotAIConfig.h"
#include "RandomPlayerbotMgr.h"
#include "Timer.h"
#include "World.h"
#include "WorldConfig.h"
#include <algorithm>
#include <map>
#include <unordered_set>

namespace
{
using BeastsByFamily = std::map<uint32, std::vector<CreatureTemplate const*>>;

constexpr uint8 HUNTER_PET_LEVEL = 10;

uint32 GetStabledPetCount()
{
    static uint32 const count = std::min<uint32>(
        sConfigMgr->GetOption<uint32>("Playerbots.DCPets.StabledPets", 3), MAX_PET_STABLES);
    return count;
}

// Only beasts that stand in the world. Some creature_template rows are leftovers of the developers or placeholders that
// have the tameable flag but no spawn - e.g. 5596 "Twain Test Prop", a wolf family beast with a dragon whelp model.
BeastsByFamily const& GetAllBeasts()
{
    static BeastsByFamily const beasts = []  // built once, at first use
    {
        std::unordered_set<uint32> spawned;
        for (auto const& [guid, data] : sObjectMgr->GetAllCreatureData())
            for (uint32 entry : DCCreatureSpawnEntries(data))
                spawned.insert(entry);

        BeastsByFamily result;
        for (uint32 entry : spawned)
            if (CreatureTemplate const* beast = sObjectMgr->GetCreatureTemplate(entry))
                if (beast->IsTameable(true))
                    result[beast->family].push_back(beast);

        return result;
    }();

    return beasts;
}

int32 GetTalentTree(uint32 family)
{
    CreatureFamilyEntry const* entry = sCreatureFamilyStore.LookupEntry(family);
    return entry ? entry->petTalentType : -1;
}

bool IsFamilyAllowed(Player* bot, uint32 family)
{
    // Wolf only, for higher dps
    if (sPlayerbotAIConfig.HunterWolfPet == 2 ||
        (sPlayerbotAIConfig.HunterWolfPet == 1 && bot->GetLevel() >= sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL)))
        return family == CREATURE_FAMILY_WOLF;

    std::vector<uint32> const& excluded = sPlayerbotAIConfig.ExcludedHunterPetFamilies;
    return std::find(excluded.begin(), excluded.end(), family) == excluded.end();
}

template <class FamilyCheck>
CreatureTemplate const* PickBeastOf(Player* bot, FamilyCheck const& isWanted)
{
    std::vector<std::vector<CreatureTemplate const*>> families;
    for (auto const& [family, beasts] : GetAllBeasts())
    {
        if (!isWanted(family) || !IsFamilyAllowed(bot, family))
            continue;

        std::vector<CreatureTemplate const*> fitting;
        for (CreatureTemplate const* beast : beasts)
            if (beast->minlevel <= bot->GetLevel() && beast->IsTameable(bot->CanTameExoticPets()))
                fitting.push_back(beast);

        if (!fitting.empty())
            families.push_back(std::move(fitting));
    }

    if (families.empty())
        return nullptr;

    std::vector<CreatureTemplate const*> const& beasts = families[urand(0, families.size() - 1)];
    return beasts[urand(0, beasts.size() - 1)];
}
}  // namespace

CreatureTemplate const* DCBotStable::PickBeast(Player* bot)
{
    return PickBeastOf(bot, [](uint32 /*family*/) { return true; });
}

void DCBotStable::ClearPetSlot(Player* bot)
{
    PetStable const* stable = bot->GetPetStable();
    if (!stable)
        return;

    if (!sRandomPlayerbotMgr.IsRandomBot(bot))
    {
        bot->StorePetInStable();
        return;
    }

    while (PetStable::PetInfo const* pet = stable->GetHunterPetOutsideStable())
        if (!bot->DeletePet(pet->PetNumber))
            return;
}

void DCBotStable::Fill(Player* bot)
{
    if (bot->getClass() != CLASS_HUNTER || bot->GetLevel() < HUNTER_PET_LEVEL || !sRandomPlayerbotMgr.IsRandomBot(bot))
        return;

    PetStable const* stable = bot->GetPetStable();
    PetStable::PetInfo const* active = stable ? stable->GetHunterPetOutsideStable() : nullptr;
    if (!active)
        return;

    std::vector<uint32> taken;
    auto const addFamily = [&taken](PetStable::PetInfo const& pet)
    {
        if (CreatureTemplate const* beast = sObjectMgr->GetCreatureTemplate(pet.CreatureId))
            taken.push_back(beast->family);
    };

    addFamily(*active);
    for (Optional<PetStable::PetInfo> const& pet : stable->StabledPets)
        if (pet)
            addFamily(*pet);

    if (taken.empty())
        return;

    int32 const activeTree = GetTalentTree(taken.front());
    for (uint32 count = stable->GetStabledPetCount(); count < GetStabledPetCount(); ++count)
    {
        CreatureTemplate const* beast = PickBeastOf(bot, [&taken, activeTree, count](uint32 family)
        {
            return std::find(taken.begin(), taken.end(), family) == taken.end() &&
                   (count || GetTalentTree(family) != activeTree);
        });
        if (!beast)
            return;

        PetStable::PetInfo pet;
        pet.CreatureId = beast->Entry;
        pet.Level = bot->GetLevel();
        if (!bot->AddPetToStable(std::move(pet)))
            return;

        taken.push_back(beast->family);
    }
}

bool DCBotStable::ChangePet(Player* bot)
{
    PetStable const* stable = bot->GetPetStable();
    if (!stable)
        return false;

    // A bot that left Beast Mastery can not control its exotic pets
    std::vector<uint32> pets;
    for (Optional<PetStable::PetInfo> const& pet : stable->StabledPets)
        if (pet)
            if (CreatureTemplate const* beast = sObjectMgr->GetCreatureTemplate(pet->CreatureId))
                if (beast->IsTameable(bot->CanTameExoticPets()))
                    pets.push_back(pet->PetNumber);

    return !pets.empty() &&
           bot->TakePetFromStable(pets[urand(0, pets.size() - 1)]) == PetStableResult::Ok;
}

uint32 DCBotStable::GetChangeInterval()
{
    static uint32 const interval = std::min<uint32>(
        sConfigMgr->GetOption<uint32>("Playerbots.DCPets.ChangeHours", 6), 24 * 7) * HOUR * IN_MILLISECONDS;
    return interval;
}
