/* What the core needs of the Switch and the Switch 2: see switch_host.h, and
 * hw/mem/_vmem.h for the rest. The SH4's memory is not mapped as the SH4 has
 * it (TARGET_NO_NVMEM): the system calls for that are not every program's. */
#include "switch_host.h"

#ifdef HOST_SWITCH

#include <malloc.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include <switch.h>
#ifdef __SWITCH2__
#include <kaihen.h>
#endif

#include "hw/mem/_vmem.h"

/* Pages and who may touch them */

static bool pages_set(void *start, size_t len, u32 perm)
{
	const uintptr_t first = (uintptr_t)start & ~(uintptr_t)PAGE_MASK;
	const uintptr_t end = ((uintptr_t)start + len + PAGE_MASK) & ~(uintptr_t)PAGE_MASK;
	uintptr_t at;
	bool done = true;

	if (first == end)
		return true;
	if (R_SUCCEEDED(svcSetMemoryPermission((void *)first, end - first, perm)))
		return true;
	/* in one call only where all of them have the same now */
	for (at = first; at < end; at += PAGE_SIZE)
	{
		const Result rc = svcSetMemoryPermission((void *)at, PAGE_SIZE, perm);
		if (R_FAILED(rc))
		{
			ERROR_LOG(VMEM, "svcSetMemoryPermission(%p, %u) failed: %x\n", (void *)at, (unsigned)perm, (unsigned)rc);
			done = false;
		}
	}
	return done;
}

bool mem_region_lock(void *start, size_t len)
{
	return pages_set(start, len, Perm_R);
}

bool mem_region_unlock(void *start, size_t len)
{
	return pages_set(start, len, Perm_Rw);
}

/* No access at all: a read faults as a write does. */
bool mem_region_noaccess(void *start, size_t len)
{
	return pages_set(start, len, Perm_None);
}

/* Addresses come with memory here, all zeroes. (At @start: in what was
 * given before) */
void *mem_region_reserve(void *start, size_t len)
{
	if (start == NULL)
	{
		start = memalign(PAGE_SIZE, len);
		if (start != NULL)
			memset(start, 0, len);
	}
	return start;
}

bool mem_region_release(void *start, size_t len)
{
	free(start);
	return true;
}

/* A file is read to where it is wanted. */
void *mem_region_map_file(void *file_handle, void *dest, size_t len, size_t offset, bool readwrite)
{
	const int file = (int)(uintptr_t)file_handle;
	size_t have = 0;

	if (lseek(file, (off_t)offset, SEEK_SET) < 0)
		return NULL;
	while (have < len)
	{
		const ssize_t got = read(file, (u8 *)dest + have, len - have);
		if (got < 0)
			return NULL;
		/* (the last page of a mapping is zeroes past the file's end) */
		if (got == 0)
			break;
		have += (size_t)got;
	}
	return dest;
}

bool mem_region_unmap_file(void *start, size_t len)
{
	return true;
}

VMemType vmem_platform_init(void **vmem_base_addr, void **sh4rcb_addr)
{
	return MemTypeError;
}

void vmem_platform_destroy(void)
{
}

void vmem_platform_reset_mem(void *ptr, unsigned size_bytes)
{
}

void vmem_platform_ondemand_page(void *address, unsigned size_bytes)
{
}

void vmem_platform_create_mappings(const vmem_mapping *vmem_maps, unsigned nummaps)
{
}

/* Recompiled code
 *
 * No memory here is both written and run: code is written at one address and
 * runs at another. On the Switch 2 the loader has what runs, and is handed
 * what is to be there. */

#define SVC_MAP_PROCESS_MEMORY   0x74
#define SVC_UNMAP_PROCESS_MEMORY 0x75

static struct
{
	Jit jit;
	u8 *rx;
	u8 *rw;
	size_t size;
	bool from_jit;		/* rx is the jit's */
	bool mapped;		/* rw is a mapping made here */
} code;

/* The pages at @rx again, to write to */
static u8 *map_to_write(void *rx, size_t size)
{
	void *at;
	bool done;

	if (!envIsSyscallHinted(SVC_MAP_PROCESS_MEMORY) || !envIsSyscallHinted(SVC_UNMAP_PROCESS_MEMORY)
			|| envGetOwnProcessHandle() == INVALID_HANDLE)
		return NULL;
	virtmemLock();
	at = virtmemFindAslr(size, PAGE_SIZE);
	done = at != NULL
		&& R_SUCCEEDED(svcMapProcessMemory(at, envGetOwnProcessHandle(), (u64)(uintptr_t)rx, size));
	virtmemUnlock();
	return done ? (u8 *)at : NULL;
}

u8 *nx_code_make(void *text, size_t size, uintptr_t *rx_offset)
{
	if (code.rw == NULL && text != NULL)
	{
		code.rx = (u8 *)text;
		code.rw = map_to_write(text, size);
		code.mapped = code.rw != NULL;
		code.from_jit = false;
	}
	if (code.rw == NULL)
	{
		memset(&code.jit, 0, sizeof(code.jit));
		if (R_FAILED(jitCreate(&code.jit, size)))
			return NULL;
		code.from_jit = true;
		code.rx = (u8 *)jitGetRxAddr(&code.jit);
		if (code.jit.type == JitType_CodeMemory || code.jit.rw_addr != code.jit.src_addr)
			code.rw = (u8 *)jitGetRwAddr(&code.jit);
		else if (R_SUCCEEDED(jitTransitionToExecutable(&code.jit)))
		{
			/* (either written or run: blocks are joined while others run) */
			code.rw = map_to_write(code.rx, size);
			code.mapped = code.rw != NULL;
		}
		if (code.rw == NULL)
		{
			jitClose(&code.jit);
			return NULL;
		}
	}
	code.size = size;
	*rx_offset = (uintptr_t)code.rx - (uintptr_t)code.rw;
	INFO_LOG(DYNAREC, "Code is written at %p and run at %p%s\n", (void *)code.rw, (void *)code.rx,
			code.from_jit ? "" : ", in the core's own");
	return code.rw;
}

void nx_code_free(void)
{
	if (code.rw == NULL)
		return;
	if (code.mapped && R_FAILED(svcUnmapProcessMemory(code.rw, envGetOwnProcessHandle(),
			(u64)(uintptr_t)code.rx, code.size)))
		return;
	if (code.from_jit)
		jitClose(&code.jit);
	memset(&code, 0, sizeof(code));
}

void vmem_platform_flush_cache(void *icache_start, void *icache_end, void *dcache_start, void *dcache_end)
{
	const size_t size = (size_t)((u8 *)icache_end - (u8 *)icache_start);

	if (size == 0)
		return;
#ifdef __SWITCH2__
	if (code.from_jit && !code.mapped && code.jit.type != JitType_CodeMemory)
	{
		if (R_FAILED(kaihenPublishJitAlias(&code.jit, (size_t)((u8 *)icache_start - code.rx), dcache_start, size)))
			die("code could not be published");	/* what was there would run */
	}
	else
#endif
		armDCacheFlush(dcache_start, size);
	armICacheInvalidate(icache_start, size);
}

/* Faults
 *
 * The system calls the program for one, and it goes on where the fault was
 * when that returns (libnx's exception.s). There is one handler, which the
 * program has when it starts: a core that is loaded later (SWITCH_MODULE) asks
 * the frontend for them. One that is part of the program has the handler
 * itself, unless the frontend does. */

typedef bool (*nx_fault_function)(ThreadExceptionDump *ctx);
/* RetroArch's os/libnx/crash_handler.c */
void libnx_set_fault_handler(nx_fault_function handler);
#pragma weak libnx_set_fault_handler

/* ngen_arm64.S: to where the fault was, with all of its registers but x17 */
void nx_resume(const ThreadExceptionDump *ctx);

/* Does not come back from one of the core's own */
static bool nx_fault_handler(ThreadExceptionDump *ctx)
{
	/* (another thread's would be put in the same place) */
	const ThreadExceptionDump regs = *ctx;

	if (!nx_page_fault((void *)(uintptr_t)regs.far.x))
		return false;
	nx_resume(&regs);
	return true;
}

#if !defined(SWITCH_MODULE)
__attribute__((aligned(16))) u8 __nx_exception_stack[0x10000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
void __libnx_exception_handler(ThreadExceptionDump *ctx);

void __libnx_exception_handler(ThreadExceptionDump *ctx)
{
	if (nx_fault_handler(ctx))
		return;
	ERROR_LOG(COMMON, "Fault at %p, address %p\n", (void *)(uintptr_t)ctx->pc.x, (void *)(uintptr_t)ctx->far.x);
	die("segfault");
}
#endif

bool nx_faults_install(void)
{
	if (libnx_set_fault_handler != NULL)
	{
		libnx_set_fault_handler(nx_fault_handler);
		return true;
	}
#ifdef SWITCH_MODULE
	return false;
#else
	return true;
#endif
}

void nx_faults_remove(void)
{
	if (libnx_set_fault_handler != NULL)
		libnx_set_fault_handler(NULL);
}

#endif
