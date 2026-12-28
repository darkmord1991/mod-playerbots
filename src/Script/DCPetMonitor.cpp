/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCPetMonitor.h"
#include "Chat.h"
#include "ChatHelper.h"
#include "DataMap.h"
#include "Log.h"
#include "Pet.h"
#include "PetCounters.h"
#include "PetIdentity.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "ScriptMgr.h"
#include "SmartEnum.h"
#include "Spell.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Timer.h"
#include <algorithm>
#include <atomic>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using DCPetMonitor::Restore;
    using DCPetMonitor::Wait;
    using DarkChaos::PetCounter;
    using DarkChaos::PetCounters;
    using DarkChaos::PetState;

    // Short, so a lookup does not allocate.
    std::string const RESTORE_NOTE_KEY = "DCPetRestore";

    // A bot without its pet tries again at once. A second try inside this time shows that the first one failed.
    constexpr uint32 RESTORE_TIME_MS = 20 * IN_MILLISECONDS;

    // The AI can ask many times each second. The same refusal of a bot counts once in this time.
    constexpr uint32 REFUSAL_REPEAT_MS = 10 * IN_MILLISECONDS;

    enum class Outcome : uint8
    {
        Started,
        Worked,
        Failed,     // started, but no pet came
        Mounted,
        Moving,
        Cooldown,
        NoMana,
        Other,
        Max
    };

    struct RestoreNote : public DataMap::Base
    {
        uint32 spellId = 0;
        uint32 noteMs = 0;
        uint32 startMs = 0;
        Restore kind = Restore::Call;
        Outcome outcome = Outcome::Other;
        bool pending = false;       // started, the result is not known
    };

    // The map threads of the bots count, the status report reads.
    std::array<std::array<std::atomic<uint32>, uint8(Outcome::Max)>, uint8(Restore::Max)> outcomeCounts{};
    std::array<std::atomic<uint32>, uint8(Wait::Max)> waitCounts{};

    void Count(Restore kind, Outcome outcome)
    {
        outcomeCounts[uint8(kind)][uint8(outcome)].fetch_add(1, std::memory_order_relaxed);
    }

    char const* GetKindName(Restore kind)
    {
        switch (kind)
        {
            case Restore::Call:
                return "call";
            case Restore::Revive:
                return "revive";
            default:
                return "summon";
        }
    }

    char const* GetOutcomeName(Outcome outcome)
    {
        switch (outcome)
        {
            case Outcome::Started:
                return "started";
            case Outcome::Worked:
                return "worked";
            case Outcome::Failed:
                return "started, but no pet came";
            case Outcome::Mounted:
                return "refused, mounted";
            case Outcome::Moving:
                return "refused, moving";
            case Outcome::Cooldown:
                return "refused, on cooldown";
            case Outcome::NoMana:
                return "refused, not enough mana";
            default:
                return "refused, other reason";
        }
    }

    // Only a Master of Ghouls has a permanent ghoul. The ghoul of other death knights is a guardian for one minute.
    bool HasOwnPet(Player const* bot)
    {
        constexpr uint32 SPELL_MASTER_OF_GHOULS = 52143;
        return bot->getClass() != CLASS_DEATH_KNIGHT || bot->HasAura(SPELL_MASTER_OF_GHOULS);
    }

    uint32 GetPowerCost(Player const* bot, SpellInfo const* spellInfo)
    {
        return uint32(std::max(0, spellInfo->CalcPowerCost(bot, spellInfo->GetSchoolMask())));
    }

    Outcome GetRefusal(Player const* bot, SpellInfo const* spellInfo)
    {
        if (!spellInfo)
            return Outcome::Other;
        if (bot->IsMounted())
            return Outcome::Mounted;
        if (bot->isMoving() && spellInfo->CalcCastTime() > 0)
            return Outcome::Moving;
        if (bot->GetSpellHistory()->HasCooldown(spellInfo->Id))
            return Outcome::Cooldown;
        if (bot->GetPower(Powers(spellInfo->PowerType)) < GetPowerCost(bot, spellInfo))
            return Outcome::NoMana;
        return Outcome::Other;
    }

    void Finish(RestoreNote* note, bool worked)
    {
        note->pending = false;
        note->outcome = worked ? Outcome::Worked : Outcome::Failed;
        Count(note->kind, note->outcome);
    }

    // The bot tries again, so the last try had no result yet. A dead pet that is revived where it lies does not enter
    // the world, so only a late second revive can mean that the first one worked.
    void FinishOld(RestoreNote* note, uint32 now)
    {
        if (note->pending)
            Finish(note, note->kind == Restore::Revive && getMSTimeDiff(note->startMs, now) >= RESTORE_TIME_MS);
    }

    bool IsPetBack(Player const* bot)
    {
        switch (DarkChaos::GetPetState(bot))
        {
            case PetState::Out:
            case PetState::PutAway:
            case PetState::Held:
            case PetState::NoWay:
                return true;
            default:
                return false;
        }
    }

    // The new pet of a bot appears: its last call, revive or summon worked.
    class DCPetMonitorPetScript : public PetScript
    {
    public:
        DCPetMonitorPetScript() : PetScript("DCPetMonitorPetScript", { PETHOOK_ON_PET_ADD_TO_WORLD }) {}

        void OnPetAddToWorld(Pet* pet) override
        {
            Player* owner = pet->GetOwner();
            if (!owner)
                return;

            RestoreNote* note = owner->CustomData.Get<RestoreNote>(RESTORE_NOTE_KEY);
            if (note && note->pending)
                Finish(note, true);
        }
    };
}

void DCPetMonitor::NoteStarted(Player* bot, Restore kind, uint32 spellId)
{
    if (!HasOwnPet(bot))
        return;

    uint32 const now = getMSTime();
    RestoreNote* note = bot->CustomData.GetDefault<RestoreNote>(RESTORE_NOTE_KEY);
    FinishOld(note, now);

    note->kind = kind;
    note->spellId = spellId;
    note->noteMs = now;
    note->startMs = now;
    note->outcome = Outcome::Started;
    Count(kind, Outcome::Started);

    // The pet of an instant call is there already.
    note->pending = true;
    if (kind != Restore::Revive && IsPetBack(bot))
        Finish(note, true);
}

void DCPetMonitor::NoteRefused(Player* bot, Restore kind, uint32 spellId)
{
    if (!HasOwnPet(bot))
        return;

    uint32 const now = getMSTime();
    RestoreNote* note = bot->CustomData.GetDefault<RestoreNote>(RESTORE_NOTE_KEY);
    FinishOld(note, now);

    Outcome const outcome = GetRefusal(bot, sSpellMgr->GetSpellInfo(spellId));
    if (note->noteMs && note->kind == kind && note->outcome == outcome &&
        getMSTimeDiff(note->noteMs, now) < REFUSAL_REPEAT_MS)
        return;

    note->kind = kind;
    note->spellId = spellId;
    note->noteMs = now;
    note->outcome = outcome;
    Count(kind, outcome);
    LOG_DEBUG("playerbots.pets", "{}: {} {} (spell {})", bot->GetName(), GetKindName(kind), GetOutcomeName(outcome),
        spellId);
}

void DCPetMonitor::NoteWait(Wait what)
{
    waitCounts[uint8(what)].fetch_add(1, std::memory_order_relaxed);
}

void DCPetMonitor::Report::Add(Player* bot)
{
    uint8 const cls = bot->getClass();
    if (cls != CLASS_HUNTER && cls != CLASS_WARLOCK && cls != CLASS_DEATH_KNIGHT && cls != CLASS_MAGE)
        return;

    ++_states[cls][uint8(DarkChaos::GetPetState(bot))];

    RestoreNote* note = bot->CustomData.Get<RestoreNote>(RESTORE_NOTE_KEY);
    if (note && note->pending && getMSTimeDiff(note->startMs, getMSTime()) >= RESTORE_TIME_MS)
        Finish(note, IsPetBack(bot));
}

void DCPetMonitor::Report::Print() const
{
    LOG_INFO("playerbots", "Bots pets:");
    for (uint8 cls : { CLASS_HUNTER, CLASS_WARLOCK, CLASS_DEATH_KNIGHT, CLASS_MAGE })
    {
        std::array<uint32, STATE_COUNT> const& states = _states[cls];
        auto count = [&states](PetState state) { return states[uint8(state)]; };
        LOG_INFO("playerbots", "    {}: {} out, {} passive or staying, {} without a way, {} dead, {} not out, {} put "
            "away, {} own none", ChatHelper::FormatClass(cls), count(PetState::Out), count(PetState::Held),
            count(PetState::NoWay), count(PetState::Dead), count(PetState::NotOut), count(PetState::PutAway),
            count(PetState::None));
    }

    LOG_INFO("playerbots", "    Since the last report:");
    for (uint8 kind = 0; kind < uint8(Restore::Max); ++kind)
    {
        auto take = [kind](Outcome outcome) { return outcomeCounts[kind][uint8(outcome)].exchange(0); };
        LOG_INFO("playerbots", "    {}: {} started, {} worked, {} failed | refused: {} mounted, {} moving, {} "
            "cooldown, {} mana, {} other", GetKindName(Restore(kind)), take(Outcome::Started), take(Outcome::Worked),
            take(Outcome::Failed), take(Outcome::Mounted), take(Outcome::Moving), take(Outcome::Cooldown),
            take(Outcome::NoMana), take(Outcome::Other));
    }

    auto takeWaits = [](Wait what) { return waitCounts[uint8(what)].exchange(0); };
    LOG_INFO("playerbots", "    waits before a pull: {} started, {} ended with the pet, {} given up",
        takeWaits(Wait::Started), takeWaits(Wait::PetBack), takeWaits(Wait::GaveUp));

    // The core counters only grow, so keep the last values.
    static std::array<std::array<uint64, uint8(PetCounter::Max)>, 2> last{};
    for (bool bots : { true, false })
    {
        auto grown = [bots](PetCounter counter)
        {
            uint64 const now = PetCounters::Get(counter, bots);
            uint64& before = last[bots][uint8(counter)];
            uint64 const difference = now - before;
            before = now;
            return difference;
        };
        LOG_INFO("playerbots", "    pets of {}: {} chases given up, {} second tries worked with {} extra "
            "searches, {} long ways round, put beside the owner {} after a drop and {} left behind, {} removed for "
            "distance, {} loads, {} of them slow, longest {} ms", bots ? "bots" : "players",
            grown(PetCounter::ChaseGivenUp), grown(PetCounter::ChaseSecondTry), grown(PetCounter::ChaseExtraSearch),
            grown(PetCounter::FollowLongWay), grown(PetCounter::PlacedAfterDrop),
            grown(PetCounter::PlacedLeftBehind), grown(PetCounter::RemovedForDistance),
            grown(PetCounter::Loaded), grown(PetCounter::LoadedSlowly),
            PetCounters::TakeLongestLoadMs(bots));
    }
}

void DCPetMonitor::Describe(ChatHandler* handler, PlayerbotAI* botAI)
{
    Player* bot = botAI->GetBot();
    uint32 const now = getMSTime();
    handler->PSendSysMessage("{}: level {} {}, pet {}", bot->GetName(), bot->GetLevel(),
        ChatHelper::FormatClass(bot->getClass()), DarkChaos::GetPetStateName(DarkChaos::GetPetState(bot)));

    if (Pet* pet = bot->GetPet())
    {
        CharmInfo const* charmInfo = pet->GetCharmInfo();
        Unit const* victim = pet->GetVictim();
        handler->PSendSysMessage("  {} (entry {}, family {}), level {}, health {:.0f}%, {:.0f} yd away, stance {}, "
            "command {}, target {}, free talent points {}", pet->GetName(), pet->GetEntry(),
            uint32(pet->GetCreatureTemplate()->family), pet->GetLevel(), pet->GetHealthPct(), bot->GetDistance(pet),
            uint32(pet->GetReactState()), charmInfo ? uint32(charmInfo->GetCommandState()) : 0,
            victim ? victim->GetName() : "none", uint32(pet->GetFreeTalentPoints()));

        std::string autocast;
        for (uint32 spellId : pet->m_autospells)
            if (SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId))
                autocast += Acore::StringFormat("{}{} ({})", autocast.empty() ? "" : ", ", spellInfo->SpellName[0],
                    spellId);
        handler->PSendSysMessage("  autocast: {}", autocast.empty() ? "none" : autocast);

        if (DarkChaos::PetChaseNote const* chase =
                pet->CustomData.Get<DarkChaos::PetChaseNote>(DarkChaos::PET_CHASE_NOTE_KEY))
            handler->PSendSysMessage("  gave up a chase {} s ago", getMSTimeDiff(chase->givenUpMs, now) / 1000);
    }

    RestoreNote const* note = bot->CustomData.Get<RestoreNote>(RESTORE_NOTE_KEY);
    if (!note)
    {
        handler->PSendSysMessage("  no call, revive or summon since login");
        return;
    }

    handler->PSendSysMessage("  last: {} (spell {}) {} s ago: {}", GetKindName(note->kind), note->spellId,
        getMSTimeDiff(note->noteMs, now) / 1000, GetOutcomeName(note->outcome));

    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(note->spellId);
    if (!spellInfo)
        return;

    // Without the power check: that one can use up a buff.
    std::unique_ptr<Spell> spell =
        std::make_unique<Spell>(bot, spellInfo, TRIGGERED_IGNORE_POWER_AND_REAGENT_COST);
    spell->m_targets.SetUnitTarget(bot);
    SpellCastResult const result = spell->CheckCast(true);
    handler->PSendSysMessage("  now: {}, power {} of {}, costs {}", EnumUtils::ToConstant(result),
        bot->GetPower(Powers(spellInfo->PowerType)), bot->GetMaxPower(Powers(spellInfo->PowerType)),
        GetPowerCost(bot, spellInfo));
}

void AddSC_dc_pet_monitor()
{
    new DCPetMonitorPetScript();

    // The pets of random bots have no rows in the database, those of a player's own bots do
    DarkChaos::SetRandomBotAccountCheck(
        [](uint32 accountId) { return sPlayerbotAIConfig.IsInRandomAccountList(accountId); });
}
