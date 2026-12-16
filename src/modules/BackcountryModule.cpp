#include "configuration.h"

#if BACKCOUNTRY_POC

#include "BackcountryModule.h"
#include "GPS.h"
#include "MeshService.h"
#include "NodeDB.h"
#include "RTC.h"
#include "Router.h"
#include "airtime.h"
#include "concurrency/LockGuard.h"
#include "main.h"
#include "mesh-pb-constants.h"
#include <pb_decode.h>
#include <pb_encode.h>

BackcountryModule *backcountryModule;

namespace
{
constexpr uint32_t tickMs = 2000;
constexpr uint32_t keepFixMs = 6UL * 60 * 60 * 1000;     // forget a member 6 hours after we last learned anything new
constexpr uint32_t quickGapMs = 20000;                   // never send digests closer together than this
constexpr uint32_t freshPositionSecs = 180;              // a position older than this is not shared as current
constexpr long periodicMinMs = 90000, periodicMaxMs = 120000;
constexpr long quickMinMs = 2000, quickMaxMs = 8000;

bool due(uint32_t now, uint32_t at)
{
    return static_cast<int32_t>(now - at) >= 0;
}

backcountry::GroupFix fixFrom(NodeNum node, const meshtastic_Position &position)
{
    backcountry::GroupFix fix;
    fix.node = node;
    fix.lat = position.latitude_i;
    fix.lon = position.longitude_i;
    fix.time = position.time;
    if (position.has_altitude)
        fix.alt = backcountry::clampAltitude(position.altitude);
    return fix;
}
} // namespace

bool backcountryPositionFresh()
{
    const meshtastic_NodeInfoLite *node = nodeDB->getMeshNode(nodeDB->getNodeNum());
    if (!node || !nodeDB->hasValidPosition(node))
        return false;
    if (config.position.fixed_position)
        return true; // a parked base camp radio still marks where it is
    if (gps && gpsStatus && gpsStatus->getHasLock())
        return true;
    // Positions from the phone count while they are recent.
    const uint32_t now = getValidTime(RTCQualityFromNet);
    return now && node->position.time && now >= node->position.time && now - node->position.time <= freshPositionSecs;
}

BackcountryModule::BackcountryModule()
    : SinglePortModule("backcountry", meshtastic_PortNum_PRIVATE_APP), concurrency::OSThread("Backcountry", tickMs)
{
}

uint32_t BackcountryModule::tripPrecision() const
{
    if (tripIndex < 0)
        return 0;
    const auto &settings = channels.getByIndex(tripIndex).settings;
    return settings.has_module_settings ? settings.module_settings.position_precision : 0;
}

void BackcountryModule::notePosition(NodeNum from, const meshtastic_Position &position, uint8_t channel)
{
    const int trip = service->getBackcountryChannel();
    if (trip < 0 || channel != trip || from == 0)
        return;
    const concurrency::LockGuard guard(&lock);
    const auto result = table.offer(fixFrom(from, position), millis());
    if (from == nodeDB->getNodeNum())
        return;
    if (result == Table::Offer::Added)
        quickDigestWanted = true; // someone new: tell the group what we know about them and everyone else
}

ProcessMessage BackcountryModule::handleReceived(const meshtastic_MeshPacket &mp)
{
    const int trip = service->getBackcountryChannel();
    if (trip < 0 || mp.channel != trip || isFromUs(&mp) || mp.via_mqtt ||
        mp.transport_mechanism != meshtastic_MeshPacket_TransportMechanism_TRANSPORT_LORA)
        return ProcessMessage::CONTINUE;

    backcountry::GroupFix received[backcountry::maxDigestEntries];
    size_t count = 0;
    if (!backcountry::decodeDigest(mp.decoded.payload.bytes, mp.decoded.payload.size, received, backcountry::maxDigestEntries,
                                   count)) {
        LOG_DEBUG("Backcountry ignored a group digest it could not read from %08x", mp.from);
        return ProcessMessage::CONTINUE;
    }

    const NodeNum self = nodeDB->getNodeNum();
    backcountry::GroupFix learned[backcountry::maxDigestEntries];
    size_t learnedCount = 0;
    {
        const concurrency::LockGuard guard(&lock);
        const uint32_t now = millis();
        for (size_t i = 0; i < count; ++i) {
            if (received[i].node == self)
                continue; // we know where we are better than anyone else does
            const auto result = table.offer(received[i], now);
            if (result == Table::Offer::Added || result == Table::Offer::Newer)
                learned[learnedCount++] = received[i];
        }
        if (table.coveredBy(received, count)) {
            if (coveredCount < 255)
                ++coveredCount; // a neighbour already said everything we would say
        } else {
            quickDigestWanted = true; // they are missing something we know
        }
    }

    LOG_DEBUG("Backcountry digest from %08x: %u fixes, %u newer", mp.from, (unsigned)count, (unsigned)learnedCount);
    for (size_t i = 0; i < learnedCount; ++i) {
        service->enrollBackcountryPeer(learned[i].node);
        showOnPhone(learned[i]);
    }
    return ProcessMessage::CONTINUE;
}

void BackcountryModule::showOnPhone(const backcountry::GroupFix &fix)
{
    const meshtastic_NodeInfoLite *node = nodeDB->getMeshNode(fix.node);
    if (!node)
        return; // never heard of them; the phone would have nothing to attach the pin to
    if (node->has_position && node->position.time >= fix.time)
        return; // the radio already has this fix or a newer one

    meshtastic_Position position = meshtastic_Position_init_zero;
    position.has_latitude_i = true;
    position.latitude_i = fix.lat;
    position.has_longitude_i = true;
    position.longitude_i = fix.lon;
    position.time = fix.time;
    if (fix.alt != backcountry::GroupFix::noAltitude) {
        position.has_altitude = true;
        position.altitude = fix.alt;
    }
    position.precision_bits = tripPrecision();
    position.location_source = meshtastic_Position_LocSource_LOC_INTERNAL;

    nodeDB->updatePosition(fix.node, position, RX_SRC_RADIO);

    // Hand the phone an ordinary position packet so the stock app moves the pin. It is stamped with the time of the
    // fix, not the time we heard it, so the app shows how old the spot really is.
    meshtastic_MeshPacket *p = packetPool.allocZeroed();
    if (!p)
        return;
    p->from = fix.node;
    p->to = NODENUM_BROADCAST;
    p->id = generatePacketId();
    p->channel = tripIndex >= 0 ? tripIndex : 0;
    p->rx_time = fix.time;
    p->hop_start = 0;
    p->hop_limit = 0;
    p->transport_mechanism = meshtastic_MeshPacket_TransportMechanism_TRANSPORT_LORA;
    p->which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    p->decoded.portnum = meshtastic_PortNum_POSITION_APP;
    p->decoded.payload.size =
        pb_encode_to_bytes(p->decoded.payload.bytes, sizeof(p->decoded.payload.bytes), &meshtastic_Position_msg, &position);
    if (p->decoded.payload.size == 0) {
        packetPool.release(p);
        return;
    }
    service->sendToPhone(p);
}

void BackcountryModule::sendDigest(uint32_t now)
{
    meshtastic_MeshPacket *p = allocDataPacket();
    if (!p)
        return;
    {
        const concurrency::LockGuard guard(&lock);
        p->decoded.payload.size = table.encode(p->decoded.payload.bytes, sizeof(p->decoded.payload.bytes));
    }
    if (p->decoded.payload.size == 0) {
        packetPool.release(p);
        return;
    }
    p->to = NODENUM_BROADCAST;
    p->channel = tripIndex;
    p->hop_limit = 0; // neighbours only; every radio re-shares on its own schedule
    p->want_ack = false;
    p->priority = meshtastic_MeshPacket_Priority_BACKGROUND;
    LOG_INFO("Backcountry sending group digest (%u bytes)", (unsigned)p->decoded.payload.size);
    service->sendToMesh(p, RX_SRC_LOCAL, false);
    lastDigest = now;
    haveSentDigest = true;
}

int32_t BackcountryModule::runOnce()
{
    const uint32_t now = millis();
    const int trip = service->getBackcountryChannel();
    if (trip != tripIndex) {
        const concurrency::LockGuard guard(&lock);
        table.clear();
        tripIndex = trip;
        coveredCount = 0;
        quickDigestWanted = false;
        quickPending = false;
        nextDigest = now + random(periodicMinMs, periodicMaxMs);
    }
    if (tripIndex < 0)
        return tickMs;

    const NodeNum self = nodeDB->getNodeNum();
    bool others;
    {
        const concurrency::LockGuard guard(&lock);
        table.expire(now, keepFixMs);
        others = table.hasOthers(self);
    }

    if (quickDigestWanted) {
        quickDigestWanted = false;
        const uint32_t soon = now + random(quickMinMs, quickMaxMs);
        if (!due(soon, nextDigest)) {
            nextDigest = soon;
            quickPending = true;
        }
    }

    if (!due(now, nextDigest))
        return tickMs;
    if (haveSentDigest && now - lastDigest < quickGapMs) {
        nextDigest = lastDigest + quickGapMs; // keep any quick request, just not back to back
        return tickMs;
    }

    // Trickle-style: if a neighbour already broadcast everything we know since our last turn, skip a routine round.
    // A quick send asked for because someone is missing news still goes.
    const bool redundant = coveredCount > 0 && !quickPending;
    coveredCount = 0;
    quickPending = false;
    nextDigest = now + random(periodicMinMs, periodicMaxMs);

    if (redundant || !others)
        return tickMs;
    if (!service->anyBackcountryPeerRecent())
        return tickMs; // nobody to hear it
    if (!airTime->isTxAllowedChannelUtil(true) || !airTime->isTxAllowedAirUtil())
        return tickMs;

    sendDigest(now);
    return tickMs;
}

#endif
