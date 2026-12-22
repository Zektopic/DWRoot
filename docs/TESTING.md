# Test notes

## Reference device (connected over ADB)

| Property | Value |
| --- | --- |
| Model | Samsung SM-M215F (Galaxy M21, `m21`) |
| Android | 11 (API 30), build `RP1A.200720.012.M215FXXU2BUG2`, patch 2021-06-01 |
| Kernel | `4.14.113-21183318` (Exynos 9611, arm64) |
| Page size | 4096 |
| Bootloader | locked (`ro.boot.flash.locked=1`, verifiedbootstate green) |
| SELinux | Enforcing |
| Installed root manager | `me.weishu.kernelsu` (KernelSU manager present; no active root) |

### Kernel configuration observed

- `CONFIG_XFRM=y`, `CONFIG_XFRM_ALGO=y`, `CONFIG_XFRM_USER=y`, `CONFIG_INET_ESP=y`
- `CONFIG_SECURITY_SELINUX=y`, `CONFIG_SECURITY_SELINUX_DEVELOP=y`
- **No `CONFIG_TLS`** (DirtyWrap impossible on this kernel)
- `/proc/sys/net/ipv4/tcp_available_ulp` is empty; no `tls` in `/proc/modules`

### Preflight result in DWRoot

```
[  --   ] DF DirtyFrag: kernel < 5.10 not supported by DF chain (4.14.113-21183318)
[  --   ] DW DirtyWrap: kTLS (tls module / TCP_ULP tls) not available
[  --   ] GL GhostLock: no exact-kernel GhostLock profile for 4.14.113-21183318
[ READY ] DC DirtyClone: vulnerable kernel range (4.14.113-21183318), libbase present
```

`Auto` therefore selects DirtyClone on this device.

## DirtyClone on Android 11 / libbase 254056 bytes

1. **Upstream `dc` v0.1** fails before writing anything:

   ```
   dc: hook entry at 0x12e64: 0xd10183ff
   dc: libbase hook is original; installing relay on port 31337
   dc: no suitable cold cave in /system/lib64/libbase.so for 1208-byte relay
   ```

   Upstream's `CAVE_SYMBOLS` only lists `fmt::v7` symbols (Android 14+ libbase).
   This device's libbase bundles `fmt::v6`; the only ≥1208-byte functions
   on non-hook pages are `fmt::v6::internal::fallback_format<double>`
   (`0x1abac`, size 2396 → 1288-byte page-aligned cave at `0x1b000`) and
   `format_float<double>` (`0x19ed4`, size 2828).

   After adding the `fmt2v6` symbols to `CAVE_SYMBOLS`, `dc` resolves:

   ```
   dc: cave _ZN3fmt2v68internal15fallback_formatIdEEvT_RNS1_6bufferIcEERi off=0x1b000 va=0x1b000 size=1288
   dc: hook off=0x12e64 va=0x12e64 cave off=0x1b000 va=0x1b000 payload=1208
   ```

2. **SA broker fails on Samsung Android 11 shell domain**:

   ```
   dc: sa broker failed: no DC_SA response
   ```

   Running `app_process` as uid 2000 on this firmware aborts/fails
   (`Error changing dalvik-cache ownership: Permission denied`; when launched
   with `ActivityThread.systemMain`, binder transaction failure and
   `DeadSystemException`), so the embedded `SaBroker` cannot create the
   `IpSecManager` SA from `adb shell`.

3. **Fix in DWRoot**: the APK creates the AES-GCM ESP-in-UDP SA in its own
   process (`DirtyCloneEngine`) and passes `DC_SA_PORT`, `DC_SA_SPI`,
   `DC_SA_SENDER` to `libdcengine.so`, whose `sa_start()` then skips the
   app_process broker.

### App test

- `scripts/build_apk.sh` (aapt2 + javac + d8 + zipalign + apksigner, no Gradle)
  builds a 16 MB APK containing `libdfengine.so`, `libbootstrap.so`,
  `libdwengine.so`, `libdcengine.so`, `libglengine.so` and the 88 GhostLock
  profiles.
- Installed on the SM-M215F. The preflight panel and selector were verified
  through a `uiautomator` dump (text above), including `DC DirtyClone [READY]`.
- End-to-end `Launch Root` from the UI requires the device to be unlocked; the
  phone was on its pattern/fingerprint lock screen during the automated test,
  so UI invocation of the DirtyClone path is left for the next interactive
  run. The headless pieces (`fmt::v6` cave resolution, no-broker SA options,
  engine build, APK packaging) are verified independently.

## GhostLock engine smoke test

The LSPrivilege native engine (`engines/gl/lsprivilege`, built by upstream for
API 35) runs on this Android 11 device:

```
[!] no entrypoint: pass --lsprivilege-app-call or --load-prebuilt-profile <bin>
```

No GhostLock profile matches `4.14.113-21183318`, so the backend is correctly
reported unavailable here.

## Developer note: Samsung "Load average" / adb state

The device was very busy (load average ~20) during testing. Reboot restores
any page-cache patch; DirtyClone refuses before triggering init if its
verification of the libbase hole/cave fails.
