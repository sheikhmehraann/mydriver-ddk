# Build and Validation Report

Target infrastructure: `feicong/droid-ddk` (`android-kernel-build-action@v2`, CI run `52922686684`).

## Built Targets

| Target | Architecture | Build Status | `vermagic` |
|---|---|---|---|
| `android13-5.15` | `aarch64` | Passed | `5.15.211-g61d896ee2a80-dirty SMP preempt mod_unload modversions aarch64` |
| `android14-5.15` | `aarch64` | Passed | `5.15.211-gb5e3fd7b7b21-dirty SMP preempt mod_unload modversions aarch64` |
| `android14-6.1` | `aarch64` | Passed | `6.1.175-g6a3a59b24b40-dirty SMP preempt mod_unload modversions aarch64` |
| `android15-6.1` | `aarch64` | Passed | `6.1.175-g6a3a59b24b40-dirty SMP preempt mod_unload modversions aarch64` |
| `android15-6.6` | `aarch64` | Passed | `6.6.142-4k-g72d9552a905a-dirty SMP preempt mod_unload modversions aarch64` |
| `android16-6.6` | `aarch64` | Passed | `6.6.142-4k-g72d9552a905a-dirty SMP preempt mod_unload modversions aarch64` |
| `android16-6.12` | `aarch64` | Passed | `6.12.92-4k-g9cf86beb1456 SMP preempt mod_unload modversions aarch64` |
| `android17-6.18` | `aarch64` | Passed | `6.18.32-4k-g4c9f09783a1d SMP preempt mod_unload modversions aarch64` |

## Unavailable Upstream DDK Targets

- `android17-6.12`: `ghcr.io/feicong/droid-ddk:android17-6.12` returned `manifest unknown` at build time.
- `android18-6.18`, `android18-7.3`: listed in `mapping.json` but rejected by `feicong/android-kernel-build-action@v2` `valid_tags`.

## Runtime Check (`1206931464123219`)

- Device kernel: `6.12.58-android16-6-g59d87130986d-ab15472332-4k`.
- `android16-6.12` (`6.12.92`) `.ko` failed `insmod` with `Exec format error` (`mydriver: disagrees about version of symbol module_layout` in `dmesg`) due to `CONFIG_MODVERSIONS` CRC mismatch between `6.12.92` and `6.12.58`.
- Inspecting the device `boot.img` `Image` (`__ksymtab` / `__kcrctab`) revealed `CONFIG_TRIM_UNUSED_KSYMS=y` trimmed `register_user_hw_breakpoint` / `unregister_hw_breakpoint`, while `perf_event_create_kernel_counter` and `perf_event_release_kernel` are exported. `driver/hwbp.c` was updated to use those KMI-exported symbols.
- `build-device-6-12-58` (CI run `52934595281`) produced `mydriver.ko` with exact `vermagic=6.12.58-android16-6-g59d87130986d-ab15472332-4k SMP preempt mod_unload modversions aarch64` and `50/50` matching `__versions` CRCs (`0` mismatches, `0` missing symbols) against the device `Image`.
- Live ADB test on `1206931464123219` passed end-to-end:
  - `insmod /data/local/tmp/mydriver.ko`: loaded (`mydriver: loaded v1.0.3`, `/dev/mydriver` `10:298`).
  - `info`: `magic=0x464f52474558 ver=1.0.3 flags=0x3 kver=0x60c3a page=4096 brps=6 wrps=4 active_hwbp=0 active_req=0`.
  - `enable 1`, `regions`, `v2p` (`va=0x56a18e8000 pa=0x186f38000 valid=1`), `read` (`7f454c46020101000000000000000000`), `write` (`deadbeef`) + `read` back (`deadbeef1d0080d2`), `hwbp-install` (`tracker_id=1`, `active_hwbp=1`), `hwbp-clear`, `hwbp-poll`: all succeeded.
  - `rmmod mydriver`: exited `0` (`mydriver: unloaded`, zero kernel warnings or oopses in `dmesg`).
