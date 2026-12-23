# M21 OC

Simple standalone app for the Samsung SM-M215F (Exynos 9611, Android 11,
kernel 4.14.113) to trigger stock-max performance and power-management state.

- Root comes from bundled DirtyClone (`libdcengine.so`, GPL-3.0, from DWRoot
  `engines/dc`): the app creates the AES-GCM ESP-in-UDP SA via IpSecManager
  and installs/reuses the init relay + root daemon (uid 0, `u:r:shell:s0`).
- **Prerequisite for sysfs controls (CPU/GPU/MIF):** first root the SM-M215F
  with [DWRoot](https://github.com/Zektopic/DWRoot) using **DirtyFrag (DF)**
  and the matching non-GKI KernelSU module (`samsung-v2.2-6-ge8e901bb`,
  versionCode 32693). DF's `dfroot-nongki` module redirects SELinux
  permission hooks for that boot, which lets the DirtyClone root daemon write
  sysfs (`scaling_governor`, Mali `dvfs_max_lock`, devfreq `max_freq`). On a
  plain DirtyClone-only root under Samsung's `CONFIG_ALWAYS_ENFORCE` SELinux,
  those writes fail with `Permission denied`. The framework commands
  (`cmd power`, `cmd thermalservice`, `dumpsys deviceidle`, `settings`) work
  with DirtyClone root alone.
- **Root + Max Performance**: enables `cmd power set-fixed-performance-mode-enabled
  true`, `cmd thermalservice override-status 0`, `dumpsys deviceidle disable`,
  `settings put global low_power 0`, then attempts CPU `performance` governor,
  Mali `dvfs_max_lock = 1053000` (stock max; clears the 764 MHz cap) and MIF
  max 2093000.
- **Restore Defaults**: reverses the framework controls and tries to restore
  `schedutil` / clear the GPU max lock.
- **Show Status**: prints CPU governors/frequencies, Mali DVFS table/lock,
  MIF devfreq, thermal service status, deviceidle and low_power state.

Known limitations on this device:
- DirtyClone root and the DirtyFrag/KernelSU hook redirect are both per-boot;
  a reboot clears root and all tweaks.
- SELinux is Enforcing at compile time (`CONFIG_ALWAYS_ENFORCE`), so without
  the DirtyFrag/KernelSU boot the sysfs writes from `u:r:shell:s0` (cpufreq
  governor, Mali `dvfs_max_lock`, devfreq `max_freq`) are denied with
  `Permission denied` even though uid is 0. Run DWRoot DF + KernelSU for the
  same boot, then use M21 OC. `getenforce` still reads `Enforcing`; the
  module's hook redirect is what allows the writes.
- No voltage or above-factory overclocking is attempted; targets are the
  stock-max OPPs in the kernel's own DVFS table.
- Removing thermal protection is hazardous; use cooling under sustained load
  (the test device has a heatsink and runs on AC with the battery removed).

Build (needs Android SDK build-tools 37 + platform 37.0 + JDK 21):
```sh
bash build.sh   # produces out/M21OC.apk
```

## Credits

- DirtyClone (`libdcengine.so`) by flipphoneguy / vanshsantoshi, from DWRoot
  `engines/dc` (GPL-3.0), based on DirtyCloneAndroid.
- Non-GKI DirtyFrag module and KernelSU integration by the DWRoot project
  (see [Zektopic/DWRoot](https://github.com/Zektopic/DWRoot) and its README
  for full credits).
- The M21 OC app UI/scripts were written for this project for the Samsung
  SM-M215F (Exynos 9611, kernel 4.14.113-21183318).
