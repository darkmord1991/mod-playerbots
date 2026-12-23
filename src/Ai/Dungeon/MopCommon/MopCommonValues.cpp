/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonValueContext.h"

#include <cmath>

#include "Timer.h"

using namespace MopDungeonBots;

namespace
{
// A smaller change of the facing is no turn (radians).
constexpr float TURN_SEEN = 0.02f;
// A longer time without a look: this is the next cone of the caster.
constexpr uint32 LOOK_GAP_MS = 1000;
}  // namespace

int32 MopConeTurnValue::Calculate()
{
    Creature* caster = FindTurningCaster(bot);
    if (!caster)
    {
        _caster.Clear();
        _turn = 0;
        return 0;
    }

    uint32 const now = getMSTime();
    float const orientation = caster->GetOrientation();
    if (_caster == caster->GetGUID() && getMSTimeDiff(_lookTime, now) < LOOK_GAP_MS)
    {
        float gap = Position::NormalizeOrientation(orientation - _orientation);
        if (gap > float(M_PI))
            gap -= 2.0f * float(M_PI);

        // A big jump is a new target, not the sweep.
        if (std::abs(gap) > TURN_SEEN && std::abs(gap) < float(M_PI_2))
            _turn = gap > 0.0f ? 1 : -1;
    }
    else
        _turn = 0;

    _caster = caster->GetGUID();
    _orientation = orientation;
    _lookTime = now;
    return _turn;
}
