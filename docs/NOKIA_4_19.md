# Nokia 5.4 (HMD, Android 12, kernel 4.19.157-perf) — DirtyFrag no-module root

Device: Nokia 5.4 (`DRDA_sprout` / `DoctorDoom`, SM6115 Snapdragon 662),
Android 12 (API 31), build `00WW_3_46F`, kernel `4.19.157-perf`, aarch64,
4K pages, locked bootloader (`ro.boot.flash.locked=1`,
`sys.oem_unlock_allowed=0`, vbmeta digest/device_state locked), SELinux
Enforcing, no KernelSU/APatch manager.

## What was tried

- **DirtyClone (DC)** — preflight says candidate (4.19 in affected range,
  `/system/lib64/libbase.so` present), but the GRO page-cache write causes the
  device to reboot during the write loop. Even a diagnostic loop writing the
  original (unchanged) bytes to the cave page rebooted after ~256 writes.
  Because `BootReceiver` auto-runs `Auto`, a plain DWRoot install also created a
  reboot loop on this phone; DC is disabled in preflight on this kernel and the
  current test builds disable BootReceiver.
- **DirtyWrap (DW)** — no kTLS ULP/module (`/proc/sys/net/ipv4/tcp_available_ulp`
  empty, no `tls` in `/proc/modules` or `/vendor/lib/modules`).
- **GhostLock (GL)** — no 4.19 profile.
- **Kernel module route** — HMD's published Nokia 5.4 tree
  (`HMD-Nokia-OSS-Kernels/android_kernel_hmd_nokia5.4`, versions <= V1.150)
  configures `CONFIG_MODULE_SIG=y`, `CONFIG_MODULE_SIG_FORCE=y`,
  `MODULE_SIG_SHA512=y`; the vendor modules in `/vendor/lib/modules` carry a
  module signature (`~Module signature appended~`). Loading an unsigned
  `dfroot.ko`/KernelSU LKM is therefore not an option without another bypass.

## Working path (DirtyFrag, no module)

1. The app creates an `IpSecManager` AES-CBC ESP-in-UDP SA and runs
   `libdfengine.so` with the port/SPI/key (same as the GKI path).
2. `libdfengine.so` detects `4.19.157-perf` from `uname`, builds the root
   command string `exec <nativeLibraryDir>/librshd.so` (from `readlink
   /proc/self/exe`), and uses `libcxx_nokia.S` instead of the GKI payload.
3. The CBC write primitive patches `/apex/com.android.runtime/bin/crash_dump64`
   with `splicehelper` (verified), then patches
   `/system/lib64/libc++.so` (`_ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryC1ERS3_`)
   with the 640-byte shellcode (hook trampoline at `0x61f00`, shellcode cave at
   the executable segment tail `0xa57d0` on this build).
4. Triggering an orphan init reap makes init log and hit the libc++ hook:
   - creates `/dev/dfg3` one-shot mutex;
   - from init (uid 0, `u:r:init:s0`, init has `fowner` + `dac_override` and
     `setattr` on `shell_data_file`) calls `fchmodat(AT_FDCWD,
     "/data/local/tmp", 0777)`;
   - writes `/proc/self/attr/exec = u:r:shell:s0` (allowed by policy:
     `allow init shell_exec execute`, `allow init shell process transition`,
     `allow init self setexec`);
   - execs `/system/bin/sh -c "exec <app>/lib/arm64/librshd.so"`.
5. `librshd.so` runs as uid 0 in `u:r:shell:s0`. It binds abstract AF_UNIX
   socket `@dwrootd` and serves a simple length-prefixed command protocol
   (fork `/system/bin/sh -c`, output + 4-byte exit status). It also forks a
   logcat poller for tag `DWRootCmd`: the app command box logs
   `<id>\t<command>`; the poller runs it and atomically writes
   `/data/local/tmp/.dwroot_out` (`<id>\n<output>\n[exit N]\n`, mode 0666),
   which the app can read (`untrusted_app_all shell_data_file file read/open`).
6. `libdfengine.so` waits for `/dev/dfg3` + 400 ms, prints `nokia root server:
   started`, returns `rc=0`, and restores the libc++ page-cache patches.

## Verified on device

- Fresh boot + Launch Root (`Auto` → DF): `DirtyFrag finished rc=0`,
  `/proc/net/unix` shows `@dwrootd`.
- Root command from app command box (`id; getenforce; uname -r`):
  `uid=0(root) gid=0(root) groups=0(root),3009(readproc) context=u:r:shell:s0`,
  `Enforcing`, `4.19.157-perf`, `[exit 0]`.
- Same server from adb shell using the APK's `librsh.so` client:
  `P=$(pm path dw.root | sed 's/package://;s/base.apk//'); "${P}lib/arm64/librsh.so" -c 'id'`.
- `/data/local/tmp` is 0777 after the exploit; root shell can create files there
  (e.g. `librshd.so` writes `.dwroot_out`), which was not possible before due to
  DAC (shell domain has no `capability dac_override` in this policy).

## Limits / notes

- Temporary per-boot root; reboot clears page-cache patches, `/dev/dfg3` mutex,
  the root server and the chmod on `/data/local/tmp`.
- SELinux remains `Enforcing` (`getenforce`); root is in `u:r:shell:s0`.
- Init seccomp blocks `socket(AF_INET)` with `EACCES` (confirmed by diagnostic
  daemon `lfd=-1 errno=13`), so the root server is AF_UNIX-only; DirtyClone's
  TCP daemon cannot be used in an init descendant without escaping seccomp.
- App process (untrusted_app) cannot connect to a shell-domain abstract socket
  (`connect: Permission denied`), hence the logcat command bridge + readable
  `/data/local/tmp/.dwroot_out` file for the app command box.
- The Nokia reference kernel tree from HMD is 4.19.95 (V1.030/V1.150); the
  device runs 4.19.157-perf, so the no-module path avoids depending on vendor
  `Module.symvers`/module signing.
