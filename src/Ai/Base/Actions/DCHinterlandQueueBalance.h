/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCHINTERLANDQUEUEBALANCE_H
#define PLAYERBOTS_DCHINTERLANDQUEUEBALANCE_H

#include <array>
#include <atomic>
#include <string>

#include "Common.h"
#include "SharedDefines.h"
#include "Timer.h"

// DarkChaos: Hinterland BG teams get mirrored class counts. A bot queues only while its team fields no more of its
// class than the other team, so the side with more death knights in its bot pool no longer stacks them.
namespace DCHinterlandQueue
{
    using ClassCounts = std::array<std::array<uint32, MAX_CLASSES>, PVP_TEAMS_COUNT>;

    // A short team that gained nobody for this long drops the class rule, so a pool lacking the classes the
    // other side fields still fills up.
    constexpr uint32 STALL_RELAX_MS = 60 * IN_MILLISECONDS;

    // Joining keeps the team's count of the class at most one above the other team's.
    inline bool ClassFits(uint32 ownCount, uint32 otherCount, uint32 joining)
    {
        return ownCount + joining <= otherCount + 1;
    }

    inline bool ValidSlot(TeamId team, uint8 playerClass)
    {
        return team < PVP_TEAMS_COUNT && playerClass < MAX_CLASSES;
    }

    // "WAR 4/4 PAL 3/2 ..." as Alliance/Horde; empty when nobody is counted.
    inline std::string Describe(ClassCounts const& counts)
    {
        static constexpr std::array<char const*, MAX_CLASSES> names = {
            "", "WAR", "PAL", "HUN", "ROG", "PRI", "DK", "SHA", "MAG", "WLK", "", "DRU"};
        std::string out;
        for (uint8 playerClass = 0; playerClass < MAX_CLASSES; ++playerClass)
        {
            uint32 const alliance = counts[TEAM_ALLIANCE][playerClass];
            uint32 const horde = counts[TEAM_HORDE][playerClass];
            if (!alliance && !horde)
                continue;

            if (!out.empty())
                out += ' ';
            if (*names[playerClass])
                out += names[playerClass];
            else
                out += std::to_string(playerClass);

            out += ' ' + std::to_string(alliance) + '/' + std::to_string(horde);
        }
        return out;
    }

    // Bots and players queued for or inside HLBG, per team and class. CheckBgQueue (world thread) replaces the
    // counts with its recount; JoinQueue (map threads) adds each joiner in between. Atomic for that reason.
    class Balance
    {
    public:
        static Balance& Instance()
        {
            static Balance instance;
            return instance;
        }

        void Store(ClassCounts const& counts)
        {
            for (uint8 team = 0; team < PVP_TEAMS_COUNT; ++team)
                for (uint8 playerClass = 0; playerClass < MAX_CLASSES; ++playerClass)
                    _counts[team][playerClass].store(counts[team][playerClass], std::memory_order_relaxed);
        }

        void Add(TeamId team, uint8 playerClass, uint32 count)
        {
            if (ValidSlot(team, playerClass))
                _counts[team][playerClass].fetch_add(count, std::memory_order_relaxed);
        }

        uint32 Count(TeamId team, uint8 playerClass) const
        {
            return ValidSlot(team, playerClass) ? _counts[team][playerClass].load(std::memory_order_relaxed) : 0;
        }

        // True once teamTotal has stayed short and unchanged for STALL_RELAX_MS.
        bool Relaxed(TeamId team, uint32 teamTotal, bool teamShort)
        {
            if (team >= PVP_TEAMS_COUNT)
                return true;

            if (!teamShort)
            {
                _stuckSinceMs[team].store(0, std::memory_order_relaxed);
                return false;
            }

            uint32 const now = getMSTime() | 1;  // 0 means "not stuck"
            uint32 const since = _stuckSinceMs[team].load(std::memory_order_relaxed);
            if (_lastTotal[team].exchange(teamTotal, std::memory_order_relaxed) != teamTotal || !since)
            {
                _stuckSinceMs[team].store(now, std::memory_order_relaxed);
                return false;
            }

            return getMSTimeDiff(since, now) >= STALL_RELAX_MS;
        }

    private:
        std::array<std::array<std::atomic<uint32>, MAX_CLASSES>, PVP_TEAMS_COUNT> _counts{};
        std::array<std::atomic<uint32>, PVP_TEAMS_COUNT> _lastTotal{};
        std::array<std::atomic<uint32>, PVP_TEAMS_COUNT> _stuckSinceMs{};
    };
}

#endif
