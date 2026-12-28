/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCPETMONITOR_H
#define PLAYERBOTS_DCPETMONITOR_H

#include "Define.h"
#include "PetState.h"
#include "SharedDefines.h"
#include <array>

class ChatHandler;
class Player;
class PlayerbotAI;

// How bots get their pet back, and where the pets of all bots are. Shown in the status report and by `.playerbots pet`.
namespace DCPetMonitor
{
    enum class Restore : uint8
    {
        Call,
        Revive,
        Summon,
        Max
    };

    // Called on the map thread of the bot.
    void NoteStarted(Player* bot, Restore kind, uint32 spellId);
    void NoteRefused(Player* bot, Restore kind, uint32 spellId);

    // A bot without its pet waits before a pull (DCPetWait).
    enum class Wait : uint8
    {
        Started,
        PetBack,
        GaveUp,
        Max
    };

    void NoteWait(Wait what);

    // One status report. The world thread makes it while no map runs.
    class Report
    {
    public:
        void Add(Player* bot);
        void Print() const;

    private:
        static constexpr uint8 STATE_COUNT = uint8(DarkChaos::PetState::NoWay) + 1;

        std::array<std::array<uint32, STATE_COUNT>, MAX_CLASSES> _states{};
    };

    // `.playerbots pet <bot>`
    void Describe(ChatHandler* handler, PlayerbotAI* botAI);
}

#endif
