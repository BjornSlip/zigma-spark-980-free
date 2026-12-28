# iHub X8 Argentina — Issue 64

[All robot variants](README.md) · Evidence date: 2026-12-27 · Installer profile: `ihub-x8-issue64-kernel16`

## 1. Summary and compatibility

The reporter's iHub X8 has the direct Linux 4.14.14 **#16** base and the exact RoboJet Issue 08 app/navigation pair. This is a different firmware combination from the [iHub X8 Issue 40](abir-x8-issue40.md) Puron pair and the [ABIR X8 Issue 12](abir-x8-issue12.md) kernel #20 base.

| Capability | Evidence for this case |
| --- | --- |
| Persistent SSH and cold boot | Reporter confirmed both after the v1.2.0 SSH-only installation. |
| Tools / Full installation | Strict profile implemented; Full passed only on a private synthetic NOR in QEMU. The reporter's original hardware has not run Full. |
| Cleaning, docking, fan, settings and status | Adapters exist for the exact RoboJet app/navigation hashes; operation on this iHub X8 is unverified. |
| Maps, areas, zones and room editing | Software adapters follow the exact native pair; persistence and physical results on this case are unverified. |
| Live LiDAR and active pose | No validated passive navigation reader for this binary pair. |
| MCU, LiDAR, calibration and physical cold boot with Full | Unknown or untested on this device. |

The installer will grant Full only if the hashed files match the reviewed profile and `S50app`, `S51hoslam` and `S60wifi` exist, with readable `ygclient` differences reported as warnings. Their contents are not checked for firmware identity. This is a conditional compatibility entry, not proof that the reporter's unlisted startup scripts match.

## 2. Identity and provenance

The [Issue 64 report](https://github.com/bultza/zigma-spark-980-free/issues/64) identifies the model as iHub X8 sold in Argentina, rated 19 V 0.6 A, and the cloud client as `yubot-ywls` 1.6.7. Its attached installer diagnostic reports the three base partition hashes, 14 base-file passes and six additional file hashes. It reports a verified 32 MiB backup, but the NOR bytes have not been supplied to this project. The local synthetic image is not the reporter's backup.

The identical rootfs partition hash supports the base `/version` value `28f784ecd 2019.11.11 10:05:29` from the received Issue 01b/RoboJet images. The app executable hash matches the reviewed `3.0.9` RoboJet build, but the Issue 64 `/root/app_server/version` file and MCU firmware metadata were not supplied. Neither build label is a direct MCU measurement.

| Property | Value |
| --- | --- |
| Installer base | `direct-kernel16` |
| Component profile | `ihub-x8-issue64-kernel16` |
| Native family | RoboJet app/navigation pair |
| Wi-Fi executables | `/usr/bin` |
| Wi-Fi library path | `/usr/lib:/lib` |
| Whole NOR, writable data, MCU and calibration | Not received or established |

## 3. Flash layout and partition hashes

The installer identifies the five-partition direct layout. Only `mtd1`–`mtd3` were reported for this robot. Their full-partition hashes equal the received RoboJet Issue 08 and Issue 01b base partitions; `mtd0` and `mtd4` remain unknown for Issue 64.

| Partition | Region | Offset | Size | Reported SHA-256 |
| --- | --- | --- | --- | --- |
| mtd0 | U-Boot | `0x0` | 1 MiB | Unknown |
| mtd1 | DTB | `0x100000` | 64 KiB | `c8189701d5e4959d7f2c2e812e655d998cf06dd6988112e7483fdd8636ec82c4` |
| mtd2 | Kernel | `0x110000` | 3 MiB | `0c34365f28425204029bd194d4797b703814ec4fe50125a764ff09f6a10b3d41` |
| mtd3 | Rootfs | `0x410000` | 6 MiB | `4034127dee238bc823c90b6a5afb5ee66f3efed64cd8d9130019d23b1ec872a3` |
| mtd4 | Writable JFFS2 | `0xa10000` | 22 MiB | Unknown |

## 4. Executables and component hashes

The complete 20-path hash acceptance inventory is in [known-firmware.json](../installer/computer/known-firmware.json) under `direct-kernel16.component_profiles`. The reported app, navigation, daemon, `S70yg`, `S99daemon` and `ygclient` hashes are recorded exactly. The other 14 reported checks match the base. The Issue 64 diagnostic did not report `S50app` or `S60wifi`; the RoboJet Issue 08 hashes below are historical candidates only, not acceptance conditions. All three native startup scripts must exist. New diagnostics report the observed `S50app` and `S60wifi` hashes regardless of profile selection. The Full installer adds only a managed timezone preamble to an existing regular `S51hoslam` and records its original bytes for rollback.

| Path | Reported or candidate SHA-256 | Evidence |
| --- | --- | --- |
| `/root/yg/ygclient` | `ce73b4c04b012c7ea57d0e46b8bacd20ab4110596093205fa62cce86b5c77d39` | Reporter; readable differences from the catalog are advisory. |
| `/root/app_server/daemon` | `4e14e5402705225964c977ce3b93b3fed0f0dcaab50f07767dc66cb468897177` | Reporter; matches RoboJet Issue 08. |
| `/root/app_server/wifi_app_server_grit` | `8e323cfe110e4aa78d680b34c6c26a4276ada7869d58f49de64c0440fa551f6c` | Reporter; matches RoboJet Issue 08. |
| `/root/hoslam/demo_rplidar` | `f793e93abb85a1a7b1cbe8cec1f53b2c6d9aac7c21c8fb3b956f460fe693f88c` | Reporter; matches RoboJet Issue 08. |
| `/root/etc/init.d/S70yg` | `1c7b3f64b4866358f4b2676b8ec05cd4d0c5e2d7e99544d343edfa1abc362e66` | Reporter; reviewed in the Issue 10/40 family. |
| `/root/etc/init.d/S99daemon` | `c498883ebe9899479c2117f7594d3e11fcb07bf872d59dad5d40f7f7adc9795e` | Reporter; matches RoboJet Issue 08. |
| `/root/etc/init.d/S50app` | `d1cb4da37406e17ca3f5bc67c97bac1ba146efe8007e2955521c36da811a0547` | RoboJet Issue 08 candidate; unreported for Issue 64. |
| `/root/etc/init.d/S60wifi` | `5cf0aa6cceea02072b2c14884391372868c220caa230ecfb911455aa051d5af5` | RoboJet Issue 08 candidate; unreported for Issue 64. |

A readable `ygclient` with another valid SHA-256 produces a warning and does not by itself block Tools/Full. An absent or unreadable client still blocks them.

## 5. Process memory and address contracts

The exact app and navigation hashes select the existing [RoboJet Issue 08](robojet-x-one-issue08.md) software profiles. Their addresses are scoped to those binaries. The same bytes do not establish this robot's MCU, LiDAR or calibration, and no new memory address was inferred for Issue 64.

## 6. Communications and command formats

Existing RoboJet IPC and command adapters apply to the exact executable pair. Queue acceptance is distinct from physical command completion, which the Issue 64 reporter has not tested with Zigma Free.

## 7. Maps, coordinates and persistence

The matching binaries enable the reviewed RoboJet map and area adapters. No Issue 64 map, room edit, zone write, saved-map restore or persistence result was supplied. The synthetic QEMU image contains no reporter maps.

## 8. Boot, hardware and timezone

The reporter confirmed SSH access after a physical cold boot **before** Full installation. The current installer completed Full installation, activation, web health and a second boot on the private synthetic NOR in QEMU. Installed files matched the generated bundle. That laboratory uses the Ciccia kernel #23 and adapted DTB, hwsim and finite MCU replay; it did not execute the Issue 64 kernel #16, U-Boot or physical hardware. The original robot's timezone and peripheral identities are not established.

## 9. Known limitations

The RoboJet startup contracts are provisional for this case. The installer permits different `S50app` and `S60wifi` contents if both files exist; their actual behavior on this robot remains unknown. `S51hoslam` likewise requires presence without a hash gate, and its runtime behavior is unknown. No physical Full activation, cleaning, docking, map operation or MCU compatibility result exists for Issue 64. The private synthetic image is not suitable for flashing.

## 10. Technical references

[Issue 64](https://github.com/bultza/zigma-spark-980-free/issues/64), [RoboJet Issue 08](robojet-x-one-issue08.md), [iHub Issue 40](abir-x8-issue40.md), [ABIR Issue 12](abir-x8-issue12.md), [installer guide](../installer/README.md).

## 11. Additional protocol details

No protocol change is introduced. The new selector is the exact app/navigation pair plus `S70yg`, so it remains distinct from the existing RoboJet profile. The original vendor files remain on the robot throughout installation.
