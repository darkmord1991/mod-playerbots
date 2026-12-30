/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_NEWRPGINFO_H
#define PLAYERBOTS_NEWRPGINFO_H

#include <unordered_set>

#include "Define.h"
#include "ObjectGuid.h"
#include "ObjectMgr.h"
#include "QuestDef.h"
#include "Strategy.h"
#include "Timer.h"
#include "TravelMgr.h"

#include <array>
#include <string>
#include <unordered_map>
#include <vector>

using NewRpgStatusTransitionProb = std::vector<std::vector<int>>;

struct NewRpgInfo
{
    NewRpgInfo() : data(Idle{}) {}
    ~NewRpgInfo() = default;

    // RPG_GO_GRIND
    struct GoGrind
    {
        WorldPosition pos{};
    };
    // RPG_GO_CAMP
    struct GoCamp
    {
        WorldPosition pos{};
    };
    // RPG_WANDER_NPC
    struct WanderNpc
    {
        ObjectGuid npcOrGo{};
        uint32 lastReach{0};
    };
    // RPG_WANDER_RANDOM
    struct WanderRandom
    {
        WanderRandom() = default;
    };
    // RPG_DO_QUEST
    struct DoQuest
    {
        Quest const* quest{nullptr};
        uint32 questId{0};
        int32 objectiveIdx{0};
        WorldPosition pos{};
        uint32 lastReachPOI{0};
        // At the POI: when the bot last stepped around it, and how long it stands before the next step.
        uint32 poiWanderAt{0};
        uint32 poiWanderPause{0};
        // The quest is not in the log yet: pos is its quest giver, and the bot goes there to take it.
        bool pickUp{false};
        // The area trigger whose centre pos is, for an objective the trigger gives; 0 for any other point.
        uint32 triggerId{0};
        // Last time the bot reported standing in one of the quest's area triggers.
        uint32 triggerReportedAt{0};
        // At the point of an object or talk objective the bot looks for its next object or creature at most this often.
        static constexpr uint32 searchGap = 2 * IN_MILLISECONDS;

        // Object objectives (a click on a goober): the object the bot is walking to and since when, the last search
        // for one, one it could not reach, and the objectives (one bit each) whose objects gave it no credit.
        ObjectGuid questObject{};
        uint32 questObjectSince{0};
        uint32 questObjectApproachedAt{0};  // the last step towards it
        uint32 questObjectSearchedAt{0};
        ObjectGuid unreachableQuestObject{};
        uint8 questObjectNoCredit{0};
        // The last use, while its credit is awaited (a key item's spell credits when its cast ends): when, for which
        // objective, and that objective's count before it.
        uint32 questObjectUsedAt{0};
        uint32 questObjectAwaitedAt{0};  // the last look for the credit
        uint32 questObjectCastMs{0};     // the cast time of its spell, 0 for a plain use
        int32 questObjectUsedIdx{0};
        uint16 questObjectCountBefore{0};
        // Talk objectives (DCQuestTalk): the creature the bot is walking to and since when, the last search for one,
        // those it talked to or could not reach, and the objectives (one bit each) where talking gave no credit.
        ObjectGuid questTalker{};
        uint32 questTalkerSince{0};
        uint32 questTalkerApproachedAt{0};  // the last step towards it
        bool questTalkerIsPrey{false};      // it is dead, or the bot could fight it: an item is to be used on it first
        uint32 questTalkSearchedAt{0};
        bool questTalkTakesItem{false};  // the bot is at the point of an objective that asks for its item's use
        std::vector<ObjectGuid> questTalkedTo{};
        uint32 questTalkRestartedAt{0};  // when questTalkedTo was last emptied because nobody else was left
        uint8 questTalkFailures{0};
        uint16 questTalkNoCredit{0};
        // The last talk, while its credit is awaited: when, how long, for which objective, and its count before.
        uint32 questTalkedAt{0};
        uint32 questTalkWait{0};
        int32 questTalkIdx{0};
        uint16 questTalkCountBefore{0};

        // The bot is about to use an item on a creature it would else kill, or on a body it would else leave for the
        // next fight: it starts no fight until then, or until this long after its last step.
        bool IsSparingPrey() const
        {
            constexpr uint32 patience = 5 * IN_MILLISECONDS;
            uint32 const since = questTalkedAt ? questTalkedAt : questTalker.IsEmpty() ? 0 : questTalkerApproachedAt;
            return questTalkerIsPrey && since && GetMSTimeDiffToNow(since) < patience;
        }

        // The next look for a creature to use the item on goes before the next fight: among many enemies the bot would
        // else never come to it, and a body does not lie there for long. Not for ever, should the look not take place.
        bool IsPreySearchDue() const
        {
            constexpr uint32 limit = 60 * IN_MILLISECONDS;
            if (!questTalkTakesItem || !questTalker.IsEmpty())
                return false;

            uint32 const since = GetMSTimeDiffToNow(questTalkSearchedAt);
            return since >= searchGap && since < limit;
        }
    };
    // RPG_TRAVEL_FLIGHT
    struct TravelFlight
    {
        uint32 flightMasterEntry{0};
        WorldPosition flightMasterPos{};
        std::vector<uint32> path;
        bool inFlight{false};
    };
    // RPG_REST
    struct Rest
    {
        Rest() = default;
    };
    // RPG_OUTDOOR_PVP
    struct OutdoorPvP
    {
        ObjectGuid::LowType capturePointSpawnId{0};
    };
    // RPG_DO_GATHER
    struct DoGather
    {
        ObjectGuid::LowType nodeSpawnId{0};
        WorldPosition nodePos{};
        std::unordered_set<ObjectGuid::LowType> visited;
        uint32 lastReach{0};
        uint32 lastPassiveCheck{0};
        ObjectGuid::LowType lastSwitchedFrom{0};
    };
    struct Idle
    {
    };

    uint32 startT{0};  // start timestamp of the current status

    // A GO_GRIND or GO_CAMP destination search that found nothing, with where the bot stood when it ran.
    // While the bot stays there at the same level the search cannot succeed, so the status update skips
    // that status for a while instead of rescanning every destination on each status change.
    // flightSelectionFailure records a TRAVEL_FLIGHT whose flight master was missing at its spawn.
    struct SelectionFailure
    {
        uint32 failedAt{0};
        uint32 mapId{0};
        uint32 zoneId{0};
        uint8 level{0};
        float x{0.0f};
        float y{0.0f};
    };
    SelectionFailure grindSelectionFailure;
    SelectionFailure campSelectionFailure;
    SelectionFailure flightSelectionFailure;

    // MOVE_FAR
    float nearestMoveFarDis{FLT_MAX};
    uint32 stuckTs{0};
    uint32 stuckAttempts{0};
    // Where and when (getMSTime) the first of the stuckAttempts was: MoveFarTo's limit of tries.
    WorldPosition stuckFromPos;
    uint32 stuckFromMs{0};
    // The time the bot stood next to stuckFromPos with its goal close by, a gap between two calls as 5 s at most.
    uint32 stuckNearMs{0};
    // The time MoveFarTo waited for a lift on the way to moveFarPos, a gap between two calls as 5 s at most.
    uint32 liftWaitMs{0};
    // When MoveFarTo last ran (getMSTime): a long gap between two calls is no time stuck.
    uint32 moveFarLastMs{0};
    WorldPosition moveFarPos;
    // The polygon corridor (dtPolyRef) of MoveFarTo's last full search to moveFarPos, on this map and instance: the
    // next legs follow it without a new search.
    std::vector<uint64> moveFarCorridor;
    uint32 moveFarCorridorMapId{0};
    uint32 moveFarCorridorInstanceId{0};
    // Hash of the quest log at the last log-pressure scan.
    uint64 pressureLogKey{0};
    // END MOVE_FAR

    // QUEST GIVER
    ObjectGuid questGiver;  // giver the bot is walking to or talking with
    uint32 questGiverSince{0};
    uint32 questGiverLastTry{0};
    uint32 questLogOrganizedAt{0};  // last clean-up of a full quest log, see NewRpgBaseAction::OrganizeQuestLog
    GuidSet ignoredQuestGivers;  // skipped until the next IDLE
    std::unordered_set<uint32> failedTurnIns;  // finished quests nobody took in, see NewRpgBaseAction::IsQuestGivenUp
    // END QUEST GIVER

    using RpgData = std::variant<
        Idle,
        GoGrind,
        GoCamp,
        WanderNpc,
        WanderRandom,
        DoQuest,
        Rest,
        TravelFlight,
        OutdoorPvP,
        DoGather
    >;
    RpgData data;

    NewRpgStatus GetStatus();
    static char const* StatusName(NewRpgStatus status);
    static NewRpgStatus StatusFromString(std::string const& name);
    bool HasStatusPersisted(uint32 maxDuration) { return GetMSTimeDiffToNow(startT) > maxDuration; }
    void ChangeToGoGrind(WorldPosition pos);
    void ChangeToGoCamp(WorldPosition pos);
    void ChangeToWanderNpc();
    void ChangeToWanderRandom();
    void ChangeToDoQuest(uint32 questId, Quest const* quest);
    void ChangeToPickUpQuest(uint32 questId, Quest const* quest, WorldPosition giverPos);
    void ChangeToTravelFlight(uint32 flightMasterEntry, WorldPosition flightMasterPos, std::vector<uint32> path);
    void ChangeToOutdoorPvp(ObjectGuid::LowType capturePointSpawnId = 0);
    void ChangeToDoGather();
    void ChangeToRest();
    void ChangeToIdle();
    bool CanChangeTo(NewRpgStatus status);
    void Reset();
    // The bot changed the layer: its status and places stay, creatures and objects of the old layer go.
    void ForgetMapObjects();
    void SetMoveFarTo(WorldPosition pos);
    std::string ToString();
};

enum class QuestDropReason : uint8
{
    Trivial,
    NotWorth,
    NotCapable,
    Failed,
    LogFull,
    Count
};

enum class QuestAbandonReason : uint8
{
    NoProgress,
    CannotTurnIn,
    Count
};

// DarkChaos: the bot holds the quest but cannot work on it. Counted once per bot and quest, and kept apart from
// the abandon counts so the totals keep meaning what upstream reports.
enum class QuestStuckReason : uint8
{
    NoPoi,         // no POI or spawn to go to for an unfinished objective
    NoTurnInPoi,   // finished, but no POI or spawn of the turn-in on this map
    GiverTimeout,  // stood at the giver and was never offered the quest
    Count
};

inline char const* QuestStuckReasonName(QuestStuckReason reason)
{
    switch (reason)
    {
        case QuestStuckReason::NoPoi:
            return "no_poi";
        case QuestStuckReason::NoTurnInPoi:
            return "no_turn_in_poi";
        case QuestStuckReason::GiverTimeout:
            return "giver_timeout";
        default:
            return "unknown";
    }
}

inline char const* QuestDropReasonName(QuestDropReason reason)
{
    switch (reason)
    {
        case QuestDropReason::Trivial:
            return "trivial";
        case QuestDropReason::NotWorth:
            return "not_worth";
        case QuestDropReason::NotCapable:
            return "not_capable";
        case QuestDropReason::Failed:
            return "failed";
        case QuestDropReason::LogFull:
            return "log_full";
        default:
            return "unknown";
    }
}

inline char const* QuestAbandonReasonName(QuestAbandonReason reason)
{
    switch (reason)
    {
        case QuestAbandonReason::NoProgress:
            return "no_progress";
        case QuestAbandonReason::CannotTurnIn:
            return "cannot_turn_in";
        default:
            return "unknown";
    }
}

struct QuestCounters
{
    uint32 accepted{0};
    uint32 completed{0};
    uint32 rewarded{0};
    std::array<uint32, static_cast<size_t>(QuestDropReason::Count)> dropped{};
    std::array<uint32, static_cast<size_t>(QuestAbandonReason::Count)> abandoned{};
    std::array<uint32, static_cast<size_t>(QuestStuckReason::Count)> stuck{};
};

struct NewRpgStatistic
{
    uint32 questAccepted{0};
    uint32 questCompleted{0};
    uint32 questAbandoned{0};
    uint32 questRewarded{0};
    uint32 questDropped{0};
    // Filled only while CollectDetailedQuestStats is enabled.
    std::unordered_map<uint32, QuestCounters> byQuest;

    NewRpgStatistic& operator+=(NewRpgStatistic const& other)
    {
        questAccepted += other.questAccepted;
        questCompleted += other.questCompleted;
        questAbandoned += other.questAbandoned;
        questRewarded += other.questRewarded;
        questDropped += other.questDropped;

        for (auto const& [questId, counters] : other.byQuest)
        {
            QuestCounters& target = byQuest[questId];
            target.accepted += counters.accepted;
            target.completed += counters.completed;
            target.rewarded += counters.rewarded;
            for (size_t i = 0; i < target.dropped.size(); ++i)
                target.dropped[i] += counters.dropped[i];
            for (size_t i = 0; i < target.abandoned.size(); ++i)
                target.abandoned[i] += counters.abandoned[i];
            for (size_t i = 0; i < target.stuck.size(); ++i)
                target.stuck[i] += counters.stuck[i];
        }
        return *this;
    }
};

#endif
