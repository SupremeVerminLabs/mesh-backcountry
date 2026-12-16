#pragma once

#if BACKCOUNTRY_POC

#include "SinglePortModule.h"
#include "backcountry/GroupTable.h"
#include "concurrency/Lock.h"
#include "concurrency/OSThread.h"

/**
 * Backcountry group position relay.
 *
 * Every radio keeps the newest known position of each trip member, compared by that member's own timestamp, and
 * shares the table with radios it can hear in a one-hop digest on the trip channel. When a middle vehicle hears the
 * tail and later the lead, the lead learns where the tail was last seen, even though the two never had a live path.
 *
 * Positions learned this way are written to the node database and handed to the phone as ordinary position packets
 * stamped with the original fix time, so the stock app shows them on its map with an honest "last heard" age.
 */
class BackcountryModule : public SinglePortModule, private concurrency::OSThread
{
  public:
    BackcountryModule();

    /// A position packet arrived on some channel; trip-channel fixes are kept.
    void notePosition(NodeNum from, const meshtastic_Position &position, uint8_t channel);

    /// A member was heard again after a quiet spell: share what we know soon.
    void memberReturned() { quickDigestWanted = true; }

  protected:
    ProcessMessage handleReceived(const meshtastic_MeshPacket &mp) override;
    int32_t runOnce() override;

  private:
    using Table = backcountry::GroupTable<backcountry::maxDigestEntries>;

    Table table;
    concurrency::Lock lock;
    int tripIndex = -1;
    uint32_t nextDigest = 0;
    uint32_t lastDigest = 0;
    bool haveSentDigest = false;
    bool quickPending = false;
    uint8_t coveredCount = 0;
    volatile bool quickDigestWanted = false;

    uint32_t tripPrecision() const;
    void noteSelf(uint32_t now);
    void sendDigest(uint32_t now);
    void showOnPhone(const backcountry::GroupFix &fix);
};

/// True when this radio's own position is current enough to share on the trip channel.
bool backcountryPositionFresh();

extern BackcountryModule *backcountryModule;

#endif
