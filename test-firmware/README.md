# Backcountry trip firmware

Use one image per board model. To start a trip, create and share a private
channel named exactly `Backcountry` through the stock Meshtastic app. Use a
fresh random key and matching region, modem preset, and frequency settings
across all radios. Leave the radios in range together for discovery, then send
a test direct message each way before setting out.

| Hardware | Image | PlatformIO target |
| --- | --- | --- |
| LilyGO T-Beam v1.0, ESP32 + SX127x | [Factory BIN](tbeam-backcountry-unconfigured.factory.bin) | `tbeam-backcountry` |
| RAKwireless RAK4631 WisBlock | [UF2](rak4631-backcountry-unconfigured.uf2) | `rak4631-backcountry` |

Both files are built from source commit `817797c29`. The filename suffix
`unconfigured` means the images ship without a shared trip key. Configure that
in the stock app after flashing. Test results cover compilation and the host
outbox suite. Bench validation still requires the radios.

### LilyGO T-Beam v1.0

Connect the board over USB and use `esptool` to write the factory BIN at
offset `0x0`. Replace `PORT` with the board's serial port.

```sh
esptool --chip esp32 --port PORT write_flash 0x0 tbeam-backcountry-unconfigured.factory.bin
```

### RAK4631 WisBlock

Confirm that the core is labeled **RAK4631**. With a Meshtastic-compatible
UF2 bootloader, connect by USB, double-press Reset, and copy the UF2 to the
bootloader drive. The board should reboot after the copy. Peer discovery works
without GPS. Position reporting needs a compatible GPS module, such as the
RAK12500.

### Verification and trip setup

Check the downloads with `sha256sum -c SHA256SUMS`. See
[BACKCOUNTRY.md](../BACKCOUNTRY.md) for setup, expected queue behavior and the
bench procedure.
