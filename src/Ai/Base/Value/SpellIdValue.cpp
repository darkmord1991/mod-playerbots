/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "SpellIdValue.h"
#include "ChatHelper.h"
#include "Playerbots.h"
#include "Vehicle.h"

#include <unordered_map>
#include <vector>

namespace
{
// A name can match a rank chain and unrelated chainless spells. Always prefer the chained spell.
bool IsBetterRank(SpellInfo const* candidate, SpellInfo const* best)
{
    if (candidate->IsRanked() != best->IsRanked())
        return candidate->IsRanked();

    return candidate->GetRank() > best->GetRank();
}

// The name lower-cased the way wcharToLower does it (only A-Z change in ASCII), or false for a name with a byte
// outside ASCII.
bool LowerAsciiName(char const* name, std::string& lower)
{
    lower.clear();
    for (; *name; ++name)
    {
        unsigned char const c = static_cast<unsigned char>(*name);
        if (c >= 0x80)
            return false;

        lower.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c));
    }

    return true;
}

// The lower-cased query as a key of the index below, or false if it has a character outside ASCII (no name can
// match it then).
bool AsciiKey(std::wstring const& lowerQuery, std::string& key)
{
    key.clear();
    for (wchar_t const c : lowerQuery)
    {
        if (static_cast<uint32>(c) >= 0x80)
            return false;

        key.push_back(static_cast<char>(c));
    }

    return true;
}

using SpellIdsByName = std::unordered_map<std::string, std::vector<uint32>>;

// Every spell under its lower-cased enUS name, ids ascending. The name test in Calculate (as many bytes as the query
// has characters, and the lower-cased name contains the query) passes only a name that is all ASCII and equal to the
// lower-cased query: UTF-8 has as many bytes as UTF-16 units only in ASCII, and wcharToLower changes only A-Z there.
// So the ids under the query are exactly the spells the test can pass, and a bot checks those instead of walking
// every spell it knows. The spell store is filled once at startup and does not change after.
SpellIdsByName const& GetSpellIdsByName()
{
    static SpellIdsByName const index = []
    {
        SpellIdsByName byName;
        std::string lower;
        for (uint32 spellId = 0; spellId < sSpellMgr->GetSpellInfoStoreSize(); ++spellId)
        {
            SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId);
            if (spellInfo && LowerAsciiName(spellInfo->SpellName[LOCALE_enUS], lower))
                byName[lower].push_back(spellId);
        }

        return byName;
    }();

    return index;
}
}

SpellIdValue::SpellIdValue(PlayerbotAI* botAI) : CalculatedValue<uint32>(botAI, "spell id", 20 * IN_MILLISECONDS) {}

VehicleSpellIdValue::VehicleSpellIdValue(PlayerbotAI* botAI) : CalculatedValue<uint32>(botAI, "vehicle spell id") {}

uint32 SpellIdValue::Calculate()
{
    std::string namepart = qualifier;
    ItemIds itemIds = ChatHelper::parseItems(namepart);

    PlayerbotChatHandler handler(bot);
    uint32 extractedSpellId = handler.extractSpellId(namepart);
    if (extractedSpellId)
        if (SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(extractedSpellId))
            namepart = spellInfo->SpellName[0];

    std::wstring wnamepart;
    if (!Utf8toWStr(namepart, wnamepart))
        return 0;

    wstrToLower(wnamepart);
    char firstSymbol = tolower(namepart[0]);
    size_t spellLength = wnamepart.length();

    LocaleConstant loc = LOCALE_enUS;

    // The spells the name test below can pass at all (GetSpellIdsByName); none if the query is not ASCII.
    static std::vector<uint32> const noSpells;
    std::vector<uint32> const* namedSpells = &noSpells;
    std::string key;
    if (AsciiKey(wnamepart, key))
    {
        SpellIdsByName const& spellIdsByName = GetSpellIdsByName();
        auto const found = spellIdsByName.find(key);
        if (found != spellIdsByName.end())
            namedSpells = &found->second;
    }

    std::set<uint32> spellIds;
    if (itemIds.empty())
    {
        // Without item links only the name test can pass a spell: look up the spells of that name in the bot's spell
        // map instead of walking all of it. The checks are the walk's, in its order; the name already matches.
        PlayerSpellMap const& spellMap = bot->GetSpellMap();
        for (uint32 spellId : *namedSpells)
        {
            auto const itr = spellMap.find(spellId);
            if (itr == spellMap.end())
                continue;

            if (itr->second->State == PLAYERSPELL_REMOVED || !itr->second->Active)
                continue;

            SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId);
            if (!spellInfo || spellInfo->IsPassive())
                continue;

            if (spellInfo->Effects[0].Effect == SPELL_EFFECT_LEARN_SPELL)
                continue;

            if (tolower(spellInfo->SpellName[loc][0]) != firstSymbol)
                continue;

            spellIds.insert(spellId);
        }
    }
    else
    {
        for (PlayerSpellMap::iterator itr = bot->GetSpellMap().begin(); itr != bot->GetSpellMap().end(); ++itr)
        {
            uint32 spellId = itr->first;

            if (itr->second->State == PLAYERSPELL_REMOVED || !itr->second->Active)
                continue;

            SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId);
            if (!spellInfo || spellInfo->IsPassive())
                continue;

            if (spellInfo->Effects[0].Effect == SPELL_EFFECT_LEARN_SPELL)
                continue;

            bool useByItem = false;
            for (uint8 i = 0; i < 3; ++i)
            {
                if (spellInfo->Effects[i].Effect == SPELL_EFFECT_CREATE_ITEM &&
                    itemIds.find(spellInfo->Effects[i].ItemType) != itemIds.end())
                {
                    useByItem = true;
                    break;
                }
            }

            char const* spellName = spellInfo->SpellName[loc];
            if (!useByItem && (tolower(spellName[0]) != firstSymbol || strlen(spellName) != spellLength ||
                               !Utf8FitTo(spellName, wnamepart)))
                continue;

            spellIds.insert(spellId);
        }
    }

    // The pet's spells are matched by name only, so the same lookup covers them.
    Pet* pet = bot->GetPet();
    if (spellIds.empty() && pet)
    {
        for (uint32 spellId : *namedSpells)
        {
            auto const itr = pet->m_spells.find(spellId);
            if (itr == pet->m_spells.end())
                continue;

            if (itr->second.state == PETSPELL_REMOVED)
                continue;

            SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId);
            if (!spellInfo)
                continue;

            if (spellInfo->Effects[0].Effect == SPELL_EFFECT_LEARN_SPELL)
                continue;

            if (tolower(spellInfo->SpellName[loc][0]) != firstSymbol)
                continue;

            spellIds.insert(spellId);
        }
    }

    SpellInfo const* best = nullptr;
    for (uint32 spellId : spellIds)
    {
        SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId);
        if (spellInfo && (!best || IsBetterRank(spellInfo, best)))
            best = spellInfo;
    }

    return best ? best->Id : 0;
}

uint32 VehicleSpellIdValue::Calculate()
{
    Vehicle* vehicle = bot->GetVehicle();
    if (!vehicle)
        return 0;

    // do not allow if no spells
    VehicleSeatEntry const* seat = vehicle->GetSeatForPassenger(bot);
    if (!seat || !(seat->m_flags & VEHICLE_SEAT_FLAG_CAN_CAST))
        return 0;

    Unit* vehicleBase = vehicle->GetBase();
    if (!vehicleBase->IsAlive())
        return 0;

    std::string namepart = qualifier;

    PlayerbotChatHandler handler(bot);
    uint32 extractedSpellId = handler.extractSpellId(namepart);
    if (extractedSpellId)
        if (SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(extractedSpellId))
            namepart = spellInfo->SpellName[0];

    std::wstring wnamepart;
    if (!Utf8toWStr(namepart, wnamepart))
        return 0;

    wstrToLower(wnamepart);
    char firstSymbol = tolower(namepart[0]);
    size_t spellLength = wnamepart.length();

    const int loc = LocaleConstant::LOCALE_enUS;

    Creature* creature = vehicleBase->ToCreature();
    for (uint32 x = 0; x < MAX_CREATURE_SPELLS; ++x)
    {
        uint32 spellId = creature->m_spells[x];
        if (spellId == 2)
            continue;

        SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId);
        if (!spellInfo || spellInfo->IsPassive())
            continue;

        char const* spellName = spellInfo->SpellName[loc];
        if (tolower(spellName[0]) != firstSymbol || strlen(spellName) != spellLength ||
            !Utf8FitTo(spellName, wnamepart))
            continue;

        return spellId;
    }

    return 0;
}
