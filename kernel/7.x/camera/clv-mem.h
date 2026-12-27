/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _CLV_MEM_H_
#define _CLV_MEM_H_
#include <linux/types.h>

int clv_mem_init(void);
void clv_mem_exit(void);
u32 clv_mem_pd(void);
void *clv_mem_kaddr(u32 vaddr, size_t *left);
void clv_mem_sync(u32 vaddr, size_t size);
void clv_mem_stats(unsigned int *count, unsigned int *pages);

#endif
