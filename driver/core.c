#include <linux/init.h>
#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/capability.h>
#include "internal.h"

struct mydriver_state g_driver_state = {
	.enabled = ATOMIC_INIT(1),
	.active_requests = ATOMIC_INIT(0),
};

static int mydriver_open(struct inode *inode, struct file *file)
{
	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	return 0;
}

static int mydriver_release(struct inode *inode, struct file *file)
{
	return 0;
}

static const struct file_operations mydriver_fops = {
	.owner = THIS_MODULE,
	.open = mydriver_open,
	.release = mydriver_release,
	.unlocked_ioctl = mydriver_unlocked_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static struct miscdevice mydriver_miscdev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = MYDRIVER_DEVICE_NAME,
	.fops = &mydriver_fops,
	.mode = 0600,
};

static int __init mydriver_init(void)
{
	int ret;

	ret = mydriver_hwbp_init();
	if (ret)
		pr_warn("mydriver: hwbp subsystem disabled (%d)\n", ret);

	ret = misc_register(&mydriver_miscdev);
	if (ret) {
		mydriver_hwbp_exit();
		pr_err("mydriver: misc_register failed (%d)\n", ret);
		return ret;
	}

	pr_info("mydriver: loaded v%u.%u.%u\n",
		MYDRIVER_VER_MAJOR, MYDRIVER_VER_MINOR, MYDRIVER_VER_PATCH);
	return 0;
}

static void __exit mydriver_exit(void)
{
	misc_deregister(&mydriver_miscdev);
	mydriver_hwbp_exit();
	pr_info("mydriver: unloaded\n");
}

module_init(mydriver_init);
module_exit(mydriver_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("sheikhmehraann");
MODULE_DESCRIPTION("ARM64 cross-version process memory and HWBP ioctl driver");
MODULE_VERSION("1.0.3");
