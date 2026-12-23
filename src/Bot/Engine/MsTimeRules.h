/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_MSTIMERULES_H
#define PLAYERBOTS_MSTIMERULES_H

#include <cstdint>

// getMSTime() is a uint32 of milliseconds since the server start and wraps after 49.7 days. A direct comparison
// such as `getMSTime() < until` can then hold for up to 49 days. For elapsed time use the core's getMSTimeDiff.
namespace BotMsTime
{
// True while the deadline `until` (a getMSTime() value, 0 for none) is ahead of `now`. Deadlines are at most a few
// minutes ahead, far below the 24.8 days that a signed difference can tell apart.
inline bool Before(uint32_t now, uint32_t until) { return until != 0 && int32_t(until - now) > 0; }
}  // namespace BotMsTime

#endif
