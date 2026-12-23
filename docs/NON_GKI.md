# Non-GKI path (Samsung Exynos 9611 / SM-M215F, kernel 4.14.113)

## What already works

DirtyClone (DC) needs no kernel module or KMI and gives a uid-0 root shell in
`u:r:shell:s0` under SELinux Enforcing. See `TESTING.md` for the verified
device output. The preflight/selector disables DF/DW/GL on this device and
`Auto` chooses DC.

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
