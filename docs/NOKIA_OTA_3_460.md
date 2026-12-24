# Nokia 5.4 Android 12 full OTA (00WW_3_460) — partition extraction record

Local workspace (Windows): `C:\Users\manup\Documents\Nokia-5.4-ROM`

| Item | Value |
|---|---|
| Device in hand | Nokia 5.4 `DRDA_sprout` / `DoctorDoom`, build `00WW_3_46F`, patch 2023-12-01 |
| Downloaded package | full OTA `00WW_3_460`, `pre-device=DRD_sprout`, Android 12 (SDK 31), patch 2023-03-01 |
| Package file | `Nokia_5.4_00WW_3_460_A12_OTA.zip` (1,831,113,219 bytes) |
| Source URL | https://android.googleapis.com/packages/ota-api/package/a0274da072e4222fad632fa4fcdbabe78b0dcb74.zip |
| OTA SHA-256 | `ea3c38e5d2fc054c290549237c6f63d544bb41d343cef512109b6746a13e0bc1` (matches SourceForge listing) |
| Payload | `payload.bin` 1,831,106,720 bytes, full payload v2, `ota-type=AB` |
| `post-build` | `Nokia/DoctorDoom_00WW/DRD_sprout:12/SKQ1.220119.001/00WW_3_460:user/release-keys` |
| `payload_properties` | `FILE_HASH=IVMxzbT+fGO5nIne5WGwus1nFZZpdtSggL90xm+CFb8=` |

Extracted with `ssut/payload-dumper-go` v2.1.0 (`-c 8`, default verification)
into `extracted/` (25 images, ~4.3 GB):

`abl, bluetooth, boot, custom, devcfg, dsp, dtbo, featenabler, hyp, imagefv,
keymaster, modem, product, qupfw, recovery, rpm, system, system_ext, tz,
uefisecapp, vbmeta, vbmeta_system, vendor, xbl, xbl_config`

Checksums: `extracted_SHA256SUMS.txt`, `OTA_SHA256.txt`; metadata:
`ota_metadata.txt`, `payload_properties.txt`; notes: `README.txt`.

## Exact 00WW_3_46F

No public full OTA exists for 3.46F; only a 6-step incremental chain from 3.460
is published (~175 MB total), recorded in `incremental_346f_urls.txt`:

- 3.460→3.46A `bb1bb91221bf66bc9201e80141196a5c8c636c79.zip`
- 3.46A→3.46B `bcac85518abc9a13f6ea87a171095983cf7d7866.zip`
- 3.46B→3.46C `b58d0051e19de186839256c931275d690d60d4cf.zip`
- 3.46C→3.46D `375197074c7067d7f7ed44c39c66e26ea22ad1d4.zip`
- 3.46D→3.46E `b7f867e057e938a94280c1aa04db19a282e5f51b.zip`
- 3.46E→3.46F `d3ad82b0cee33b216663ed881537ffda6478ddef.zip`

All under `https://android.googleapis.com/packages/ota-api/package/<hash>.zip`.
Metadata says `pre-device=DRD_sprout`; the phone reports `DRDA_sprout`. Do not
flash extracted images without verifying variant/bootloader compatibility.

## XDA references gathered

- Stock ROM thread: https://xdaforums.com/t/stock-rom-nokia-5-4-android-12-and-android-10.4700094/
  (Google OTA link above; Android 10 fastboot package on SourceForge).
- Unofficial TWRP 3.7.1-0: https://xdaforums.com/t/recovery-unofficial-twrp-3-7-1-0-for-nokia-5-4.4686998/
  — built from HMD kernel source, requires Android 12 vendor, unlocked
  bootloader, `fastboot boot TWRP.img` then Install Recovery Ramdisk; known bugs:
  fastbootd and limited root-in-TWRP/system writes. Custom ROM work (LineageOS
  19 plan) stated as in-progress by the maintainer.
- Prototype ABL unlock binaries (Nokia 3.4/5.4):
  https://xdaforums.com/t/prototype-abl-binaries-from-nokia-3-4-and-5-4-for-bootloader-unlock-purpose.4573163/
  — unofficial bootloader-unlock route; high risk.
- Device tree candidates: `DoctorDoom93/android_device_hmd_DRD_sprout`,
  `cdpcrp/custom_recovery_tree_nokia_DRD_sprout`,
  `twrpdtgen/android_device_hmd_DRD_sprout`.
