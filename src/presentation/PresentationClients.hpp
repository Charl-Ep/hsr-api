#pragma once
#include <hksr/presentation/PresentationIsolation.hpp>
#include <map>
#include <mutex>
#include <tuple>
#include <stdexcept>

namespace hksr::api::detail {
// One process service, not one set of global detours per SDK client. Failed
// construction is not published. The service survives the last client because
// official callbacks may still refer to its playback records.
template <class Service> class PresentationServiceSlot {
    std::mutex mutex_;
    std::shared_ptr<Service> service_;

  public:
    template <class Factory> std::shared_ptr<Service> Acquire(Factory&& create) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!service_)
            service_ = create();
        return service_;
    }
    std::shared_ptr<Service> Existing() {
        std::lock_guard<std::mutex> lock(mutex_);
        return service_;
    }
};

// Client callbacks can be registered on preparation threads and detached on
// shutdown. Origins contain world + entity generation, never just an address.
// Retired owners retain policy values but no client callback or DLL dependency.
class PresentationClients {
    using Key = std::tuple<std::uintptr_t, std::uintptr_t, std::uint64_t>;
    struct TraceSlot {
        std::recursive_mutex call_mutex;
        bool active = true;
        PresentationIsolation::Trace trace;
    };
    struct Client {
        PresentationIsolationPolicy policy;
        std::shared_ptr<TraceSlot> trace;
        bool camera_presentations = true;
    };
    struct Source {
        std::uint64_t client;
        PresentationIsolationPolicy policy;
        bool camera_presentations = true;
    };
    std::recursive_mutex mutex_;
    std::uint64_t next_ = 0;
    std::map<std::uint64_t, Client> clients_;
    std::map<Key, Source> sources_;
    static Key KeyOf(EntityOrigin o) {
        return {reinterpret_cast<std::uintptr_t>(o.world), reinterpret_cast<std::uintptr_t>(o.token.entity),
                o.token.generation};
    }

  public:
    std::uint64_t Add(PresentationIsolationPolicy policy, PresentationIsolation::Trace trace) {
        auto slot = std::make_shared<TraceSlot>();
        slot->trace = std::move(trace);
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        const auto id = ++next_;
        clients_.emplace(id, Client{policy, std::move(slot)});
        return id;
    }
    void Detach(std::uint64_t id) {
        std::shared_ptr<TraceSlot> slot;
        {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            const auto found = clients_.find(id);
            if (found != clients_.end()) {
                slot = std::move(found->second.trace);
                clients_.erase(found);
            }
        }
        if (slot) {
            std::lock_guard<std::recursive_mutex> call_lock(slot->call_mutex);
            slot->active = false;
            slot->trace = {};
        }
    }
    void Remember(std::uint64_t id, EntityOrigin origin) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        const auto client = clients_.find(id);
        if (client == clients_.end())
            throw std::logic_error("presentation client retired");
        const auto result =
            sources_.emplace(KeyOf(origin), Source{id, client->second.policy, client->second.camera_presentations});
        if (!result.second && result.first->second.client != id)
            throw std::logic_error("presentation origin already belongs to another client");
    }
    PresentationIsolationPolicy Policy(EntityOrigin origin) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        const auto i = sources_.find(KeyOf(origin));
        if (i == sources_.end())
            throw std::logic_error("presentation owner policy unavailable");
        return i->second.policy;
    }
    void SetCameraPresentations(std::uint64_t id, bool enabled) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        const auto client = clients_.find(id);
        if (client == clients_.end())
            throw std::logic_error("presentation client retired");
        client->second.camera_presentations = enabled;
        for (auto& item : sources_)
            if (item.second.client == id)
                item.second.camera_presentations = enabled;
    }
    bool CameraPresentations(EntityOrigin origin) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        const auto i = sources_.find(KeyOf(origin));
        if (i == sources_.end())
            throw std::logic_error("presentation owner policy unavailable");
        return i->second.camera_presentations;
    }
    void RequireOwner(std::uint64_t id, EntityOrigin origin) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        const auto i = sources_.find(KeyOf(origin));
        if (!clients_.count(id) || i == sources_.end() || i->second.client != id)
            throw std::logic_error("presentation request belongs to another client");
    }
    bool Owns(std::uint64_t id, EntityOrigin origin) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        const auto i = sources_.find(KeyOf(origin));
        return clients_.count(id) && i != sources_.end() && i->second.client == id;
    }
    template <class Alive> void Collect(Alive&& alive) {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        for (auto i = sources_.begin(); i != sources_.end();) {
            const auto& [world, entity, generation] = i->first;
            const EntityOrigin origin{{reinterpret_cast<GameEntity*>(entity), generation},
                                      reinterpret_cast<GameWorld*>(world)};
            if (alive(origin))
                ++i;
            else
                i = sources_.erase(i);
        }
    }
    void Log(const std::string& text) noexcept {
        try {
            std::vector<std::shared_ptr<TraceSlot>> slots;
            {
                std::lock_guard<std::recursive_mutex> lock(mutex_);
                slots.reserve(clients_.size());
                for (const auto& c : clients_)
                    if (c.second.trace)
                        slots.push_back(c.second.trace);
            }
            for (const auto& slot : slots) {
                std::lock_guard<std::recursive_mutex> call_lock(slot->call_mutex);
                if (slot->active && slot->trace)
                    try {
                        slot->trace(text);
                    } catch (...) {
                    }
            }
        } catch (...) {
        }
    }
};
}
