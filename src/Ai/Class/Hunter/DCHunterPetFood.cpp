/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCHunterPetFood.h"
#include "Event.h"
#include "ObjectMgr.h"
#include "Pet.h"
#include "PetIdentity.h"
#include "PetRolls.h"
#include "Player.h"
#include "ScriptMgr.h"

namespace
{
// One item of each kind of food, by item_template.FoodType - 1
constexpr uint32 FOOD_ITEMS[DarkChaos::PetRolls::FOOD_TYPES] = {
    117,   // Tough Jerky (meat)
    787,   // Slitherskin Mackerel (fish)
    2070,  // Darnassian Bleu (cheese)
    4540,  // Tough Hunk of Bread (bread)
    4604,  // Forest Mushroom Cap (fungus)
    4536   // Shiny Red Apple (fruit)
};

// What the pet likes best. A pet without a favourite gets the first kind that it eats.
ItemTemplate const* GetFoodFor(Pet const* pet)
{
    DarkChaos::PetTraits const* traits = DarkChaos::GetPetTraits(pet);
    uint8 const favourite = traits ? traits->FavouriteFood : 0;
    if (favourite && favourite <= DarkChaos::PetRolls::FOOD_TYPES)
        return sObjectMgr->GetItemTemplate(FOOD_ITEMS[favourite - 1]);

    for (uint32 item : FOOD_ITEMS)
        if (ItemTemplate const* food = sObjectMgr->GetItemTemplate(item))
            if (pet->HaveInDiet(food))
                return food;

    return nullptr;
}

// The food for a pet that is hungry, nullptr if it is not. The server decides that: never in arenas, for example.
// The character of a player keeps its pet's bonus after the bot logs out, so it has to use real food.
ItemTemplate const* GetMeal(Player* bot)
{
    if (DarkChaos::HasStoredPets(bot))
        return nullptr;

    Pet* pet = bot->GetPet();
    if (!pet || pet->getPetType() != HUNTER_PET || !pet->IsAlive() || pet->isBeingLoaded() || pet->IsInCombat())
        return nullptr;

    ItemTemplate const* food = GetFoodFor(pet);
    return food && sScriptMgr->CanFeedPet(bot, pet, food) ? food : nullptr;
}
}  // namespace

bool DCHunterPetNotFedTrigger::IsActive() { return !bot->IsMounted() && GetMeal(bot); }

bool DCHunterFeedPetAction::Execute(Event /*event*/)
{
    ItemTemplate const* food = GetMeal(bot);
    if (!food)
        return false;

    sScriptMgr->OnPetFed(bot, bot->GetPet(), food);
    return true;
}
