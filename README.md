# DWRoot

A multi-exploit temporary-root app for Android, in the spirit of
[DFRoot](https://github.com/diabl0w/DFRoot), with an explicit exploit selector:

| Selector | Exploit | CVE | Engine (source of truth) | License |
| --- | --- | --- | --- | --- |
| DF | DirtyFrag | CVE-2026-43284 | `engines/df` (from DFRoot) | GPL-2.0 |
| DW | DirtyWrap (kTLS) | CVE-2026-145930 | `engines/dw` (from DirtyWrap-Android) | GPL-2.0 |
| GL | GhostLock (PI-futex) | CVE-2026-43499 | `engines/gl` (LSPrivilege native engine + profiles) | GPL-3.0 (engine), GPL-2.0 (kernel modules) |
| DC | DirtyClone (GRO/ESP) | CVE-2026-43503 | `engines/dc` (from dirtyclone-cli) | GPL-3.0 |

`Auto` runs a preflight check and picks the first applicable exploit in the
order DF → DW → DC → GL.

> **Authorized devices only.** These are kernel privilege-escalation exploits.
> They modify page cache in RAM, can crash or reboot the device, and in the
> worst case leave it unstable until a reboot. Use only hardware you own or
> are explicitly authorized to test. Nothing here unlocks a bootloader, flashes
> a partition, or survives a reboot.

## What "Android 7+" means here

The APK is built with `minSdk 24` (Android 7.0) and `arm64-v8a`, and it will
install and run its preflight on Android 7+. That does **not** mean every
exploit works on every Android 7+ device: each engine depends on the kernel,
kernel config and SELinux policy. The app checks these and only enables the
exploits whose preconditions are present:

| Exploit | Minimum Android | Kernel conditions | Other requirements |
| --- | --- | --- | --- |
| DF DirtyFrag | 9 (API 28, `IpSecManager`) | GKI 5.10/5.15/6.1/6.6/6.12/6.18 before the stable fix (5.10.255, 5.15.205, 6.1.171, 6.6.138, 6.12.87, 6.18.28, 7.0.5). Also has a non-GKI 4.14 port for the Samsung Exynos 9611 SM-M215F (`4.14.113-21183318`) and a 4.19 no-module port for the HMD Nokia 5.4 (`4.19.157-perf`) — see below. | `/apex/.../crash_dump64` (or `/system/bin/crash_dump64` on the Samsung non-GKI port), writable-by-init app data dir, loadable unsigned module (GKI/Samsung), or APEX `crash_dump64` + `/system/lib64/libc++.so` (Nokia port), SU manager with `libksud.so` (GKI/Samsung). 4K pages, arm64. |
| DW DirtyWrap | 9 | v4.20 up to the fix (6.1.195, 6.6.165, 6.12.122, 6.18.68, 7.3.9, 7.4-rc6). 5.10/5.15 went EOL without a fix | `CONFIG_TLS` and the `tls` module/ULP already loaded (`/proc/sys/net/ipv4/tcp_available_ulp` contains `tls`, or `tls` in `/proc/modules`). GKI builds after Jan 2026 disabled `CONFIG_TLS`; some OEM kernels still ship it. 4K pages. |
| DC DirtyClone | 9 | 3.9–5.10.256, 5.11–5.15.207, 5.16–6.1.173, 6.2–6.6.140, 6.7–6.12.90, 6.13–6.18.32, 6.19–7.0.9 (fixes: 5.10.257, 5.15.208, 6.1.174, 6.6.141, 6.12.91, 6.18.33, 7.0.10, 7.1-rc5) | `libbase.so` with `~LogMessage`, loopback UDP, `app_process`/IpSecManager. 4K pages, arm64. |
| GL GhostLock | profile-defined (engine verified to start on Android 11; bundled profiles target 5.10–6.18) | Exact `uname -r` match against a bundled LSPrivilege profile (88 profiles, kernels 5.10–6.18) | arm64, profile in `assets/glprofiles`. This is inherently per-build: an exact kernel release is required. |

So on Android 7/8 (API 24–27) only GhostLock could apply, and only if the
device kernel exactly matches a bundled profile (the bundled profile set
starts at 5.10, so in practice Android 12+). DF/DW/DC all depend on
`IpSecManager` (API 28) or kTLS. There is no single kernel bug that covers all
Android 7+ devices; DWRoot makes the constraint explicit instead of claiming
universal support.

### Non-GKI kernels (e.g. Samsung Exynos 9611, kernel 4.14)

Tested device: **Samsung SM-M215F (Galaxy M21), Exynos 9611, Android 11,
kernel `4.14.113-21183318`, build `M215FXXU2BUG2`**, locked bootloader,
SELinux Enforcing with Samsung's `CONFIG_ALWAYS_ENFORCE`.

- **DirtyClone (DC)** is the no-module non-GKI path. It patches `libbase.so`,
  gets init-domain execution and starts a uid-0 root daemon
  (`u:r:shell:s0`). It works on this device and is what `Auto` picks, because
  it needs no kernel module, no KMI match and no APEX layout.
- **DirtyFrag (DF)** now also works on this non-GKI kernel and **loads
  KernelSU**. The DF engine resolves `/system/bin/crash_dump64` when the APEX
  path is absent, uses the BUG2-matched `dfroot-nongki` 4.14 LKM
  (`engines/df/lkm/nongki/dfroot.c`) and the bundled
  `assets/nongki/4.14.113-21183318/kernelsu.ko`. Select **DF** and tap
  **Launch Root** to get KernelSU (`su` in `u:r:shell:s0` under Enforcing).
  This is a data-only path: it rewrites SELinux permission-hook function
  pointers in `security_hook_heads` to a `mov w0,#0; ret` stub via the
  `FIX_TEXT_POKE0` fixmap, keeps all label/transition hooks and redirects
  `inode_post_setxattr` so KernelSU's `ksu_file` context is stored as
  valid `shell_data_file`. It does not reboot and does not disable SELinux
  globally; the module stays resident and the changes are per-boot.
  The bundled prebuilt `kernelsu.ko` targets manager versionCode `32693`
  (`samsung-v2.2-6-ge8e901bb`, debug cert size `0x2e8`) and verifies the
  manager certificate.
- **DW** remains GKI-only (`CONFIG_TLS` is absent on this device).
- **GhostLock** is profile-driven and can cover non-GKI kernels if an exact
  `uname -r` PRIV1 profile is added under `app/src/main/assets/glprofiles/`.

The GKI path of DF still uses `/apex/.../crash_dump64`, a KMI-built
`dfroot.ko` and the `ksud late-load` handoff of the selected manager's
`libksud.so`. The non-GKI path stages `bootstrap`, `ksud`, `dwroot.conf` and
`kernelsu.ko` into `/data/local/tmp` (after copying them out of the app data
dir with init's keyrings, so fscrypt `/data/adb` lookups succeed) and lets
the manager's `ksud late-load` load the module for KMI `android11-4.14`.
Full notes and debugging history are in [`docs/NON_GKI.md`](docs/NON_GKI.md).

Known limits of the non-GKI DF path:
- Exact kernel/module build match required: `dfroot-nongki` and
  `kernelsu.ko` are built against the `M215FXXU2BUG2` `Module.symvers`
  (`module_layout` CRC `0x7626fb03`) and vermagic
  `4.14.113-21183318`. Other builds need the module rebuilt against their
  own headers.
- The KernelSU manager must match the bundled module's version/cert
  (`samsung-v2.2-6-ge8e901bb`, versionCode `32693`).
- Every cold boot must be re-rooted: run DF once after boot to load
  `dfroot` + `kernelsu`; `su` and KernelSU are gone after a reboot.
- `su` runs as uid 0 in `u:r:shell:s0` and `getenforce` still reports
  `Enforcing`. The module redirects SELinux permission hooks, so SELinux
  checks are bypassed while it is loaded; normal Linux file ownership/mode
  checks still apply. Sysfs tuning such as the M21 OC app expects this
  DF+KernelSU boot rather than DirtyClone-only root (see below).

### Nokia 5.4 (Android 12, kernel 4.19.157-perf, non-GKI)

Tested device: **HMD Nokia 5.4** (`DRDA_sprout` / `DoctorDoom`, SM6115 Snapdragon 662),
Android 12 (API 31), build `00WW_3_46F`, kernel `4.19.157-perf`, 4K pages, arm64,
locked bootloader (`ro.boot.flash.locked=1`, `sys.oem_unlock_allowed=0`),
SELinux Enforcing.

- **DirtyFrag (DF)** now has a no-module 4.19 port: the AES-CBC page-cache write
  patches `/apex/com.android.runtime/bin/crash_dump64` with `splicehelper`, then
  patches `/system/lib64/libc++.so` (`std::ostream::sentry`) with a small
  shellcode (`engines/df/libcxx_nokia.S`). When init logs and hits the hook, the
  shellcode calls `fchmodat("/data/local/tmp", 0777)` from init, sets
  `/proc/self/attr/exec = u:r:shell:s0`, and execs
  `<app nativeLibraryDir>/librshd.so` through `/system/bin/sh -c`. A second
  init child transitions to `vendor_qti_init_shell` via `/vendor/bin/sh` and
  sets stock-max `performance` CPU governors (and `*kgsl*` devfreq governors
  where exposed); `fchmodat`/`sysfs` changes are per-boot and thermal
  protections are unchanged. The engine considers it successful when
  `/dev/dfg3` appears and returns `rc=0`.
- **Root server** (`engines/df/nokia/rshd.c`, packaged as `librshd.so`): runs as
  uid 0 in `u:r:shell:s0` and serves commands on the abstract UNIX socket
  `@dwrootd`. It also forks a logcat poller (`DWRootCmd` tag) and writes results
  to `/data/local/tmp/.dwroot_out` (0666) so the app command box can run root
  commands even though the app domain cannot connect to a shell-domain socket.
  The client `engines/df/nokia/rsh.c` (`librsh.so`) can be run from adb shell:
  `P=$(pm path dw.root | sed 's/package://;s/base.apk//'); "${P}lib/arm64/librsh.so" -c 'id'`.
- **DirtyClone (DC)** is disabled on this kernel: its GRO page-cache write
  path crashed/rebooted the Nokia during testing (even unchanged no-op writes).
  **DirtyWrap (DW)** is unavailable (no kTLS module/ULP); **GhostLock (GL)** has
  no 4.19 profile. Kernel module loading is not used: HMD's matching 5.4
  defconfigs enable `CONFIG_MODULE_SIG_FORCE=y` + SHA512 signing and vendor
  `.ko` files are signed.
- **Known limits of the Nokia port**: init's seccomp filter blocks
  `socket(AF_INET)` with `EACCES`, so the root server uses AF_UNIX only; the
  shell domain lacks `capability dac_override`, so the init shellcode
  temporarily chmods `/data/local/tmp` to 0777 (until reboot) and the server
  writes its response file there; `getenforce` still reports `Enforcing`; root
  and the server are per-boot. No SU manager is required for this path. Full
  notes: [`docs/NOKIA_4_19.md`](docs/NOKIA_4_19.md).

## How it works

The app is a thin UI + preflight + launcher. Each exploit is a standalone
aarch64 program packaged as `lib<name>.so` in the APK's native library
directory and executed as its own process (not linked into the app):

- **DF** (`libdfengine.so` + `libbootstrap.so`): the app creates an AES-CBC
  ESP-in-UDP transform with `IpSecManager` and passes the encap port, SPI and
  key to the engine. The engine performs the ESP page-cache writes, patches
  `crash_dump64` (`/apex/com.android.runtime/bin/crash_dump64` on GKI,
  `/system/bin/crash_dump64` on the non-GKI port) with a `splicehelper`,
  writes `dfroot.ko` into a vendor `.so`, hooks libc++'s
  `std::ostream::sentry`, triggers init to run shellcode, transitions to
  `vendor_modprobe` and `insmod`s the module. On GKI the module makes SELinux
  permissive and runs `bootstrap`, which reads
  `/data/user_de/0/dw.root/dwroot.conf` and late-loads the selected SU
  manager's `ksud`/`apd`. On the non-GKI SM-M215F port the module instead
  stays resident, redirects SELinux permission hooks data-only,
  maps `inode_post_setxattr` (`ksu_file` → `shell_data_file`) so `/data/adb/ksud`
  stays executable while `bprm_set_creds` remains active, copies the staged
  files to `/data/local/tmp`, and runs `bootstrap` as a shell-SID UMH helper
  with init's keyrings; `bootstrap` invokes the manager's `ksud late-load`
  and relabels `/data/adb/ksud`. On the Nokia 5.4 4.19 port DF skips the
  kernel module and instead installs a `libc++` shellcode that transitions
  init to `u:r:shell:s0` and starts the `librshd.so` root command server (see
  the Nokia section above).
- **DW** (`libdwengine.so`): single self-contained binary from
  DirtyWrap-Android. Stage 0 overwrites the page cache of `/system/bin/iptables`
  via the kTLS `sk_msg_clone` cursor bug so netd re-execs a payload on
  `127.0.0.1:45678`; stage 1 runs the same `crash_dump → libc++ → init →
  vendor_modprobe → dfroot.ko` chain. Staging paths are patched from
  `/data/local/tmp/dwroot` to `/data/user_de/0/dw.root` so the app can write
  them. After `full` starts the root shell, the command box sends commands to
  the engine's stdin.
- **DC** (`libdcengine.so`): DirtyClone CLI with an added Android 9–12 (`fmt`
  v6) cave symbol list for `libbase.so`. The app runs `-v [-z] -S` to install
  the init relay + daemon, then `-C -c <cmd>` for commands. The command box
  runs further `-C -c` commands through the same root daemon.
- **GL** (`libglengine.so`): LSPrivilege's native engine. The app copies the
  bundled PRIV1 profile whose name equals `uname -r` and runs
  `--load-prebuilt-profile <bin>` with `LSPRIVILEGE_HOME`/`TMPDIR` set to the
  app files dir and `LSPRIVILEGE_KSUD` pointing at the staged `ksud`.

The `applicationId` is `dw.root` so the device-protected data directory
(`/data/user_de/0/dw.root`) is exactly the fallback path baked into the
DirtyWrap-Android `dfroot.ko`/`bootstrap`.

## Layout

```
app/                 Android app (Java, minSdk 24, arm64-v8a)
  src/main/java/dw/root/
    MainActivity.java       device panel, exploit selector, SU manager picker, command box
    ExploitRunner.java      preflight, kernel-range checks, engine dispatch
    DirtyFragEngine.java    IpSecManager AES-CBC setup + libdfengine.so
    GhostLockEngine.java    exact-profile lookup + libglengine.so
    BootReceiver.java       optional start-at-boot (Auto)
  src/main/jniLibs/arm64-v8a/   built engines (see scripts/build_engines.sh; includes librshd.so/librsh.so for Nokia)
  src/main/assets/glprofiles/   LSPrivilege PRIV1 profiles, named by uname -r
  src/main/assets/nongki/4.14.113-21183318/kernelsu.ko  non-GKI KernelSU LKM
engines/
  df/   DFRoot sources (exp.c, libcxx.S, libcxx_nokia.S, splicehelper.c, bootstrap.c, lkm/) + ko/
        nokia/rshd.c, nokia/rsh.c  Nokia 4.19 AF_UNIX root server + client (librshd.so/librsh.so)
        lkm/nongki/dfroot.c   non-GKI 4.14 data-only SELinux hook-redirect LKM
  dw/   DirtyWrap-Android sources and prebuilt blobs (GPL-2.0)
  dc/   dirtyclone-cli sources (GPL-3.0), with Android 11 cave symbols added
  gl/   LSPrivilege prebuilt native engine + profiles (GPL-3.0)
m21oc/                     standalone M21 OC app (bundles libdcengine.so)
scripts/build_engines.sh   builds DF/DW/DC with NDK, installs GL binary + profiles
scripts/fetch_gl.sh        re-downloads LSPrivilege release assets if needed
docs/                      architecture and test notes (NON_GKI.md, TESTING.md)
```

## Releases

GitHub releases under
[Zektopic/DWRoot](https://github.com/Zektopic/DWRoot/releases):

- `v0.3-alpha` — DWRoot APK with non-GKI DirtyFrag + KernelSU (SM-M215F),
  Nokia 5.4 4.19 no-module root server port, and the M21 OC controls; latest
  APK asset at the time of writing.
- `m21oc-v1.0` — standalone M21 OC APK.
- `v0.2-alpha` — earlier multi-exploit build (superseded).

## Build

Prerequisites (Linux recommended; all steps also work from Git Bash):

- JDK 21 (`JAVA_HOME`), Android SDK with platform/build-tools and NDK r29
  (`ANDROID_NDK_HOME`), `xxd`, `unzip`.
- Android SDK Platform 37 + Build-Tools 37.0.0 (AGP 9.4.0, Gradle 9.7.1).

```sh
# 1. native engines -> app/src/main/jniLibs/arm64-v8a + assets/glprofiles
bash scripts/build_engines.sh

# 2. APK
./gradlew :app:assembleDebug
# output: app/build/outputs/apk/debug/DWRoot_0.1.apk

# 3. install
adb install -r app/build/outputs/apk/debug/DWRoot_0.1.apk
```

`scripts/build_engines.sh` uses `$HOME/android-sdk/ndk/29.0.14206865` by
default; override `ANDROID_NDK_HOME`, `ANDROID_JAR`, `D8` and `JAVA_HOME` as
needed.

## Usage

1. Install a KernelSU-compatible manager (KernelSU, SukiSU Ultra, ReSukiSU,
   BakaSU, KowSU) or APatch if you want `ksud`/`apd` late-load.
2. Open DWRoot. The top panel shows model, Android version, security patch,
   kernel release, ABI, page size, SELinux, kTLS state and which exploits are
   applicable.
3. Pick an exploit (or leave **Auto**), pick the SU manager, tap **Launch
   Root**.
4. For DirtyWrap and DirtyClone, use the command box at the bottom to run
   commands as root (DW: written to the engine's root shell stdin; DC: `-C -c`
   against the root daemon). For DF/GL, the selected SU manager provides `su`.
5. **Non-GKI SM-M215F (BUG2)**: install the matching KernelSU manager
   (`samsung-v2.2-6-ge8e901bb`, versionCode `32693`), pick **DF** (not
   `Auto`, which prefers DirtyClone on this device) and tap **Launch Root**.
   After `ksud late-load` completes, KernelSU shows Working and
   `adb shell su -c 'id; getenforce'` returns uid 0 under `Enforcing`.
   Root and the hook redirect are per-boot.
6. **Nokia 5.4 (4.19.157-perf, Android 12)**: open DWRoot and pick **Auto**
   (Auto selects DF; DirtyClone is disabled on this kernel), then tap
   **Launch Root**. No SU manager is needed. The app command box then runs
   commands as uid 0 (`u:r:shell:s0`, SELinux still `Enforcing`) through the
   root server; from adb shell the same server is reachable with the APK's
   `librsh.so` client:
   `P=$(pm path dw.root | sed 's/package://;s/base.apk//'); "${P}lib/arm64/librsh.so" -c 'id'`.
   Root is per-boot.

### M21 OC app

`m21oc/` is a small standalone Android app for the SM-M215F that toggles
stock-max performance and restores defaults. **CPU Max OC** is the CPU-only
profile for BOINC/sustained CPU work (fixed-performance mode, deviceidle
disabled, low-power off, all cores `performance` governor with stock-max
`scaling_max_freq`). **Complete GPU+CPU** adds thermal override status 0,
Mali `dvfs_max_lock` 1053000 and MIF 2093000 (via the writable Exynos
`debug_scaling_devfreq_max`). No voltage/above-factory overclocking is done,
and the Exynos thermal driver remains active. Its sysfs writes need root and
an enforcing-bypassed domain, so boot the device with DWRoot **DF +
KernelSU** first; DirtyClone-only root (`u:r:shell:s0` with SELinux actively
enforcing at boot) gets `Permission denied` on those sysfs files.
See [`m21oc/README.md`](m21oc/README.md).

Recovery is a reboot: page-cache patches, the module and SELinux state all
reset. Do not run `setenforce 1` inside a DirtyWrap/DirtyClone root shell that
was started with permissive mode.

## Licensing and credits

DWRoot is a combined distribution of separate programs:

- `app/`, `engines/df/`: GPL-2.0, derived from
  [diabl0w/DFRoot](https://github.com/diabl0w/DFRoot). `engines/df/bootstrap.c`,
  the embedded `ko/dfroot-*.ko` and `engines/df/lkm/dfroot.c` come from
  [HoneyWhiteCloud/DirtyWrap-Android](https://github.com/honeywhitecloud/dirtywrap-android)
  (GPL-2.0) because its module probes both `/data/local/tmp/dwroot` and
  `/data/user_de/0/dw.root`. The non-GKI 4.14 module source
  `engines/df/lkm/nongki/dfroot.c` and its built
  `ko/dfroot-nongki-4.14.113-21183318.ko` were written for DWRoot
  (GPL-2.0) from DFRoot's module loader and the BUG2 kernel symbol data
  described below.
- `app/src/main/assets/nongki/4.14.113-21183318/kernelsu.ko` and the
  matching `ksud`/manager path: GPL-2.0 KernelSU LKM built from the
  [KernelSU](https://github.com/tiann/KernelSU) fork at
  [Rikugan-LK/KernelSU](https://github.com/Rikugan-LK/KernelSU) branch
  `android11-4.14-main`, with non-GKI 4.14 fixes (legacy direct syscall
  wrappers, pre-4.17 SID fallback, BUG2 `Module.symvers`). The KernelSU
  manager APK itself is not redistributed here.
- `engines/df/libcxx_nokia.S`, `engines/df/nokia/rshd.c`,
  `engines/df/nokia/rsh.c` and the built `librshd.so`/`librsh.so`: written for
  DWRoot (GPL-2.0) for the Nokia 5.4 4.19 port; the Nokia reference kernel tree
  used during development came from
  [HMD-Nokia-OSS-Kernels/android_kernel_hmd_nokia5.4](https://github.com/HMD-Nokia-OSS-Kernels/android_kernel_hmd_nokia5.4)
  (HMD Global's published GPL kernel source).
- `engines/dw/`: GPL-2.0, from
  [HoneyWhiteCloud/DirtyWrap-Android](https://github.com/honeywhitecloud/dirtywrap-android).
  Local change: staging directory patched to `/data/user_de/0/dw.root`.
- `engines/dc/`: GPL-3.0, from
  [flipphoneguy/dirtyclone-cli](https://github.com/flipphoneguy/dirtyclone-cli)
  (based on DirtyCloneAndroid by vanshsantoshi). Local change: Android 9–12
  `fmt::v6` `fallback_format<double>` / `format_float<double>` cave symbols.
- `engines/gl/`: GPL-3.0, LSPrivilege native binary and kernel profiles from
  [LSPosed/LSPrivilege](https://github.com/LSPosed/LSPrivilege) pre-release
  (`lsprivilege`, `LSPrivilege-kernel-profiles.zip`). See `engines/gl/NOTICE`.
  LSPrivilege's `kernel/` sources are GPL-2.0-only.

Each engine is an independent executable invoked through `ProcessBuilder`;
licenses and full corresponding sources live in their own `engines/*`
directories.

Vulnerability research and upstream credits: Juan Agustín Niccolini /
@agusnicco (DirtyWrap), diabl0w (DFRoot), HoneyWhiteCloud
(DirtyWrap-Android), flipphoneguy / vanshsantoshi (DirtyClone), LSPosed /
LSPrivilege and its upstreams (GhostLock), tiann and the KernelSU
contributors (KernelSU, GPL-2.0), the Rikugan-LK KernelSU fork for the
Android 11 / 4.14 non-GKI patches and prebuilt module, topser9's
`kernel_samsung_Exynos9611` repository for the `M215FXXU2BUG2` kernel source
and `Module.symvers` used to build the BUG2 modules, Samsung for the Exynos
9611 / SM-M215F kernel and its published kernel sources, and the
`awesome-temporary-root` maintainers for the patch-floor references.

M21 OC credits: DirtyClone engine by flipphoneguy / vanshsantoshi
(`engines/dc`, GPL-3.0), used from DWRoot; the M21 OC app itself was written
for this project. Its stock-max targets (CPU `performance`, Mali
`dvfs_max_lock` 1053000, MIF 2093000) come from the kernel's own
`dvfs_table`/devfreq limits and do not raise voltages or exceed factory
clock ceilings.
