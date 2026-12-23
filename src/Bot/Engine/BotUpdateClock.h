/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_BOTUPDATECLOCK_H
#define PLAYERBOTS_BOTUPDATECLOCK_H

#include "Define.h"
#include "Timer.h"

// The clock read once at the start of a bot's update, for the cached values it looks up during it: their check
// intervals (100 ms and up) do not need a fresher time. Outside an update NowMs() reads the clock.
class BotUpdateClock
{
public:
    static uint32 NowMs() { return _depth ? _nowMs : getMSTime(); }

    class Scope
    {
    public:
        Scope() : _savedNowMs(_nowMs)
        {
            _nowMs = getMSTime();
            ++_depth;
        }

        ~Scope()
        {
            --_depth;
            _nowMs = _savedNowMs;
        }

        Scope(Scope const&) = delete;
        Scope& operator=(Scope const&) = delete;

    private:
        uint32 _savedNowMs;
    };

private:
    static constinit inline thread_local uint32 _nowMs = 0;
    static constinit inline thread_local uint32 _depth = 0;
};

#endif
