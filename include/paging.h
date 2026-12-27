#ifndef MEHTA_PAGING_H
#define MEHTA_PAGING_H

#include "types.h"

#define PAGING_PAGE_SIZE       4096u
#define PAGING_ENTRIES         1024u
#define PAGING_IDENTITY_TABLES 4u     /* 4 * 4 MiB = 16 MiB identity map */

#define PAGE_PRESENT           0x001u
#define PAGE_RW                0x002u
#define PAGE_USER              0x004u
#define PAGE_PWT               0x008u
#define PAGE_PCD               0x010u

void     paging_init(void);
bool     paging_is_enabled(void);
bool     paging_is_mapped(uint32_t virt_addr);
uint32_t paging_virt_to_phys(uint32_t virt_addr);
bool     paging_map_page(uint32_t virt_addr, uint32_t phys_addr, uint32_t flags);
bool     paging_unmap_page(uint32_t virt_addr);
uint32_t paging_mapped_pages(void);
uint32_t paging_read_cr2(void);

#endif
