// SPDX-License-Identifier: GPL-2.0-only
/* Compatibility controls expected by pipa's downstream Qualcomm Wi-Fi HAL. */

#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/string.h>
#include <linux/uaccess.h>

static char fwpath[256];
module_param_string(fwpath, fwpath, sizeof(fwpath), 0644);
MODULE_PARM_DESC(fwpath, "Firmware mode path requested by the vendor Wi-Fi HAL");

static char driver_state[8] = "on";

static ssize_t pipa_wlan_read(struct file *file, char __user *buf,
			      size_t count, loff_t *ppos)
{
	char state[sizeof(driver_state) + 1];
	int len;

	len = scnprintf(state, sizeof(state), "%s\n", driver_state);
	return simple_read_from_buffer(buf, count, ppos, state, len);
}

static ssize_t pipa_wlan_write(struct file *file, const char __user *buf,
			       size_t count, loff_t *ppos)
{
	char state[sizeof(driver_state)];
	size_t len;

	if (!count)
		return 0;

	len = min(count, sizeof(state) - 1);
	if (copy_from_user(state, buf, len))
		return -EFAULT;

	state[len] = '\0';
	strim(state);

	if (strcasecmp(state, "on") && strcasecmp(state, "off"))
		return -EINVAL;

	if (!strcasecmp(state, "on"))
		strscpy(driver_state, "on", sizeof(driver_state));
	else
		strscpy(driver_state, "off", sizeof(driver_state));
	pr_debug("pipa-wlan-compat: vendor HAL requested state %s\n",
		 driver_state);

	/* ath11k is built in and has already initialized the QCA6390. */
	return count;
}

static const struct file_operations pipa_wlan_fops = {
	.owner = THIS_MODULE,
	.read = pipa_wlan_read,
	.write = pipa_wlan_write,
	.llseek = noop_llseek,
};

static struct miscdevice pipa_wlan_miscdev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "wlan",
	.fops = &pipa_wlan_fops,
	.mode = 0660,
};

static int __init pipa_wlan_compat_init(void)
{
	int ret;

	ret = misc_register(&pipa_wlan_miscdev);
	if (ret)
		pr_err("pipa-wlan-compat: failed to register /dev/wlan: %d\n", ret);
	else
		pr_info("pipa-wlan-compat: registered downstream HAL controls\n");

	return ret;
}
device_initcall(pipa_wlan_compat_init);

MODULE_DESCRIPTION("Xiaomi pipa downstream Wi-Fi HAL compatibility");
MODULE_LICENSE("GPL");
