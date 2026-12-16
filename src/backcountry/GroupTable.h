#pragma once

#include <cstddef>
#include <cstdint>

namespace backcountry
{

// One member's newest known position, as stamped by that member's own clock (GPS or phone time).
// Fixes for one member are only ever compared with that member's own timestamps, so no shared clock is needed.
struct GroupFix {
    uint32_t node = 0;
    int32_t lat = 0;
    int32_t lon = 0;
    int16_t alt = noAltitude; // metres above sea level, clamped
    uint32_t time = 0;        // originator's UTC seconds; 0 means unknown and the fix is not shared

    static constexpr int16_t noAltitude = INT16_MIN;
};

// Wire format of a group digest, carried as the payload of a PRIVATE_APP packet on the trip channel:
//   'B' 'G' version count, then count entries of node(4) lat(4) lon(4) time(4) alt(2), little endian.
// Stock radios relay it like any other channel packet and the stock app ignores the port.
static constexpr uint8_t digestMagic0 = 'B';
static constexpr uint8_t digestMagic1 = 'G';
static constexpr uint8_t digestVersion = 1;
static constexpr size_t digestHeader = 4;
static constexpr size_t digestEntrySize = 18;
static constexpr size_t maxDigestEntries = 12; // 4 + 12 * 18 = 220 bytes, under the 233-byte payload limit

// Same rounding the stock PositionModule applies for a channel's position precision.
inline int32_t truncateCoordinate(int32_t value, uint32_t precision)
{
    if (precision == 0 || precision >= 32)
        return value;
    uint32_t bits = static_cast<uint32_t>(value) & (UINT32_MAX << (32 - precision));
    bits += 1u << (31 - precision);
    return static_cast<int32_t>(bits);
}

inline int16_t clampAltitude(int32_t metres)
{
    if (metres <= GroupFix::noAltitude)
        return GroupFix::noAltitude + 1;
    if (metres > INT16_MAX)
        return INT16_MAX;
    return static_cast<int16_t>(metres);
}

namespace detail
{
inline void put32(uint8_t *out, uint32_t value)
{
    for (int i = 0; i < 4; ++i)
        out[i] = static_cast<uint8_t>(value >> (8 * i));
}
inline uint32_t get32(const uint8_t *in)
{
    return static_cast<uint32_t>(in[0]) | static_cast<uint32_t>(in[1]) << 8 | static_cast<uint32_t>(in[2]) << 16 |
           static_cast<uint32_t>(in[3]) << 24;
}
} // namespace detail

// Decodes a digest. Returns false and leaves count at 0 for anything malformed.
inline bool decodeDigest(const uint8_t *data, size_t size, GroupFix *out, size_t outCapacity, size_t &count)
{
    count = 0;
    if (!data || size < digestHeader || data[0] != digestMagic0 || data[1] != digestMagic1 || data[2] != digestVersion)
        return false;
    const size_t entries = data[3];
    if (entries > maxDigestEntries || entries > outCapacity || size != digestHeader + entries * digestEntrySize)
        return false;
    const uint8_t *p = data + digestHeader;
    for (size_t i = 0; i < entries; ++i, p += digestEntrySize) {
        GroupFix fix;
        fix.node = detail::get32(p);
        fix.lat = static_cast<int32_t>(detail::get32(p + 4));
        fix.lon = static_cast<int32_t>(detail::get32(p + 8));
        fix.time = detail::get32(p + 12);
        fix.alt = static_cast<int16_t>(static_cast<uint16_t>(p[16] | p[17] << 8));
        out[count++] = fix;
    }
    return true;
}

template <size_t Capacity> class GroupTable
{
  public:
    static_assert(Capacity >= maxDigestEntries, "a full digest must fit in the table");
    static constexpr size_t capacity = Capacity;
    enum class Offer { Ignored, Added, Newer, Same, Older };

    // Keeps the newest fix per member. When full, the stalest member makes room for a newer fix.
    Offer offer(const GroupFix &fix, uint32_t nowMs)
    {
        if (fix.node == 0 || fix.time == 0)
            return Offer::Ignored;
        Slot *empty = nullptr;
        Slot *stalest = nullptr;
        for (auto &slot : slots) {
            if (slot.used && slot.fix.node == fix.node) {
                if (fix.time < slot.fix.time)
                    return Offer::Older;
                if (fix.time == slot.fix.time)
                    return Offer::Same;
                slot.fix = fix;
                slot.learnedMs = nowMs;
                return Offer::Newer;
            }
            if (!slot.used && !empty)
                empty = &slot;
            if (slot.used && (!stalest || slot.fix.time < stalest->fix.time))
                stalest = &slot;
        }
        Slot *target = empty;
        if (!target) {
            if (!stalest || stalest->fix.time >= fix.time)
                return Offer::Ignored;
            target = stalest;
        }
        target->fix = fix;
        target->learnedMs = nowMs;
        target->used = true;
        return Offer::Added;
    }

    const GroupFix *find(uint32_t node) const
    {
        for (const auto &slot : slots) {
            if (slot.used && slot.fix.node == node)
                return &slot.fix;
        }
        return nullptr;
    }

    // Drops fixes that have not been refreshed for maxAgeMs.
    void expire(uint32_t nowMs, uint32_t maxAgeMs)
    {
        for (auto &slot : slots) {
            if (slot.used && nowMs - slot.learnedMs >= maxAgeMs)
                slot.used = false;
        }
    }

    void clear()
    {
        for (auto &slot : slots)
            slot = Slot{};
    }

    size_t size() const
    {
        size_t n = 0;
        for (const auto &slot : slots)
            n += slot.used ? 1 : 0;
        return n;
    }

    bool hasOthers(uint32_t self) const
    {
        for (const auto &slot : slots) {
            if (slot.used && slot.fix.node != self)
                return true;
        }
        return false;
    }

    // True when the received fixes already hold every fix we know at least as fresh, so our digest would add nothing.
    bool coveredBy(const GroupFix *fixes, size_t count) const
    {
        for (const auto &slot : slots) {
            if (!slot.used)
                continue;
            bool covered = false;
            for (size_t i = 0; i < count && !covered; ++i)
                covered = fixes[i].node == slot.fix.node && fixes[i].time >= slot.fix.time;
            if (!covered)
                return false;
        }
        return true;
    }

    // Writes a digest, newest fixes first. Returns the byte count, or 0 if there is nothing to send.
    size_t encode(uint8_t *out, size_t outSize) const
    {
        if (!out || outSize < digestHeader)
            return 0;
        const size_t room = (outSize - digestHeader) / digestEntrySize;
        const size_t limit = room < maxDigestEntries ? room : maxDigestEntries;
        bool taken[Capacity] = {};
        size_t written = 0;
        uint8_t *p = out + digestHeader;
        while (written < limit) {
            int best = -1;
            for (size_t i = 0; i < Capacity; ++i) {
                if (slots[i].used && !taken[i] && (best < 0 || slots[i].fix.time > slots[best].fix.time))
                    best = static_cast<int>(i);
            }
            if (best < 0)
                break;
            taken[best] = true;
            const GroupFix &fix = slots[best].fix;
            detail::put32(p, fix.node);
            detail::put32(p + 4, static_cast<uint32_t>(fix.lat));
            detail::put32(p + 8, static_cast<uint32_t>(fix.lon));
            detail::put32(p + 12, fix.time);
            const uint16_t alt = static_cast<uint16_t>(fix.alt);
            p[16] = static_cast<uint8_t>(alt);
            p[17] = static_cast<uint8_t>(alt >> 8);
            p += digestEntrySize;
            ++written;
        }
        if (written == 0)
            return 0;
        out[0] = digestMagic0;
        out[1] = digestMagic1;
        out[2] = digestVersion;
        out[3] = static_cast<uint8_t>(written);
        return digestHeader + written * digestEntrySize;
    }

  private:
    struct Slot {
        GroupFix fix{};
        uint32_t learnedMs = 0;
        bool used = false;
    };
    Slot slots[Capacity]{};
};

} // namespace backcountry
