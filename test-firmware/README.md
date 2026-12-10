# Backcountry test firmware

Both images compiled successfully and have an empty group roster. They are ready
for boot, pairing, radio, and GPS smoke tests. Hardware behavior still needs
bench validation.

| Hardware | Image | Build target | Source commit |
| --- | --- | --- | --- |
| LilyGO T-Beam v1.0, ESP32 + SX127x | [Factory BIN](tbeam-backcountry-unconfigured.factory.bin) | `tbeam-backcountry` | `60fb294758df8056d0a2a65d9515eac6beac70b4` |
| RAKwireless RAK4631 WisBlock | [UF2](rak4631-backcountry-unconfigured.uf2) | `rak4631-backcountry` | `8150da06c16d429ba3dc2849c06dd1b653878eec` |

### LilyGO T-Beam v1.0

Connect the board over USB and use `esptool` to write the factory BIN at
offset `0x0`. Replace `PORT` with the board's serial port.

```sh
esptool --chip esp32 --port PORT write_flash 0x0 tbeam-backcountry-unconfigured.factory.bin
```

### RAK4631 WisBlock

Confirm that the core module is labeled **RAK4631**. With a Meshtastic-compatible
UF2 bootloader, connect by USB, double-press Reset, and copy the UF2 to the
bootloader drive. The board should reboot after the copy. GPS reporting requires
a compatible GPS module, such as the RAK12500.

### Checksums and group tests

Check the downloads with `sha256sum -c SHA256SUMS`. For queued DM testing,
enter the same group node IDs in `src/backcountry/Roster.h` and rebuild each
target. See [BACKCOUNTRY.md](../BACKCOUNTRY.md) for build instructions and the
bench procedure.
