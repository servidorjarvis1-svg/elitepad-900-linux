// SPDX-License-Identifier: GPL-2.0-only
/*
 * Memory of the Clover Trail camera ISP (ISP2300)
 *
 * The ISP sees memory through its own two-level page table, 1024 entries each
 * and 4 KiB pages. This is the "mmgr" interface the CSS code expects.
 *
 * Pages stay cached for the CPU. The ISP is taken as not coherent: every access
 * from this side flushes the lines before and after.
 */
#include <linux/bitmap.h>
#include <linux/highmem.h>
#include <linux/list.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/vmalloc.h>
#include <asm/cacheflush.h>

#include "sh_css.h"
#include "sh_css_firmware.h"
#include "memory_access.h"
#include "clv-mem.h"

#define PTE_VALID	1u
#define VM_FIRST	0x100u		/* pages; keeps address 0 unmapped */
#define VM_PAGES	(256u << (20 - PAGE_SHIFT))

struct clv_bo {
	struct list_head node;
	u32 first;			/* page number in the ISP */
	unsigned int n;
	struct page **pages;
};

const hrt_vaddress mmgr_NULL;

static u32 *l1;
static u32 *l2[1024];
static unsigned long *used;
static LIST_HEAD(bos);
static DEFINE_SPINLOCK(bo_lock);
static sys_address base = (sys_address)-1;

/* The flag lives in the memory of the SP: wait until the firmware is known. */
static void clv_tlb_flush(void)
{
	if (sh_css_sp_fw.info.sp.invalidate_tlb)
		sh_css_enable_sp_invalidate_tlb();
}

static struct clv_bo *clv_find(u32 vaddr)
{
	u32 pn = vaddr >> PAGE_SHIFT;
	struct clv_bo *bo;

	list_for_each_entry(bo, &bos, node)
		if (pn >= bo->first && pn < bo->first + bo->n)
			return bo;
	return NULL;
}

enum clv_op { CLV_LOAD, CLV_STORE, CLV_SET };

/*
 * Page by page and without a permanent mapping: a picture of 8 MP needs 16 MB in
 * a row, and a 32-bit kernel does not have many of those.
 */
static void clv_access(u32 vaddr, void *data, u8 val, size_t size, enum clv_op op)
{
	struct clv_bo *bo;
	unsigned long flags;
	size_t off = 0;

	spin_lock_irqsave(&bo_lock, flags);
	bo = clv_find(vaddr);
	spin_unlock_irqrestore(&bo_lock, flags);
	if (bo)
		off = vaddr - (bo->first << PAGE_SHIFT);
	if (!bo || off + size > (size_t)bo->n << PAGE_SHIFT) {
		pr_err_ratelimited("clv-isp: access %d outside of a buffer: %08x + %zu\n",
				   op, vaddr, size);
		return;
	}
	while (size) {
		size_t in = offset_in_page(off), len = min_t(size_t, size, PAGE_SIZE - in);
		u8 *map = kmap_local_page(bo->pages[off >> PAGE_SHIFT]), *p = map + in;

		clflush_cache_range(p, len);
		if (op == CLV_LOAD)
			memcpy(data, p, len);
		else if (op == CLV_STORE)
			memcpy(p, data, len);
		else
			memset(p, val, len);
		if (op != CLV_LOAD)
			clflush_cache_range(p, len);
		kunmap_local(map);
		if (data)
			data += len;
		off += len;
		size -= len;
	}
}

static int clv_map(struct clv_bo *bo)
{
	unsigned int i;

	for (i = 0; i < bo->n; i++) {
		u32 pn = bo->first + i;
		u32 *t = l2[pn >> 10];

		if (!t) {
			t = (u32 *)get_zeroed_page(GFP_KERNEL);
			if (!t)
				return -ENOMEM;
			clflush_cache_range(t, PAGE_SIZE);
			l2[pn >> 10] = t;
			l1[pn >> 10] = virt_to_phys(t) | PTE_VALID;
			clflush_cache_range(&l1[pn >> 10], 4);
		}
		t[pn & 1023] = (u32)page_to_phys(bo->pages[i]) | PTE_VALID;
		clflush_cache_range(&t[pn & 1023], 4);
	}
	return 0;
}

static void clv_unmap(struct clv_bo *bo)
{
	unsigned int i;

	for (i = 0; i < bo->n; i++) {
		u32 pn = bo->first + i;

		if (l2[pn >> 10]) {
			l2[pn >> 10][pn & 1023] = 0;
			clflush_cache_range(&l2[pn >> 10][pn & 1023], 4);
		}
	}
}

static void clv_bo_release(struct clv_bo *bo)
{
	unsigned int i;

	clv_unmap(bo);
	for (i = 0; i < bo->n; i++)
		if (bo->pages[i])
			__free_page(bo->pages[i]);
	bitmap_clear(used, bo->first, bo->n);
	kvfree(bo->pages);
	kfree(bo);
}

hrt_vaddress mmgr_alloc_attr(const size_t size, const uint16_t attribute)
{
	unsigned int n = PAGE_ALIGN(size) >> PAGE_SHIFT, i;
	unsigned long first, flags;
	struct clv_bo *bo;
	void *p;

	if (!l1 || !n)
		return mmgr_NULL;
	bo = kzalloc(sizeof(*bo), GFP_KERNEL);
	if (!bo)
		return mmgr_NULL;
	bo->pages = kvcalloc(n, sizeof(*bo->pages), GFP_KERNEL);
	if (!bo->pages)
		goto free_bo;

	spin_lock_irqsave(&bo_lock, flags);
	/* one page of hole after each buffer, so that an overrun faults */
	first = bitmap_find_next_zero_area(used, VM_PAGES, VM_FIRST, n + 1, 0);
	if (first < VM_PAGES)
		bitmap_set(used, first, n);
	spin_unlock_irqrestore(&bo_lock, flags);
	if (first >= VM_PAGES)
		goto free_pages;
	bo->first = first;
	bo->n = n;
	for (i = 0; i < n; i++) {
		bo->pages[i] = alloc_page(GFP_KERNEL | __GFP_HIGHMEM | __GFP_ZERO);
		if (!bo->pages[i])
			goto release;
		p = kmap_local_page(bo->pages[i]);
		clflush_cache_range(p, PAGE_SIZE);
		kunmap_local(p);
	}
	if (clv_map(bo))
		goto release;
	spin_lock_irqsave(&bo_lock, flags);
	list_add(&bo->node, &bos);
	spin_unlock_irqrestore(&bo_lock, flags);
	clv_tlb_flush();
	return bo->first << PAGE_SHIFT;

release:
	clv_bo_release(bo);
	return mmgr_NULL;
free_pages:
	kvfree(bo->pages);
free_bo:
	kfree(bo);
	return mmgr_NULL;
}

void mmgr_free(hrt_vaddress vaddr)
{
	struct clv_bo *bo;
	unsigned long flags;

	if (vaddr == mmgr_NULL)
		return;
	spin_lock_irqsave(&bo_lock, flags);
	bo = clv_find(vaddr);
	if (bo)
		list_del(&bo->node);
	spin_unlock_irqrestore(&bo_lock, flags);
	if (!bo) {
		pr_err("clv-isp: free of unknown address %08x\n", vaddr);
		return;
	}
	clv_bo_release(bo);
	clv_tlb_flush();
}

void mmgr_set(hrt_vaddress vaddr, const uint8_t data, const size_t size)
{
	clv_access(vaddr, NULL, data, size, CLV_SET);
}

void mmgr_clear(hrt_vaddress vaddr, const size_t size)
{
	mmgr_set(vaddr, 0, size);
}

void mmgr_load(const hrt_vaddress vaddr, void *data, const size_t size)
{
	clv_access(vaddr, data, 0, size, CLV_LOAD);
}

void mmgr_store(const hrt_vaddress vaddr, const void *data, const size_t size)
{
	clv_access(vaddr, (void *)data, 0, size, CLV_STORE);
}

hrt_vaddress mmgr_malloc(const size_t size)
{
	return mmgr_alloc_attr(size, MMGR_ATTRIBUTE_CACHED);
}

hrt_vaddress mmgr_calloc(const size_t n, const size_t size)
{
	return mmgr_alloc_attr(n * size, MMGR_ATTRIBUTE_CLEARED);
}

hrt_vaddress mmgr_mmap(const void *ptr, const size_t size, uint16_t attribute, void *context)
{
	return mmgr_NULL;
}

void mmgr_set_base_address(const sys_address addr)
{
	base = addr;
}

sys_address mmgr_get_base_address(void)
{
	return base;
}

u32 clv_mem_pd(void)
{
	return virt_to_phys(l1);
}

void clv_mem_stats(unsigned int *count, unsigned int *pages)
{
	struct clv_bo *bo;
	unsigned long flags;

	*count = 0;
	*pages = 0;
	spin_lock_irqsave(&bo_lock, flags);
	list_for_each_entry(bo, &bos, node) {
		(*count)++;
		*pages += bo->n;
	}
	spin_unlock_irqrestore(&bo_lock, flags);
}

int clv_mem_init(void)
{
	l1 = (u32 *)get_zeroed_page(GFP_KERNEL);
	used = bitmap_zalloc(VM_PAGES + 1, GFP_KERNEL);
	if (!l1 || !used) {
		clv_mem_exit();
		return -ENOMEM;
	}
	clflush_cache_range(l1, PAGE_SIZE);
	return 0;
}

/* Only with the ISP stopped and its bus mastering off. */
void clv_mem_exit(void)
{
	struct clv_bo *bo, *tmp;
	unsigned int i;

	list_for_each_entry_safe(bo, tmp, &bos, node) {
		list_del(&bo->node);
		clv_bo_release(bo);
	}
	for (i = 0; i < ARRAY_SIZE(l2); i++) {
		free_page((unsigned long)l2[i]);
		l2[i] = NULL;
	}
	free_page((unsigned long)l1);
	l1 = NULL;
	bitmap_free(used);
	used = NULL;
}
