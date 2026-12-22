# Architecture

DWRoot is an Android app (`dw.root`, `minSdk 24`, `arm64-v8a`) that launches
one of several independent temporary-root engines. Engines are separate
processes shipped as `lib*.so` in the APK's native library directory; nothing
is linked into the app.

## Components

```
MainActivity (Java)
  ├─ ExploitRunner.preflight()   reads props / proc / assets, computes kernel patch floors
  ├─ ExploitRunner.run(DIRTYFRAG) -> DirtyFragEngine  -> libdfengine.so (+ libbootstrap.so)
  ├─ ExploitRunner.run(DIRTYWRAP) -> startDirtyWrap    -> libdwengine.so  (stdin kept open)
  ├─ ExploitRunner.run(GHOSTLOCK) -> GhostLockEngine   -> libglengine.so  (profile asset)
  └─ ExploitRunner.run(DIRTYCLONE)-> DirtyCloneEngine  -> libdcengine.so
```

### DF — DirtyFrag (CVE-2026-43284)

`DirtyFragEngine` mirrors DFRoot's app flow:

1. `IpSecManager` opens a UDP encapsulation socket, allocates an SPI on
   `127.0.0.1`, and builds an AES-CBC transport-mode ESP transform.
2. `libdfengine.so` (DFRoot `exp.c`) receives `--encap-port --sender-port
   --spi --aes-key`, computes `IV = AES_ECB_DEC(key, old) XOR new`, splices
   16-byte blocks of the target file into a UDP socket and lets ESP decrypt in
   place into the page cache.
3. The engine writes `splicehelper` into `crash_dump64`, uses the resulting
   `crash_dump`-domain bridge to read/write `vendor_file` pages, writes
   `dfroot.ko` into a vendor `.so`, hooks `std::ostream::sentry::sentry()` in
   `libc++.so`, and triggers init (`tid=1`) via an orphan reap.
4. The init shellcode writes `u:r:vendor_modprobe:s0` to
   `/proc/self/attr/exec` and executes `/vendor/bin/insmod <vendor carrier>`.
5. `dfroot.ko` sets `selinux_state = false` (with an `avc_has_perm*` fallback
   when `CONFIG_SECURITY_SELINUX_DEVELOP=n`), patches known OEM hooks
   (Oppo/OnePlus, Samsung DEFEX), and runs `call_usermodehelper` with a shell
   that probes `/data/local/tmp/dwroot` and `/data/user_de/0/dw.root` for
   `bootstrap`.
6. `bootstrap` reads `dwroot.conf` (`su_manager`, `kmi`, `run_id`,
   `allow_shell`, `soft_reboot`, `set_ro`, `disable_modules`) and runs
   `ksud late-load --kmi <kmi> --allow-shell --package-name <su_manager>`.

DFRoot's original `dfroot.ko` hard-codes `/data/user_de/0/df.root/bootstrap`.
DWRoot instead embeds DirtyWrap-Android's `dfroot-*.ko` builds and
`bootstrap.c`, which already probe `/data/user_de/0/dw.root` — so no binary
patching of the module is needed and the same module serves DF and DW.

### DW — DirtyWrap (CVE-2026-145930)

`libdwengine.so` is DirtyWrap-Android's `dw_netd_root_full` built from source
with two path edits: `DW_STAGE_DIR` and `exp_dw.c:g_stage` changed from
`/data/local/tmp/dwroot` to `/data/user_de/0/dw.root` (app-writable device
protected storage). Stage 0 uses the kTLS `sk_msg_clone()` cursor wrap to
overwrite `/system/bin/iptables` page cache and gets netd to re-exec a payload
on `127.0.0.1:45678`. Stage 1 reuses the `crash_dump64 → libc++ → init →
vendor_modprobe → dfroot.ko` chain.

The app starts `libdwengine.so full` and keeps its stdin open; the command box
forwards lines to the engine's root shell stdin, whose output is streamed to
the log view.

### GL — GhostLock (CVE-2026-43499)

GhostLock needs exact kernel offsets and stack geometry, so it is profile
driven. `engines/gl` bundles the LSPrivilege native engine (arm64, release
`pre-release`) and its 88 PRIV1 `.bin` profiles under
`app/src/main/assets/glprofiles/<uname-r>.bin`. Preflight enables GhostLock
only when the current `uname -r` has an exact profile file. The engine runs
with `--load-prebuilt-profile` and `LSPRIVILEGE_HOME/TMPDIR/HOME` pointing at
the app files dir; `LSPRIVILEGE_KSUD` points at a staged `ksud`/`apd`.

### DC — DirtyClone (CVE-2026-43503)

`libdcengine.so` is dirtyclone-cli's `dc` with two changes:

1. `CAVE_SYMBOLS` gains the `fmt::v6` (`fmt2v6`) `fallback_format<double>`,
   `format_float<double>`, `fallback_format<long double>` and
   `format_float<long double>` symbols used by Android 9–12 libbase (the
   upstream list only knows `fmt::v7`, which exists on Android 14+). On an
   Android 11 libbase, `fallback_format<double>` at `0x1abac` (2396 bytes)
   yields a 1288-byte page-aligned cave after `0x1b000`.
2. When `DC_SA_PORT`, `DC_SA_SPI` and `DC_SA_SENDER` are present in the
   environment, `sa_start()` uses them instead of forking
   `/system/bin/app_process SaBroker`.

The app creates the AES-GCM ESP-in-UDP SA itself
(`AUTH_CRYPT_AES_GCM`, 20-byte `GRO_KEY`, 128-bit tag) because Samsung
Android 11 firmware aborts `app_process` started from the shell domain
("Error changing dalvik-cache ownership" / binder failure). The engine's
per-byte GRO + ESP writer then patches `libbase.so` (`~LogMessage` branch to a
relay in the cave), triggers an init reap, and the relay stages
`/data/local/tmp/.dirtyclone/dc` and starts the root daemon (uid 0,
`u:r:shell:s0`). The app talks to it over `127.0.0.1:31337` through
`libdcengine.so -C -c <cmd>`.

## Preflight and patch floors

`ExploitRunner.preflight()` parses the leading `a.b.c` of the kernel release
and compares against stable fix versions:

| Exploit | Stable fixes |
| --- | --- |
| DF DirtyFrag | 5.10.255, 5.15.205, 6.1.171, 6.6.138, 6.12.87, 6.18.28, 7.0.5 |
| DW DirtyWrap | 6.1.195, 6.6.165, 6.12.122, 6.18.68, 7.3.9 (5.10/5.15 never fixed) |
| DC DirtyClone | 5.10.257, 5.15.208, 6.1.174, 6.6.141, 6.12.91, 6.18.33, 7.0.10 |
| GL GhostLock | not version-gated; exact profile match only |

Vendor kernels backport out of order, so these are heuristic gates. The
engine itself verifies the write before triggering init (DF/DW/DC check the
page-cache bytes; DC/DW refuse before touching init if verification fails).

## Process / SELinux boundary

- DF, DW, DC stage 0, and GL run under the app UID (`untrusted_app`).
- DF/DW's `crash_dump64` patch executes `splicehelper` in `crash_dump` domain
  via the AOSP `crash_dump_exec` transition to reach `vendor_file`.
- The DF/DW kernel module's UMH shell executes `bootstrap` from
  `/data/user_de/0/dw.root`; the app owns that directory and writes
  `bootstrap`, `ksud`/`apd` and `dwroot.conf` there.
- DC's relay runs in init, then forks a child that transitions to
  `u:r:shell:s0` (uid 0) to stage and run the daemon.

## Why separate engine processes

The engines carry different upstream licenses (GPL-2.0 for DF/DW, GPL-3.0
for DC/GL). Keeping each as its own executable with its own source tree and
`LICENSE`, invoked over `ProcessBuilder`/sockets/stdin, keeps the distribution
an aggregate of independent programs while reusing the proven upstream code
unchanged.
