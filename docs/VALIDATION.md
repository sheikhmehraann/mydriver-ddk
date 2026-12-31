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
- `insmod /data/local/tmp/mydriver.ko` (`android16-6.12` `6.12.92`) failed with `Exec format error` (`mydriver: disagrees about version of symbol module_layout` in `dmesg`) due to `CONFIG_MODVERSIONS` CRC mismatch between `6.12.92` and `6.12.58`. Runtime functional verification requires a matching `6.12.92` kernel or building against the target device's exact `Module.symvers`.
