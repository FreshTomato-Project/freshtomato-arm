# FreshTomato Platform and Build Symbols

This document records the platform/build symbol semantics discovered while
unifying the ARM and MIPS FreshTomato trees.

Its main purpose is to prevent accidental substitutions between symbols that
currently select similar targets but belong to different build layers or have
different meanings.

## Supported platform families

| Family | Repository / tree | Router platform symbols |
|---|---|---|
| ARM | `arm-master`, `release/src-rt-6.x.4708` | `TCONFIG_BCMARM=y`, `TCONFIG_RTNPLUS=y` |
| MIPS RT | `mips-master`, `release/src-rt` | `TCONFIG_MIPS_RT=y` |
| MIPS RT-N | `mips-RT-AC`, `release/src-rt` | `TCONFIG_MIPS_RTN=y`, `TCONFIG_BLINK=y`, `TCONFIG_RTNPLUS=y` |
| MIPS RT-AC | `mips-RT-AC`, `release/src-rt-6.x` | `TCONFIG_MIPS_RTAC=y`, `TCONFIG_BLINK=y`, `TCONFIG_RTNPLUS=y`, `TCONFIG_BCMWL6=y` |

`TCONFIG_MIPS` is derived from the three MIPS families.

`TCONFIG_RTNPLUS` is a generation/capability selector:

```text
ARM        -> y
MIPS RT    -> n
MIPS RT-N  -> y
MIPS RT-AC -> y
```

It must be derived from the platform family, not set manually by targets.

## Symbol layers

Do not treat symbols from different rows as interchangeable.

| Layer | Examples | Meaning |
|---|---|---|
| Top-level/bootstrap identity | `TARGET_PLATFORM`, `TARGET_VARIANT` | Selects the build tree/toolchain before router Kconfig is necessarily available |
| Vendor/SDK build identity | `CONFIG_BCMWL6`, `CONFIG_BCMWL6A`, `CONFIG_BCM7`, `CONFIG_BCM714` | Low-level Broadcom SDK/driver build selection |
| Router platform identity | `TCONFIG_BCMARM`, `TCONFIG_MIPS_RT`, `TCONFIG_MIPS_RTN`, `TCONFIG_MIPS_RTAC`, `TCONFIG_MIPS` | Router/Kconfig platform family |
| Router generation/capability | `TCONFIG_RTNPLUS`, `TCONFIG_BLINK`, `TCONFIG_BCMWL6`, `TCONFIG_BCMWL6A` | Derived router-side selectors; semantics are narrower than simple platform aliases |
| Vendor compile macros | `__CONFIG_DHDAP__` | Driver/vendor source compile-time identity |
| Router feature symbols | `TCONFIG_DHDAP`, `TCONFIG_DPSTA`, `TCONFIG_GMAC3`, etc. | Router feature selection |
| Raw SDK/Make variables | `AC3200`, `AC5300`, `DPSTA` | Still consumed directly by vendor/top-level Makefiles |

## Platform matrix

The important platform selectors currently behave as follows:

| Symbol | ARM | MIPS RT | MIPS RT-N | MIPS RT-AC | Meaning |
|---|:---:|:---:|:---:|:---:|---|
| `TCONFIG_BCMARM` | y | n | n | n | Router-side ARM platform |
| `TCONFIG_MIPS` | n | y | y | y | Any MIPS family |
| `TCONFIG_MIPS_RT` | n | y | n | n | Legacy MIPS RT |
| `TCONFIG_MIPS_RTN` | n | n | y | n | MIPS RT-N |
| `TCONFIG_MIPS_RTAC` | n | n | n | y | MIPS RT-AC |
| `TCONFIG_RTNPLUS` | y | n | y | y | RT-N generation or newer |
| `TCONFIG_BLINK` | n | n | y | y | MIPS RT-N / RT-AC selector |
| `TCONFIG_BCMWL6` | y | n | n | y | Router-side WL6 capability |
| `TCONFIG_BCMWL6A` | y | n | n | n | Router-side ARM WL6A capability |
| `CONFIG_BCMWL6` | y | n | n | y | Low-level WL6 SDK/build identity |
| `CONFIG_BCMWL6A` | y | n | n | n | Low-level ARM WL6A/build identity |

`TCONFIG_BCM7` and `TCONFIG_BCM714` are ARM SDK-family subsets, not generic
"newer platform" selectors.

## Choosing between selectors with equal truth tables

Some expressions currently evaluate to the same target set:

```c
defined(TCONFIG_BLINK) || defined(TCONFIG_BCMARM)
defined(CONFIG_BCMWL6) || defined(TCONFIG_BLINK)
defined(CONFIG_BCMWL6A) || defined(TCONFIG_BLINK)
```

Today all three can select ARM + RT-N + RT-AC.

They are **not** interchangeable.

Use `TCONFIG_RTNPLUS` only when the code really means:

> RT-N generation or newer, regardless of the concrete SDK/driver family.

Do not replace `CONFIG_BCMWL6` or `CONFIG_BCMWL6A` merely because the resulting
truth table happens to match `TCONFIG_RTNPLUS`.

Examples:

```c
#ifdef TCONFIG_RTNPLUS
/* functionality shared by ARM, RT-N and RT-AC */
#endif
```

is appropriate for genuine RT-N+ behavior.

This:

```c
#ifdef CONFIG_BCMWL6
/* code tied to the WL6 SDK/driver */
#endif
```

must remain tied to `CONFIG_BCMWL6`.

Likewise:

```c
#ifdef CONFIG_BCMWL6A
/* ARM-specific vendor/SDK path */
#endif
```

must not be rewritten as a generic ARM or RT-N+ test without checking the
consumer and build stage.

## `TCONFIG_BLINK`

`TCONFIG_BLINK` is currently derived from:

```text
TCONFIG_MIPS_RTN || TCONFIG_MIPS_RTAC
```

It therefore means MIPS RT-N/RT-AC, not generic RT-N+.

Keep it when code intentionally distinguishes the MIPS RT-N/RT-AC path from
ARM or legacy RT.

Do not mechanically replace all `TCONFIG_BLINK` uses with
`TCONFIG_RTNPLUS`.

## `CONFIG_BCMWL6A` and ARM

`CONFIG_BCMWL6A` is an active low-level ARM build identity.

Known consumers include:

```text
src/btools/libfoo.pl
src/target.mak
```

For example, `libfoo.pl` detects ARM through the environment variable
`CONFIG_BCMWL6A`.

There is also router/build glue using `TCONFIG_BCMWL6A`, such as
`src/ctools/Makefile`.

These are different layers. Do not remove one just because the other exists.

## Raw Make variables that are still active

Full-tree auditing confirmed direct Makefile consumers of variables such as:

```text
AC3200
AC5300
DPSTA
```

Examples include top-level SDK Makefiles and `wl/config/wl.mk`.

Their router-side `TCONFIG_*` equivalents do not make the raw variables
automatically obsolete.

## DHDAP

Keep these concepts separate:

```text
__CONFIG_DHDAP__  -> vendor/driver compile macro
TCONFIG_DHDAP     -> router-side feature/config symbol
```

Code may intentionally accept either:

```c
#if defined(__CONFIG_DHDAP__) || defined(TCONFIG_DHDAP)
```

Do not collapse them without auditing the vendor driver build.

## `common.mak` and early build stages

Some Makefiles execute before `router/.config` is guaranteed to have been
loaded.

Do not introduce dependencies on derived `TCONFIG_*` symbols into an early
bootstrap stage unless the include/order is verified.

For early build identity prefer the values exported by the target layer, such
as:

```text
TARGET_PLATFORM
TARGET_VARIANT
CONFIG_BCMWL6
CONFIG_BCMWL6A
CONFIG_BCM7
CONFIG_BCM714
```

when that is the existing build contract.

## MIPS branch unification policy

The long-term goal is for common source files to be text-identical between
`mips-master` and `mips-RT-AC`.

`mips-master` should therefore contain the full RT / RT-N / RT-AC source
superset, with branch-specific behavior selected by explicit symbols.

In particular:

- RT-N/RT-AC-only code should be moved into `mips-master` behind the correct
  `TCONFIG_*` or `CONFIG_*` guard before relying on merges.
- A first merge after introducing such guards may still conflict because Git
  sees the old branch-specific code and the new conditional superset as
  competing edits.
- Resolve that first merge to the common superset version.
- Afterward, keep the common files byte-identical across branches where
  practical.

Do not solve a merge conflict by dropping RT-N/RT-AC code merely because it is
absent from legacy RT.

## ABI-sensitive enums and constants

Model IDs, hardware IDs and LED numbers can be externally significant.

When editing `shared.h`:

- preserve historical numeric values;
- do not insert model/hardware enum entries in the middle if their numeric
  value is persisted or otherwise relied upon;
- verify RT, RT-N/RT-AC and ARM separately;
- keep platform-specific LED numbering stable.

Current LED layout:

```text
MIPS RT:     LED_USB=7,              LED_COUNT=8
MIPS RT-N+:  LED_USB=7, LED_5G=8,    LED_COUNT=9
ARM:         LED_USB=7, LED_USB3=8, LED_5G=9, LED_COUNT=10
ARM AC3200:  LED_USB=7, LED_USB3=8, LED_5G=9, LED_52G=10, LED_COUNT=11
```

## `defaults.c`

The unified `shared/defaults.c` intentionally has different consumers on ARM
and MIPS.

ARM uses Broadcom's larger `struct nvram_tuple`.

MIPS keeps the compact two-pointer `defaults_t` for the nvram utility, and
builds the full defaults tables with `NVRAM_DEFAULTS_FULL`. The normal MIPS
`libshared` path keeps the historical empty `router_defaults[]` stub.

Do not change that ownership/model as part of unrelated source unification.

RT-AC-specific `nvram_default_get()` / name-fixup behavior is tied to
`CONFIG_BCMWL6`, not to generic `TCONFIG_RTNPLUS`.

## Known full-tree audit findings

An earlier full-tree audit found no active project consumer for the following
identifiers. Repeat the search on the target revision before removing them.

```text
ARM_SDK
MIPS_FAMILY
SDK6MIPS
NO_BLINK
$(ARM)
$(BCM7)
$(BCM714)
$(MIPS_FAMILY)
$(ARM_SDK)
```

`CONFIG_RT` requires care during grep audits: old MIPS kernel/driver sources
also use an unrelated local `CONFIG_RT` macro ("Retries"). Such hits are not
evidence that the old FreshTomato branch selector is still alive.

`TCONFIG_MIPSR2` has had low-level consumers in kernel/build code in the past.
Do not remove or rename low-level architecture/compiler symbols based only on
a `router/` search.

## Audit before changing platform symbols

Before removing, renaming or redefining a platform/build symbol:

1. Search the **entire branch**, not only `router/` or the kernel.
2. Search C/C++ sources, headers, Makefiles, shell, Perl and generated/build
   helper scripts.
3. Search both `TCONFIG_*` and raw `CONFIG_*` / Make-variable forms.
4. Distinguish definitions from consumers.
5. Check vendor/kernel trees separately from router code.
6. Compare ARM, MIPS RT and the combined MIPS RT-N/RT-AC branch.
7. Interpret name collisions manually; do not rely on grep counts alone.
8. Build representative targets after the change.
9. For common files, verify the resulting file is identical between branches
   when identical text is the intended end state.

For deprecated symbols, prefer exact-name matching. Avoid broad expressions
such as `CONFIG_RT.*`, because they also match unrelated kernel options such
as `CONFIG_RTC_*`, `CONFIG_RT_MUTEXES`, `CONFIG_RT_GROUP_SCHED`, etc.

## Shared router symbol catalogue

The canonical files are under `release/src-rt-6.x.4708/router` on ARM and
`release/src/router` on both MIPS branches. The MIPS build tree names above
identify targets. RT-N and RT-AC share the same router configuration source.

1. `config/config.in` defines the router symbols, types and constraints.
2. The top-level Makefile copies `router/config_base` and applies
   `RouterOptions` to the image copy. Its helpers edit existing entries and
   fail if a required entry is missing.
3. Kconfig resolves dependencies, choices and derived values. Inspect the
   resulting router configuration and generated headers for the selected
   image before interpreting a Make or C conditional.

**Base** records the shared input file. A boolean `n` represents
`# TCONFIG_NAME is not set`. Do not write a literal `=n` in its place.
GNU Make treats a non-empty `n` as true in `$(if ...)`, and C `#ifdef` tests
presence. The base can enable options such as `TRXKEY` and `ZEBRA` together
even though their platform constraints are mutually exclusive. Both have
Kconfig default `n`. Derived rows show their formula instead of the
disabled placeholder in the base.

In the rules column, names omit the `TCONFIG_` prefix. A bare condition
means **requires**, including inherited choice constraints. **Selects**
describes a reverse dependency. A dash means no explicit Kconfig restriction
here. Image recipes, hardware and package availability can further limit a
feature. Each optional choice permits at most one member.

### Build and target configuration

| Symbol | Base | Purpose | Kconfig rules |
|---|:---:|---|---|
| `TCONFIG_OPTIMIZE_SHARED_LIBS` | y | Strip unused symbols from shared libraries | — |
| `TCONFIG_BCMARM` | n | ARM router family | selects `ADVTHEMES`, `TERMLIB` |
| `TCONFIG_MIPS_RT` | n | Legacy MIPS RT target | `!BCMARM`; family choice |
| `TCONFIG_MIPS_RTN` | n | MIPS RT-N target | `!BCMARM`; family choice |
| `TCONFIG_MIPS_RTAC` | n | MIPS RT-AC target | `!BCMARM`; family choice |
| `TCONFIG_MIPS` | derived | Any MIPS router family | `MIPS_RT OR MIPS_RTN OR MIPS_RTAC` |
| `TCONFIG_RTNPLUS` | derived | RT-N generation or newer, including ARM | `BCMARM OR MIPS_RTN OR MIPS_RTAC` |
| `TCONFIG_MIPSR2` | n | MIPS32 Release 2 instruction set | `MIPS` |
| `TCONFIG_BCMWL6` | derived | Router WL6 capability | `BCMARM OR MIPS_RTAC` |
| `TCONFIG_BCMWL6A` | derived | ARM WL6A router capability | `BCMARM && BCMWL6` |
| `TCONFIG_BCM7` | n | SDK 7 family, including 7.14 | `BCMARM`; selects `5301X`, `BCMDCS`, `TRAFFIC_MGMT_RSSI_POLICY`, `TOAD` |
| `TCONFIG_BCM714` | n | SDK 7.14 subset | `BCMARM`; selects `BCM7` |
| `TCONFIG_BCMSMP` | n | Broadcom symmetric multiprocessing | `BCMARM` |
| `TCONFIG_NVRAM_32K` | n | 32 KiB NVRAM layout | — |
| `TCONFIG_NVRAM_64K` | n | 64 KiB NVRAM layout | — |
| `TCONFIG_NVRAM_128K` | n | 128 KiB NVRAM layout | `BCMARM` |
| `TCONFIG_DRAM_512M` | n | 512 MiB RAM profile | `BCMARM` |
| `TCONFIG_AIO` | n | All-in-one image marker | — |
| `TCONFIG_OPTIMIZE_SIZE` | n | Size-sensitive build paths | — |
| `TCONFIG_OPTIMIZE_SIZE_MORE` | n | Additional MIPS size reductions | `OPTIMIZE_SIZE && MIPS` |
| `TCONFIG_TRXKEY` | y | ASUS TRX key for GUI migration to Asuswrt | `BCMARM` |

### Networking and routing

| Symbol | Base | Purpose | Kconfig rules |
|---|:---:|---|---|
| `TCONFIG_MWAN_MAX` | 2 | Compile-time WAN interface limit | range 1–8 |
| `TCONFIG_BRIDGE_COUNT` | 4 | Compile-time LAN bridge count | range 1–16 |
| `TCONFIG_IPV6` | n | IPv6 networking | — |
| `TCONFIG_EBTABLES` | n | Ethernet bridge packet filtering | — |
| `TCONFIG_EMF` | n | Broadcom multicast forwarding and IGMP snooping | — |
| `TCONFIG_CTF` | n | Broadcom cut-through forwarding | — |
| `TCONFIG_BCMNAT` | n | Broadcom FastNAT module | `MIPS` |
| `TCONFIG_ZEBRA` | y | Zebra routing suite | `MIPS` |
| `TCONFIG_L7` | y | Layer 7 Netfilter matching | — |
| `TCONFIG_L7PAT` | y | Standard Layer 7 protocol patterns | `L7` |
| `TCONFIG_BONDING` | n | Bonding module and link aggregation script | — |
| `TCONFIG_PROXY` | n | IGMP proxy and udpxy multicast relay | — |
| `TCONFIG_UPNP` | y | miniupnpd for UPnP IGD, NAT-PMP and PCP | — |
| `TCONFIG_MDNS` | n | Avahi multicast DNS | — |
| `TCONFIG_DMZ` | y | DMZ host forwarding | — |
| `TCONFIG_DMZMAC` | y | DMZ destination by MAC through DHCP reservation | `DMZ` |
| `TCONFIG_CONNTRACK_TOOL` | n | conntrack-tools and userspace Netfilter libraries | `BCMARM` |

### VPN, security and cryptography

| Symbol | Base | Purpose | Kconfig rules |
|---|:---:|---|---|
| `TCONFIG_L2TP` | y | L2TP support | — |
| `TCONFIG_PPTP` | y | PPTP protocol support | — |
| `TCONFIG_PPTPD` | n | PPTP server daemon | `PPTP` |
| `TCONFIG_OPENVPN` | n | OpenVPN support | — |
| `TCONFIG_WIREGUARD` | n | WireGuard tools and router integration | `BCMARM` |
| `TCONFIG_IPSEC` | n | IPsec support and kernel module packaging | — |
| `TCONFIG_TINC` | n | Tinc mesh VPN | — |
| `TCONFIG_HTTPS` | y | HTTPS management | — |
| `TCONFIG_ADBLOCK` | y | Ad blocking | `HTTPS` |
| `TCONFIG_ADBLOCK3` | n | Install Adblock v3, enable rc list processing and dnsmasq block/allow files | `ADBLOCK` and (`BCMARM` or `MIPSR2`) |
| `TCONFIG_DNSSEC` | n | DNSSEC validation | — |
| `TCONFIG_OPENSSL35` | n | OpenSSL 3.5 provider | TLS choice |
| `TCONFIG_OPENSSL30` | n | OpenSSL 3.0 provider | TLS choice |
| `TCONFIG_OPENSSL11` | n | OpenSSL 1.1 provider | TLS choice |
| `TCONFIG_KEYGEN` | n | GUI key generation for the OpenVPN server | `OPENVPN` |
| `TCONFIG_HAVEGED` | n | haveged entropy daemon | — |

### DNS and network services

| Symbol | Base | Purpose | Kconfig rules |
|---|:---:|---|---|
| `TCONFIG_DDNS` | y | Dynamic DNS updates | — |
| `TCONFIG_DNSCRYPT` | n | dnscrypt-proxy resolver | — |
| `TCONFIG_STUBBY` | n | Stubby DNS-over-TLS resolver | — |
| `TCONFIG_CTRLD` | n | ctrld encrypted DNS resolver | `BCMARM` |
| `TCONFIG_TOR` | n | Tor anonymity network | — |
| `TCONFIG_NOCAT` | n | NoCatSplash captive portal | — |
| `TCONFIG_NGINX` | n | nginx web server | — |
| `TCONFIG_SNMP` | n | SNMP monitoring | — |

### Storage, filesystems and USB

| Symbol | Base | Purpose | Kconfig rules |
|---|:---:|---|---|
| `TCONFIG_USB` | y | USB subsystem | — |
| `TCONFIG_CIFS` | y | CIFS network share client | — |
| `TCONFIG_JFFS2` | y | JFFS support with filesystem version selected separately | — |
| `TCONFIG_JFFSV1` | y | Use JFFS v1 instead of JFFS2 | `JFFS2` |
| `TCONFIG_BRCM_NAND_JFFS2` | n | JFFS2 on Broadcom NAND | `NAND` |
| `TCONFIG_NAND` | n | NAND flash support | — |
| `TCONFIG_MEDIA_SERVER` | n | MiniDLNA media server | `USB` |
| `TCONFIG_FTP` | y | FTP server | `USB && !REMOVE_USBAPP` |
| `TCONFIG_FTP_SSL` | n | TLS for the FTP server | `FTP` |
| `TCONFIG_SAMBASRV` | y | Samba file sharing | `USB && !REMOVE_USBAPP` |
| `TCONFIG_USB_EXTRAS` | n | Additional USB modules and utilities | `USB` |
| `TCONFIG_NTFS` | n | NTFS support with driver selection below | `USB` |
| `TCONFIG_HFS` | n | HFS and HFS+ filesystems | `USB` |
| `TCONFIG_ZFS` | n | ZFS filesystem | `BCMARM && USB` |
| `TCONFIG_UFSD` | n | Paragon NTFS driver for MIPS RT-AC | `USB && NTFS`; `MIPS_RTAC`; NTFS driver choice |
| `TCONFIG_UFSDA` | n | Paragon NTFS driver for ARM | `USB && NTFS`; `BCMARM`; NTFS driver choice |
| `TCONFIG_TUXERA` | n | Tuxera NTFS driver | `USB && NTFS`; `BCMARM`; NTFS driver choice |
| `TCONFIG_TUX_HFS` | n | Tuxera HFS driver | `BCMARM && USB && HFS && TUXERA` |
| `TCONFIG_UPS` | n | UPS monitoring | `USB` |
| `TCONFIG_MICROSD` | n | RT-N66U SD card support | `USB && (MIPS_RTN OR MIPS_RTAC)` |
| `TCONFIG_SDHC` | n | WRT54G/GL SDHC or MMC modification | `MIPS_RT` |
| `TCONFIG_USBAP` | n | Broadcom wl_high module | `USB` |
| `TCONFIG_REMOVE_USBAPP` | n | Omit Samba, FTP and USB application page | `USBAP` |
| `TCONFIG_NFS` | n | NFS server | — |
| `TCONFIG_RAID` | n | mdadm and software RAID modules | — |

### Applications and utilities

| Symbol | Base | Purpose | Kconfig rules |
|---|:---:|---|---|
| `TCONFIG_BT` | n | Transmission web interface | — |
| `TCONFIG_BBT` | n | Transmission binaries | — |
| `TCONFIG_TR_EXTRAS` | n | Extra Transmission utilities | `BBT` |
| `TCONFIG_NANO` | n | Nano text editor | — |
| `TCONFIG_ADVPING` | y | Advanced ping diagnostics | — |
| `TCONFIG_IPERF` | n | iperf throughput testing | — |
| `TCONFIG_QRCODE` | n | Wi-Fi QR code generation | — |
| `TCONFIG_TERMLIB` | n | Terminal library for tools-shell.asp | — |
| `TCONFIG_ADVTHEMES` | n | Additional web interface themes | — |
| `TCONFIG_FANCTRL` | n | Fan control | `BCMARM` |
| `TCONFIG_IRQBALANCE` | n | IRQ balancing daemon | `BCMARM` |

### Broadcom wireless and hardware

| Symbol | Base | Purpose | Kconfig rules |
|---|:---:|---|---|
| `TCONFIG_AC66U` | n | ASUS RT-AC66U discriminator | `MIPS_RTAC`; model choice |
| `TCONFIG_R6300V1` | n | Netgear R6300 v1 discriminator | `MIPS_RTAC`; model choice |
| `TCONFIG_WNDR4500V1` | n | Netgear WNDR4500 v1 discriminator | `MIPS_RTAC`; model choice |
| `TCONFIG_WNDR4500V2` | n | Netgear WNDR4500 v2 discriminator | `MIPS_RTAC`; model choice |
| `TCONFIG_EA6500V1` | n | Linksys EA6500 v1 discriminator | `MIPS_RTAC`; model choice |
| `TCONFIG_AC3200` | n | Tri-band AC3200 class, including AC5300 | `BCM7` |
| `TCONFIG_AC5300` | n | AC5300 tri-band profile | `BCM714`; selects `AC3200` |
| `TCONFIG_DHDAP` | derived | Router-side DHD access point support | `BCM7` |
| `TCONFIG_GMAC3` | derived | Broadcom GMAC3 Ethernet path | `BCM7` |
| `TCONFIG_PROXYSTA` | n | Broadcom proxy station mode | `BCMARM` |
| `TCONFIG_DPSTA` | n | Broadcom dual proxy station mode | `BCMARM` |
| `TCONFIG_GROCTRL` | n | Generic receive offload control | `BCMARM` |
| `TCONFIG_BCMFA` | n | Broadcom flow acceleration | `BCMARM` |
| `TCONFIG_5301X` | n | BCM5301x family support | `BCM7` |
| `TCONFIG_BCMDCS` | n | Broadcom dynamic channel selection | `BCM7` |
| `TCONFIG_TRAFFIC_MGMT_RSSI_POLICY` | n | RSSI-based traffic management | `BCM7` |
| `TCONFIG_TOAD` | n | Traffic Ordering Agent daemon | `BCM7` |
| `TCONFIG_BCMBSD` | n | Broadcom band steering daemon | `BCMARM` |
| `TCONFIG_ROAM` | n | RSSI-based roaming assistant | — |
| `TCONFIG_BLINK` | derived | MIPS RT-N and RT-AC only | `MIPS_RTN OR MIPS_RTAC` |
| `TCONFIG_EXTSW` | n | RTL8365MB external switch on RT-AC88U | `BCM714` |

## Image recipe overrides

### Platform, SDK and model

- `RouterOptions` clears the family and ARM SDK flags before mapping
  `TARGET_PLATFORM:TARGET_VARIANT`. ARM SDK6 sets BCMARM, SDK7 adds BCM7,
  and SDK714 sets all three of BCMARM, BCM7 and BCM714. Use BCM714 for
  7.14-only code. Both SDK7 variants derive DHDAP and GMAC3.
- MIPS RT, RTN and RTAC select one family each. `MIPS32=r2` controls
  `TCONFIG_MIPSR2` separately. MIPS builds set OPTIMIZE_SIZE unless AIO
  is selected. ARM uses `DO_OPTIMIZE_SIZE=y` for this path.
- The MIPS recipes reject multiple RT-AC model flags or a model flag on
  another family. EA6500V1 also requires `MIPS32=r2`, `NVRAM_64K=y`,
  `NAND=y`, `NVRAM_SIZE=0` and `ASUS_TRX=0`. The two NVRAM inputs
  have different roles. Preserve both checks.

### Adblock backend

- The optional image variable `ADBLOCK3=y` requests `TCONFIG_ADBLOCK3`
  through RouterOptions. No image enables it by default. Kconfig requires
  Adblock and either ARM or MIPS R2. Disabling HTTPS or Adblock disables v3.
- With Adblock enabled, MIPS R1 keeps v1. ARM and MIPS R2 use v2 unless
  v3 is selected. The rc applet keeps its v2 commands in both builds.
  Only v3 builds include native extraction, pruning, sorting and the
  dnsmasq block-file and allow-file implementation.

### Numeric limits

`shared/shared.h` maps `MWAN_MAX` and `BRIDGE_COUNT` to the corresponding
integer symbols. Use their values in bounds and array sizes. A presence
test cannot distinguish two WANs from four.

- An explicit non-empty `MWAN_MAX` takes precedence. Otherwise the recipe
  chooses four for `NVRAM_64K=y` or `NVRAM_SIZE` equal to 60 or 64.
  ARM also accepts `NVRAM_128K=y` for this rule. Other cases get two.
- A non-empty `BRIDGE_COUNT` overrides the base value of four.
- The ranges above describe accepted configuration inputs. Check GUI,
  interface naming, NVRAM keys and runtime loops before increasing a limit.

### Feature switches

| Recipe input | Effect before final dependency resolution |
|---|---|
| `NO_ADVPING=y` | Disable advanced ping. Otherwise the recipe explicitly enables it. |
| `NO_UPNP=y` | Disable miniupnpd support. |
| `NO_DMZ=y` | Disable DMZ. Its dependent MAC option becomes unavailable. |
| `NO_DMZMAC=y` | Disable only MAC targeting when DMZ remains enabled. |
| `USB=USB` | Enable USB. Other values take the USB-disabled path. |
| `BTGUI=y` / `BTCLIENT=y` | Request BT alone / both BT and BBT, respectively. |
| `KEYGEN=y` | Request GUI key generation only if `NO_KEYGEN` is empty. Even `NO_KEYGEN=n` is non-empty. |
| `CTRLD=y`, `WIREGUARD=y`, `CONNTRACK_TOOL=y` | Request separate ARM-only features. Shared recipe code also exists on MIPS. |

`TCONFIG_CONNTRACK_TOOL` controls the userspace utility and libraries.
Check kernel connection tracking and NAT support independently.

### TLS selection

The optional TLS choice selects one of OPENSSL35, OPENSSL30 or OPENSSL11.
The recipe rejects conflicting provider requests. With no provider selected,
`router/Makefile` falls back to the legacy `openssl` directory.

| Selected option | `SSL_TARGET` |
|---|---|
| OPENSSL35 | `openssl-3.5` |
| OPENSSL30 | `openssl-3.0` |
| OPENSSL11 | `openssl-1.1` |
| None | `openssl` |

`USE_OPENSSL3` groups 3.0 and 3.5 for shared build logic. Check the
specific selector when changing version-dependent flags or patches.

## Keeping the catalogue current

Update the matching section in the same commit as a symbol change. Check
the recipe, its consumers and the enabled and disabled configurations.
Keep the document identical in all three branches.

Run this on the build host from `router/` to catch missing, stale or
duplicate entries. It checks names only. Review values and dependencies
separately. The table scan is limited to the catalogue.

```sh
python3 - <<'PYTHON'
from pathlib import Path
import re
import sys
from collections import Counter

def read(path):
    return Path(path).read_text(encoding="utf-8")

text = read("PLATFORM-SYMBOLS.md").split("## Shared router symbol catalogue", 1)[1]
text = text.split("## Image recipe overrides", 1)[0]
sources = {
    "Kconfig": (read("config/config.in"), r"^(?:menu)?config\s+(TCONFIG_\w+)"),
    "base": (read("config_base"), r"^(?:# )?(TCONFIG_\w+)(?:=| is not set)"),
    "catalogue": (text, r"^\| `(TCONFIG_\w+)` \|"),
}
counts = {k: Counter(re.findall(p, s, re.M)) for k, (s, p) in sources.items()}
names = sorted(set().union(*counts.values()))
bad = [n for n in names if any(c[n] != 1 for c in counts.values())]
for n in bad:
    print(n, {k: c[n] for k, c in counts.items()})
print(len(names), "symbols,", len(bad), "inconsistent")
sys.exit(bool(bad) or not names)
PYTHON
```

## Rule of thumb

When reviewing a conditional, ask what it describes:

```text
platform?
generation?
SDK?
wireless driver?
vendor compile mode?
router feature?
```

Choose the symbol that expresses that meaning, not merely one that happens to
select the same targets today.
