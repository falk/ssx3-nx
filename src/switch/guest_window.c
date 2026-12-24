/* A linear guest address window for the SDK build (SSX3NX_WINDOW).
 *
 * Guest VA v is window + v for the two ranges the game's data lives in:
 * RAM (0x00000000, 64 MB) and the contiguous heap (0x80000000, 64 MB). The
 * translated code reaches both with one test and an indexed load, where the
 * page map costs a range check, a table load and an addition per access.
 * Devices, mirrors, the tiled view and unmapped addresses keep the page map
 * (src/xbe/memory.h).
 *
 * Horizon only places heap pages at a chosen address as an alias. This uses
 * the calls XboxXBERecomp's runtime/kernel/memory.cpp established on
 * hardware: svcMapProcessCodeMemory, then read-write permission. The kernel
 * locks the source pages, so the heap block is only reached through the
 * window. A loader that refuses the alias (Ryujinx) gets code memory. */
#include <switch.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>

#define WINDOW_BYTES (1ull << 32)
/* Keeps the heap's 2 MB translation blocks, and with them its TLB reach. */
#define ALIGN        (4ull << 20)
/* An access that straddles the end of a range lands here. */
#define TAIL         0x10000u

static uint8_t *s_base;
static bool s_mapped;

static bool hinted(unsigned a, unsigned b)
{
    return envIsSyscallHinted(a) && envIsSyscallHinted(b);
}

static Result alias(uint8_t *at, void *src, size_t size)
{
    Handle self = envGetOwnProcessHandle();
    Result rc;
    if (self == INVALID_HANDLE || !hinted(0x73, 0x77) || !envIsSyscallHinted(0x78))
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    rc = svcMapProcessCodeMemory(self, (u64)at, (u64)src, size);
    if (R_FAILED(rc))
        return rc;
    rc = svcSetProcessMemoryPermission(self, (u64)at, size, Perm_Rw);
    if (R_FAILED(rc))
        svcUnmapProcessCodeMemory(self, (u64)at, (u64)src, size);
    return rc;
}

static Result code_memory(uint8_t *at, void *src, size_t size)
{
    Handle code;
    Result rc;
    if (!hinted(0x4B, 0x4C))
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    rc = svcCreateCodeMemory(&code, src, size);
    if (R_SUCCEEDED(rc))
        rc = svcControlCodeMemory(code, CodeMapOperation_MapOwner, at, size, Perm_Rw);
    return rc;
}

/* The host address of guest 0, or NULL. Reserved once, on the first call. */
uint8_t *ssx_window_base(void)
{
    void *at;
    if (s_base)
        return s_base;
    virtmemLock();
    at = virtmemFindAslr(WINDOW_BYTES + ALIGN, 0x10000);
    if (at && virtmemAddReservation(at, WINDOW_BYTES + ALIGN))
        s_base = (uint8_t *)(((uintptr_t)at + ALIGN - 1) & ~(uintptr_t)(ALIGN - 1));
    virtmemUnlock();
    return s_base;
}

/* Zeroed memory at guest address va, or NULL. */
uint8_t *ssx_window_map(uint32_t va, size_t bytes)
{
    uint8_t *base = ssx_window_base();
    size_t size = bytes + TAIL;
    if (!base)
        return NULL;
    /* An earlier program in this process can leave heap pages locked by a
     * service. Keep such a block allocated and try the next one. */
    for (int tries = 0; tries < 8; tries++) {
        const char *how = "process alias";
        void *src = memalign(ALIGN, size);
        Result rc;
        if (!src)
            break;
        rc = alias(base + va, src, size);
        if (R_FAILED(rc) && R_VALUE(rc) != KERNELRESULT(InvalidMemoryState)) {
            how = "code memory";
            rc = code_memory(base + va, src, size);
        }
        if (R_SUCCEEDED(rc)) {
            s_mapped = true;
            memset(base + va, 0, size);
            fprintf(stderr, "  [WINDOW] guest %08X + %zu MB at %p (%s)\n", va, bytes >> 20, (void *)(base + va), how);
            return base + va;
        }
        fprintf(stderr, "  [WINDOW] guest %08X from heap %p failed: %X\n", va, src, rc);
    }
    return NULL;
}

/* The loader reuses this process and its heap, and the pages under the
 * window stay locked. The game's threads still use them here, so end the
 * process instead of handing it back. */
void ssx_window_exit(void)
{
    if (s_mapped)
        svcExitProcess();
}
