#include <linux/uaccess.h>
#include <linux/capability.h>
#include <linux/version.h>
#include "internal.h"

static long handle_get_info(unsigned long arg)
{
	struct mydriver_info info;
	u32 brps = 0, wrps = 0, active = 0;
	int ready = 0;

	memset(&info, 0, sizeof(info));
	mydriver_hwbp_get_caps(&brps, &wrps, &active, &ready);

	info.magic = MYDRIVER_MAGIC;
	info.version_major = MYDRIVER_VER_MAJOR;
	info.version_minor = MYDRIVER_VER_MINOR;
	info.version_patch = MYDRIVER_VER_PATCH;
	info.flags = atomic_read(&g_driver_state.enabled) ? MYDRIVER_FLAG_ENABLED : 0;
	if (ready)
		info.flags |= MYDRIVER_FLAG_HWBP_READY;
	info.kernel_version = (u32)LINUX_VERSION_CODE;
	info.page_size = (u32)PAGE_SIZE;
	info.hwbp_brps = brps;
	info.hwbp_wrps = wrps;
	info.active_hwbp = active;
	info.active_requests = (u32)atomic_read(&g_driver_state.active_requests);

	if (copy_to_user((void __user *)arg, &info, sizeof(info)))
		return -EFAULT;
	return 0;
}

static long handle_set_enabled(unsigned long arg)
{
	u32 val = 0;

	if (copy_from_user(&val, (const void __user *)arg, sizeof(val)))
		return -EFAULT;
	atomic_set(&g_driver_state.enabled, val ? 1 : 0);
	return 0;
}

long mydriver_unlocked_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	long ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;

	if (cmd == MYDRIVER_IOCTL_GET_INFO)
		return handle_get_info(arg);
	if (cmd == MYDRIVER_IOCTL_SET_ENABLED)
		return handle_set_enabled(arg);

	if (!atomic_read(&g_driver_state.enabled))
		return -EACCES;

	atomic_inc(&g_driver_state.active_requests);

	switch (cmd) {
	case MYDRIVER_IOCTL_RW_SINGLE: {
		struct mydriver_rw_req req;

		if (copy_from_user(&req, (const void __user *)arg, sizeof(req))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_rw_single(&req);
		break;
	}
	case MYDRIVER_IOCTL_RW_BATCH: {
		struct mydriver_batch_req req;

		if (copy_from_user(&req, (const void __user *)arg, sizeof(req))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_rw_batch(&req);
		if (!ret && copy_to_user((void __user *)arg, &req, sizeof(req)))
			ret = -EFAULT;
		break;
	}
	case MYDRIVER_IOCTL_V2P_BATCH: {
		struct mydriver_v2p_req req;

		if (copy_from_user(&req, (const void __user *)arg, sizeof(req))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_v2p_batch(&req);
		break;
	}
	case MYDRIVER_IOCTL_READ_CHAIN: {
		struct mydriver_chain_req req;

		if (copy_from_user(&req, (const void __user *)arg, sizeof(req))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_read_chain(&req);
		break;
	}
	case MYDRIVER_IOCTL_ENUM_REGIONS: {
		struct mydriver_enum_regions_req req;

		if (copy_from_user(&req, (const void __user *)arg, sizeof(req))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_enum_regions(&req);
		if (!ret && copy_to_user((void __user *)arg, &req, sizeof(req)))
			ret = -EFAULT;
		break;
	}
	case MYDRIVER_IOCTL_SCAN: {
		struct mydriver_scan_req req;

		if (copy_from_user(&req, (const void __user *)arg, sizeof(req))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_scan(&req);
		if (!ret && copy_to_user((void __user *)arg, &req, sizeof(req)))
			ret = -EFAULT;
		break;
	}
	case MYDRIVER_IOCTL_SCAN_REFINE: {
		struct mydriver_refine_req req;

		if (copy_from_user(&req, (const void __user *)arg, sizeof(req))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_scan_refine(&req);
		if (!ret && copy_to_user((void __user *)arg, &req, sizeof(req)))
			ret = -EFAULT;
		break;
	}
	case MYDRIVER_IOCTL_HWBP_INSTALL: {
		struct mydriver_hwbp_install_req req;

		if (copy_from_user(&req, (const void __user *)arg, sizeof(req))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_hwbp_install(&req);
		if (!ret && copy_to_user((void __user *)arg, &req, sizeof(req)))
			ret = -EFAULT;
		break;
	}
	case MYDRIVER_IOCTL_HWBP_REMOVE: {
		u32 tracker_id = 0;

		if (copy_from_user(&tracker_id, (const void __user *)arg, sizeof(tracker_id))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_hwbp_remove(tracker_id);
		break;
	}
	case MYDRIVER_IOCTL_HWBP_CLEAR:
		mydriver_hwbp_clear_all();
		ret = 0;
		break;
	case MYDRIVER_IOCTL_HWBP_POLL: {
		struct mydriver_hwbp_poll_req req;

		if (copy_from_user(&req, (const void __user *)arg, sizeof(req))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_hwbp_poll(&req);
		if (!ret && copy_to_user((void __user *)arg, &req, sizeof(req)))
			ret = -EFAULT;
		break;
	}
	case MYDRIVER_IOCTL_HWBP_INSTALL_EX: {
		struct mydriver_hwbp_install_ex_req req;

		if (copy_from_user(&req, (const void __user *)arg, sizeof(req))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_hwbp_install_ex(&req);
		if (!ret && copy_to_user((void __user *)arg, &req, sizeof(req)))
			ret = -EFAULT;
		break;
	}
	case MYDRIVER_IOCTL_HWBP_SET_OVERRIDES: {
		struct mydriver_hwbp_overrides_req req;

		if (copy_from_user(&req, (const void __user *)arg, sizeof(req))) {
			ret = -EFAULT;
			break;
		}
		ret = mydriver_hwbp_set_overrides(&req);
		break;
	}
	default:
		ret = -ENOTTY;
		break;
	}

	atomic_dec(&g_driver_state.active_requests);
	return ret;
}
