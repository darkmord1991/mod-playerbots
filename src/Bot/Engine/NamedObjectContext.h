/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_NAMEDOBJECTCONTEXT_H
#define PLAYERBOTS_NAMEDOBJECTCONTEXT_H

#include "Common.h"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <deque>
#include <functional>
#include <list>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class PlayerbotAI;

// Hash for a name map that is searched with a std::string_view (C++20 heterogeneous lookup): a name given as a literal
// is found without building a std::string, which allocated for every name longer than 15 characters.
struct NamedObjectNameHash
{
    using is_transparent = void;

    size_t operator()(std::string_view name) const noexcept { return std::hash<std::string_view>{}(name); }
};

// Small numbers for object names, the same for all bots, in the order of first use. A list keeps its objects by this
// number too, so most lookups end with one read of a small array: no lock, no search in the bot's own map.
class NamedObjectIds
{
public:
    static constexpr uint32 MAX_IDS = 512;

    // MAX_IDS for a name that has no number.
    uint32 Find(std::string_view name) const noexcept
    {
        for (size_t slot = FirstSlot(name); ; slot = (slot + 1) % SLOTS)
        {
            Entry const* const entry = _slots[slot].load(std::memory_order_acquire);
            if (!entry)
                return MAX_IDS;

            if (entry->name == name)
                return entry->id;
        }
    }

    uint32 FindOrAdd(std::string_view name)
    {
        if (_full.load(std::memory_order_relaxed) || HasNumericQualifier(name))
            return Find(name);

        std::lock_guard<std::mutex> lock(_mutex);
        uint32 const known = Find(name);
        if (known != MAX_IDS || _entries.size() >= MAX_IDS)
            return known;

        _entries.push_back({static_cast<uint32>(_entries.size()), std::string(name)});
        size_t slot = FirstSlot(name);
        while (_slots[slot].load(std::memory_order_relaxed))
            slot = (slot + 1) % SLOTS;

        _slots[slot].store(&_entries.back(), std::memory_order_release);
        _full.store(_entries.size() >= MAX_IDS, std::memory_order_relaxed);
        return _entries.back().id;
    }

private:
    struct Entry
    {
        uint32 id;
        std::string name;
    };

    static constexpr size_t SLOTS = MAX_IDS * 4;  // never more than a quarter full, so a search is short and ends

    // From the length and the first and last 8 bytes; Find() compares the full name.
    static size_t FirstSlot(std::string_view name) noexcept
    {
        uint64 first = 0;
        uint64 last = 0;
        if (name.size() >= sizeof(uint64))
        {
            std::memcpy(&first, name.data(), sizeof(uint64));
            std::memcpy(&last, name.data() + name.size() - sizeof(uint64), sizeof(uint64));
        }
        else
            for (char const c : name)
                first = (first << 8) | static_cast<uint8>(c);

        uint64 const mixed = (first ^ (last * 0x9E3779B97F4A7C15ULL) ^ name.size()) * 0xD6E8FEB86659FD93ULL;
        return static_cast<size_t>(mixed >> 32) % SLOTS;
    }

    // "item usage::1234": there are thousands of these, and each is used only for a short time.
    static bool HasNumericQualifier(std::string_view name) noexcept
    {
        size_t const found = name.find("::");
        return found != std::string_view::npos && found + 2 < name.size() && name[found + 2] >= '0' &&
               name[found + 2] <= '9';
    }

    std::array<std::atomic<Entry const*>, SLOTS> _slots{};
    std::atomic<bool> _full{false};
    std::mutex _mutex;
    std::deque<Entry> _entries;  // an entry never moves and never changes
};

class Qualified
{
public:
    Qualified(){};
    Qualified(std::string const qualifier) : qualifier(qualifier) {}
    Qualified(int32 qualifier1) { Qualify(qualifier1); }

    virtual void Qualify(int qual);

    virtual void Qualify(std::string const qual) { qualifier = qual; }

    std::string const getQualifier() { return qualifier; }

    static std::string const MultiQualify(std::vector<std::string> const& qualifiers, std::string const& separator,
                                          const std::string_view brackets = "{}");
    static std::vector<std::string> getMultiQualifiers(std::string const& qualifier1);
    static int32 getMultiQualifier(std::string const& qualifier1, uint32 pos);

protected:
    std::string qualifier;
};

template <class T>
class NamedObjectFactory
{
public:
    using ObjectCreator = std::function<T*(PlayerbotAI* botAI)>;
    std::unordered_map<std::string, ObjectCreator> creators;

public:
    virtual ~NamedObjectFactory() = default;

    virtual T* create(std::string name, PlayerbotAI* botAI)
    {
        size_t found = name.find("::");
        std::string qualifier;
        if (found != std::string::npos)
        {
            qualifier = name.substr(found + 2);
            name = name.substr(0, found);
        }

        if (creators.find(name) == creators.end())
            return nullptr;

        ObjectCreator& creator = creators[name];

        T* object = creator(botAI);
        Qualified* q = dynamic_cast<Qualified*>(object);
        if (q && found != std::string::npos)
            q->Qualify(qualifier);

        return object;
    }

    std::set<std::string> supports()
    {
        std::set<std::string> keys;
        for (typename std::unordered_map<std::string, ObjectCreator>::const_iterator it = creators.begin();
             it != creators.end(); it++)
            keys.insert(it->first);

        return keys;
    }

protected:
    // Registers a creator that builds a U from the bot's AI and any extra constructor arguments.
    template <class U, class... Args>
    void Register(std::string const& name, Args... args)
    {
        // Every lambda is a new type with its own std::function code. Most classes have no extra
        // arguments, so share one type for them to keep object files below MSVC's section limit.
        if constexpr (sizeof...(Args) == 0)
            creators[name] = &CreateObject<U>;
        else
            creators[name] = [args...](PlayerbotAI* botAI) -> T* { return new U(botAI, args...); };
    }

    // Like Register, but also passes the name to U's constructor, ahead of the extra arguments.
    template <class U, class... Args>
    void RegisterNamed(std::string const& name, Args... args)
    {
        creators[name] = [name, args...](PlayerbotAI* botAI) -> T*
        { return new U(botAI, name, args...); };
    }

private:
    template <class U>
    static T* CreateObject(PlayerbotAI* botAI)
    {
        return new U(botAI);
    }
};

template <class T>
class NamedObjectContext : public NamedObjectFactory<T>
{
public:
    NamedObjectContext(bool shared = false, bool supportsSiblings = false)
        : NamedObjectFactory<T>(), shared(shared), supportsSiblings(supportsSiblings)
    {
    }

    virtual ~NamedObjectContext() { Clear(); }

    virtual T* create(std::string name, PlayerbotAI* botAI) override
    {
        if (created.find(name) == created.end())
            return created[name] = NamedObjectFactory<T>::create(name, botAI);

        return created[name];
    }

    void Clear()
    {
        for (typename std::unordered_map<std::string, T*>::const_iterator i = created.begin(); i != created.end(); i++)
        {
            if (i->second)
                delete i->second;
        }

        created.clear();
    }

    bool IsShared() { return shared; }
    bool IsSupportsSiblings() { return supportsSiblings; }

    std::set<std::string> GetCreated()
    {
        std::set<std::string> keys;
        for (typename std::unordered_map<std::string, T*>::iterator it = created.begin(); it != created.end(); it++)
            keys.insert(it->first);

        return keys;
    }

protected:
    std::unordered_map<std::string, T*> created;
    bool shared;
    bool supportsSiblings;
};

template <class T>
class SharedNamedObjectContextList
{
public:
    using ObjectCreator = std::function<T*(PlayerbotAI* botAI)>;
    std::unordered_map<std::string, ObjectCreator> creators;
    std::vector<NamedObjectContext<T>*> contexts;

    ~SharedNamedObjectContextList()
    {
        for (typename std::vector<NamedObjectContext<T>*>::const_iterator i = contexts.begin(); i != contexts.end(); i++)
            delete *i;
    }

    void Add(NamedObjectContext<T>* context)
    {
        contexts.push_back(context);
        for (auto const& iter : context->creators)
            creators[iter.first] = iter.second;
    }
};

template <class T>
class NamedObjectContextList
{
public:
    using ObjectCreator = std::function<T*(PlayerbotAI* botAI)>;
    std::unordered_map<std::string, ObjectCreator> const& creators;
    std::vector<NamedObjectContext<T>*> const& contexts;
    // One bot's objects, but not only one thread's: bots also read and set other bots' values (group travel
    // targets, "last said", item counts), and when the two bots are on different maps that access comes from
    // another map update thread. A lookup that inserts while another thread walks this map corrupts it, and the
    // next find() never returns - the world-thread freezes seen in AiObjectContext::GetUntypedValue.
    std::unordered_map<std::string, T*, NamedObjectNameHash, std::equal_to<>> created;
    mutable std::shared_mutex createdLock;

    NamedObjectContextList(SharedNamedObjectContextList<T> const& shared)
        : creators(shared.creators), contexts(shared.contexts)
    {
    }

    ~NamedObjectContextList()
    {
        for (auto i = created.begin(); i != created.end(); i++)
        {
            if (i->second)
                delete i->second;
        }

        created.clear();
    }

    T* create(std::string name, PlayerbotAI* botAI)
    {
        size_t found = name.find("::");
        std::string qualifier;
        if (found != std::string::npos)
        {
            qualifier = name.substr(found + 2);
            name = name.substr(0, found);
        }

        if (creators.find(name) == creators.end())
            return nullptr;

        ObjectCreator const& creator = creators.at(name);

        T* object = creator(botAI);
        Qualified* q = dynamic_cast<Qualified*>(object);
        if (q && found != std::string::npos)
            q->Qualify(qualifier);

        return object;
    }

    T* GetContextObject(std::string_view name, PlayerbotAI* botAI)
    {
        if (uint32 const id = _ids.Find(name); id != NamedObjectIds::MAX_IDS)
            if (T* object = _byId[id].load(std::memory_order_acquire))
                return object;

        T* const object = FindOrCreate(name, botAI);
        if (uint32 const id = _ids.FindOrAdd(name); id != NamedObjectIds::MAX_IDS)
            _byId[id].store(object, std::memory_order_release);

        return object;
    }

    T* FindOrCreate(std::string_view name, PlayerbotAI* botAI)
    {
        {
            std::shared_lock<std::shared_mutex> lock(createdLock);
            auto const itr = created.find(name);
            if (itr != created.end())
                return itr->second;
        }

        // Built outside the lock: a creator may look up other objects of this same context, and the lock is not
        // recursive. Only EraseIf() removes objects before the list itself is destroyed, at a time when no other
        // thread uses the list, so the returned pointer stays valid after the lock is released.
        T* object = create(std::string(name), botAI);

        std::unique_lock<std::shared_mutex> lock(createdLock);
        auto const [itr, inserted] = created.try_emplace(std::string(name), object);
        if (!inserted)
            delete object; // another thread created it first; nothing has seen this copy yet

        return itr->second;
    }

    // Calls the function for every object made so far. It must not look up objects of this list: the lock is not
    // recursive.
    template <class Function>
    void ForEach(Function function)
    {
        std::shared_lock<std::shared_mutex> lock(createdLock);
        for (auto const& [name, object] : created)
            if (object)
                function(object);
    }

    // Deletes the objects whose name the predicate selects. Call it only when no other thread uses the list: a
    // pointer from GetContextObject() has no protection after the lock is released.
    template <class Predicate>
    uint32 EraseIf(Predicate predicate)
    {
        std::unique_lock<std::shared_mutex> lock(createdLock);
        uint32 erased = 0;
        for (auto itr = created.begin(); itr != created.end();)
        {
            if (!predicate(std::string_view(itr->first)))
            {
                ++itr;
                continue;
            }

            if (uint32 const id = _ids.Find(itr->first); id != NamedObjectIds::MAX_IDS)
                _byId[id].store(nullptr, std::memory_order_release);

            delete itr->second;
            itr = created.erase(itr);
            ++erased;
        }

        return erased;
    }

    std::set<std::string> GetSiblings(std::string const& name)
    {
        for (auto i = contexts.begin(); i != contexts.end(); i++)
        {
            if (!(*i)->IsSupportsSiblings())
                continue;

            std::set<std::string> supported = (*i)->supports();
            std::set<std::string>::iterator found = supported.find(name);
            if (found == supported.end())
                continue;

            supported.erase(found);
            return supported;
        }

        return std::set<std::string>();
    }

    std::set<std::string> supports()
    {
        std::set<std::string> result;
        for (auto i = contexts.begin(); i != contexts.end(); i++)
        {
            std::set<std::string> supported = (*i)->supports();
            for (std::set<std::string>::const_iterator j = supported.begin(); j != supported.end(); ++j)
                result.insert(*j);
        }

        return result;
    }

    std::set<std::string> GetCreated()
    {
        std::shared_lock<std::shared_mutex> lock(createdLock);

        std::set<std::string> result;
        for (auto i = created.begin(); i != created.end(); i++)
            result.insert(i->first);

        return result;
    }

private:
    inline static NamedObjectIds _ids;
    std::array<std::atomic<T*>, NamedObjectIds::MAX_IDS> _byId{};  // the objects of `created` whose name has a number
};

template <class T>
class NamedObjectFactoryList
{
public:
    using ObjectCreator = std::function<T*(PlayerbotAI* botAI)>;
    std::vector<NamedObjectFactory<T>*> factories;
    std::unordered_map<std::string, ObjectCreator> creators;

    virtual ~NamedObjectFactoryList()
    {
        for (typename std::vector<NamedObjectFactory<T>*>::const_iterator i = factories.begin(); i != factories.end(); i++)
            delete *i;
    }

    T* create(std::string const& name, PlayerbotAI* botAI)
    {
        size_t const found = name.find("::");
        auto const itr = creators.find(found == std::string::npos ? name : name.substr(0, found));
        if (itr == creators.end())
            return nullptr;

        T* object = itr->second(botAI);
        if (found != std::string::npos)
            if (Qualified* q = dynamic_cast<Qualified*>(object))
                q->Qualify(name.substr(found + 2));

        return object;
    }

    void Add(NamedObjectFactory<T>* context)
    {
        factories.push_back(context);
        for (auto const& iter : context->creators)
            creators[iter.first] = iter.second;
    }

    T* GetContextObject(std::string const& name, PlayerbotAI* botAI)
    {
        if (T* object = create(name, botAI))
            return object;

        return nullptr;
    }
};

#endif
