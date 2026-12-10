#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace backcountry
{
struct TripChannel {
    int index = -1;
    size_t keySize = 0;
    uint8_t key[32]{};

    bool operator==(const TripChannel &other) const
    {
        return index == other.index && keySize == other.keySize && std::memcmp(key, other.key, keySize) == 0;
    }
};

inline bool isExplicitKey(const uint8_t *key, size_t size)
{
    if (size != 16 && size != 32)
        return false;
    for (size_t i = 0; i < size; ++i) {
        if (key[i] != 0)
            return true;
    }
    return false;
}
} // namespace backcountry
