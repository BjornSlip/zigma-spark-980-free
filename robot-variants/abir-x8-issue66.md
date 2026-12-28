# ABIR X8 — Issue 66

[All robot variants](README.md) · Evidence date: 2026-12-27 · Shared installer profile: `okami-u100-plus-issue09-kernel23`

## 1. Summary and compatibility

The reporter's ABIR X8 (`xs-x8-2103`) has the overlay kernel #23 base and the exact RoboJet app/navigation pair. All 17 hashes used by the existing OKAMI Issue 09 component profile match the on-device report; the three presence-only startup scripts are also reported. No new firmware selector is needed: the two models cannot be distinguished by the catalogued identity hashes. This records the ABIR as a known case sharing that profile, not as an OKAMI hardware identity.

| Capability | Evidence for this case |
| --- | --- |
| SSH and persistence | Reporter installed SSH-only through local HTTPS pairing and reports working root SSH. |
| Tools / Full | Catalog identity matches; reporter has not attempted either profile. |
| Native app and navigation | Exact RoboJet pair, for which software adapters exist; physical behavior on this ABIR is untested. |
| Wi-Fi, AP and cloud | Vendor pairing was blocked by WeBack's blank graphical verification. The supplied Wi-Fi binaries are known from Redmond Issue 50, but that does not prove ABIR runtime behavior. |
| Maps, LiDAR, MCU and cleaning | Not measured on this robot with Zigma Free. |

## 2. Identity and provenance

[Issue 66](https://github.com/bultza/zigma-spark-980-free/issues/66) reports `firmware_type yubot-ywls`, version `1.6.7`, `/root/fwversion` `4.0.30`, Linux 4.14.14 #23 (7 November 2020), BusyBox 1.27.1 and 58,256 kB RAM. Its hashes were read with `sha256sum` on the robot. No whole NOR dump, partition mtd0/mtd4 digest, calibration file contents or original app-server version was supplied. The vendor cloud is blocked in `/etc/hosts` after the SSH-only installation.

## 3. Flash layout and partition hashes

The reported partition table is 320 KiB U-Boot, 64 KiB DTB, 3 MiB kernel, 8 MiB rootfs, 4,736 KiB writable data and 16 MiB firmware. SquashFS is the lower filesystem and JFFS2 on mtd4 is the overlay upper. The reported mtd1–mtd3 SHA-256 values exactly equal the reviewed Ciccia/OKAMI kernel #23 base.

| Partition | Reported SHA-256 |
| --- | --- |
| `mtd1` | `0ed7dd1f94706b4202101727c57a4f5a9c966559078c89f7f37ced7115ad3b3b` |
| `mtd2` | `0e912343ba5e0ce27e302c3b98b0755540be6c503838d6bf8cca0633d2300d3c` |
| `mtd3` | `84f570dfc1bcdf115e7e009025861a5c2b0a72be6d6315b28a1828e50fcc065f` |

## 4. Executables and component hashes

Every reported path used by `okami-u100-plus-issue09-kernel23` matches its reviewed hash. The existing profile checks 17 exact hashes, including mtd1–mtd3; it requires `S50app`, `S51hoslam` and `S60wifi` to exist but does not compare their hashes. The reporter additionally supplied `wpa_cli` and `hostapd`, which match the reviewed Redmond Issue 50 binaries but are not selectors for this profile. These are observations, not a received NOR inventory.

| Runtime path | Reported SHA-256 | Installer role |
| --- | --- | --- |
| `/usr/sbin/dropbear` | `4384269322e256de64f34cbff3d3a9f08735f86e5a4a27daff3997ad3dcbff06` | catalogued exact match |
| `/bin/busybox` | `101dbf222f6ba88368242e9ce8f83ea90aa3b114772ac3ab70bb0a71c73cbccf` | catalogued exact match |
| `/etc/init.d/S70user` | `dcfe47f7fda31f66bcef490719aff2eb9ac635bfd8a954162367e03acedad2d4` | catalogued exact match |
| `/etc/inittab` | `1fa0bd9865c42c44fa045f63abe7b91fe975180c94964ca32f02cb9f0e4a22b4` | catalogued exact match |
| `/root/yg/ygclient` | `ce73b4c04b012c7ea57d0e46b8bacd20ab4110596093205fa62cce86b5c77d39` | catalogued exact match |
| `/root/app_server/daemon` | `4e14e5402705225964c977ce3b93b3fed0f0dcaab50f07767dc66cb468897177` | catalogued exact match |
| `/root/app_server/wifi_app_server_grit` | `8e323cfe110e4aa78d680b34c6c26a4276ada7869d58f49de64c0440fa551f6c` | catalogued exact match |
| `/root/hoslam/demo_rplidar` | `f793e93abb85a1a7b1cbe8cec1f53b2c6d9aac7c21c8fb3b956f460fe693f88c` | catalogued exact match |
| `/root/modules/8189fs.ko` | `04eb388d14a53145c7b00790519f084d472b1fee87811c8313b6bc418b9fe208` | catalogued exact match |
| `/root/lib/libnl.so.1` | `9ab8d584e5f3205f24dcaaed049a562183801741f22206650df5d43f3611cb53` | catalogued exact match |
| `/root/bin/hold380` | `8a5a2538c5b21b6916867b2ea4173d45b2a1d9fafbcc16e1f66eb37f7f536e58` | catalogued exact match |
| `/root/etc/init.d/S99daemon` | `c498883ebe9899479c2117f7594d3e11fcb07bf872d59dad5d40f7f7adc9795e` | catalogued exact match |
| `/root/etc/init.d/S60wifi` | `5cf0aa6cceea02072b2c14884391372868c220caa230ecfb911455aa051d5af5` | presence only; provenance |
| `/root/etc/udhcpc.script` | `7f9428aae1e5f35592b21e418c3d366cc91c7c6e58e07a02771d929f1a0f8a7a` | catalogued exact match |
| `/root/bin/wpa_supplicant` | `45b23ee81401f80def60690441d2afb0c18e8d2c27240452b938e1c1ee45f22c` | catalogued exact match |
| `/root/bin/wpa_cli` | `04b7f4cdba1fdb35a344a56af241d961bce251a454e5a14330a03c629d7f7aff` | reported; not a profile selector |
| `/root/bin/hostapd` | `a5241abb0a9800ef2511d784828302d3469b001d5a46fac107ba4b5270b167f9` | reported; not a profile selector |
| `/root/etc/init.d/S70yg` | `4763d5eb69652f338f6abf29e92da90753893819b339ea3bf48414a864ea800d` | catalogued exact match |
| `/root/etc/init.d/S50app` | `07c8aa36ce74e8f8571eeac5c7002d3161f197ccc0b91ceafd79a079bc24699a` | presence only; provenance |
| `/root/etc/init.d/S51hoslam` | `3af2419a43ad68fe5ece07562da7060eff1751fcb5beeb117d33b35024a31f57` | presence only; provenance |

## 5. Process memory and address contracts

The exact RoboJet app/navigation pair selects its existing software adapters. Address layouts belong to those executable hashes; no new process-memory address was inferred for this ABIR. Matching binaries alone do not establish MCU, LiDAR or sensor behavior.

## 6. Communications and command formats

The RoboJet IPC and command formats apply to the matching native pair. Queue acceptance and physical action completion have not been tested on this ABIR.

## 7. Maps, coordinates and persistence

The matching native pair makes existing map and area adapters available. No ABIR Issue 66 map, zone write, saved-map restore or persistence result was supplied.

## 8. Boot, hardware and timezone

The reporter confirms SSH after SSH-only provisioning, but has not attempted Full activation or its cold boot. `S50app` and `S60wifi` hashes are recorded without gating Full; `S51hoslam` is present and its reported hash is provenance only. Its calibration values and active timezone were not supplied.

The current installer completed pairing, SSH, Full, activation, web health and a second boot in QEMU using the reviewed OKAMI Issue 09 NOR, which has the same 17 catalogued identity hashes. The installed files matched the generated bundle on both boots. This is a software proxy: it does not boot the ABIR reporter's unsupplied NOR or prove its hardware behavior.

## 9. Known limitations

No NOR was supplied. mtd4, MCU firmware, owner-specific calibration and physical Wi-Fi/cleaning/docking behavior remain unknown. Distinct model identity cannot be inferred from the shared 17-hash installer profile. Full on the reporter's hardware remains untested.

## 10. Technical references

[Issue 66](https://github.com/bultza/zigma-spark-980-free/issues/66), [OKAMI Issue 09](okami-u100-plus-issue09.md), [RoboJet Issue 08](robojet-x-one-issue08.md), [Redmond Issue 50](redmond-rv-r670s-issue50.md), [installer guide](../installer/README.md).

## 11. Additional protocol details

No protocol change or new binary adapter is introduced. The ABIR shares the existing component selector; scripts used for vendor startup are left untouched by the installer.
