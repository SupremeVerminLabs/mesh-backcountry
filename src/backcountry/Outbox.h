#pragma once
#include <cstdint>

namespace backcountry
{
template <typename Packet> class Outbox
{
  public:
    static constexpr uint32_t retryMs = 120000;
    static constexpr uint32_t recentMs = 180000;
    static constexpr uint32_t lifetimeMs = 1800000;
    static constexpr unsigned capacity = 8;
    static constexpr unsigned maxPeers = 12; // Twelve peers plus this radio.
    enum class Admission { Added, Duplicate, Full };
    enum class Discovery { Joined, Known, Full, Invalid };

    Discovery discover(uint32_t id, uint32_t now)
    {
        if (id == 0)
            return Discovery::Invalid;
        if (member(id)) {
            heard(id, now);
            return Discovery::Known;
        }
        for (auto &entry : peers) {
            if (entry.id == 0) {
                entry.id = id;
                entry.last = now;
                entry.heard = true;
                return Discovery::Joined;
            }
        }
        return Discovery::Full;
    }

    void clear()
    {
        for (auto &entry : peers)
            entry = Peer{};
        for (auto &slot : slots)
            slot.active = false;
        lastRetry = 0;
    }

    bool member(uint32_t id) const { return peer(id) != nullptr; }

    bool heard(uint32_t id, uint32_t now)
    {
        for (auto &entry : peers) {
            if (entry.id == id && id != 0) {
                bool newlyRecent = !recent(id, now);
                entry.last = now;
                entry.heard = true;
                return newlyRecent;
            }
        }
        return false;
    }

    bool anyRecent(uint32_t now) const
    {
        for (const auto &entry : peers) {
            if (entry.id != 0 && entry.heard && now - entry.last < recentMs)
                return true;
        }
        return false;
    }

    bool recent(uint32_t id, uint32_t now) const
    {
        auto entry = peer(id);
        return entry && entry->heard && now - entry->last < recentMs;
    }

    Admission add(const Packet &packet, uint32_t now)
    {
        Slot *available = nullptr;
        for (auto &slot : slots) {
            if (slot.active && slot.packet.id == packet.id)
                return Admission::Duplicate;
            if (!slot.active && !available)
                available = &slot;
        }
        if (!available)
            return Admission::Full;
        available->packet = packet;
        available->created = now;
        available->lastAttempt = now;
        available->active = true;
        return Admission::Added;
    }

    bool acknowledge(uint32_t sender, uint32_t id)
    {
        for (auto &slot : slots) {
            if (slot.active && slot.packet.to == sender && slot.packet.id == id) {
                slot.active = false;
                return true;
            }
        }
        return false;
    }

    template <typename OnExpire> bool retry(uint32_t now, Packet &packet, bool canSend, OnExpire onExpire)
    {
        for (auto &entry : peers) {
            if (entry.heard && now - entry.last >= recentMs)
                entry.heard = false;
        }
        for (auto &slot : slots) {
            if (slot.active && now - slot.created >= lifetimeMs) {
                onExpire(slot.packet.id);
                slot.active = false;
            }
        }
        if (!canSend || now - lastRetry < 5000)
            return false;
        for (auto &slot : slots) {
            if (slot.active && now - slot.lastAttempt >= retryMs && recent(slot.packet.to, now)) {
                packet = slot.packet;
                slot.lastAttempt = lastRetry = now;
                return true;
            }
        }
        return false;
    }

  private:
    struct Peer {
        uint32_t id = 0;
        uint32_t last = 0;
        bool heard = false;
    };
    struct Slot {
        Packet packet{};
        uint32_t created = 0;
        uint32_t lastAttempt = 0;
        bool active = false;
    };

    const Peer *peer(uint32_t id) const
    {
        for (const auto &entry : peers) {
            if (id != 0 && entry.id == id)
                return &entry;
        }
        return nullptr;
    }

    Peer peers[maxPeers]{};
    Slot slots[capacity]{};
    uint32_t lastRetry = 0;
};
} // namespace backcountry
