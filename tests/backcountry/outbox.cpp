#include "backcountry/Outbox.h"
#include <cassert>

struct Packet {
    uint32_t id;
    uint32_t to;
};
using Queue = backcountry::Outbox<Packet>;
using Admission = Queue::Admission;

int main()
{
    constexpr uint32_t roster[5] = {1, 2, 3, 4, 5};
    Queue queue(roster);
    Packet packet{};
    unsigned expired = 0;
    auto expire = [&](uint32_t id) {
        assert(id > 0);
        ++expired;
    };
    assert(queue.member(5) && !queue.member(6) && !queue.member(0));
    assert(queue.add({1, 2}, 1) == Admission::Added);
    assert(queue.add({1, 2}, 2) == Admission::Duplicate);
    assert(!queue.acknowledge(3, 1));
    assert(!queue.retry(150000, packet, true, expire));
    assert(queue.heard(2, 150000));
    assert(!queue.heard(2, 150001));
    assert(!queue.retry(150002, packet, false, expire));
    assert(queue.retry(150002, packet, true, expire));
    assert(packet.id == 1 && packet.to == 2);
    assert(!queue.retry(155002, packet, true, expire));
    assert(queue.acknowledge(2, 1));
    assert(!queue.acknowledge(2, 1));
    for (unsigned i = 1; i <= Queue::capacity; ++i)
        assert(queue.add({i, 2}, 160000) == Admission::Added);
    assert(queue.add({9, 2}, 160001) == Admission::Full);
    assert(!queue.retry(330001, packet, true, expire));
    assert(!queue.recent(2, 330001));
    assert(!queue.retry(160000 + Queue::lifetimeMs, packet, false, expire));
    assert(expired == Queue::capacity);
    assert(queue.add({9, 2}, 2000000) == Admission::Added);

    Queue afterRestart(roster);
    assert(!afterRestart.recent(2, 0));
    assert(!afterRestart.acknowledge(2, 9));
    const uint32_t nearWrap = UINT32_MAX - 30000;
    assert(afterRestart.add({10, 2}, nearWrap) == Admission::Added);
    assert(afterRestart.heard(2, nearWrap));
    assert(afterRestart.retry(nearWrap + Queue::retryMs, packet, true, expire));
    assert(packet.id == 10);
}
