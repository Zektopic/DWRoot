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
