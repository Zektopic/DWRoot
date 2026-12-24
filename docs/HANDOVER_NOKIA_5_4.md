# Handover — Nokia 5.4 (HMD) proper root + KernelSU investigation

Date: 2026-12-24. Use this as the starting point for a new chat/session.

## Goal

Get **proper root** and **KernelSU** working on the second test phone, a
**Nokia 5.4** (`DRDA_sprout` / `DoctorDoom`, SM6115 Snapdragon 662), Android 12
(API 31), build `00WW_3_46F`, kernel `4.19.157-perf`, aarch64, 4K pages,
locked bootloader, SELinux Enforcing.

## Bottom line

- **KernelSU is currently impossible on this Nokia** without one of:
  1. an OEM/HMD-signed `kernelsu.ko`,
  2. a kernel-memory write / module-signature-check bypass for 4.19.157, or
  3. bootloader unlock + flashing a boot image/kernel that disables
     `CONFIG_MODULE_SIG_FORCE` or has KernelSU built in.
- A **temporary no-module root** works via DirtyFrag (DF) and is verified:
  uid 0 in `u:r:shell:s0` under SELinux `Enforcing`, per-boot, with app command
  box and Termux helpers. This is not KernelSU (no `su` kernel driver/manager
  support).
- No further software-only fix was found with the available DWRoot engines.

## Why KernelSU fails — exact evidence

`/proc/config.gz` is readable via the root shell (`IKCONFIG_PROC=y`) and
contains:

```
CONFIG_MODULES=y
CONFIG_MODULE_UNLOAD=y
CONFIG_MODVERSIONS=y
CONFIG_MODULE_SIG=y
CONFIG_MODULE_SIG_FORCE=y
CONFIG_MODULE_SIG_ALL=y
CONFIG_MODULE_SIG_SHA512=y
CONFIG_MODULE_SIG_HASH="sha512"
CONFIG_MODULE_SIG_KEY="certs/signing_key.pem"
CONFIG_SECURITY_SELINUX=y
CONFIG_SECURITY_SELINUX_DEVELOP=y
CONFIG_KALLSYMS=y
CONFIG_KALLSYMS_ALL=y
CONFIG_KPROBES=y
```

- Linux 4.19 `kernel/module.c`: `static bool sig_enforce = IS_ENABLED(CONFIG_MODULE_SIG_FORCE); module_param(sig_enforce, bool_enable_only, 0644);` — `module_sig_check()` returns `-ENOKEY` for an unsigned module when `sig_enforce` is true. `bool_enable_only` refuses unsetting it via sysfs.
- Vendor modules in `/vendor/lib/modules` are signed (`~Module signature appended~` found in dumped `audio_stub.ko`; vermagic `4.19.157-perf SMP preempt mod_unload modversions aarch64`, `module_layout` CRC `0x9890f0af`).
- HMD published kernel source `HMD-Nokia-OSS-Kernels/android_kernel_hmd_nokia5.4` branch `nokia5.4_v1.030` is **4.19.95**, not target 4.19.157; its `certs/` directory has no `signing_key.pem` (`git show`/GitHub API checked). The private module-signing key is not available.
- KernelSU Manager installed on the Nokia: `me.weishu.kernelsu` **v3.3.2, versionCode 32767** (installed 2026-12-24 17:29). No KernelSU driver; `/system/bin/su` is absent. Manager stays "not working" because the LKM can't load.
- Rikugan-LK KernelSU fork prebuilt `android11-4.14_kernelsu.ko` targets Samsung SM-M215F 4.14.113 (`KSU_VERSION=32693`), not Nokia 4.19.157 or manager 32767.

## Why the other engines don't give kernel memory write

- **DirtyClone (DC)**: GRO page-cache write reboots the Nokia during the write
  loop; even a diagnostic loop restoring unchanged original bytes crashed after
  ~256 writes. DC is disabled in preflight on this kernel.
- **DirtyWrap (DW)**: no kTLS ULP/module on device.
- **GhostLock (GL)**: no exact 4.19 profile.
- **DirtyFrag (DF)**: AES-CBC page-cache write works, but only writes file page
  cache (used to patch `crash_dump64` and `/system/lib64/libc++.so`), not kernel
  text/data.
- Target config does **not** expose `DEVMEM`/`DEVKMEM`/`KEXEC`; `/proc/kcore`
  is read-only; locked bootloader (`ro.boot.flash.locked=1`,
  `sys.oem_unlock_allowed=0`, verified boot green).
- `sig_enforce` cannot be written via sysfs (bool_enable_only + SELinux), and
  even reading `/sys/module/module/parameters/sig_enforce` from the shell domain
  is denied.

## What currently works on the Nokia (DF no-module port)

Repo commit `e54d1b4` (root server) and `0e58e93` (CPU/GPU performance child).
Latest release asset `v0.3-alpha` `DWRoot-nonGKI.apk`: 9,497,608 bytes, sha256
`24d1d79aa95659dec5c8a3d565aba5ffc450a0f99a012b36468cb71c8cff9e67`.

Chain:
1. App creates IpSecManager AES-CBC SA and runs `libdfengine.so`.
2. `exp.c` detects `uname -r` contains `4.19.157-perf`, skips module
   (`patch_ko`), patches `/apex/com.android.runtime/bin/crash_dump64` with
   `splicehelper`, then patches `/system/lib64/libc++.so` sentry
   (`0x61f00`, cave `0xa57d0`, shellcode 912 bytes) with `libcxx_nokia.S`.
3. Init orphan reap triggers the hook in init tid 1:
   - creates `/dev/dfg3`;
   - `fchmodat("/data/local/tmp", 0777)` from init (`fowner`/`dac_override` +
     policy `setattr` on `shell_data_file`), so the later shell-domain server can
     create files there;
   - child A execs `/vendor/bin/sh -c "for f in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do echo performance > $f; done; for f in /sys/class/devfreq/*kgsl*/governor; do echo performance > $f; done"`.
     Type transition `init vendor_shell_exec -> vendor_qti_init_shell` (vendor
     policy line ~3919). `vendor_qti_init_shell` is the only available domain
     with SELinux write on `sysfs_devices_system_cpu` and `vendor_sysfs_devfreq`.
     Verified all CPU0–7 governors become `performance`. `/sys/class/kgsl` is
     `vendor_sysfs_kgsl`; this domain has read/setattr only (no write), so no
     explicit GPU max-clock lock. Only `vendor_hal_perf` has write there.
   - child B writes `/proc/self/attr/exec = u:r:shell:s0` and execs
     `<app nativeLibraryDir>/librshd.so` via `/system/bin/sh -c`.
4. `librshd.so` (uid 0 `u:r:shell:s0`) listens on abstract AF_UNIX
   `@dwrootd` (length-prefixed command protocol, spawns `/system/bin/sh -c`).
   It forks a logcat poller for tag `DWRootCmd`: app logs `<id>\t<cmd>`, server
   runs it and writes `<id>\n<output>\n[exit N]\n` atomically to
   `/data/local/tmp/.dwroot_out` (0666). This bridge exists because:
   - app domain (untrusted_app) cannot connect to shell-domain UNIX sockets
     (`connect: Permission denied`; policy allows appdomain only to logd/adbd/
     tombstoned);
   - init seccomp blocks `socket(AF_INET)` with `EACCES` (diagnostic daemon:
     `lfd=-1 errno=13`), so DirtyClone's TCP daemon can't run in init descendants;
   - app can read `shell_data_file` (`allow untrusted_app_all shell_data_file
     file read/open`) but cannot write it.
5. `exp.c` waits for `/dev/dfg3` + 400 ms, prints success, returns `rc=0`,
   restores libc++ page cache. Server persists until reboot.

Verified fresh boot:
- Launch Root (Auto selects DF; DC disabled): `DirtyFrag finished rc=0`,
  `@dwrootd` present.
- App command box `id; getenforce; uname -r` → `uid=0(root)
  gid=0(root) groups=0(root),3009(readproc) context=u:r:shell:s0`,
  `Enforcing`, `4.19.157-perf`, `[exit 0]`.
- Adb shell root client:
  ```sh
  P=$(pm path dw.root | sed 's/package://;s/base.apk//')
  "${P}lib/arm64/librsh.so" -c 'id; getenforce'
  ```
  works from shell domain (`u:r:shell:s0`).
- CPU0–7 `scaling_governor` = `performance` after Launch Root.
- Thermal trip points/vendor `thermal-engine` untouched. Android
  `ThermalService` override status 0 only.

## Known limitations of current root

- Root is **per-boot**; reboot clears page-cache patches, `/dev/dfg3`, root
  server, and `/data/local/tmp` mode change.
- Root shell is `u:r:shell:s0`; no `capability dac_override` (can't traverse
  `/storage` or create files in `/data/local/tmp` unless dir was chmod 0777 by
  init shellcode); can't write cpufreq/kgsl sysfs.
- BootReceiver did **not** auto-run on test reboots (even after app launch);
  manual **Launch Root** works.
- App UI `M21 OC` is SM-M215F-specific; Nokia framework controls are applied via
  Termux `nokia-perf` using the root bridge.

## Termux / present phone state

- Termux 0.118.3, Termux:API 0.54.1, Termux:Boot 0.8.1 (GitHub debug arm64).
- Packages: openssh 10.6p2-2, termux-api 0.60.1, root-repo, btop 1.4.8,
  htop 3.5.3. Mirror changed to `packages-cf.termux.dev` (auto mirror
  `is.mirror.flokinet.net` stalled).
- SSH: port **8022**, `ssh -p 8022 u0_a31@192.168.1.69` (PC key in
  `~/.ssh/authorized_keys`; host key added to PC known_hosts). `sshd` was started
  manually; `~/.termux/boot/start-sshd.sh` configured but Termux:Boot process was
  killed early on test boot, so auto-start didn't happen.
- Termux:API permissions granted (camera, mic, location, sensors, storage,
  contacts, phone/SMS, WRITE_SETTINGS/MANAGE_EXTERNAL_STORAGE); battery/sensors/
  torch verified.
- `$PREFIX/bin/dwroot [cmd]`: root command bridge via logcat/file; tested.
- `$PREFIX/bin/su`: shim: `su -c "cmd"` runs via dwroot (uid0/Enforcing), not a
  full PTY shell; line loop supported.
- `$PREFIX/bin/nokia-perf [apply|restore|status]`: framework fixed-performance
  true, thermalservice override 0, deviceidle disable, low_power 0; status
  prints CPU gov/thermal zones.
- Battery ops: Doze whitelist `com.termux`, `com.termux.api`, `com.termux.boot`,
  `dw.root`; appops `RUN_IN_BACKGROUND allow` and `WAKE_LOCK allow` for Termux
  (`RUN_ANY_BACKGROUND` not valid on Android 12); low_power 0; wake lock.
- **btop**: root-repo btop refuses unprivileged; root bridge has no TTY.
  Termux unprivileged can't read `/proc/stat` and can't connect `@dwrootd`.
  **htop 3.5.3 works unprivileged** in Termux (verified over SSH).
- Current boot: root server active; CPU performance governors active; thermal
  override status 0; SSH sshd manually started. Phone USB serial
  `HZQL1849GAL12300207`.

## Repo / files

- Main repo local: `C:\Users\manup\DWRoot`; remote
  `git@github.com:Zektopic/DWRoot.git`; branch `master` at `0e58e93`.
  `v0.3-alpha` asset `DWRoot-nonGKI.apk` matches `out/DWRoot-nonGKI.apk` sha256
  `24d1d79a…9e67`.
- Nokia-relevant repo files:
  - `engines/df/exp.c` — g_nokia branch, `libcxx_nokia.S` hook, skip
    `patch_ko`, fixed wait, root server launch path built from `/proc/self/exe`.
  - `engines/df/libcxx_nokia.S` — 912-byte shellcode, data + code; max stage
    budget is 1024 bytes (`restore->shell_orig[1024]`).
  - `engines/df/nokia/rshd.c` — AF_UNIX server + logcat poller + `.dwroot_out`.
  - `engines/df/nokia/rsh.c` — AF_UNIX client (librsh.so).
  - `scripts/build_engines.sh` — updated to compile `libcxx_nokia.S`,
    `librshd.so`, `librsh.so`.
  - `app/src/main/java/dw/root/ExploitRunner.java` — `isNokia194()`, DF
    preflight Nokia branch, DC disabled on Nokia.
  - `app/src/main/java/dw/root/DirtyFragEngine.java` — skip SU manager/staging
    for Nokia.
  - `app/src/main/java/dw/root/MainActivity.java` — Nokia DF command box via
    `DWRootCmd` logcat + `/data/local/tmp/.dwroot_out`.
  - `docs/NOKIA_4_19.md` — detailed Nokia notes.
- Obsidian note:
  `C:\Users\manup\Documents\GitHub\manupas-obsidian-notes\Projects\Electronics\OSS\Software-Dev\DWRoot\00-INDEX.md`
  (pushed to `ManupaKDU/manupas-obsidian-notes`).
- Build toolchain: local Windows SDK `C:\Users\manup\AppData\Local\Android\Sdk`
  (build-tools 37.0.0, platform android-37.0, NDK 29.0.14206865), JDK at
  `C:\Program Files\Android\Android Studio\jbr`. `scripts/build_engines.sh` expects
  Linux paths; for a one-off local `libdfengine.so` build we used
  `aarch64-linux-android28-clang.cmd` with `libcxx.S libcxx_nokia.S exp.c
  elf_parser.c -llog -Wl,-z,max-page-size=16384` and a locally compiled
  `splicehelper` (must be removed after build; gitignored/untracked).
  Gradle needs a temporary `signing.properties` (ignored by git) because
  `app/build.gradle.kts` reads it even for debug; remove after build.

## Possible next routes to real KernelSU (none attempted)

1. **Bootloader unlock / ABL route** (high risk, irreversible/wipe, needs
   explicit user approval): prototype-ABL repositories for Nokia 5.4 exist
   (HikariCalyx prototype ABL etc.), or EDL/firehose exploit. After unlock,
   flash a modified boot/kernel built with `CONFIG_MODULE_SIG_FORCE=n` or
   built-in KernelSU. Problem: published HMD kernel is 4.19.95, device is
   4.19.157; need exact target kernel source/config or a compatible build;
   bootloader/prototype ABL route is undocumented/risky.
2. **Kernel memory write / signature check bypass for 4.19.157**: need a new
   kernel vulnerability or primitive beyond DirtyFrag page-cache writes; not in
   DWRoot engines. `CONFIG_MODULE_SIG_FORCE=y` rules out unsigned LKM until
   `sig_enforce`/check is bypassed.
3. **OEM-signed kernelsu.ko**: impossible without HMD private key.
4. **Implement a real su daemon without kernel driver**: not KernelSU; Android
   apps cannot be elevated to uid0 by a shell-domain userspace server because
   the app cannot reach it (SELinux) and kernel credentials are not changed.
5. Optional improvements to current root if KernelSU abandoned: PTY-capable root
   bridge for interactive apps (would need app<->shell-domain IPC; SELinux
   currently blocks AF_UNIX connect, logcat file bridge is non-interactive),
   or package `htop`/status scripts in a Nokia helper app.

## Quick recovery commands

```sh
adb devices -l                      # Nokia serial HZQL1849GAL12300207
adb shell 'input keyevent KEYCODE_WAKEUP; am start -n dw.root/.MainActivity'
# tap LAUNCH ROOT (or use uiautomator bounds from current UI)
P=$(adb shell pm path dw.root | tr -d '\r' | sed 's/package://;s/base.apk//')
adb shell "${P}lib/arm64/librsh.so -c 'id; getenforce'"
adb shell 'cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor'
ssh -p 8022 u0_a31@192.168.1.69 'dwroot "id; getenforce"; su -c "id"; nokia-perf status'
```
