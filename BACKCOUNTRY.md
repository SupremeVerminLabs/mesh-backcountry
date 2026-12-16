# Meshtastic Backcountry proof of concept

This experimental firmware uses the stock Meshtastic app to set up a small
off-road group. It supports the GPS-equipped LilyGO T-Beam v1.0 (ESP32 + SX127x)
and the RAK4631 WisBlock with a Meshtastic-compatible UF2 bootloader. The
RAK4631 can discover peers and queue DMs with or without a supported GPS module.
The base firmware is Meshtastic v2.7.15.567b8ea, commit
`567b8ea1c2b2d100c24b0d6cbc437ec89fae0a56`.

## Before the trip

1. Flash the same Backcountry build on each radio of a given model. The
   [test firmware folder](https://github.com/SupremeVerminLabs/mesh-backcountry/tree/test-firmware/test-firmware)
   has board-specific images and flashing instructions.
2. In the stock app, configure each radio for your region and the same modem
   preset and frequency slot. Use the CLIENT role for this trial. Give each radio
   a recognizable short name, such as LEAD or TAIL.
3. Have the trip lead create one enabled channel named exactly `Backcountry`
   with a freshly generated random 128-bit or 256-bit key. Use the app's channel
   QR code to share the configuration privately with the group. Keep an existing
   primary channel if everyone already uses matching radio settings, or import
   the same trip configuration on all radios. Keep MQTT off for the trial.
   Enable position sharing on the trip channel if wanted and enable onboard GPS
   on GPS-equipped radios.
4. Wait together while the radios exchange presence packets. Typically this
   takes less than 90 seconds on an idle channel. Confirm with a test DM in
   each direction. In serial logs at 115200 baud, `Backcountry discovered`
   identifies enrolled peers, and `Backcountry retained` followed by
   `Backcountry delivered` confirms that the DM used the outbox.
5. During the trip, send ordinary direct messages in the app. Use channel
   broadcasts for messages everyone should see immediately. Broadcasts follow
   stock delivery behavior. Share a fresh channel key for a new trip. A change
   to the selected channel slot or key clears the old membership and outbox.

The trip channel must have an explicit key. The firmware rejects duplicate
enabled channels named `Backcountry`, no-key and inherited-key settings,
all-zero keys, and the built-in public default and event keys. Channel settings
use Meshtastic's normal saved configuration, so a radio discovers its peers again
after a restart. Membership and pending messages are held in RAM.

## What the radio does

- **Discovery.** A radio sends an ordinary, one-hop NodeInfo broadcast on the
  trip channel at startup and every 65–85 seconds, subject to airtime. Each
  participant enrolls up to twelve peers (a group of thirteen radios). A
  received NodeInfo must resolve to the trip channel and the peer's public key
  in the node database. A member named in a group position digest is also
  enrolled when its public key is already known, so radios that only meet
  through a middle vehicle still treat each other as members. A peer stays
  enrolled while out of contact. Any trip traffic from a member, direct or
  relayed, or a PKI packet addressed to this radio refreshes that member's
  three-minute recency window.
- **DM recovery.** The sender tries a text DM immediately using the existing
  Meshtastic PKI path. For a discovered peer, it keeps a copy for up to 30 minutes
  in an eight-message RAM outbox. The same packet ID is reused. Background
  retry waits until the member has been heard recently, directly or through a
  relay, then applies a two-minute cooldown per message, airtime, and radio
  queue space. Retries are paced at least five seconds apart. A middle radio
  that already relayed the first copy forwards the retry again when it hears it
  straight from the sender (stock Meshtastic behaviour). When the outbox is
  full, a new DM is still sent once; it is just not held for retry.
- **Acknowledgment.** An explicit successful routing ACK addressed to the sender
  and matching the expected destination node and original packet ID completes
  the outbox entry. The ACK follows Meshtastic's routing path and indicates
  reception by the destination radio. The phone might show an upstream timeout
  before a later success ACK.
- **Position on the trip channel.** With position sharing allowed on the trip
  channel and a current position (GPS lock, a fixed position, or a phone
  position less than three minutes old), the radio sends its position on that
  channel about once a minute, subject to airtime. This timer is separate from
  the stock one.
- **Position on the main channel.** Stock periodic and smart position sharing
  work as normal on the first channel that allows positions. If that channel
  is the trip channel, the one-minute trip timer covers it instead.
- **Group position relay.** Each radio keeps the newest known position of up
  to twelve members, compared by each member's own timestamp, so no shared
  clock is needed. It shares that table with radios in direct range as a
  compact one-hop digest on the trip channel (portnum PRIVATE_APP, at most 220
  bytes). A digest goes out a few seconds after a member comes back into range,
  and otherwise every 90–120 seconds while there is news to share and someone
  to hear it. A routine digest is skipped when a neighbour has just broadcast
  everything this radio knows. When the lead hears from the middle vehicle, it
  learns where the tail was last seen, even if the lead and tail never had a
  path. Relayed spots go into the node database and to the phone as ordinary
  position packets stamped with the original fix time, so the stock app moves
  the pin and shows its true age. Entries are forgotten six hours after
  nothing newer arrived, and the table is cleared when the trip channel
  changes. Radios without this firmware ignore the digest.

The trip channel key controls access to group discovery and position digests,
and the stock PKI mechanism encrypts the eligible text DMs. Use a unique key
for each group and share it only with that group.

### Limits of this version

- A held DM is retried by its sender only, so it crosses one middle radio
  reliably. A chain of two or more middle radios that each heard the first copy
  may not forward a retry. Carrying a message across a gap would need relay
  custody, which is not built.
- Relayed spots are only shown for members this radio has heard of before, for
  example while everyone was together at the trailhead.
- The group table and digest hold twelve members. A larger group keeps the
  newest twelve.
- Digests add airtime. On slow presets with many radios, expect them to be
  delayed by the airtime limits rather than to crowd out messages.
- This build stays on Meshtastic 2.7.15. Moving to the current stock release
  (2.7.25 or 2.8.0) is a separate step, because it needs its own bench test.

## Build

Install PlatformIO Core 6.1.19 in a Python virtual environment. From the
repository root:

```sh
git submodule update --init --recursive
pio run -e tbeam-backcountry
pio run -e rak4631-backcountry
```

The T-Beam factory image is `.pio/build/tbeam-backcountry/firmware.factory.bin`.
Flash it with esptool at offset `0x0`, or use PlatformIO's upload target. The
RAK4631 image is `.pio/build/rak4631-backcountry/firmware.uf2`. Double-press
Reset and copy it to the UF2 bootloader drive. Verify the WisBlock core is
marked RAK4631 before flashing.

## Architecture and implementation

| Upstream component                             | Reuse                                                                                                                                                                                                                                                                                                             |
| ---------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Channels, PhoneAPI, and saved configuration    | Stock app configures and shares the trip channel. The firmware matches its name and explicit PSK and clears RAM state if the channel identity changes.                                                                                                                                                            |
| NodeInfo, GPS, NodeDB, and PositionModule      | Standard NodeInfo announces identity and exchanges keys. Native GPS acquisition, position packets, precision controls, and the app map remain in use.                                                                                                                                                             |
| MeshService, ReliableRouter, and NextHopRouter | MeshService retains eligible phone-originated DMs. Native routing, packet IDs, PKI, ACKs, and duplicate filtering carry them. A PKI DM whose first attempt arrived before the peer key was available can be delivered on the first retry that decodes. A previously decoded DM is suppressed and can be re-ACKed. |
| AirTime and radio interface                    | The background scheduler respects channel utilization, TX queue space, and ordinary radio limits.                                                                                                                                                                                                                 |

The compiled-roster prototype established bounded DM retention. This iteration
replaces that roster with trip-channel discovery and verifies that both target
builds can be produced without per-radio firmware inputs. Bench testing is the
next step before using it on a trip.

## Validation

Run the deterministic host tests:

```sh
g++ -std=c++11 -Wall -Wextra -Werror -Isrc tests/backcountry/outbox.cpp -o /tmp/backcountry-outbox
/tmp/backcountry-outbox
g++ -std=c++11 -Wall -Wextra -Werror -Isrc tests/backcountry/group.cpp -o /tmp/backcountry-group
/tmp/backcountry-group
```

The Backcountry GitHub Actions workflow runs both and builds the T-Beam and
RAK4631 images on every push to the branch.

Use two flashed radios paired to stock apps, with antennas connected. A third
radio on a wrong-key channel can serve as a control. For outage tests use
shielding or attenuation and keep both antennas connected. Collect serial logs
at 115200 baud.

| Case                       | Procedure and expected observation                                                                                                                                                                                                                                                                                                         |
| -------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Provisioning and isolation | Import the same trip QR code on A and B, allowing either board model. Confirm mutual discovery with or without GPS. Use the same channel name but a different key on C. Its traffic must leave A and B's member and retry state unchanged. Also try disabling the channel, setting no key, and using a duplicate enabled channel name.     |
| Normal and recovery        | Check DMs in both directions. Isolate B until its recency window expires. Send three numbered DMs to B and let native retries finish. Restore the link and wait for a trip beacon or a position packet. Check retries reuse the original IDs and the sender logs a destination ACK for each. Record restoration-to-ACK time in ten trials. |
| Delayed key exchange       | Have A discover B before B learns A’s key. Send a DM and verify that a retry is delivered to B’s app after B learns A’s key, before the outbox reports delivery.                                                                                                                                                                           |
| Duplicate                  | Block the reverse path after B receives a DM. Restore it and wait for renewed contact. Verify a retry is re-ACKed and B shows one copy while its packet history still contains that ID. Watch for different behavior after receiver restart.                                                                                               |
| Capacity                   | While isolated, send nine eligible DMs within 30 minutes. Check eight admissions and that the ninth is sent once with a "sending without retry" log. Restore connectivity and verify acknowledged entries free space. Separately wait past 30 minutes and look for expiry.                                                                 |
| Ridgeline relay            | Three radios A, B, C in a line where A and C cannot hear each other. Confirm C's pin on A's phone moves within about two minutes of C moving, with C's own fix time, and the reverse. Serial logs show `Backcountry digest from`.                                                                                                          |
| Retry through a relay      | Same line. Send a DM from A to C while B is out of range of both. Bring B between them and confirm C receives it and A logs delivery.                                                                                                                                                                                                      |
| Main channel position      | With a trip channel and a primary channel that allows positions, confirm the primary channel gets stock position broadcasts and the trip channel gets one-minute updates.                                                                                                                                                                  |
| Mixed group                | Add a radio on stock firmware with the same trip channel. It must keep working with the stock app and ignore digests.                                                                                                                                                                                                                      |
| Restart and new trip       | Restart the sender with a pending DM and check that it rediscovers peers without replaying the old ID. Change the trip key in the same slot and confirm peers and pending data from the earlier trip are cleared.                                                                                                                          |
| GPS                        | With a fix and position sharing active, compare timestamps for ten packets on the private channel. Observe fix loss and recovery while keeping LoRa available. Confirm a GPS-less member can still announce itself and receive DMs.                                                                                                        |

Duplicate suppression depends on bounded upstream packet history. Companion-app
status display and RF performance need hardware validation. Regional duty-cycle
limits and slow LoRa presets can lengthen discovery and retry timing. For the
bench trial, set your region and use the same modem preset on every radio.

## Future dependencies

| Objective                                      | Approach and dependencies                                                                                                                         |
| ---------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------- |
| Fixed slots and scheduling across packet types | Assign slots from group membership and schedule at radio TX arbitration with guard time, airtime budgets, ACK deadlines, and contention fallback. |
| GPS-independent time                           | Exchange monotonic clock measurements, estimate drift, and handle holdover and partition recovery.                                                |
| Durable queues                                 | Use a bounded, versioned flash journal with atomic recovery, expiry without wall time, and replay-safe IDs.                                       |
| Relay custody                                  | Define custody, end-to-end acknowledgment, copy limits, expiry, deduplication, and privacy before storing other people's messages.                |
| Historical positions                           | Retain bounded local samples and define provenance and missing-range synchronization.                                                             |
| Adaptive position and app status               | Reuse motion thresholds where possible and negotiate explicit delivery events with compatible clients.                                            |
| More hardware                                  | Qualify GPS, power behavior, radio drivers, flash, and RAM for each target.                                                                       |
