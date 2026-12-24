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
  sysfs (`scaling_governor`, Mali `dvfs_max_lock`, MIF
  `exynos_data/debug_scaling_devfreq_max`). On a plain DirtyClone-only root
  under Samsung's `CONFIG_ALWAYS_ENFORCE` SELinux, those writes fail with
  `Permission denied`. The framework commands (`cmd power`,
  `cmd thermalservice`, `dumpsys deviceidle`, `settings`) work with
  DirtyClone root alone.
- **CPU Max OC**: CPU-only profile for BOINC and other sustained CPU work.
  Enables `cmd power set-fixed-performance-mode-enabled true`,
  `dumpsys deviceidle disable`, `settings put global low_power 0`, then sets
  all CPU0–7 to the `performance` governor and writes each core's stock
  `cpuinfo_max_freq` to `scaling_max_freq` (no voltage or above-factory
  overclocking; the Exynos thermal driver remains active and can still
  throttle).
- **Complete GPU+CPU**: everything in CPU Max OC plus `cmd thermalservice
  override-status 0`, Mali `dvfs_max_lock = 1053000` (stock max; the driver
  then reports `-1` / unlocked) and MIF max 2093000 via the writable Exynos
  `exynos_data/debug_scaling_devfreq_max` PM-QoS request (the generic devfreq
  `max_freq` file is read-only 0444 on this kernel and always returns
  `Permission denied` on write, even as root).
- **Restore Defaults**: reverses the framework controls and tries to restore
  `schedutil` / clear the GPU max lock.
- **Show Status**: prints CPU governors/current/max/hwmax frequencies, Mali
  DVFS table/lock, MIF devfreq, vendor thermal cooling-device states, thermal
  service status, deviceidle and low_power state.

Known limitations on this device:
- DirtyClone root and the DirtyFrag/KernelSU hook redirect are both per-boot;
  a reboot clears root and all tweaks.
- SELinux is Enforcing at compile time (`CONFIG_ALWAYS_ENFORCE`), so without
  the DirtyFrag/KernelSU boot the sysfs writes from `u:r:shell:s0` (cpufreq
  governor, Mali `dvfs_max_lock`, MIF `exynos_data/debug_scaling_devfreq_max`)
  are denied with `Permission denied` even though uid is 0. Run DWRoot DF +
  KernelSU for the same boot, then use M21 OC. `getenforce` still reads
  `Enforcing`; the module's hook redirect is what allows the writes.
- The daemon-alive probe uses `libdcengine.so -C -c true` (`--connect` and
  `--serve` are mutually exclusive), so an existing DirtyClone daemon is
  reused instead of reinstalled.
- No voltage or above-factory overclocking is attempted; targets are the
  stock-max OPPs in the kernel's own DVFS table. "OC" here means stock-max
  clocks.
- `cmd thermalservice override-status 0` only overrides the Android
  ThermalService status; the Exynos vendor thermal driver
  (`cooling_device*` / thermal zones) still throttles at its limits. Removing
  thermal protection is hazardous; use cooling under sustained load (the
  test device has a heatsink and runs on AC with the battery removed).

Verified on 2026-12-24 on the SM-M215F (`4.14.113-21183318`, BUG2) with
DWRoot DF + KernelSU loaded and the DirtyClone daemon already running:
- Probe reports `DirtyClone daemon already active` and skips reinstall.
- **CPU Max OC**: `fixed_perf_rc=0`, `low_power_rc=0`, all 8 CPU
  `gov_rc=0 max_rc=0` (governors `performance`; little cores keep
  `scaling_max_freq=1742000`; big-core `scaling_max_freq` writes return 0 but
  the Exynos thermal driver re-applies `cooling_device3` caps immediately,
  e.g. 1456000–1768000 while BIG is ~85 °C), `exit rc=0`.
- **Complete GPU+CPU**: framework fixed-perf/thermal-override/low-power
  `rc=0`, CPU as above, `gpu_max_lock_rc=0`, `mif_max_rc=0`, `exit rc=0`.
- **Show Status** reports CPU max/hwmax, vendor cooling-device states,
  thermal override active/status 0, `deviceidle` disabled, governors
  `performance`, MIF `debug_scaling_devfreq_max=2093000`.
- **Restore Defaults**: enables deviceidle, resets thermal override
  (`IsStatusOverride: false`), all 8 CPU governors back to `schedutil`,
  `gpu_unlock_rc=0`, `exit rc=0`.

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
