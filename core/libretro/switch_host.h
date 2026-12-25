/* The Switch and the Switch 2 as the host: memory for recompiled code, and
 * the faults of the pages the core protects. (switch_host.c has what
 * hw/mem/_vmem.h asks of a platform as well.)
 *
 * SWITCH_HOST_TEST is this on Linux, on a system of the test's own
 * (tools/switch). */
#ifndef SWITCH_HOST_H
#define SWITCH_HOST_H

#include "types.h"

/* Memory for @size bytes of code: where it is written, or NULL if the system
 * has none to give. It runs @rx_offset further on, once
 * vmem_platform_flush_cache() has been told of it. @text is room for it in
 * the core's own code, whose functions are within reach of a branch there,
 * or NULL; the system may give other memory. */
u8 *nx_code_make(void *text, size_t size, uintptr_t *rx_offset);
/* Before the core goes */
void nx_code_free(void);

/* Whether the faults of this module's memory come to nx_fault_handler() */
bool nx_faults_install(void);
void nx_faults_remove(void);

/* The core's part of a fault (common.c): whether @address is of a page it
 * protected, which is then open */
bool nx_page_fault(void *address);

#endif
