/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCPETWAITVALUE_H
#define PLAYERBOTS_DCPETWAITVALUE_H

#include "Value.h"

class Player;
class PlayerbotAI;

// A hunter or warlock without its pet first gets the pet back. Alone it stops for that at once, in a group it only waits
// with its next pull. The wait is short, and after one that did not help comes a long pause: a bot that can not get its
// pet back must never stand still.
class DCPetWait
{
public:
    // The bot is about to pull. True: not now, its pet is dead, not out, or put away because the bot rides.
    bool HoldPull(Player* bot);

    // True while the bot waits and the pet can come back at this moment. Then the bot stays where it is, on foot.
    bool IsStandingBy(Player* bot);

    // True if the bot has not enough mana to bring its pet back.
    static bool NeedsDrink(Player* bot);

private:
    bool Run(uint32 now);
    bool IsRunning(uint32 now);
    void End();
    bool IsGettingOff(Player* bot, uint32 now) const;

    uint32 _startMs = 0;  // 0: no wait
    uint32 _lastMs = 0;
    uint32 _gaveUpMs = 0;  // 0: never
    uint32 _getOffMs = 0;  // 0: never
};

class DCPetWaitValue : public ManualSetValue<DCPetWait&>
{
public:
    DCPetWaitValue(PlayerbotAI* botAI) : ManualSetValue<DCPetWait&>(botAI, _wait, "dc pet wait") {}

private:
    DCPetWait _wait;
};

#endif
