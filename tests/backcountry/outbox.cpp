#include "backcountry/Outbox.h"
#include "backcountry/TripChannel.h"
#include <cassert>

struct Packet {
    uint32_t id;
    uint32_t to;
};
using Queue = backcountry::Outbox<Packet>;
using Admission = Queue::Admission;

int main()
{
    Queue queue;
    using Discovery = Queue::Discovery;
    assert(!queue.member(2));
    assert(!queue.heard(2, 0));
    assert(queue.discover(0, 0) == Discovery::Invalid);
    for (uint32_t id = 2; id < 2 + Queue::maxPeers; ++id)
        assert(queue.discover(id, 0) == Discovery::Joined);
    assert(queue.discover(2 + Queue::maxPeers, 1) == Discovery::Full);
    assert(queue.anyRecent(1));
    assert(queue.discover(5, 1) == Discovery::Known);
    Packet packet{};
    unsigned expired = 0;
    auto expire = [&](uint32_t id) {
        assert(id > 0);
        ++expired;
    };
    assert(queue.member(5) && !queue.member(2 + Queue::maxPeers) && !queue.member(0));
    assert(queue.add({1, 2}, 1) == Admission::Added);
    assert(queue.add({1, 2}, 2) == Admission::Duplicate);
    assert(!queue.acknowledge(3, 1));
    assert(!queue.retry(180000, packet, true, expire));
    assert(queue.member(2)); // Silence affects retries and preserves group membership.
    assert(queue.discover(2, 180001) == Discovery::Known);
    assert(!queue.heard(2, 180002));
    assert(!queue.retry(180003, packet, false, expire));
    assert(queue.retry(180003, packet, true, expire));
    assert(packet.id == 1 && packet.to == 2);
    assert(!queue.retry(185003, packet, true, expire));
    assert(queue.acknowledge(2, 1));
    assert(!queue.acknowledge(2, 1));
    for (unsigned i = 1; i <= Queue::capacity; ++i)
        assert(queue.add({i, 2}, 190000) == Admission::Added);
    assert(queue.add({9, 2}, 190001) == Admission::Full);
    assert(!queue.retry(360002, packet, true, expire));
    assert(!queue.recent(2, 360002));
    assert(!queue.retry(190000 + Queue::lifetimeMs, packet, false, expire));
    assert(expired == Queue::capacity);
    assert(queue.add({9, 2}, 2000000) == Admission::Added);

    queue.clear();
    assert(!queue.member(2));
    assert(!queue.acknowledge(2, 9));
    assert(queue.discover(6, 2000000) == Discovery::Joined);

    uint8_t key[32]{};
    assert(!backcountry::isExplicitKey(key, 32));
    key[31] = 1;
    assert(!backcountry::isExplicitKey(key, 1));
    assert(backcountry::isExplicitKey(key, 32));
    backcountry::TripChannel first;
    first.index = 1;
    first.keySize = 32;
    first.key[31] = 1;
    auto second = first;
    assert(first == second);
    second.key[31] = 2;
    assert(!(first == second));
    second = first;
    second.index = 2;
    assert(!(first == second));

    Queue afterRestart;
    assert(!afterRestart.recent(2, 0));
    assert(!afterRestart.acknowledge(2, 9));
    const uint32_t nearWrap = UINT32_MAX - 30000;
    assert(afterRestart.add({10, 2}, nearWrap) == Admission::Added);
    assert(afterRestart.discover(2, nearWrap) == Discovery::Joined);
    assert(afterRestart.retry(nearWrap + Queue::retryMs, packet, true, expire));
    assert(packet.id == 10);
}
