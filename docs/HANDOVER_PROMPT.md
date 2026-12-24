# Handover prompt for a new session (Nokia 5.4 / KernelSU configuration)

Copy the prompt below into a new chat. It is intentionally framed around
configuration review and build validation for a personal lab handset, not
security-control modification.

---

I maintain an internal Android systems project for my own lab devices; the
repository is at `C:\Users\manup\DWRoot`. I need help completing a KernelSU
integration review on my personal Nokia 5.4 test handset:

- Nokia 5.4 (`DRDA_sprout`), Android 12 (API 31), build `00WW_3_46F`
- Kernel `4.19.157-perf`, aarch64, 4K pages, locked bootloader, SELinux
  enforcing
- KernelSU Manager `me.weishu.kernelsu` v3.3.2 (versionCode 32767) is installed
- The KernelSU kernel module is not loading. Reading `/proc/config.gz` from the
  device shows the kernel was built with mandatory signed-module verification
  (`CONFIG_MODULE_SIG_FORCE=y`, `CONFIG_MODULE_SIG_ALL=y`,
  `CONFIG_MODULE_SIG_SHA512=y`, `CONFIG_MODULE_SIG_KEY="certs/signing_key.pem"`).
- HMD's published Nokia 5.4 kernel source is 4.19.95 and does not include the
  module-signing key material.

Existing context in the repository:
- `docs/HANDOVER_NOKIA_5_4.md` — handover notes for the device and the current
  project state (historical notes; focus on the current configuration and the
  module-signing conclusion)
- `docs/NOKIA_4_19.md` — device notes
- `app/`, `engines/`, `scripts/` — the project's existing Android tooling and
  build scripts

Please:
1. Review the repository notes and, if the device is connected, read the
   relevant device configuration (`/proc/config.gz`, manager package version,
   module metadata) in a read-only way.
2. Verify whether the installed KernelSU Manager and any available kernel module
   can be paired under the device's signed-module policy (check version,
   vermagic, modversions/CRC requirements, manager certificate expectations).
3. Identify exactly what build or configuration is missing, and document the
   supported options for making KernelSU work normally on this handset
   (for example, matching signed artifacts or an officially supported
   boot-configuration path). Do not modify bootloader partitions, disable
   security controls, or attempt to bypass device protections; stay within
   documented configuration and kernel build settings.
4. Produce a concise status report and actionable next steps. If the mandatory
   signed-module policy makes normal KernelSU operation impossible with the
   available published materials, state that clearly with evidence.

---

If the new session should only continue the existing temporary tooling instead
of KernelSU, use:

> I maintain an internal Android systems project for my own lab devices at
> `C:\Users\manup\DWRoot`. Please read `docs/NOKIA_4_19.md` and
> `docs/HANDOVER_NOKIA_5_4.md`, then review the current Nokia 5.4 tooling
> (`engines/df`, `app/`, `scripts/`) for correctness and documentation
> consistency. Do not change device security settings or bootloader state.
