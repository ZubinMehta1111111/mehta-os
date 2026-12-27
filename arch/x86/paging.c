#include "paging.h"
#include "kstring.h"

static uint32_t g_page_directory[PAGING_ENTRIES] __attribute__((aligned(PAGING_PAGE_SIZE)));
static uint32_t g_page_tables[PAGING_IDENTITY_TABLES][PAGING_ENTRIES] __attribute__((aligned(PAGING_PAGE_SIZE)));
static bool     g_paging_enabled = false;

static inline void invlpg(uint32_t virt_addr) {
    __asm__ volatile ("invlpg (%0)" :: "r"(virt_addr) : "memory");
}

uint32_t paging_read_cr2(void) {
    uint32_t cr2 = 0;
    __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
    return cr2;
}

void paging_init(void) {
    kmemset(g_page_directory, 0, sizeof(g_page_directory));
    kmemset(g_page_tables, 0, sizeof(g_page_tables));

    /*
     * Identity-map 0x00001000 .. 0x00FFFFFF (16 MiB minus page 0).
     * Page 0 (0x00000000 .. 0x00000FFF) is intentionally left unmapped
     * so NULL pointer dereferences trap immediately with #PF (ISR 14).
     */
    for (uint32_t t = 0; t < PAGING_IDENTITY_TABLES; t++) {
        for (uint32_t i = 0; i < PAGING_ENTRIES; i++) {
            uint32_t phys = ((t * PAGING_ENTRIES) + i) * PAGING_PAGE_SIZE;
            if (phys == 0) {
                g_page_tables[t][i] = 0; /* Unmapped NULL guard page */
            } else {
                g_page_tables[t][i] = phys | PAGE_PRESENT | PAGE_RW;
            }
        }
        uint32_t pt_phys = (uint32_t)(uintptr_t)&g_page_tables[t][0];
        g_page_directory[t] = (pt_phys & 0xFFFFF000u) | PAGE_PRESENT | PAGE_RW;
    }

    uint32_t pd_phys = (uint32_t)(uintptr_t)&g_page_directory[0];
    __asm__ volatile ("mov %0, %%cr3" :: "r"(pd_phys) : "memory");

    uint32_t cr0 = 0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80010000u; /* PG (bit 31) | WP (bit 16) */
    __asm__ volatile ("mov %0, %%cr0" :: "r"(cr0) : "memory");

    g_paging_enabled = true;
}

bool paging_is_enabled(void) {
    return g_paging_enabled;
}

bool paging_is_mapped(uint32_t virt_addr) {
    uint32_t pd_idx = (virt_addr >> 22) & 0x3FFu;
    uint32_t pt_idx = (virt_addr >> 12) & 0x3FFu;
    if (pd_idx >= PAGING_IDENTITY_TABLES) return false;
    if ((g_page_directory[pd_idx] & PAGE_PRESENT) == 0) return false;
    return (g_page_tables[pd_idx][pt_idx] & PAGE_PRESENT) != 0;
}

uint32_t paging_virt_to_phys(uint32_t virt_addr) {
    uint32_t pd_idx = (virt_addr >> 22) & 0x3FFu;
    uint32_t pt_idx = (virt_addr >> 12) & 0x3FFu;
    if (pd_idx >= PAGING_IDENTITY_TABLES) return 0;
    if ((g_page_directory[pd_idx] & PAGE_PRESENT) == 0) return 0;
    uint32_t pte = g_page_tables[pd_idx][pt_idx];
    if ((pte & PAGE_PRESENT) == 0) return 0;
    return (pte & 0xFFFFF000u) | (virt_addr & 0x0FFFu);
}

bool paging_map_page(uint32_t virt_addr, uint32_t phys_addr, uint32_t flags) {
    uint32_t pd_idx = (virt_addr >> 22) & 0x3FFu;
    uint32_t pt_idx = (virt_addr >> 12) & 0x3FFu;
    if (pd_idx >= PAGING_IDENTITY_TABLES) return false;
    g_page_tables[pd_idx][pt_idx] = (phys_addr & 0xFFFFF000u) | (flags & 0x0FFFu) | PAGE_PRESENT;
    if (g_paging_enabled) {
        invlpg(virt_addr & 0xFFFFF000u);
    }
    return true;
}

bool paging_unmap_page(uint32_t virt_addr) {
    uint32_t pd_idx = (virt_addr >> 22) & 0x3FFu;
    uint32_t pt_idx = (virt_addr >> 12) & 0x3FFu;
    if (pd_idx >= PAGING_IDENTITY_TABLES) return false;
    g_page_tables[pd_idx][pt_idx] = 0;
    if (g_paging_enabled) {
        invlpg(virt_addr & 0xFFFFF000u);
    }
    return true;
}

uint32_t paging_mapped_pages(void) {
    uint32_t count = 0;
    for (uint32_t t = 0; t < PAGING_IDENTITY_TABLES; t++) {
        if ((g_page_directory[t] & PAGE_PRESENT) == 0) continue;
        for (uint32_t i = 0; i < PAGING_ENTRIES; i++) {
            if (g_page_tables[t][i] & PAGE_PRESENT) count++;
        }
    }
    return count;
}
