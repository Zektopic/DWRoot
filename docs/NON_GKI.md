# Non-GKI path (Samsung Exynos 9611 / SM-M215F, kernel 4.14.113)

> **Status note (2026-12-24):** the sections between here and
> [Final working KernelSU path](#final-working-kernel-su-path-2026-12-24-verified-on-sm-m215f-bug2)
> are chronological investigation notes and contain superseded conclusions
> (e.g. "DF disabled", "SELinux permissive", "open steps"). The authoritative
> end state is the final section: **DirtyFrag + non-GKI KernelSU works on
> BUG2** via data-only SELinux permission-hook redirection, and `Auto` still
> prefers DirtyClone because it needs no module.

## What already works

DirtyClone (DC) needs no kernel module or KMI and gives a uid-0 root shell in
`u:r:shell:s0` under SELinux Enforcing. See `TESTING.md` for the verified
device output. The preflight/selector disables DF/DW/GL on this device and
`Auto` chooses DC. DirtyFrag is selectable manually and now also loads
KernelSU on this device.

## KernelSU on this non-GKI kernel

The device has a Samsung-targeted KernelSU manager installed
(`me.weishu.kernelsu`, version `samsung-v2.2-6-ge8e901bb`). On the Linux build
box (`~/m21root`) a matching kernel tree and modules were prepared earlier:

- `kern-src/Kernel` — Samsung 4.14.113 source, `.config` and `Module.symvers`
  present; `include/generated/utsrelease.h` is `4.14.113-21183318` (matches
  the device `uname -r`).
- `ksu/kernel/kernelsu.ko` — KernelSU LKM built against that tree, vermagic
  `4.14.113-21183318 SMP preempt mod_unload modversions aarch64`.
- `dfroot/lkm/nongki/dfroot.ko` — non-GKI DFRoot module (kallsyms_lookup_name,
  pre-4.17 `selinux_enforcing`, `/system/bin/crash_dump64` page-cache drop,
  UMH bootstrap under `/data/user_de/0/df.root/bootstrap`).
- `kbuild.sh` — clang module build wrapper. Modules compile; the full vmlinux
  link currently ends on an undefined `stpcpy` from the host toolchain, which
  does not affect `.ko` builds.

### Open steps

1. Load `kernelsu.ko` through the DirtyClone root daemon:
   `libdcengine.so -C -c 'insmod /data/local/tmp/kernelsu.ko allow_shell=1'`
   (and check `/proc/modules`, `/data/adb/ksu`).
2. On this Samsung kernel SELinux is Enforcing in `u:r:shell:s0`, so the
   module load may be denied by policy (`sys_module` / `kernel_load_module`).
   If so, the non-GKI unblock is to run the load from a domain that the
   policy allows, e.g. the init-context relay or the DFRoot page-cache chain
   (which needs the non-APEX `/system/bin/crash_dump64` path in the DF engine
   and the non-GKI `dfroot.ko` built against `dw.root`'s bootstrap path).
3. Keep the module/root manager handoff temporary: a full reboot unloads the
   LKM and clears the page-cache patch.

## Implemented non-GKI port (branch `feat/non-gki`)

- **DF engine (`engines/df`)**
  - `kCrashDump` is resolved at runtime: `/apex/com.android.runtime/bin/crash_dump64`
    when present, otherwise `/system/bin/crash_dump64` (Android 11 Samsung).
  - Embeds the non-GKI module `ko/dfroot-nongki-4.14.113-21183318.ko`, built from
    `lkm/nongki/dfroot.c` (kallsyms lookup, `selinux_enforcing = 0`, Samsung
    vendor carrier candidates added: `libcodec2_soft_eac3dec.so`,
    `libcodec2_soft_ac4dec.so`, `libremosaiclib_s5kgm2.so`).
  - The module's UMH shell probes `/data/user_de/0/dw.root/bootstrap` first.
  - The libc++ shellcode one-shot guard was renamed `/dev/df` -> `/dev/dfg`:
    Samsung's 4.14 kernel already exposes a `/dev/df` device node, which made
    DFRoot skip as "already hooked" and would have blocked `O_CREAT|O_EXCL`.
- **bootstrap (`engines/df/bootstrap.c`, `engines/dw/src/bootstrap.c`)**
  - If `kernelsu.ko` is staged next to `dwroot.conf`, it is loaded with
    `finit_module(..., "allow_shell=1", 0)` instead of the GKI-only
    `ksud late-load`; success touches `/dev/dfm6`, failure `/dev/dfme2`.
  - The manager's `libksud.so` is staged as `ksud`; after a successful load
    bootstrap runs `ksud install` (userspace component + `/data/adb/ksu`).
- **App**
  - Assets: `assets/nongki/<uname -r>/kernelsu.ko`; DF preflight enables the
    non-GKI port when the asset and `/system/bin/crash_dump64` +
    `/vendor/bin/insmod` exist.
  - `Auto` still prefers DirtyClone on non-GKI (root shell) and only picks the
    experimental DF port if selected explicitly or nothing else applies.
  - DF staging writes `bootstrap`, `kernelsu.ko`, `dwroot.conf` into
    `/data/user_de/0/dw.root`.

### Still to verify on hardware

1. Select **DirtyFrag** in DWRoot and tap Launch Root on the SM-M215F; check
   the engine output reaches `ksud start: SUCCESS` via the non-GKI
   `kernelsu.ko` load and `lsmod` / `getenforce` show permissive.
2. If DirtyFrag's ESP page-cache write does not work on 4.14, fall back to the
   DirtyClone root shell (`u:r:shell:s0`, uid 0, Enforcing) and revisit the
   init-domain/vendor_modprobe module-load route.
3. After `kernelsu.ko` is loaded, run the staged `ksud` install/sepolicy steps
   so the KernelSU manager picks up the driver.

## Cross-session debugging notes (DFRoot peer + DWRoot)

- Verified from device CIL (DFRoot peer): init -> vendor_modprobe transition is
  policy-allowed; `vendor_modprobe` has `module_load` on `vendor_file` and
  `entrypoint` on `vendor_toolbox_exec`. Instrumented libcxx.S confirmed
  `execve("/vendor/bin/insmod", ...)` succeeds (no exec-fail marker), but the
  module still never reaches init (no `/dev/dfm0`). SELinux shows no
  `module_load` denial, so the failure is inside the kernel module loader
  (validation/CRC/unknown symbol) or toybox insmod, not the domain transition.
- Device `/proc/config.gz` and `kern-src/Kernel/.config` are identical (only two
  tree-only keys: `CONFIG_SWAP_ENABLE_READAHEAD`, `CONFIG_SEC_DEBUG_SOFTDOG`),
  so MODVERSIONS CRCs from that tree's `Module.symvers` should match.
- `/dev/df*` collisions: Samsung exposes `/dev/df`, `/dev/df2`, `/dev/df3`,
  `/dev/dfxpre`. `create_mark` files are created with mode 0000, so markers
  and kmsg dumps are unreadable until created with mode 0666.
- KernelSU module must match the installed manager: manager versionCode 32693
  (`samsung-v2.2-6-ge8e901bb`, debug cert SHA-256
  `fbe4bf0c9c664e519cfeab8aad1837a0694cab0bbf1cd04c6fb4011923176ebd`, cert size
  0x2e8). Rebuild `kernelsu.ko` with `CONFIG_KSU=m KSU_VERSION=32693
  KSU_EXPECTED_SIZE=0x2e8 KSU_EXPECTED_HASH=fbe4...` (Kbuild fallback in a
  git-less source tree otherwise hardcodes KSU_VERSION=16).
- Diagnostic shellcode in `engines/df/libcxx.S` now creates `/dev/dfg_wk`,
  `/dev/dfg_gc`, `/dev/dfg_ctx`, `/dev/dfg_oe`, `/dev/dfg_we`, `/dev/dfg_xe`
  stage markers and redirects insmod stdout/stderr to `/dev/dfg_err` (0666) to
  capture toybox's strerror(errno).

- Additional instrumentation: init-context shellcode dumps `syslog(READ_ALL)`
  to `/dev/dfg_kmsg` (0666) before cloning; the grandchild redirects
  stdout/stderr to `/dev/dfg_err` (0666) before execve("/vendor/bin/insmod").
  Check both immediately after the next DF run.
- Offline module audit:
  - `kernelsu.ko` originally contained SHN_COMMON symbols (`backup_sepolicy`,
    `ksu_late_loaded`, `ksu_cred`) because KCFLAGS included `-fcommon`. Linux
    4.14 `kernel/module.c` rejects SHN_COMMON with `-ENOEXEC`; rebuild without
    `-fcommon` (default clang 21) -> no COMMON symbols; all 134 undefined
    symbols and 135 `__versions` CRCs match `Module.symvers`; relocations all
    supported; vermagic exact.
  - `dfroot-nongki-4.14.113-21183318.ko` has no COMMON symbols; its only
    undefined symbols are `__stack_chk_guard`, `__stack_chk_fail`, `memcpy`,
    `printk`, `kallsyms_lookup_name` (all vmlinux exports), CRCs match, relocs
    supported, vermagic exact.

## Confirmed root cause (DFRoot peer kernel-log dump)

Kernel log from init (`klogctl(READ_ALL)` dumped by init-domain shellcode):

```
<4>[21484.106042] [1: insmod:19197] dfroot: disagrees about version of symbol module_layout
```

- `init -> vendor_modprobe -> execve(/vendor/bin/insmod)` all succeed; the
  kernel module loader rejects the module at `check_modstruct_version` because
  `module_layout`'s CRC in the module's `__versions` does not match the
  running kernel.
- The existing build tree `~/m21root/kern-src/Kernel` is
  `M215FXXU2BUH6` (one month newer than the device's `M215FXXU2BUG2`,
  kernel 4.14.113-21183318). Kernel `.config` matches the device exactly, so
  the mismatch comes from source differences between BUG2 and BUH6 in
  `struct module` / related headers (genksyms is compiler-independent).
- Fix: build `dfroot.ko` and `kernelsu.ko` against `M215FXXU2BUG2` kernel
  headers/Module.symvers (source: topser9/kernel_samsung_Exynos9611, root import
  commit labelled M215FXXU2BUG2), or patch the `__versions` CRC values once the
  BUG2 CRCs are known.
- Kernel-log exfil trick (useful for non-GKI debugging): init shellcode can
  `klogctl(3, buf, 262144)` into a `/dev/<name>` file and then
  `setxattr("/dev/<name>", "security.selinux", "u:object_r:shell_data_file:s0\0", len, 0)`
  so `adb shell` can read it. Files created by init in `/dev` are not readable
  by shell even with mode 0666 (SELinux `device:file`), and
  `vendor_modprobe` has no file write permissions at all (so redirecting
  insmod stderr to a file does not work).

## BUG2 CRC fix (DFRoot peer + DWRoot)

- `~/m21root/kern-src/Kernel` was updated by the DFRoot session with the 367
  BUG2-version files overlaid from topser9/kernel_samsung_Exynos9611 (blobless
  clone at `~/m21root/bug2-src`, root commit `bef0ad4` "M215FXXU2BUG2").
- `genksyms` with BUG2 headers gives `module_layout = 0x7626fb03` (vs
  `0x7b8e5612` with BUH6). Per-file BUG2 CRCs for the required symbols live in
  `/tmp/bug2_custom_symvers` (135 lines) and are now the active
  `~/m21root/kern-src/Kernel/Module.symvers` (backup:
  `Module.symvers.buh6`).
- Rebuilt modules validated against `bug2_custom_symvers`:
  - `engines/df/ko/dfroot-nongki-4.14.113-21183318.ko` (158112 B, our DWRoot
    source probing `/data/user_de/0/dw.root/bootstrap` first; module_layout
    0x7626fb03, 5 undef + 6 CRCs, no COMMON)
  - `app/src/main/assets/nongki/4.14.113-21183318/kernelsu.ko` (3379320 B,
    KSU_VERSION 32693, debug manager cert 0x2e8/fbe4bf..., 134 undef + 135
    CRCs, no COMMON)

## Samsung CONFIG_ALWAYS_ENFORCE (why selinux_enforcing = 0 is not enough)

`security/selinux/Makefile` defines `CONFIG_ALWAYS_ENFORCE=true` as a ccflag
(not a Kconfig symbol, so it is absent from `/proc/config.gz`) for user/ship
builds with `SEC_BUILD_OPTION_SELINUX_ENFORCE=true`. In `avc.c:avc_denied()`:

```c
#ifdef CONFIG_ALWAYS_ENFORCE
    if (!(avd->flags & AVD_FLAGS_PERMISSIVE))
#else
    if (selinux_enforcing && !(avd->flags & AVD_FLAGS_PERMISSIVE))
#endif
        return -EACCES;
```

So writing `selinux_enforcing = 0` only changes what `getenforce`/selinuxfs
displays; AVC enforcement ignores it. Denials stop only when a type is marked
permissive in `policydb.permissive_map` (`avd->flags`), or the AVC deny path is
bypassed. DFRoot peer confirmed AVC denials still report `permissive=0` after
`selinux_enforcing = 0` + patched `avc_*` entries.

Other findings from DFRoot peer's instrumented runs (same boot):
- `dfroot.ko` loaded fine from the `libarcsoft_super_night_raw.so` carrier.
- Text patches to `avc_has_perm_noaudit`/`avc_has_perm`/`flags`/`extended` were
  confirmed by before/after readback in one run, yet a later run read the
  original prologues again (same boot) — text patch persistence/icache or a
  runtime protector needs checking.
- `panic_on_warn` appears set: a concurrent `WARN_ONCE` in
  `do_mount -> get_fs_type` during a `stop_machine_cpuslocked` window caused a
  panic/reboot. Batch all instruction patches into a single
  `aarch64_insn_patch_text` call, or patch a single conditional branch / use a
  data-only bypass (e.g. `avc_denied` entry, or permissive_map) to avoid
  long stop_machine windows.

## Working SELinux bypass (data-only LSM hook unlink) and KernelSU progress

- CONFIG_ALWAYS_ENFORCE (ccflag) also defines `AVD_FLAGS_PERMISSIVE` as 0, so
  permissive domains/policy bits are no-ops too. Text patches to `avc_*`
  reverting unpredictably make them unreliable.
- Working approach in `engines/df/lkm/nongki/dfroot.c`: walk
  `security_hook_heads` (in `__ro_after_init`) and unlink SELinux's
  permission-enforcing hooks, keeping the alloc/free/copy/context/query hooks
  needed by cred blobs and KernelSU. Pointer stores go through the
  `FIX_TEXT_POKE0` fixmap alias with __virt_to_phys replicated from kallsyms
  `memstart_addr`/`kimage_voffset` (module `__pa` would pull unexported
  symbols). `panic_notifier_list` is cleared so Samsung's debug-snapshot dump
  does not overwrite the panic banner.
- Result on SM-M215F (DFRoot session, 10:4x): `security_syslog=0`, UMH exec=0,
  `/dev/dfm0,1,2,3,5,6` markers (ksud SUCCESS), `kernelsu.ko` loaded
  ("welcome to KernelSU version 32693"), manager found/crowned uid 10472.
- Remaining blocker: ~1-3s after KernelSU loads, init (pid 1) dies via
  `get_signal -> do_group_exit -> panic("Attempted to kill init task group!")`.
  KSU-side fixes (legacy syscall wrapper recursion using saved original
  sys_call_table entries; <4.17 SID fallback to `u:r:shell:s0` for missing
  `u:r:ksu:s0`/`ksu_file`) were rebuilt into the kernelsu.ko used here.
- DWRoot bootstrap now calls the staged manager `ksud late-load` (matching
  DFRoot) instead of calling finit_module directly: the manager's libksud.so
  embeds `android11-4.14_kernelsu.ko` and detects non-GKI KMI from
  build.prop/`ro.build.version.release`, and ksud must be the loader process
  for the late-load ksu fd handoff.

## Init death after KernelSU load (offline analysis)

- Pstore stack from the 10:43 run: `panic <- do_group_exit <- get_signal <-
  do_notify_resume` on pid 1 while `crash_dump64` is running (a task comm
  "init" in ptrace_stop). PID 1 took a fatal coredump signal (likely SIGSEGV)
  in userspace 1-3 s after KernelSU initialized.
- 4.14 arm64 `sys_call_table` entries are direct-argument `sys_*` functions
  (`arch/arm64/kernel/sys.c`), so KernelSU's 6-argument legacy wrappers and
  `ksu_syscall_table_call` are ABI-correct. KernelSU's `ksu_sys_read`/`fstat`
  wrappers are excluded under `KSU_LEGACY_DIRECT_SYSCALL_HOOKS`.
- Suspects: a missing SELinux hook that init/libselinux depends on
  (`bprm_set_creds` exec transitions were unlinked too), a bug in a legacy
  syscall wrapper/sucompat path touching init's `faccessat`/`newfstatat`/
  `execve`, or a kernel oops in syscall context delivering SIGSEGV to init.
- Isolation test planned: rebuild `kernelsu.ko` with
  `ksu_install_legacy_syscall_hooks()` disabled (or sucompat off) to see if
  init survives; and/or keep `bprm_set_creds` while dropping only bitmap
  permission hooks.

## DWRoot 19:25 hardware run (LSM-unlink dfroot.ko + ksud late-load)

- Vendor carrier `libarcsoft_super_night_raw.so`: `dfroot.ko (11552 bytes)`
  patched and verified by readback (`verify[0] OK`, `verify[5776] OK`,
  `verify[11536] OK`); no more "Module len truncated".
- Shellcode hook ran; markers `/dev/dfm0..dfm6` all appeared:
  `bootstrap: loading app preferences file`, `cloning zygote env`,
  `setting partitions ro`, `starting SU daemon`, `ksud start: SUCCESS`.
- Engine restored libc++.so and reported `DirtyFrag - CVE-2026-43284
  finished rc=0`, then the phone rebooted (same init-death panic as the DFRoot
  session's run). This confirms the whole non-GKI chain up to KernelSU load.
- Because the init death follows KernelSU loading, the user asked to root via
  DirtyClone (no kernel module / no reboot) instead; DWRoot Auto picks
  DirtyClone on this device.

## Final working KernelSU path (2026-12-24, verified on SM-M215F BUG2)

Hooks-unlink and AVC text patching were both abandoned: unlinking SELinux hooks
removes label/transition state (breaking property service and killing
system_server via the 100 s SoBugArm watchdog), while text patches are not
visible to other CPUs/processes on this big.LITTLE kernel.

The working `engines/df/lkm/nongki/dfroot.c` is data-only and keeps the module
resident:

1. Walk the live `security_hook_heads` lists and rewrite the function pointer of
   every pure SELinux permission hook to a module `mov w0,#0; ret` stub via
   `FIX_TEXT_POKE0` + `__virt_to_phys` (`memstart_addr`/`kimage_voffset`). The
   hook nodes stay linked and all state-maintaining hooks are preserved
   (cred/inode/file/sb/socket/ipc labels, `bprm_set_creds` transitions,
   `socket_post_create`, `socket_accept`, `unix_stream_connect`, `sock_graft`,
   peer-context queries, etc.). 105 hooks are redirected in the working build.
2. `inode_post_setxattr` is replaced by a module hook that maps KernelSU's
   nonexistent `u:object_r:ksu_file:s0` context to `u:object_r:shell_data_file:s0`
   (valid on the stock policy) so `/data/adb/ksud` stays executable from the
   shell domain under the real `bprm_set_creds` checks.
3. The UMH helper is started with the shell SID (`security_context_to_sid`) and
   inherits init's keyrings (`find_task_by_vpid(1)` + `refcount_inc_not_zero`)
   so fscrypt lookups such as `/data/adb` succeed (otherwise `ksud install`
   fails with ENOKEY).
4. Bootstrap app data (`bootstrap`, `ksud`, `dwroot.conf`) is copied by the
   module to `/data/local/tmp` with mode 0755, and `bootstrap.c` now probes
   `/data/local/tmp` first.  Bootstrap runs the manager's `ksud late-load`
   (which loads `kernelsu.ko` for KMI `android11-4.14`), waits for the
   daemonized late-load to finish, and relabels `/data/adb/ksud` to
   `shell_data_file` as an extra safeguard.

Verified on a fresh boot (M215FXXU2BUG2, 4.14.113-21183318, Enforcing):
`dfroot` and `kernelsu` both Live, `ksud late-load` reaches "kernelsu.ko loaded
successfully", Manager is crowned uid 10472 and gets the ksu fd, KernelSU
Manager shows "Working [Jailbreak mode]" with version 32693-5, and
`adb shell su -c 'id; getenforce; uname -r'` prints
`uid=0(root) ... context=u:r:shell:s0`, `Enforcing`, `4.14.113-21183318`.
system_server stays healthy and no watchdog reboot occurs.

Other fixes in this branch: the `libc++` one-shot mutex is `/dev/dfg3`
(`/dev/df`, `/dev/df2`, `/dev/df3` are Samsung nodes); `exp.c` verifies the
embedded module against the zero-padded buffer actually written; DF bootstrap
uses `/data/local/tmp` staging so the shell-domain UMH helper can execute it.
