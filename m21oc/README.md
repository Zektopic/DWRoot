# M21 OC

Simple standalone app for the Samsung SM-M215F (Exynos 9611, Android 11,
kernel 4.14.113) to trigger stock-max performance and power-management state.

- Root comes from bundled DirtyClone (`libdcengine.so`, GPL-3.0, from DWRoot
  `engines/dc`): the app creates the AES-GCM ESP-in-UDP SA via IpSecManager
  and installs/reuses the init relay + root daemon (uid 0, `u:r:shell:s0`).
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
- DirtyClone root is per-boot; a reboot clears root and all tweaks.
- SELinux is Enforcing (`CONFIG_ALWAYS_ENFORCE`), so sysfs writes from
  `u:r:shell:s0` (cpufreq governor, Mali `dvfs_max_lock`, devfreq `max_freq`)
  are denied with `Permission denied`. The framework controls (fixed
  performance mode, thermal override status, deviceidle disable, low_power 0)
  work; the log reports each rc.
- No voltage or above-factory overclocking is attempted.
- Removing thermal protection is hazardous; use cooling under sustained load.

Build (needs Android SDK build-tools 37 + platform 37.0 + JDK 21):
```sh
bash build.sh   # produces out/M21OC.apk
```
