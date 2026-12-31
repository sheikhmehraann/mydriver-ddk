# mydriver

Cross-version Android ARM64 Linux Kernel Module (`mydriver.ko`) providing ioctl-based process memory operations, virtual-to-physical translation, pointer-chain resolution, VMA enumeration, pattern scanning, and ARM64 hardware breakpoint monitoring.

## Structure

- `driver/`: Kernel module source (`core.c`, `ioctl.c`, `mem.c`, `hwbp.c`, `compat.h`, `internal.h`, `mydriver_ioctl.h`, `Makefile`).
- `include/mydriver_ioctl.h`: Shared UAPI header for kernel and userspace.
- `client/`: Example userspace CLI (`mydriver_cli`).
- `scripts/`: Multi-kernel `droid-ddk` build script and Dockerfile.
- `docs/`: Protocol reference and multi-kernel validation report.

## Build

Builds automatically across all 11 `droid-ddk` Android ARM64 kernel targets via `.github/workflows/build.yml`.
