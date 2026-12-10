# Meshtastic Backcountry proof of concept

Base firmware is Meshtastic v2.7.15.567b8ea, commit
`567b8ea1c2b2d100c24b0d6cbc437ec89fae0a56`. The experimental target is
`tbeam-backcountry` for a GPS-equipped LilyGO T-Beam v1.0 with an SX127x radio.

## Architecture assessment

| Upstream component | Phase 1 use |
| --- | --- |
| GPS, GPSStatus, NodeDB and PositionModule | Keep GPS acquisition, fix reporting, node map and POSITION_APP encoding. Override the scheduled broadcast interval and skip scheduled broadcasts without a valid GPS fix. |
| PhoneAPI and MeshService | Use the existing BLE client protocol. Capture decoded outgoing text DMs between roster members before the router can mutate or release the packet. |
| RoutingModule and ReliableRouter | Observe decoded LoRa frames and use existing ACKs, short-term retry, encryption, channel selection and forwarding. Require a success ROUTING_APP frame to the local node with the expected destination as sender and original ID as request ID. |
| NextHopRouter and PacketHistory | Retry with the original packet ID. Receiving firmware normally suppresses repeated message display and can ACK a repeated directly received DM. History is bounded. |
| AirTime and radio interface | Keep regulatory checks and normal radio queue and channel arbitration. Gate background retry on available queue space and channel utilization. |

## Phase 1 implementation and evaluation plan

1. Pin upstream and create one experimental hardware target. Establish baseline BLE, GPS, DM and ACK behavior with paired stock clients.
2. Add a shared compile-time roster and observe decoded direct LoRa traffic. Run periodic GPS broadcasts at a nominal 60-second interval using the upstream position scheduler.
3. Retain up to eight text DMs per sender in RAM and send the initial packet through normal routing. Retry pending messages after a two-minute per-message cooldown when the destination has been heard directly in the last three minutes. Allow at most one background retry every five seconds. Expire entries after 30 minutes. Reject new DMs when full and preserve admitted messages.
4. Run the host checks and target build, then run the bench matrix below. Repeat the recovery test ten times. Compare with the stock target using the same RF setup and report the observed delivery rate, recovery latency, duplicate count and GPS intervals before deciding whether to extend the prototype.

## Build and setup

1. Start from the `backcountry-poc` branch. If using the patch, check out the pinned upstream tag and run `git am /path/to/backcountry.patch`. Run `git submodule update --init --recursive`.
2. Obtain up to five node numbers from the existing app or Meshtastic CLI. Replace the zeros in `src/backcountry/Roster.h` with the corresponding 32-bit hexadecimal values, including each radio's own ID in the shared list. Leave unused slots zero. A zero-filled roster leaves the outbox inactive.
3. Install PlatformIO Core 6.1.19 in a Python virtual environment. From the repository root run `pio run -e tbeam-backcountry`, then `pio run -e tbeam-backcountry -t upload --upload-port /dev/ttyUSB0` with the appropriate serial port. Use the upload target to write the generated ESP32 images at their required offsets.
4. Pair stock Meshtastic apps. Give the radios matching channel, modem and region settings. Use CLIENT role, enabled onboard GPS, a 10-second GPS update interval, fixed position disabled, smart position disabled, and a channel with position sharing enabled. Disable MQTT and independent application or module traffic for the baseline measurements. Capture serial logs at 115200 baud.

## Automated check

```sh
g++ -std=c++11 -Wall -Wextra -Werror -Isrc tests/backcountry/outbox.cpp -o /tmp/backcountry-outbox
/tmp/backcountry-outbox
```

This checks admission, duplicates, wrong-sender ACK rejection, correct ACK removal, recovery, retry gating, capacity, expiry, reboot state and timer wrap. Compile and flash tests cover separate integration concerns.

## Bench procedure

Use two rostered radios A and B, each paired to its own stock app. Add a rostered C for the group test and a non-rostered radio for the control. Use RF shielding or a controlled attenuation setup for outage tests. Keep both antennas connected. First verify that A and B can exchange NodeInfo and ordinary DMs with the link open.

| Case | Action and expected observation |
| --- | --- |
| Normal | Send a uniquely numbered text DM A to B. B displays it once. A logs `Backcountry retained` and `Backcountry delivered` with the same ID and B's node number. Check each rostered pair and confirm a non-rostered DM takes the stock path. |
| Loss and recovery | Block A↔B until A's last sighting is older than three minutes. Send three numbered DMs and wait for upstream short-term retries to end. Verify they stay pending without a delivery log. Restore RF and wait for a decoded direct frame from B, or send a channel message from B to trigger one. Expect queued retries under their original packet IDs. With an idle channel and cooldown elapsed, expect the first retry within one five-second pacing window of renewed contact, plus normal radio scheduling. Record restoration-to-ACK latencies and any failures. |
| Duplicate | Use a bidirectional RF test setup that can temporarily suppress B→A after B has received a DM, leaving A→B open. Restore B→A and trigger a direct B frame. Verify retries reuse the same ID, B displays a single message while packet history is resident, and A records delivery only after B's ACK reaches A. |
| Capacity and expiry | While isolated, send nine uniquely numbered DMs from A within 30 minutes. Verify eight admissions and a rejection. Recover and count eight delivery ACKs, then send another DM. Repeat with a >30-minute outage and verify expiry logs and no late retries for expired IDs. |
| Restart | Queue a DM while isolated and restart A. Reconnect and verify the previous ID is not retried, then send a fresh DM and confirm delivery. Separately restart B after it displays an unacknowledged DM and record whether the retry appears again. |
| GPS | With clear sky and an idle channel, capture ten GPS packet timestamps on B. Expect roughly 60 seconds between scheduled packets after A acquires a fix, allowing scheduler and radio jitter. Shield GPS while leaving LoRa open, wait for upstream fix-loss detection, and verify scheduled position packets stop. Restore sky view and confirm reporting resumes after a valid fix. |

## Changes and limitations

Outbox eligibility is scoped to phone-originated, decoded TEXT_MESSAGE_APP DMs between configured members. Group broadcasts retain upstream semantics. A decoded direct frame provides a hint about link recovery. Silence, stale node information, asymmetric RF and lost ACKs can delay delivery. Destination ACK means reception at the radio protocol layer. Companion apps can show an upstream timeout before a later ACK, and their status and dedup behavior should be measured independently. Serial delivery logs report the outbox's state. Duplicate suppression relies on upstream packet history and may fail after receiver restart or eviction. The roster is a scope filter and relies on the upstream channel and identity trust model. Scheduled GPS sends are best effort and may slip with RF activity, GPS loss or airtime restrictions. Upstream solicited position responses and other packet classes follow their existing paths. The prototype preserves normal BLE and protobuf interfaces and makes no flash schema changes. Validate on bench radios before using the firmware in the field.

## Future dependencies

| Objective | Approach and dependencies |
| --- | --- |
| Fixed synchronized slots | Assign slots from the roster, estimate worst-case LoRa airtime and add guard time for uncertainty. Require a common epoch and slot ownership rules. |
| GPS-independent time | Timestamp peer beacons, estimate offset and drift against monotonic clocks, and define holdover and resynchronization after partition. |
| Scheduling all traffic | Place a shared scheduler at radio TX arbitration. Account for ACK deadlines, native retransmits, duty limits, priority and contention fallback. |
| Persistent outbox | Use a versioned flash journal with bounded writes, atomic recovery, expiry rules without wall time and replay-safe message IDs. |
| Distributed store-and-forward | Define custody, end-to-end destination ACKs, hop/age limits, relay capacity and deduplication across partitions. |
| Historical positions | Define bounded local sample history, time provenance, missing-range requests and rate limits. |
| Adaptive reporting | Reuse smart-position motion and threshold logic once position freshness and scheduling behavior are measured. |
| App delivery status | Add capability discovery and explicit queue, expiry and destination delivery events. Requires compatible phone changes or negotiated extensions. |
| Additional boards | Evaluate GPS acquisition, power and sleep, RAM, radio drivers and build coverage for each target. |

## RAK4631 WisBlock test build

The separate `rak4631-backcountry` target inherits upstream's `rak4631` support.
Check the core module label before flashing. GPS reporting requires a supported
WisBlock GPS module, such as the RAK12500. Build with:

```sh
pio run -e rak4631-backcountry
```

Use `.pio/build/rak4631-backcountry/firmware.uf2` with the Meshtastic-compatible
UF2 bootloader. Connect a data-capable USB cable, double-press reset, and copy
the UF2 to the bootloader drive. The board should reboot after the copy.
With an empty roster, use this image for boot, pairing, radio and GPS checks.
For outbox tests, fill in the same roster on both boards and rebuild each target.

This target has the same hardware validation matrix as the T-Beam and requires
separate bench results, including GPS detection and behavior across radio restart.
