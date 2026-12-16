#include "backcountry/GroupTable.h"
#include <cassert>
#include <cstring>

using namespace backcountry;
using Table = GroupTable<12>;

static GroupFix fix(uint32_t node, uint32_t time, int32_t lat = 389000000, int32_t lon = -1208000000, int16_t alt = 800)
{
    GroupFix f;
    f.node = node;
    f.time = time;
    f.lat = lat;
    f.lon = lon;
    f.alt = alt;
    return f;
}

int main()
{
    Table table;

    // Fixes without a timestamp or node are never kept, because they cannot be compared.
    assert(table.offer(fix(0, 100), 0) == Table::Offer::Ignored);
    assert(table.offer(fix(2, 0), 0) == Table::Offer::Ignored);

    // Newest timestamp wins per member.
    assert(table.offer(fix(2, 100), 0) == Table::Offer::Added);
    assert(table.offer(fix(2, 100), 1) == Table::Offer::Same);
    assert(table.offer(fix(2, 90), 2) == Table::Offer::Older);
    assert(table.offer(fix(2, 110, 1, 2), 3) == Table::Offer::Newer);
    assert(table.find(2)->time == 110 && table.find(2)->lat == 1 && table.find(2)->lon == 2);
    assert(!table.hasOthers(2) && table.hasOthers(3));

    // Round trip through the wire format, newest first.
    assert(table.offer(fix(3, 120, -5, -6, -40), 4) == Table::Offer::Added);
    uint8_t buf[233];
    size_t len = table.encode(buf, sizeof(buf));
    assert(len == digestHeader + 2 * digestEntrySize);
    GroupFix decoded[maxDigestEntries];
    size_t count = 0;
    assert(decodeDigest(buf, len, decoded, maxDigestEntries, count) && count == 2);
    assert(decoded[0].node == 3 && decoded[0].time == 120 && decoded[0].lat == -5 && decoded[0].lon == -6 &&
           decoded[0].alt == -40);
    assert(decoded[1].node == 2 && decoded[1].time == 110);

    // Malformed digests are rejected.
    assert(!decodeDigest(buf, len - 1, decoded, maxDigestEntries, count) && count == 0);
    buf[2] = 9;
    assert(!decodeDigest(buf, len, decoded, maxDigestEntries, count));
    buf[2] = digestVersion;
    buf[3] = 200;
    assert(!decodeDigest(buf, len, decoded, maxDigestEntries, count));
    buf[3] = 2;
    assert(!decodeDigest(nullptr, 0, decoded, maxDigestEntries, count));

    // Coverage: a neighbour that already has everything we know (or newer) suppresses our digest.
    GroupFix theirs[2] = {fix(2, 110), fix(3, 125)};
    assert(table.coveredBy(theirs, 2));
    theirs[1] = fix(3, 119);
    assert(!table.coveredBy(theirs, 2));
    assert(!table.coveredBy(theirs, 1));

    // Ridgeline relay: middle hears tail, later lead hears middle and learns tail's fix.
    Table lead, middle;
    assert(middle.offer(fix(0x7a11, 500), 1000) == Table::Offer::Added); // tail's fix heard by middle
    len = middle.encode(buf, sizeof(buf));
    assert(decodeDigest(buf, len, decoded, maxDigestEntries, count) && count == 1);
    assert(lead.offer(decoded[0], 9000) == Table::Offer::Added);
    assert(lead.find(0x7a11)->time == 500);

    // A full table makes room by dropping the stalest member, never a fresher one.
    Table full;
    for (uint32_t n = 1; n <= Table::capacity; ++n)
        assert(full.offer(fix(n, 1000 + n), 0) == Table::Offer::Added);
    assert(full.offer(fix(99, 500), 0) == Table::Offer::Ignored);
    assert(full.offer(fix(99, 5000), 0) == Table::Offer::Added);
    assert(!full.find(1) && full.find(99));
    assert(full.size() == Table::capacity);
    len = full.encode(buf, sizeof(buf));
    assert(len == digestHeader + maxDigestEntries * digestEntrySize && len <= 233);

    // A short buffer limits the entries written.
    assert(full.encode(buf, digestHeader + digestEntrySize) == digestHeader + digestEntrySize);
    assert(decodeDigest(buf, digestHeader + digestEntrySize, decoded, maxDigestEntries, count) && count == 1);
    assert(decoded[0].node == 99);
    assert(full.encode(buf, 3) == 0);
    Table none;
    assert(none.encode(buf, sizeof(buf)) == 0);

    // Expiry.
    full.expire(6 * 3600 * 1000u, 6 * 3600 * 1000u);
    assert(full.size() == 0);

    // Precision rounding matches the stock firmware: low bits cleared, then centred in the cell.
    assert(truncateCoordinate(389123456, 32) == 389123456);
    assert(truncateCoordinate(389123456, 0) == 389123456);
    const int32_t rounded = truncateCoordinate(389123456, 16);
    assert((static_cast<uint32_t>(rounded) & 0xFFFF) == 0x8000);
    assert((static_cast<uint32_t>(rounded) >> 16) == (static_cast<uint32_t>(389123456) >> 16));
    const int32_t negative = truncateCoordinate(-1208123456, 13);
    assert((static_cast<uint32_t>(negative) >> 19) == (static_cast<uint32_t>(-1208123456) >> 19));

    assert(clampAltitude(100000) == INT16_MAX);
    assert(clampAltitude(-100000) == GroupFix::noAltitude + 1);
    assert(clampAltitude(1234) == 1234);
    return 0;
}
