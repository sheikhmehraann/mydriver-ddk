# Protocol and Loading Guide

## Loading Procedure

Copy the `mydriver.ko` matching your device kernel (`uname -r`) to the device and load as root:

```sh
insmod /data/local/tmp/mydriver.ko
ls -l /dev/mydriver
dmesg | grep mydriver
```

To unload:

```sh
rmmod mydriver
```

## Device Interface

- Device path: `/dev/mydriver`
- Permissions: `0600` (`root:root`), `CAP_SYS_ADMIN` enforced on `open()` and `unlocked_ioctl()`.
- Shared header: `include/mydriver_ioctl.h` (`MYDRIVER_IOC_MAGIC = 'F'`).

## IOCTL Commands

| Command | Direction | Struct | Purpose |
|---|---|---|---|
| `MYDRIVER_IOCTL_GET_INFO` | `_IOR('F', 0x01, ...)` | `struct mydriver_info` | Query driver version, enabled state, `LINUX_VERSION_CODE`, `PAGE_SIZE`, and HWBP slot counts |
| `MYDRIVER_IOCTL_SET_ENABLED` | `_IOW('F', 0x02, ...)` | `uint32_t` | Enable (`1`) or disable (`0`) operational ioctls |
| `MYDRIVER_IOCTL_RW_SINGLE` | `_IOWR('F', 0x03, ...)` | `struct mydriver_rw_req` | Read or write a single virtual address range (`<= 64 MiB`) in target PID |
| `MYDRIVER_IOCTL_RW_BATCH` | `_IOWR('F', 0x04, ...)` | `struct mydriver_batch_req` | Execute up to `4096` read/write operations in one ioctl (`<= 128 MiB` total) |
| `MYDRIVER_IOCTL_V2P_BATCH` | `_IOWR('F', 0x05, ...)` | `struct mydriver_v2p_req` | Translate up to `4096` user VAs to physical addresses |
| `MYDRIVER_IOCTL_READ_CHAIN` | `_IOWR('F', 0x06, ...)` | `struct mydriver_chain_req` | Dereference pointer chains (`4`-byte or `8`-byte pointers) into a contiguous output buffer |
| `MYDRIVER_IOCTL_ENUM_REGIONS` | `_IOWR('F', 0x07, ...)` | `struct mydriver_enum_regions_req` | Enumerate VMAs (`ALL`, `READ`, `EXEC`, `RW`) in a VA range |
| `MYDRIVER_IOCTL_SCAN` | `_IOWR('F', 0x08, ...)` | `struct mydriver_scan_req` | Scan readable VMAs for a masked byte pattern |
| `MYDRIVER_IOCTL_SCAN_REFINE` | `_IOWR('F', 0x09, ...)` | `struct mydriver_refine_req` | Re-check candidate addresses against a masked byte pattern |
| `MYDRIVER_IOCTL_HWBP_INSTALL` | `_IOWR('F', 0x0A, ...)` | `struct mydriver_hwbp_install_req` | Install an ARM64 hardware breakpoint/watchpoint on a target TID |
| `MYDRIVER_IOCTL_HWBP_REMOVE` | `_IOW('F', 0x0B, ...)` | `uint32_t` | Remove an active HWBP tracker by ID |
| `MYDRIVER_IOCTL_HWBP_CLEAR` | `_IO('F', 0x0C)` | none | Remove all active HWBP trackers |
| `MYDRIVER_IOCTL_HWBP_POLL` | `_IOWR('F', 0x0D, ...)` | `struct mydriver_hwbp_poll_req` | Drain hit events (`tracker_id`, `pid`, `tid`, `addr`, `pc`, `timestamp_ns`) |
