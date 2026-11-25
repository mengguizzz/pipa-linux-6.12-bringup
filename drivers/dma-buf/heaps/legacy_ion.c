// SPDX-License-Identifier: GPL-2.0
#include <linux/cma.h>
#include <linux/dma-heap.h>
#include <linux/fdtable.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/ion.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#define LEGACY_ION_ABI_VERSION 3
#define LEGACY_ION_SYSTEM_HEAP_ID 25
#define LEGACY_ION_QSEECOM_TA_HEAP_ID 19
#define LEGACY_ION_QSEECOM_HEAP_ID 27
#define LEGACY_ION_QSEECOM_TA_HEAP_MASK BIT(LEGACY_ION_QSEECOM_TA_HEAP_ID)
#define LEGACY_ION_QSEECOM_HEAP_MASK BIT(LEGACY_ION_QSEECOM_HEAP_ID)
#define LEGACY_ION_QSEECOM_TA_HEAP_NAME "qsecom_ta"
#define LEGACY_ION_QSEECOM_HEAP_NAME "qsecom"

struct legacy_ion_handle_data {
	__s32 handle;
};

struct legacy_ion_allocation_data {
	__u64 len;
	__u64 align;
	__u32 heap_id_mask;
	__u32 flags;
	__s32 handle;
	__u32 reserved;
};

struct legacy_ion_fd_data {
	__s32 handle;
	__s32 fd;
};

#define LEGACY_ION_IOC_ALLOC _IOWR('I', 0, struct legacy_ion_allocation_data)
#define LEGACY_ION_IOC_FREE _IOWR('I', 1, struct legacy_ion_handle_data)
#define LEGACY_ION_IOC_MAP _IOWR('I', 2, struct legacy_ion_fd_data)
#define LEGACY_ION_IOC_SHARE _IOWR('I', 4, struct legacy_ion_fd_data)

static int legacy_ion_alloc_fd(u64 len, u32 heap_id_mask, u32 flags)
{
        struct dma_heap *heap;
        const char *heap_name;
        int fd;

        if (!len)
                return -EINVAL;

	if (heap_id_mask & LEGACY_ION_QSEECOM_TA_HEAP_MASK)
		heap = dma_heap_find(LEGACY_ION_QSEECOM_TA_HEAP_NAME);
	else if (heap_id_mask & LEGACY_ION_QSEECOM_HEAP_MASK)
                heap = dma_heap_find(LEGACY_ION_QSEECOM_HEAP_NAME);
        else
                heap = dma_heap_find("system-uncached");
        if (!heap)
                return -ENODEV;
        heap_name = dma_heap_get_name(heap);

        fd = dma_heap_bufferfd_alloc(heap, PAGE_ALIGN(len),
                                     O_RDWR | O_CLOEXEC, 0);
        dma_heap_put(heap);
        if (fd < 0) {
                pr_err("pipa-ion: alloc len=%llu mask=0x%x flags=0x%x heap=%s ret=%d\n",
                       len, heap_id_mask, flags, heap_name, fd);
                return fd;
        }

        pr_info("pipa-ion: alloc len=%llu mask=0x%x flags=0x%x heap=%s fd=%d\n",
                len, heap_id_mask, flags, heap_name, fd);
        return fd;
}

static long legacy_ion_alloc(void __user *argp)
{
        struct ion_allocation_data data;
        int fd;

        if (copy_from_user(&data, argp, sizeof(data)))
                return -EFAULT;
        if (data.unused)
                return -EINVAL;

        fd = legacy_ion_alloc_fd(data.len, data.heap_id_mask, data.flags);
        if (fd < 0)
                return fd;
        data.fd = fd;
        if (copy_to_user(argp, &data, sizeof(data))) {
                close_fd(fd);
                return -EFAULT;
        }
        return 0;
}

static long legacy_ion_alloc_handle(void __user *argp)
{
        struct legacy_ion_allocation_data data;
        int fd;

        if (copy_from_user(&data, argp, sizeof(data)))
                return -EFAULT;
        fd = legacy_ion_alloc_fd(data.len, data.heap_id_mask, data.flags);
        if (fd < 0)
                return fd;
        data.handle = fd;
        if (copy_to_user(argp, &data, sizeof(data))) {
                close_fd(fd);
                return -EFAULT;
        }
        return 0;
}

static long legacy_ion_share(void __user *argp)
{
        struct legacy_ion_fd_data data;
        struct file *file;
        int fd;

        if (copy_from_user(&data, argp, sizeof(data)))
                return -EFAULT;
        file = fget(data.handle);
        if (!file)
                return -EINVAL;
        fd = get_unused_fd_flags(O_CLOEXEC);
        if (fd < 0) {
                fput(file);
                return fd;
        }
        fd_install(fd, file);
        data.fd = fd;
        if (copy_to_user(argp, &data, sizeof(data))) {
                close_fd(fd);
                return -EFAULT;
        }
        return 0;
}

static long legacy_ion_free(void __user *argp)
{
        struct legacy_ion_handle_data data;

        if (copy_from_user(&data, argp, sizeof(data)))
                return -EFAULT;
        return close_fd(data.handle);
}

static long legacy_ion_heap_query(void __user *argp)
{
	static const struct ion_heap_data heaps[] = {
		{
			.name = "system-uncached",
			.type = 0,
			.heap_id = LEGACY_ION_SYSTEM_HEAP_ID,
		},
		{
			.name = LEGACY_ION_QSEECOM_TA_HEAP_NAME,
			.type = 0,
			.heap_id = LEGACY_ION_QSEECOM_TA_HEAP_ID,
		},
		{
			.name = LEGACY_ION_QSEECOM_HEAP_NAME,
			.type = 0,
			.heap_id = LEGACY_ION_QSEECOM_HEAP_ID,
		},
	};
        struct ion_heap_query query;

        if (copy_from_user(&query, argp, sizeof(query)))
                return -EFAULT;
        if (!query.heaps) {
		query.cnt = ARRAY_SIZE(heaps);
                return copy_to_user(argp, &query, sizeof(query)) ? -EFAULT : 0;
        }
        if (!query.cnt)
                return -EINVAL;
	query.cnt = min_t(u32, query.cnt, ARRAY_SIZE(heaps));
	if (copy_to_user(u64_to_user_ptr(query.heaps), heaps,
			 query.cnt * sizeof(heaps[0])) ||
            copy_to_user(argp, &query, sizeof(query)))
                return -EFAULT;
        return 0;
}

static long legacy_ion_ioctl(struct file *file, unsigned int cmd,
                             unsigned long arg)
{
        void __user *argp = (void __user *)arg;
        u32 version = LEGACY_ION_ABI_VERSION;

        switch (cmd) {
        case ION_IOC_ABI_VERSION:
                return copy_to_user(argp, &version, sizeof(version)) ?
                       -EFAULT : 0;
        case ION_IOC_ALLOC:
                return legacy_ion_alloc(argp);
	case LEGACY_ION_IOC_ALLOC:
		return legacy_ion_alloc_handle(argp);
	case LEGACY_ION_IOC_FREE:
		return legacy_ion_free(argp);
	case LEGACY_ION_IOC_MAP:
	case LEGACY_ION_IOC_SHARE:
		return legacy_ion_share(argp);
        case ION_IOC_HEAP_QUERY:
                return legacy_ion_heap_query(argp);
        default:
                pr_err("pipa-ion: unsupported ioctl cmd=0x%x\n", cmd);
                return -ENOTTY;
        }
}

static const struct file_operations legacy_ion_fops = {
        .owner = THIS_MODULE,
        .unlocked_ioctl = legacy_ion_ioctl,
        .compat_ioctl = compat_ptr_ioctl,
};

static struct miscdevice legacy_ion_device = {
        .minor = MISC_DYNAMIC_MINOR,
        .name = "ion",
        .fops = &legacy_ion_fops,
        .mode = 0660,
};

static int __init legacy_ion_add_cma_heap(struct device_node *qseecom_np,
					 const char *property, const char *name)
{
	struct device_node *rmem_np;
        struct reserved_mem *rmem;
        struct dma_heap *heap;

	rmem_np = of_parse_phandle(qseecom_np, property, 0);
        if (!rmem_np)
                return -ENODEV;
        rmem = of_reserved_mem_lookup(rmem_np);
        of_node_put(rmem_np);
        if (!rmem || !rmem->priv)
                return -ENODEV;

	heap = dma_heap_add_cma(rmem->priv, name);
        if (IS_ERR(heap))
                return PTR_ERR(heap);
	pr_info("pipa-ion: %s CMA heap base=%pa size=%pa\n",
		name, &rmem->base, &rmem->size);
        return 0;
}

static int __init legacy_ion_init(void)
{
	struct device_node *qseecom_np;
        int ret;

	qseecom_np = of_find_compatible_node(NULL, NULL, "qcom,qseecom");
	if (!qseecom_np)
		return -ENODEV;

	ret = legacy_ion_add_cma_heap(qseecom_np, "qseecom_mem",
				      LEGACY_ION_QSEECOM_HEAP_NAME);
        if (ret) {
                pr_err("pipa-ion: failed to register qseecom CMA heap: %d\n", ret);
		of_node_put(qseecom_np);
		return ret;
	}
	ret = legacy_ion_add_cma_heap(qseecom_np, "qseecom_ta_mem",
				      LEGACY_ION_QSEECOM_TA_HEAP_NAME);
	of_node_put(qseecom_np);
	if (ret) {
		pr_err("pipa-ion: failed to register qseecom TA CMA heap: %d\n", ret);
                return ret;
        }
        ret = misc_register(&legacy_ion_device);

        if (!ret)
                pr_info("pipa-ion: registered /dev/ion with qseecom CMA bridge\n");
        return ret;
}
module_init(legacy_ion_init);

MODULE_DESCRIPTION("Legacy Android ION fd ABI compatibility");
MODULE_LICENSE("GPL");
