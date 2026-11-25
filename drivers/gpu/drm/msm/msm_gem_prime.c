// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2013 Red Hat
 * Author: Rob Clark <robdclark@gmail.com>
 */

#include <linux/dma-buf.h>

#include <drm/drm_prime.h>

#include "msm_drv.h"
#include "msm_gem.h"

struct sg_table *msm_gem_prime_get_sg_table(struct drm_gem_object *obj)
{
	struct msm_gem_object *msm_obj = to_msm_bo(obj);
	int npages = obj->size >> PAGE_SHIFT;

	if (WARN_ON(!msm_obj->pages))  /* should have already pinned! */
		return ERR_PTR(-ENOMEM);

	return drm_prime_pages_to_sg(obj->dev, msm_obj->pages, npages);
}

int msm_gem_prime_vmap(struct drm_gem_object *obj, struct iosys_map *map)
{
	void *vaddr;

	vaddr = msm_gem_get_vaddr_locked(obj);
	if (IS_ERR(vaddr))
		return PTR_ERR(vaddr);
	iosys_map_set_vaddr(map, vaddr);

	return 0;
}

void msm_gem_prime_vunmap(struct drm_gem_object *obj, struct iosys_map *map)
{
	msm_gem_put_vaddr_locked(obj);
}

struct drm_gem_object *msm_gem_prime_import_sg_table(struct drm_device *dev,
		struct dma_buf_attachment *attach, struct sg_table *sg)
{
	static atomic_t pipa_prime_logs = ATOMIC_INIT(0);
	char name[64] = "";
	struct drm_gem_object *obj;

	obj = msm_gem_import(dev, attach->dmabuf, sg);

	if ((!strcmp(current->comm, "BootAnimation") ||
	     !strcmp(current->comm, "surfaceflinger") ||
	     !strcmp(current->comm, "AdrenoOsLib") ||
	     !strncmp(current->comm, "android.hardwar", TASK_COMM_LEN)) &&
	    atomic_inc_return(&pipa_prime_logs) <= 512) {
		spin_lock(&attach->dmabuf->name_lock);
		if (attach->dmabuf->name)
			strscpy(name, attach->dmabuf->name, sizeof(name));
		spin_unlock(&attach->dmabuf->name_lock);

		pr_err("pipa-prime-import: comm=%s pid=%d size=%zu exp=%s name=%s nents=%u orig_nents=%u dev=%s ret=%d\n",
		       current->comm, task_pid_nr(current), attach->dmabuf->size,
		       attach->dmabuf->exp_name, name, sg->nents, sg->orig_nents,
		       dev_name(attach->dev), PTR_ERR_OR_ZERO(obj));
	}

	return obj;
}

int msm_gem_prime_pin(struct drm_gem_object *obj)
{
	struct page **pages;
	int ret = 0;

	if (obj->import_attach)
		return 0;

	pages = msm_gem_pin_pages_locked(obj);
	if (IS_ERR(pages))
		ret = PTR_ERR(pages);

	return ret;
}

void msm_gem_prime_unpin(struct drm_gem_object *obj)
{
	if (obj->import_attach)
		return;

	msm_gem_unpin_pages_locked(obj);
}
