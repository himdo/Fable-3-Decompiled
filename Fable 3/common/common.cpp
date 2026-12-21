// Fable 3 — common module (engine-wide memory / buffer helpers).

#include "common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <exception>
#include <stdexcept>
#include <excpt.h>       // _ReturnAddress (the UAF detector's free-site capture)

// HeapSetInformation compatibility class is 0 in the original (see disasm of
// LHAlloc: `push 0 ; HeapInformationClass`); define it locally so the
// build does not depend on a newer SDK header exposing the name.
#ifndef HeapCompatibilityInformation
#define HeapCompatibilityInformation 0
#endif

// ---- custom heap allocator table (dword_2075B24) --------------------------
// Function-pointer table the engine uses for all heap traffic (the object
// pointer is stored in the global at 0x02075B24). Only the two slots the
// current code touches are backed by real (malloc/free) routines; the rest
// are left null. Layout (x86, 4-byte slots):
//   +0  (unused here)
//   +4  (unused here)
//   +8  allocate(size)      <- LHAlloc calls this
//   +12 (unused here)
//   +16 free(ptr)           <- LHFree / SharedBufferAssign / SharedBufferFree
static void *f3_heap_alloc(unsigned int size) { return malloc(size); }
static void  f3_heap_free(void *p) { free(p); }
typedef struct F3HeapTable
{
    void *                 pad0;
    void *                 pad4;
    void *(*alloc)(unsigned int);
    void *                 pad12;
    void  (*free)(void *);
} F3HeapTable;
static F3HeapTable g_heapTable = { 0, 0, f3_heap_alloc, 0, f3_heap_free };

// ---- F3_PAGEHEAP: the page-heap-backed game heap ---------------------------
//  The `c0000374` hunt needs page heap, but the game heap is the CRT heap
//  (malloc / free above), not GetProcessHeap() -- which is why main.cpp's
//  EnablePageHeapIfRequested (HeapSetInformation on the process heap) never
//  took: it enabled page heap on a heap no game allocation ever came from.
//
//  So the opt-in instead creates a dedicated heap, turns page heap on for it
//  (HeapDebuggingInfo, enum value 3 -- heapapi.h is absent from SDK v7.1) and
//  re-points the two table slots at it.  Every guard page then catches the
//  offending write / freed-block read at the moment it happens instead of at
//  the next free that walks the damaged region.
//
//  The free slot stays tolerant: XLip and the file loaders allocate with a
//  plain malloc and hand the block to the installed LHFree, so a block that is
//  not from this heap falls back to the CRT free.
static HANDLE          g_f3PageHeap   = 0;

//  Page heap alone does NOT catch a small-block overrun: it places its guard
//  page after the block's page-rounded size, so writing a few bytes past a
//  48-byte name-map node lands inside the same page and faults on nothing.  So
//  the opt-in also wraps every block in a checked header + trailer:
//
//      raw + 0   F3CHK_MAGIC
//      raw + 4   the requested size
//      raw + 8   (16 bytes of front pad, so LHAllocAligned's 8-byte header in
//                front of its aligned pointer cannot reach the magic)
//      raw + 16  <- the pointer handed out
//      raw + 16 + size    F3CHK_MAGIC   (the trailer)
//
//  The trailer is re-checked on free, so the FIRST free of an over-run block
//  names it -- which is what the bare c0000374 never did.  Blocks that are not
//  ours (a plain malloc from XLip / the file loaders, freed through the same
//  table slot) fail the header test and fall back to HeapFree / free.
#define F3CHK_MAGIC 0x46334348u          // "F3CH" -- the block is live
#define F3CHK_FREED 0x46334652u          // "F3FR" -- already released once

// ---- use-after-free detector: poison + re-check the freed blocks ----------
//  Page heap with PAGE_HEAP_NO_USER_FAST_FAIL keeps freed blocks committed
//  and fills them (0xFD), so a write through a stale pointer lands in the
//  fill instead of faulting -- the one corruption class no in-block check
//  (trailer, header snapshot, HeapValidate) can see.  Every freed block is
//  therefore poisoned with 0xDD and recorded in a ring of recent frees; every
//  1024th allocation re-walks the ring and re-reads the user area of every
//  block that has not been reallocated (magic back to F3CHK_MAGIC) or
//  touched by the page heap's own fill.  A word that is neither the poison
//  nor the fill names the block and the first clobbered offset -- the write
//  through the dangling pointer, at the moment it is noticed.
#define F3_UAF_RING 8192
#define F3CHK_POISON 0xDDDDDDDDu
static char   *g_f3UafRaw[F3_UAF_RING];        // 0 = empty slot
static unsigned g_f3UafSize[F3_UAF_RING];
static void   *g_f3UafSite[F3_UAF_RING];       // the free's caller (code addr)
static unsigned g_f3UafPos    = 0;
static unsigned g_f3AllocSeq  = 0;
static unsigned g_f3UafScans  = 0;
static volatile LONG g_f3UafLock = 0;          // test-and-set spinlock

//  The game heap is used from several threads (GameThread, the Permanent Bank
//  Mounter, the D3D threads), so the ring needs a lock: an unlocked
//  g_f3UafPos++ / slot write tears entries between threads (a {raw, size}
//  pair from two different frees -> the scan re-reads one block with the
//  other's size and reports phantom clobbers -- pass 107's first detector
//  run reported 629 of those).  A plain test-and-set spinlock is enough:
//  the critical sections are a handful of word writes / a bounded scan.
static void f3_uaf_lock(void)
{
    while (InterlockedExchange(&g_f3UafLock, 1) != 0)
        Sleep(0);
}
static void f3_uaf_unlock(void)
{
    InterlockedDecrement(&g_f3UafLock);
}

static void f3_uaf_note_freed(char *raw, unsigned int size, void *site)
{
    unsigned int slot;
    f3_uaf_lock();
    slot = g_f3UafPos % F3_UAF_RING;
    g_f3UafPos++;
    g_f3UafRaw[slot]  = raw;
    g_f3UafSize[slot] = size;
    g_f3UafSite[slot] = site;
    f3_uaf_unlock();
}

//  The magic word (raw+0) is NOT checked any more: after HeapFree the heap's
//  own free-list bookkeeping may legitimately rewrite the block's first word
//  (pass 107: 629 "UAF WRITE (magic)" reports whose values were heap pointers,
//  string fragments and code addresses -- the free-list links, not engine
//  writes).  The user area (raw+16 ..) is what the engine can reach through a
//  dangling pointer, and that is what the scan re-reads.
static void f3_uaf_scan(void)
{
    unsigned int i;
    f3_uaf_lock();
    g_f3UafScans++;
    for (i = 0; i < F3_UAF_RING; ++i)
    {
        char     *raw  = g_f3UafRaw[i];
        unsigned  size = g_f3UafSize[i];
        void     *site = g_f3UafSite[i];
        unsigned  off;
        if (raw == 0)
            continue;
        if (*(DWORD *)raw == F3CHK_MAGIC)
        {
            // reallocated since the free -- the poison is legitimately gone
            g_f3UafRaw[i] = 0;
            continue;
        }
        //  The block's live size word (raw+4, written by f3_heap_alloc_page)
        //  must still match the recorded size.  If it does not, the block was
        //  reallocated at a different size since this free and the entry is
        //  stale: scanning `size` bytes would run past the now-smaller block
        //  into the next block's header / magic -- the 46334348 "clobbers" of
        //  the first pass-108 runs.  Drop it instead of reporting a phantom.
        if (*(DWORD *)(raw + 4) != size)
        {
            g_f3UafRaw[i] = 0;
            continue;
        }
        for (off = 0; off + 4u <= size; off += 4u)
        {
            DWORD w = *(DWORD *)(raw + 16u + off);
            if (w != F3CHK_POISON && w != 0xFDFDFDFDu)
            {
                //  Rich report (pass 108): the magic word, the clobbering word
                //  and the next three user words, plus whether the trailer is
                //  still intact -- enough to tell a real dangling-pointer write
                //  from heap free-list bookkeeping or a coalesced/stale block.
                char m[352];
                wsprintfA(m,
                    "[Fable3] UAF WRITE: block %p size=%u first clobber +%u: %08X "
                    "magic=%08X trailer=%08X site=%p words=%08X %08X %08X %08X\n",
                    (void *)(raw + 16u), size, off, (unsigned int)w,
                    (unsigned int)*(DWORD *)raw,
                    (unsigned int)*(DWORD *)(raw + 16u + size),
                    site,
                    (off + 4u  <= size) ? *(DWORD *)(raw + 16u + off + 4u)  : 0,
                    (off + 8u  <= size) ? *(DWORD *)(raw + 16u + off + 8u)  : 0,
                    (off + 12u <= size) ? *(DWORD *)(raw + 16u + off + 12u) : 0,
                    (off + 16u <= size) ? *(DWORD *)(raw + 16u + off + 16u) : 0);
                OutputDebugStringA(m);
                g_f3UafRaw[i] = 0;    // report once per free
                break;
            }
        }
    }
    f3_uaf_unlock();
}

static void *f3_heap_alloc_page(unsigned int size)
{
    char *raw = (char *)HeapAlloc(g_f3PageHeap, 0, (SIZE_T)(size + 24u));
    if (raw == 0)
        return 0;
    if ((++g_f3AllocSeq & 0x3FFu) == 0)
        f3_uaf_scan();
    *(DWORD *)(raw + 0) = F3CHK_MAGIC;
    *(DWORD *)(raw + 4) = size;
    // Snapshot the heap's own 8-byte entry header that sits immediately in
    // front of the block: RtlValidateHeap rejects a block whose entry header is
    // damaged even when every word inside the block is intact, and the entry
    // header is the one thing the in-block checks never look at.
    *(DWORD *)(raw + 8)  = *(DWORD *)(raw - 8);
    *(DWORD *)(raw + 12) = *(DWORD *)(raw - 4);
    *(DWORD *)(raw + 16u + size) = F3CHK_MAGIC;
    return raw + 16u;
}
static void f3_report(const char *fmt, void *a, void *b, DWORD c)
{
    char msg[192];
    wsprintfA(msg, fmt, a, b, (unsigned int)c);
    OutputDebugStringA(msg);
}

static unsigned g_f3FreeCount = 0;

static void f3_heap_free_page(void *q)
{
    char  *raw;
    DWORD  size, hdr;
    if (q == 0) return;
    // every 8192nd free, walk the WHOLE heap once: that brackets the damage to
    // a window of frees even when it sits in a free list rather than in a block
    if ((++g_f3FreeCount & 0x1FFFu) == 0 && !HeapValidate(g_f3PageHeap, 0, NULL))
        OutputDebugStringA("[Fable3] HEAPVALIDATE-FULL-FAIL (whole heap)\n");
    raw = (char *)q - 16u;
    hdr = *(DWORD *)(raw + 0);

    if (hdr == F3CHK_FREED)
    {
        // released twice -- the classic c0000374 producer
        f3_report("[Fable3] DOUBLE FREE: %p\n", q, 0, 0);
        HeapFree(g_f3PageHeap, 0, raw);
        return;
    }
    if (hdr != F3CHK_MAGIC)
    {
        if (HeapValidate(g_f3PageHeap, 0, (LPCVOID)raw))
        {
            // Still a block of this heap, so the header magic itself was
            // written over -- the neighbour in front over-ran into it.  Name it
            // instead of freeing it silently.
            f3_report("[Fable3] HEADER CLOBBERED: block %p raw %p hdr=%08X\n",
                      q, (void *)raw, (DWORD)hdr);
            HeapFree(g_f3PageHeap, 0, raw);
            return;
        }
        if (!HeapFree(g_f3PageHeap, 0, q))
        {
            // not one of ours and not a block of this heap: a foreign (plain
            // malloc) pointer.
            f3_report("[Fable3] BAD HEADER: %p hdr=%08X\n", q, 0, hdr);
            free(q);
        }
        return;
    }
    size = *(DWORD *)(raw + 4);
    if (*(DWORD *)(raw + 16u + size) != F3CHK_MAGIC)
        f3_report("[Fable3] OVERRUN: block %p trailer=%08X size=%u\n",
                  q, (void *)(DWORD)*(DWORD *)(raw + 16u + size), size);
    if (*(DWORD *)(raw - 8) != *(DWORD *)(raw + 8) ||
        *(DWORD *)(raw - 4) != *(DWORD *)(raw + 12))
    {
        char hmsg[192];
        wsprintfA(hmsg,
            "[Fable3] ENTRY HEADER CHANGED: block %p size=%u  was %08X %08X now %08X %08X\n",
            q, (unsigned int)size,
            *(DWORD *)(raw + 8), *(DWORD *)(raw + 12),
            *(DWORD *)(raw - 8), *(DWORD *)(raw - 4));
        OutputDebugStringA(hmsg);
    }
    // HeapValidate on the single block is cheap and names the block whose
    // header / neighbour metadata the heap considers invalid -- the bare
    // c0000374 only ever named the free that happened to notice.
    // NB: it takes the HeapAlloc-returned block base (`raw`), NOT the wrapped
    // user pointer -- passing `q` (raw + 16) fails for every block.
    if (!HeapValidate(g_f3PageHeap, 0, (LPCVOID)raw))
    {
        char vmsg[160];
        wsprintfA(vmsg, "[Fable3] HEAPVALIDATE-FAIL: block %p raw %p size=%u\n",
                  q, (void *)raw, (unsigned int)size);
        OutputDebugStringA(vmsg);
    }
    // poison the user area and record the block: the UAF scan re-reads it
    // later and names any write that lands through a dangling pointer.  If
    // the page heap's own free-fill (0xFD) lands on top of the poison that
    // is fine -- the scan accepts either pattern as "untouched".
    if (size != 0)
        memset(raw + 16u, 0xDD, size);
    //  LHFree / LHFreeCore are 11-byte `jmp [heaptable+10h]` tail thunks, so
    //  this function's return address ([ebp+4]; the frame is present -- cdb
    //  unwinds these frames) is the code that CALLED LHFree -- the owner that
    //  released the block and the prime suspect for still holding a pointer to
    //  it (the dangling writer the scan later catches).  VS2008 has no
    //  _ReturnAddress intrinsic, so read the frame directly.
    {
        void *site;
        __asm mov eax, [ebp+4]
        __asm mov site, eax
        f3_uaf_note_freed(raw, size, site);
    }
    *(DWORD *)(raw + 0) = F3CHK_FREED;    // mark, so a second free is named
    HeapFree(g_f3PageHeap, 0, raw);
}

void F3GameHeapUsePageHeap(void)
{
    if (g_f3PageHeap != 0)
        return;
    HANDLE h = HeapCreate(0, 0x100000u, 0);
    if (h == 0)
        return;
    typedef struct { ULONG_PTR Flags; SIZE_T CommitThreshold; } F3HeapDebuggingInfo;
    F3HeapDebuggingInfo info;
    // Flags = 1 = PAGE_HEAP_NO_USER_FAST_FAIL.  This is the ONLY value this
    // heap accepts: Flags = 0 ("let the guard-page AV break") is refused with
    // ERROR_INVALID_PARAMETER on both GetProcessHeap() and a fresh HeapCreate()
    // heap (measured with a standalone VS2008 probe).  Freed blocks therefore
    // stay committed and get the 0xFD fill instead of faulting, while the
    // guard page *after* a live block still catches the overflow write.
    info.Flags          = 1;
    info.CommitThreshold = 0;
    BOOL ok = HeapSetInformation(h, (HEAP_INFORMATION_CLASS)3,   // HeapDebuggingInfo
                                 &info, sizeof(info));
    if (!ok)
    {
        OutputDebugStringA("[Fable3] game-heap HeapSetInformation(page) failed\n");
        HeapDestroy(h);
        return;
    }
    g_f3PageHeap = h;
    g_heapTable.alloc = f3_heap_alloc_page;
    g_heapTable.free  = f3_heap_free_page;
    {
        char msg[128];
        wsprintfA(msg, "[Fable3] game heap -> page heap %p\n", (void *)h);
        OutputDebugStringA(msg);
    }
}

// ---- globals referenced by the allocator ----------------------------------
static BYTE  g_byte_2075B30  = 0;  // 0x2075B30: heap info initialized
static DWORD g_dword_1DADD10 = 0;  // 0x1DADD10: verbose / OOM-report flag

// 0x2075C48: global live-slot counter (the IDA name is "Addend"). Bumped by
// InitSharedSlot and the worker ctor, dropped by ReleaseSharedSlot and the
// worker dtor body. (Was worker.cpp; moved here with its slot ctor/dtor.)
DWORD g_Addend = 0;

// 0x2075C4C: the live-slot counter for the WIDE (WCHAR) shared-slot family --
// a second, separate counter from g_Addend. Bumped by the wide slot ctor
// (sub_19FF580) / wide setters, dropped by ReleaseSharedSlotWide (0x19FFA70).
DWORD g_WideSlotCount = 0;

// 0x1E2EEF4: the current XLO device object (a vtable-backed pointer). Single
// engine-wide global shared by worker.cpp (device create/destroy),
// gamemain.cpp (the per-frame render loop) and xlo_device.cpp (the XLO
// on-create / on-reset callbacks).
void *g_dword_1E2EEF4 = 0;

// 0x1E2ED80: the 56-byte (14 DWORD) XLO device-caps block (the D3DPRESENT_
// PARAMETERS) handed to XLiveOnCreateDevice / XLiveOnResetDevice.
DWORD g_dword_1E2ED80[14];

// 0x1DBD048: the engine "ApplicationName" shared slot (F3SharedBuffer*).
// Single engine-wide global shared by luavm.cpp (SetApplicationName /
// GetApplicationName, the Lua builtins that write it) and gamemain.cpp (the
// frontend window-title path that reads it to build the worker window class
// name). (Was a duplicated per-TU static in luavm.cpp plus a zeroed int[8]
// placeholder in gamemain.cpp, so a name set by Lua never reached the
// window-title code and the worker window class name came out empty.)
F3SharedBuffer *g_slot_1DBD048 = 0;

// ============================================================
//  OutOfMemory  (0x01A034F0 - 0x01A0356C)  -- report an out-of-memory condition
//  [NOT byte-identical] placement-dependent (relative calls to swprintf_s, OutputDebugStringW, DebugBreak).
//
//  void OutOfMemory(const wchar_t *context, unsigned int size)
//
//  Locks a private critical section, calls the optional pre-callback
//  (dword_2075B20), formats and writes to the debugger:
//      "Out Of Memory allocating <size> in <context>\n"
//  then calls the optional post-callback (dword_2075B2C) with (0, 0) and breaks.
//
//  Only runs when an allocation fails AND the verbose flag (0x1DADD10) is set.
// ============================================================
static CRITICAL_SECTION g_OomCs;
struct OomCsInit
{
    OomCsInit()  { InitializeCriticalSection(&g_OomCs); }
    ~OomCsInit() { DeleteCriticalSection(&g_OomCs); }
};
static OomCsInit g_OomCsInit;

static void (*g_dword_2075B20)(void)          = 0;   // 0x2075B20: optional pre-callback
static void (*g_dword_2075B2C)(void *, void *) = 0;   // 0x2075B2C: optional post-callback

static void OutOfMemory(const wchar_t *context, unsigned int size)
{
    WCHAR buf[512];

    EnterCriticalSection(&g_OomCs);
    if (g_dword_2075B20 != 0)
        g_dword_2075B20();
    swprintf_s(buf, 0x1FF, L"Out Of Memory allocating %u in %s\n", size, context);
    OutputDebugStringW(buf);
    if (g_dword_2075B2C != 0)
        g_dword_2075B2C(0, 0);
    DebugBreak();
    LeaveCriticalSection(&g_OomCs);
}

// ============================================================
//  LHAlloc  (0x1A035C0 - 0x1A03627)  -- game heap allocator
//  [NOT byte-identical] placement-dependent (relative call to OutOfMemory).
// ============================================================
void *LHAlloc(unsigned int size)
{
    if (g_byte_2075B30 == 0)
    {
        DWORD compat = 2;
        HANDLE hHeap = GetProcessHeap();
        HeapSetInformation(hHeap, (HEAP_INFORMATION_CLASS)HeapCompatibilityInformation, &compat, 4);
        g_byte_2075B30 = 1;
    }

    void *p = g_heapTable.alloc(size);
    if (p == 0 && (g_dword_1DADD10 & 1))
        OutOfMemory(L"LHBaseMemory::Alloc", size);
    return p;
}

// ============================================================
//  LHAllocAligned  (0x1A03630 - 0x1A0365E)  -- the aligned allocator built
//  on the game heap (the heap's _aligned_malloc)
//  [NOT byte-identical] placement-dependent (relative call to LHAlloc).
//
//  void *LHAllocAligned(unsigned int size, unsigned int align)
//
//  The aligned counterpart of LHAlloc: allocate (size + align + 8) bytes
//  from the game heap, round the raw block up to the next multiple of
//  `align` (power of two), and write the 8-byte header just before the
//  aligned result: [result-8] = result - raw (the front offset into the raw
//  block -- the counterpart free, LHFreeAligned, recovers the raw pointer via
//  it and frees it through the heap table's free slot) and [result-4] =
//  align. Returns the aligned pointer. This is the allocator Havok's global
//  memory interface is wired to: RunFrontEnd (0x61D40E) installs the
//  5-byte jmp thunk JmpLHAllocAligned (0x619990, below) into off_1D8C850
//  (the aligned-allocate slot; the free slot off_1D8C854 gets the sibling
//  thunk JmpLHFreeAligned -> LHFreeAligned), and the Havok hkFreeListMemoryServer /
//  hkDefaultFreeListMemoryServer objects call through that slot pair
//  (e.g. sub_186E690: off_1D8C850(16, 16)).
//
//  Original body (46 bytes, 8B 44 24 04 ... 5E C3):
//      mov eax, [esp+4]          ; eax = size
//      push esi; mov esi, [esp+4+arg_4]   ; esi = align
//      lea ecx, [eax+esi+8]; push ecx; call LHAlloc
//      mov ecx, eax; mov edx, esi; neg edx
//      lea eax, [ecx+esi+7]; and eax, edx ; align the raw block up
//      mov edx, eax; add esp, 4; sub edx, ecx ; edx = aligned - raw
//      mov [eax-4], esi; mov [eax-8], edx
//      pop esi; retn
// ============================================================
void *LHAllocAligned(unsigned int size, unsigned int align)
{
    char *raw = (char *)LHAlloc(size + align + 8);
    char *p   = (char *)((unsigned int)(raw + align + 7) & (0u - align));
    *(unsigned int *)(p - 4) = align;
    *(unsigned int *)(p - 8) = (unsigned int)(p - raw);
    return p;
}

// ============================================================
//  JmpLHAllocAligned  (0x619990 - 0x619995)  -- 5-byte `jmp LHAllocAligned`
//  thunk, stored in Havok's global aligned-allocate slot (off_1D8C850)
//  [NOT byte-identical] placement-dependent: the near `jmp LHAllocAligned` is
//  rebased to this build's LHAllocAligned (the original displacement
//  0x013E9C9B targets 0x1A03630).
//
//  A raw tail jump with no arg handling of its own: (size, align) are
//  cdecl stack args and pass straight through to LHAllocAligned. RunFrontEnd
//  stores this thunk's address (not the implementation's) in the slot, so
//  the thunk is its own function in the original (a sibling of JmpLHFree,
//  0x615870, in the 0x619xxx engine-thunk cluster).
// ============================================================
__declspec(naked) void *JmpLHAllocAligned(unsigned int, unsigned int)
{
    __asm { jmp LHAllocAligned }
}

// ============================================================
//  LHFreeAligned  (0x1A034D0 - 0x1A034ED)  -- the free counterpart of
//  LHAllocAligned (the heap's _aligned_free)
//  [NOT byte-identical] placement-independent, but refs the heap-table
//  pointer global (0x02075B24) at the original high VA not present in this
//  build.
//
//  void LHFreeAligned(void *obj)
//
//  The counterpart free of LHAllocAligned (0x1A03630): recover the raw
//  block pointer via the 8-byte front header the allocator wrote
//  ([result-8] = the front offset into the raw block) and free the raw
//  block through the heap table's free slot. Null is a no-op. This is the
//  free Havok's global memory interface calls through the JmpLHFreeAligned
//  thunk (0x6199A0, RunFrontEnd stores it in off_1D8C854, the paired slot
//  next to JmpLHAllocAligned's off_1D8C850). cdecl (the pointer on the
//  stack).
//
//  Original body (29 bytes, 8B 44 24 04 ... FFE0 C3):
//      mov eax, [esp+arg_0]    ; eax = obj (the aligned pointer)
//      test eax, eax
//      jz short L_ret          ; null is a no-op
//      mov edx, dword_2075B24  ; edx = heap table
//      mov ecx, eax
//      sub ecx, [eax-8]        ; ecx = raw block (aligned - front offset)
//      mov eax, [edx+10h]      ; eax = the table's free slot
//      mov [esp+arg_0], ecx    ; free the raw block, not the aligned one
//      jmp eax                 ; tail-call the free (this + stack arg = raw)
//  L_ret:
//      retn
// ============================================================
void LHFreeAligned(void *obj)
{
    if (obj != 0)
    {
        char *raw = (char *)obj - *(unsigned int *)((char *)obj - 8);
        LHFree(raw);
    }
}

// ============================================================
//  JmpLHFreeAligned  (0x6199A0 - 0x6199A5)  -- 5-byte `jmp LHFreeAligned`
//  thunk, stored in Havok's global aligned-free slot (off_1D8C854)
//  [NOT byte-identical] placement-dependent: the near `jmp LHFreeAligned` is
//  rebased to this build's LHFreeAligned (the original displacement
//  0x013E9B2B targets 0x1A034D0).
//
//  A raw tail jump with no arg handling of its own: the aligned pointer is
//  a cdecl stack arg and passes straight through to LHFreeAligned.
//  RunFrontEnd stores this thunk's address (not the implementation's) in the
//  slot, so the thunk is its own function in the original (the sibling of
//  JmpLHAllocAligned, 0x619990, in the 0x619xxx engine-thunk cluster).
// ============================================================
__declspec(naked) void JmpLHFreeAligned(void *obj)
{
    __asm { jmp LHFreeAligned }
}

// ============================================================
//  RoundUpToMultiple  (0x401000 - 0x401011)  -- round a value up to the next
//  multiple of a power-of-two multiple
//  [BYTE-IDENTICAL] placement-independent -- no E8 / E9 / 0F 8x long
//  conditional, no high-VA globals or IAT refs; emits the original 17
//  bytes exactly:
//      mov ecx, [esp+8]     ; ecx = multiple (a2)
//      mov eax, [esp+4]     ; eax = value (a1)
//      lea eax, [eax+ecx-1] ; eax = value + multiple - 1
//      neg ecx             ; ecx = -multiple
//      and eax, ecx        ; eax = (value + multiple - 1) & -multiple
//      retn
//
//  cdecl (value, multiple on the stack, result in EAX). The .text helper is
//  not called anywhere in this build (no direct call sites in the database).
// ============================================================
__declspec(naked) int RoundUpToMultiple(int value, int multiple)
{
    __asm {
        mov    ecx, [esp+8]
        mov    eax, [esp+4]
        lea    eax, [eax+ecx-1]
        neg    ecx
        and    eax, ecx
        retn
    }
}

// ============================================================
//  SetObjectFields3  (0x4010A0 - 0x4010B9)  -- the 3-word thiscall writer
//  [BYTE-IDENTICAL] no E8 / E9 / 0F 8x long conditional, no high-VA globals
//  or IAT refs -- emits the original 25 bytes exactly:
//      mov edx, [esp+8]     ; edx = arg_1 (second stack arg)
//      mov eax, ecx         ; eax = this (ECX)
//      mov ecx, [esp+4]     ; ecx = arg_0 (first stack arg)
//      mov [eax], ecx       ; *this = a2
//      mov ecx, [esp+0Ch]   ; ecx = arg_2 (third stack arg)
//      mov [eax+4], edx     ; *(this + 1) = a3
//      mov [eax+8], ecx     ; *(this + 2) = a4
//      retn 0Ch
//
//  thiscall: obj in ECX, three stack args (a2/a3/a4), callee-cleanup retn
//  0Ch, result in EAX (the object pointer). The .text sibling 0x4010E0 (SetExceptionVftable) is the
//  vftable-only writer in the same engine-.text cluster (the 2-word
//  vftable+field writer 0x4010C0 is InitExceptionObject below); this one
//  takes three stack args and writes all three words (+0/+4/+8). No direct
//  call sites in the database.
// ============================================================
__declspec(naked) void *SetObjectFields3(void *obj)
{
    __asm {
        mov    edx, [esp+8]
        mov    eax, ecx
        mov    ecx, [esp+4]
        mov    dword ptr [eax], ecx
        mov    ecx, [esp+0Ch]
        mov    dword ptr [eax+4], edx
        mov    dword ptr [eax+8], ecx
        retn    0Ch
    }
}

// ============================================================
//  InitExceptionObject  (0x4010C0 - 0x4010D2)  -- the 2-word vftable+field writer
//  [NOT byte-identical] placement-independent, but refs the high-VA
//  stdext::exception vftable (0x1AE58A8) not present in this build -- the body
//  is the original's exact instruction sequence minus the vftable immediate:
//      mov eax, ecx         ; eax = this (ECX)
//      mov ecx, [esp+4]     ; ecx = the message (a2)
//      mov [eax], imm32     ; *this = &stdext::exception::`vftable'
//      mov [eax+4], ecx     ; *(this + 1) = the message (a2)
//      retn 8               ; callee-cleanup; two stack args (a2/a3) -- a3 is
//                          ; ignored; result in EAX (the object pointer)
//
//  thiscall (obj in ECX, two stack args a2/a3, callee-cleanup retn 8, result in
//  EAX (the object pointer) -- the 8-byte {vftable, message} exception record;
//  the +4 field is what the sibling what() method (0x4010F0) returns). The .text
//  sibling 0x4010E0 (SetExceptionVftable) is in the same engine-.text cluster;
//  this one additionally stores the message. No direct call sites in this build
//  (the sole reference in the original is the absolute address stored in
//  .rdata, which is not modeled).
// ============================================================
static void *g_ExceptionVftable[4] = { 0 };   // 0x1AE58A8: &stdext::exception::`vftable' (placeholder)

void *InitExceptionObject(void *obj, const char *msg)
{
    ((void **)obj)[0] = (void *)g_ExceptionVftable;
    ((void **)obj)[1] = (void *)msg;
    return obj;
}

// ============================================================
//  SetExceptionVftable  (0x4010E0 - 0x4010E7)  -- the vftable-only writer
//  [NOT byte-identical] placement-independent, but refs the high-VA
//  stdext::exception vftable (0x1AE58A8) not present in this build -- the body
//  is the original's exact instruction sequence minus the vftable immediate:
//      mov dword ptr [ecx], imm32     ; *this = &stdext::exception::`vftable'
//      retn                           ; callee-cleanup not needed (no stack args)
//
//  thiscall (obj in ECX, no stack args, void result): install the
//  stdext::exception vftable on an object. The .text sibling 0x4010C0
//  (InitExceptionObject) additionally stores the message; this one writes
//  only the vptr. No direct call sites in this build (the sole reference in
//  the original is the absolute address stored in .rdata, which is not
//  modeled).
// ============================================================
void SetExceptionVftable(void *obj)
{
    ((void **)obj)[0] = (void *)g_ExceptionVftable;
}

// 0x01DDCFC8: the engine-wide exception-hook callback (the original's
// dword_1DDCFC8 global). 0 here -- the callback is never armed.
static void (*g_dword_1DDCFC8)(const void *) = 0;

// ============================================================
//  ThrowException  (0x401100 - 0x401131)  -- the general exception-throw thunk
//  [NOT byte-identical] placement-dependent (the E8 calls to the dword_1DDCFC8
//  hook / the vftable slot-+8 dispatch / std::_Throw, and refs the high-VA
//  exception-hook global dword_1DDCFC8 at 0x01DDCFC8).
//
//  void __thiscall __noreturn ThrowException(struct exception *this)
//
//  The engine's general exception-throw thunk (33 bytes, thiscall + noreturn):
//    1. invokes the non-NULL callback at the high-VA global dword_1DDCFC8
//       (0x01DDCFC8) with the exception record (this) as the first arg;
//    2. dispatches the vftable slot +8 (the empty destructor stub 0x401130)
//       with this as the thiscall argument;
//    3. pushes `this` and calls std::_Throw, which calls what() (vftable slot
//       +4), logs "exception: <msg>" via std::_Debug_message and _abort()s.
//  Emulated with a plain C++ throw of the what() message -- matching the other
//  throw helpers in this module; the indirect vftable dispatches and the
//  _Debug_message/_abort tail are not modeled. No callers in this build (the
//  13 call sites are in the engine .text cluster, outstanding).
// ============================================================
__declspec(noreturn) void ThrowException(void *obj)
{
    if (g_dword_1DDCFC8 != 0)
        g_dword_1DDCFC8(obj);
    const char *msg = (const char *)((const char **)obj)[1];
    throw std::exception(msg ? msg : "unknown exception");
}

// ============================================================
//  ExceptionDeletingDtor  (0x401140 - 0x401164)  -- the stdext::exception
//  deleting-destructor writer (the exception vftable slot 0) -- set the
//  stdext::exception vftable on an object, free the object if the free-
//  flag bit is set, and return it.
//  [NOT byte-identical] placement-independent, but refs the high-VA
//  stdext::exception vftable (0x1AE58A8) not present in this build -- the
//  body is the original's exact instruction sequence minus the vftable
//  immediate and the heap-table dispatch:
//      test    [esp+arg_0], 1  ; arg_0 = the free flag
//      push    esi
//      mov     esi, ecx          ; esi = this (ECX)
//      mov     dword ptr [esi], imm32  ; *this = &stdext::exception::`vftable'
//      jz      loc_40115E        ; flag clear -> skip the free
//      mov     eax, dword_2075B24
//      mov     ecx, [eax+10h]     ; the heap table's free slot
//      push    esi
//      call    ecx                ; free(this)
//      add     esp, 4
//      mov     eax, esi
//      pop     esi
//      retn    4                  ; callee-cleanup: one stack arg
//
//  thiscall (obj in ECX, one stack arg -- the free flag; callee-cleanup
//  retn 4; result in EAX (the object pointer). The sibling cluster
//  InitExceptionObject / SetExceptionVftable / ThrowException is in the same
//  engine-.text cluster. The
//  free dispatch is the original's `[dword_2075B24+16]` free slot --
//  LHFreeCore (the thiscall-idiom free thunk) here. The original's sole
//  reference is the vftable slot 0 of the stdext::exception vftable
//  (0x1AE58A8), not modeled in this build -- no direct call sites.
// ============================================================
void *ExceptionDeletingDtor(void *obj, int freeIt)
{
    ((void **)obj)[0] = (void *)g_ExceptionVftable;
    if (freeIt & 1)
        LHFreeCore(obj);   // the original's [dword_2075B24+16] indirect free
    return obj;
}

// ============================================================
//  InitBadAllocObject  (0x401170 - 0x401182)  -- the stdext::bad_alloc
//  2-word vftable+field writer (the bad_alloc sibling of InitExceptionObject)
//  [NOT byte-identical] placement-independent, but refs the high-VA
//  stdext::bad_alloc vftable (0xC201AEB8) not present in this build -- the
//  body is the original's exact instruction sequence minus the vftable
//  immediate:
//      mov eax, ecx                ; eax = this (ECX)
//      mov ecx, [esp+4]            ; ecx = the message (a2)
//      mov [eax+4], ecx            ; *(this + 1) = the message (a2)
//      mov [eax], imm32            ; *this = &stdext::bad_alloc::`vftable'
//      retn 4                      ; callee-cleanup; one stack arg -- a3 is
//                                  ; not passed (a single stack arg)
//
//  thiscall (obj in ECX, one stack arg -- the message string; callee-cleanup
//  retn 4, result in EAX (the object pointer). The 8-byte {vftable,
//  message} bad_alloc record; the +4 field is what the sibling what() method
//  returns. The engine-.text sibling 0x4010C0 (InitExceptionObject) is the
//  exception counterpart in the same cluster. No direct call sites in this
//  build (the sole reference in the original is the absolute address stored
//  in .rdata, which is not modeled).
// ============================================================
static void *g_BadAllocVftable[4] = { 0 };   // 0xC201AEB8: &stdext::bad_alloc::`vftable' (placeholder)

void *InitBadAllocObject(void *obj, const char *msg)
{
    ((void **)obj)[0] = (void *)g_BadAllocVftable;
    ((void **)obj)[1] = (void *)msg;
    return obj;
}

// ============================================================
//  BadAllocThrow  (0x4011A0 - 0x4011A6)  -- the stdext::bad_alloc throw
//  thunk (the bad_alloc counterpart of ExceptionDeletingDtor /
//  InitBadAllocObject in the same engine-.text cluster, and the
//  bad_alloc-specific sibling of ThrowException (0x401100))
//  [NOT byte-identical] placement-dependent (the E8 call to std::_Throw
//  (0x1519612), which is not modeled).
//
//  void __thiscall __noreturn BadAllocThrow(struct exception *this)
//
//  6-byte thiscall noreturn thunk: push the exception record (this) onto the
//  stack and call std::_Throw, which calls what() (vftable slot +4), logs
//  "exception: <msg>" via std::_Debug_message and _abort()s. Emulated with a
//  plain C++ throw of the what() message -- the same emulation the sibling
//  throw helpers in this module use; the indirect _Throw tail is not modeled.
//  No direct call sites in this build (the sole reference in the original is
//  the .rdata exception-type table slot for bad_alloc, which is not modeled).
// ============================================================
__declspec(noreturn) void BadAllocThrow(void *obj)
{
    const char *msg = (const char *)((const char **)obj)[1];
    throw std::exception(msg ? msg : "unknown exception");
}

// ===============================================================
//  BadAllocDeletingDtor  (0x4011B0 - 0x4011D4)  -- the stdext::bad_alloc
//  deleting-destructor writer (the bad_alloc counterpart of
//  ExceptionDeletingDtor / 0x401140, byte-identical body)
//  [NOT byte-identical] placement-independent, but refs the high-VA
//  stdext::exception vftable (0x1AE58A8) not present in this build -- the
//  body is the original's exact instruction sequence minus the vftable
//  immediate and the heap-table dispatch:
//      test    [esp+arg_0], 1  ; arg_0 = the free flag
//      push    esi
//      mov     esi, ecx          ; esi = this (ECX)
//      mov     dword ptr [esi], imm32  ; *this = &stdext::exception::`vftable'
//      jz      loc_4011CE        ; flag clear -> skip the free
//      mov     eax, dword_2075B24
//      mov     ecx, [eax+10h]     ; the heap table's free slot
//      push    esi
//      call    ecx                ; free(this)
//      add     esp, 4
//      mov     eax, esi
//      pop     esi
//      retn    4                  ; callee-cleanup: one stack arg
//
//  thiscall (obj in ECX, one stack arg -- the free flag; callee-cleanup
//  retn 4; result in EAX (the object pointer)). The original's only
//  reference is the slot 0 of the stdext::bad_alloc vftable (0x1AE58B8) --
//  not modeled in this build -- and the slot 4 of the stdext::exception
//  vftable (0x1AE58A8), which is not modeled either. Byte-identical body
//  to ExceptionDeletingDtor (0x401140): both install the stdext::exception
//  vftable on the object and free it via the heap table's free slot when
//  the flag bit is set. The free dispatch is the original's
//  `[dword_2075B24+16]` free slot -- LHFreeCore here, as for the sibling.
// ============================================================
void *BadAllocDeletingDtor(void *obj, int freeIt)
{
    ((void **)obj)[0] = (void *)g_ExceptionVftable;
    if (freeIt & 1)
        LHFreeCore(obj);   // the original's [dword_2075B24+16] indirect free
    return obj;
}

// ============================================================
//  CopyByteAndReturnSrc  (0x4011F0 - 0x4011FD)  -- the byte-copy helper
//  [BYTE-IDENTICAL] no E8 / E9 / 0F 8x long conditional, no high-VA globals
//  or IAT refs -- the body is the original's exact instruction sequence:
//      mov eax, [esp+8]     ; eax = src (a2, the second stack arg)
//      mov cl, [eax]        ; cl = *src
//      mov edx, [esp+4]     ; edx = dest (a1, the first stack arg)
//      mov [edx], cl        ; *dest = *src
//      retn                ; result in EAX = src
//
//  cdecl (dest in arg_0, src in arg_4, result in EAX = the src pointer):
//  copies the byte at src into dest and returns src. The sole caller in the
//  original is sub_17B96E0 (the setlen helper in XLip.cpp); no direct call
//  sites in this build.
// ============================================================
__declspec(naked) BYTE *CopyByteAndReturnSrc(BYTE *dest, BYTE *src)
{
    __asm {
        mov    eax, [esp+8]
        mov    cl, [eax]
        mov    edx, [esp+4]
        mov    [edx], cl
        retn
    }
}

// ============================================================
//  StrLen  (0x401200 - 0x401211)  -- the string-length helper
//  [BYTE-IDENTICAL] no E8 / E9 / 0F 8x long conditional, no high-VA globals
//  or IAT refs -- emits the original 17 bytes exactly:
//      mov eax, [esp+4]     ; eax = arg_0 (the string)
//      lea edx, [eax+1]     ; edx = arg_0 + 1
//      mov cl, [eax]        ; cl = current char
//      inc eax              ; eax = next
//      test cl, cl          ; loop while the char is non-zero
//      jnz short loop
//      sub eax, edx         ; eax = (null position) - (arg+1) == length
//      retn
//
//  cdecl (arg_0 on the stack, result in EAX): return the string length
//  (the null-terminator position minus (arg_0 + 1)). No callers in this build
//  (the original callers are std::basic_string::compare (0x17B3D9B),
//  sub_17B9240 and std::basic_string::append (0x17C11BB) in the engine .text
//  cluster, outstanding).
// ============================================================
__declspec(naked) int StrLen(const char *s)
{
    __asm {
        mov    eax, [esp+4]
        lea    edx, [eax+1]
    f3_strlen_loop:
        mov    cl, [eax]
        inc    eax
        test   cl, cl
        jnz    f3_strlen_loop
        sub    eax, edx
        retn
    }
}


// ============================================================
//  ReturnThis  (0x401290 - 0x401293)  -- the identity thiscall thunk
//  [BYTE-IDENTICAL] no E8 / E9 / 0F 8x long conditional, no high-VA globals
//  or IAT refs -- emits the original 3 bytes exactly:
//      mov eax, ecx         ; eax = this (ECX)
//      retn
//
//  thiscall (obj in ECX, no stack args, result in EAX = the object pointer):
//  pass the object pointer straight through. The 0x401xxx engine-.text
//  cluster sibling of the RoundUpToMultiple / SetObjectFields3 / StrLen
//  helpers in the same .text cluster. The original has 12 direct call
//  sites (all in the engine .text cluster, 0x17B7690 .. 0x17D00C0, each a
//  thiscall check that ignores the result); no direct call sites in this
//  build.
// ============================================================
__declspec(naked) void *ReturnThis(void *obj)
{
    __asm {
        mov    eax, ecx
        retn
    }
}


// ============================================================
//  CopyDwordAndReturnSrc  (0x4012C0 - 0x4012CB)  -- the dword-copy helper
//  [BYTE-IDENTICAL] no E8 / E9 / 0F 8x long conditional, no high-VA globals
//  or IAT refs -- the body is the original's exact instruction sequence:
//      mov eax, [esp+4]     ; eax = a2 (the source pointer)
//      mov edx, [eax]       ; edx = *a2
//      mov [ecx], edx       ; *this = *a2
//      retn 4               ; callee-cleanup; result in EAX = a2
//
//  thiscall + retn 4 hybrid (obj in ECX, one stack arg a2, callee-cleanup
//  retn 4, result in EAX = the source pointer): copy the dword at src into
//  dest and return src. The 0x401xxx engine-.text cluster sibling of the
//  RoundUpToMultiple / SetObjectFields3 / StrLen / ReturnThis helpers. The
//  original has 12 direct call sites (all in the engine .text cluster,
//  0x17B741E .. 0x17CBDAB, each a thiscall-style copy that returns the
//  source pointer; the callers then reload [ebp+var_4] and return it); no
//  direct call sites in this build.
// ============================================================
__declspec(naked) void *CopyDwordAndReturnSrc(void *obj, void *src)
{
    __asm {
        mov    eax, [esp+4]
        mov    edx, [eax]
        mov    dword ptr [ecx], edx
        retn    4
    }
}


// ============================================================
//  DwordEqual  (0x4012D0 - 0x4012E2)  -- the dword-equality helper
//  [BYTE-IDENTICAL] no E8 / E9 / 0F 8x long conditional, no high-VA globals
//  or IAT refs -- the body is the original's exact instruction sequence:
//      mov eax, [ecx]         ; eax = *obj (this in ECX)
//      mov edx, [esp+4]       ; edx = a2 (the second pointer)
//      xor ecx, ecx
//      cmp eax, [edx]         ; compare *obj with *a2
//      setz cl
//      mov al, cl
//      retn 4               ; callee-cleanup retn 4
//
//  thiscall + retn 4 hybrid (obj in ECX, one stack arg a2, callee-cleanup
//  retn 4, result in EAX = the bool): return (*obj == *a2). The 0x401xxx
//  engine-.text cluster sibling of ReturnThis / CopyDwordAndReturnSrc. The
//  original has 19 direct call sites (all in the engine .text cluster,
//  0x17B5A8D .. 0x17CE86D), each a thiscall-style first-word equality check
//  gated by a sibling *this != 0 guard; no direct call sites in this build.
// ============================================================
__declspec(naked) bool DwordEqual(void *obj, void *a2)
{
    __asm {
        mov     eax, [ecx]
        mov     edx, [esp+4]
        xor     ecx, ecx
        cmp     eax, [edx]
        setz    cl
        mov     al, cl
        retn    4
    }
}

// ============================================================
//  DwordIsNonZero  (0x4012F0 - 0x4012F7)  -- the dword-non-zero guard
//  [BYTE-IDENTICAL] no E8 / E9 / 0F 8x long conditional, no high-VA globals
//  or IAT refs -- the body is the original's exact instruction sequence:
//      xor eax, eax          ; eax = 0
//      cmp [ecx], eax        ; compare *obj with 0
//      setnz al              ; AL = (*obj != 0)
//      retn
//
//  thiscall (obj in ECX, no stack args, result in EAX = the bool): return
//  (*obj != 0). The 0x401xxx engine-.text cluster sibling of ReturnThis /
//  CopyDwordAndReturnSrc / DwordEqual. The original has ~60 direct call
//  sites (all in the engine .text cluster, 0x17B45B0 .. 0x17CEA10), each a
//  sibling guard gating the thiscall first-word checks (e.g. DwordEqual); no
//  direct call sites in this build.
// ============================================================
__declspec(naked) bool DwordIsNonZero(void *obj)
{
    __asm {
        xor     eax, eax
        cmp     [ecx], eax
        setnz    al
        retn
    }
}



// ===============================================================
//  SetExceptionVftableDup  (0x401190 - 0x401197)  -- the vftable-only writer
//  (byte-identical body to SetExceptionVftable / 0x4010E0)
//  [NOT byte-identical] placement-independent, but refs the high-VA
//  stdext::exception vftable (0x1AE58A8) not present in this build -- the body
//  is the original's exact instruction sequence minus the vftable immediate:
//      mov dword ptr [ecx], imm32     ; *this = &stdext::exception::`vftable'
//      retn                           ; callee-cleanup not needed (no stack args)
//
//  thiscall (obj in ECX, no stack args, void result): install the
//  stdext::exception vftable on an object. The .text sibling 0x4010E0
//  (SetExceptionVftable) is byte-identical in body -- both install the same
//  stdext::exception vftable on an object; this one takes no stack args and
//  writes only the vptr. No direct call sites in this build (the sole
//  reference in the original is the absolute address stored in .rdata, which
//  is not modeled).
// ============================================================
void SetExceptionVftableDup(void *obj)
{
    ((void **)obj)[0] = (void *)g_ExceptionVftable;
}

// ============================================================
//  InitLogicErrorObject  (0x401300 - 0x401335)  -- the logic_error record
//  writer: seed an 8-byte {vftable, "unknown"} record and copy the source
//  string into the fresh nested 28-byte string at this+8
//  [NOT byte-identical] placement-dependent (the E8 call to sub_401BD0, the
//  high-VA "unknown" string (0x1BCE448, aUnknown) and the logic_error
//  vftable (0x1AE58D4, ??_7logic_error@std@@6B@) not present in this build),
//  so C++ reimplementation.
//
//  thiscall semantics (callee-cleanup retn 4); this in ECX, the source
//  F3NestedString on the stack (a2); result in EAX (the object pointer).
//
//  Body (faithful to the original):
//    1. *this = &std::logic_error::`vftable'
//    2. *(this+1) = "unknown"
//    3. nested F3NestedString at this+8 (28 bytes): d0 left as-is, len = 0,
//       cap = 15 (SSO), buffer[0] = 0
//    4. copy the source's contents into the nested string (sub_401BD0
//       semantics, offset 0, SourceSize = -1): an SSO copy for len <= 15,
//       otherwise the sub_402C00-style heap growth (new cap = len | 0xF
//       with the half-growth rule, LHAlloc, the stale copy of the now-empty
//       buffer elided because the source already replaces it, null-terminate);
//       throws std::length_error("string too long") when len == 0xFFFFFFFF
//       (the original's sub_15196EA).
//    5. returns this
//
//  No direct call sites in this build (its sole reference is the
//  invalid_argument constructor sub_151969B at 0x151969B in the engine .text
//  cluster, which seeds the base logic_error record here and then overwrites
//  the vftable with &std::invalid_argument::`vftable').
// ============================================================
static void *g_LogicErrorVftable[4] = { 0 };   // 0x1AE58D4: &std::logic_error::`vftable' (placeholder)
static void *g_LengthErrorVftable[4] = { 0 };   // 0x1AE58E4: &std::length_error::`vftable' (placeholder)
static void *g_OutOfRangeVftable[4] = { 0 };    // 0x1AE9BFC: &std::out_of_range::`vftable' (placeholder)
static const char g_UnknownMessage[] = "unknown";   // 0x1BCE448: aUnknown

void *InitLogicErrorObject(void *obj, const F3NestedString *src)
{
    ((void **)obj)[0] = (void *)g_LogicErrorVftable;
    ((void **)obj)[1] = (void *)g_UnknownMessage;

    F3NestedString *s = (F3NestedString *)((char *)obj + 8);
    s->cap = 15;
    s->len = 0;
    s->u.buf[0] = 0;

    if (src == 0)
        return obj;                    // the original never runs with a null source

    unsigned int len = src->len;
    if (len == 0xFFFFFFFFu)
        throw std::length_error("string too long");    // the original's sub_15196EA

    const char *srcData = (src->cap < 0x10u) ? src->u.buf : (const char *)src->u.ptr;

    if (s->cap >= len)
    {
        // SSO fast path (the original's sub_401BD0 SSO branch)
        memcpy(s->u.buf, srcData, len);
        s->u.buf[len] = 0;
        s->len = len;
        return obj;
    }

    // heap growth (the sub_402C00 semantics; the initial cap here is 15)
    unsigned int v3 = len | 0xF;
    if (v3 == 0xFFFFFFFFu)
        v3 = len;
    else
    {
        unsigned int half = 15 >> 1;                    // 7
        if (v3 / 3 < half && 15 <= (unsigned int)(-2 - (int)half))
            v3 = half + 15;
    }

    char *newBuf = (char *)LHAlloc(v3 + 1);
    if (newBuf == 0)
        throw std::bad_alloc();

    memcpy(newBuf, srcData, len);
    s->u.ptr = (DWORD)newBuf;
    s->cap = v3;
    s->len = len;
    newBuf[len] = 0;
    return obj;
}

// ============================================================
//  InitLengthErrorObject  (0x401400 - 0x40143B)  -- the length_error record
//  writer: the logic_error record writer (InitLogicErrorObject / 0x401300)
//  with the final vftable swapped to std::length_error
//  [NOT byte-identical] placement-dependent (the E8 call to sub_401BD0, the
//  high-VA "unknown" string (0x1BCE448, aUnknown), the logic_error vftable
//  (0x1AE58D4, ??_7logic_error@std@@6B@) and the length_error vftable
//  (0x1AE58E4, ??_7length_error@std@@6B@) not present in this build), so
//  C++ reimplementation.
//
//  thiscall semantics (callee-cleanup retn 4); this in ECX, the source
//  F3NestedString on the stack (a2); result in EAX (the object pointer).
//
//  Body (faithful to the original): identical to InitLogicErrorObject
//  (seed the 8-byte {vftable, "unknown"} record, reset the nested 28-byte
//  string at this+8 to cap = 15 / len = 0 / buffer[0] = 0 (d0 left as-is),
//  copy the source's contents into it via the sub_401BD0 semantics), then
//  overwrite the vftable with &std::length_error::`vftable' and return this.
//  The derived-class counterpart of InitLogicErrorObject in the same 0x401xxx
//  engine-.text cluster. The original sets the logic_error vftable first (so
//  the throw path leaves a logic_error-family record), then swaps to
//  length_error after the copy succeeds.
//
//  No direct call sites in this build (its sole references are the eight
//  engine .text callers of the original at 0x5404A6 / 0x540956 / 0x547A66 /
//  0x59F464 / 0x5AD65B / 0x655C96 / 0xB71A26 / 0xC02786 / 0xC02976 /
//  0xD2E376 / 0xF6DBE6 / 0xF6E726 / 0x1042D36 / 0x151970E / 0x17B4B20 /
//  0x17B6637 / 0x17B6D97 / 0x17BA1A0 / 0x17C2420 / 0x17C2770 / 0x17C2AB0 /
//  0x17C3207 / 0x17C6C70 / 0x17CADE0 / 0x17CD6B0 / 0x17CE427, all thiscall-style
//  "list<T> bad splice" exception writers that seed the base logic_error record
//  and then swap the vftable to the derived length_error vftable).
// ============================================================
void *InitLengthErrorObject(void *obj, const F3NestedString *src)
{
    void *result = InitLogicErrorObject(obj, src);
    ((void **)result)[0] = (void *)g_LengthErrorVftable;
    return result;
}

// ============================================================
//  InitOutOfRangeObject  (0x4014F0 - 0x40152B)  -- the out_of_range record
//  writer: the logic_error record writer (InitLogicErrorObject / 0x401300)
//  with the final vftable swapped to std::out_of_range at the end
//  [NOT byte-identical] placement-dependent (the E8 call to sub_401BD0, the
//  high-VA "unknown" string (0x1BCE448, aUnknown), the logic_error vftable
//  (0x1AE58D4, ??_7logic_error@std@@6B@) and the out_of_range vftable
//  (0x1AE9BFC, ??_7out_of_range@std@@6B@) not present in this build), so
//  C++ reimplementation.
//
//  thiscall semantics (callee-cleanup retn 4); this in ECX, the source
//  F3NestedString on the stack (a2); result in EAX (the object pointer).
//
//  Body (faithful to the original): identical to InitLogicErrorObject
//  (seed the 8-byte {vftable, "unknown"} record, reset the nested 28-byte
//  string at this+8 to cap = 15 / len = 0 / buffer[0] = 0 (d0 left as-is),
//  copy the source's contents into it via the sub_401BD0 semantics), then
//  overwrite the vftable with &std::out_of_range::`vftable' and return this.
//  The derived-class counterpart of InitLogicErrorObject in the same 0x401xxx
//  engine-.text cluster. The original sets the logic_error vftable first (so
//  the throw path leaves a logic_error-family record), then swaps to
//  out_of_range after the copy succeeds.
//
//  No direct call sites in this build (its sole references are the five
//  engine .text callers at 0x1519746 / 0x17bc9cc / 0x17bd59c / 0x17be16c /
//  0x17c720c in the engine .text cluster, all thiscall-style "invalid
//  iterator" / "invalid string position" exception writers that seed the
//  base logic_error record and then overwrite the vftable with the derived
//  out_of_range vftable).
// ============================================================
void *InitOutOfRangeObject(void *obj, const F3NestedString *src)
{
    void *result = InitLogicErrorObject(obj, src);
    ((void **)result)[0] = (void *)g_OutOfRangeVftable;
    return result;
}

// ============================================================
//  LHFree  (0x1A032C0 - 0x1A032CB)  -- the game heap free (counterpart to
//  LHAlloc)
//  [NOT byte-identical] placement-independent, but refs the heap-table
//  pointer global (0x02075B24) at the original high VA not present in this
//  build.
//
//  void LHFree(void *p)
//
//  11-byte thiscall thunk: `mov ecx, dword_2075B24; mov edx, [ecx+10h];
//  jmp edx` -- calls the allocator table's free member with p as the first
//  stack argument. Unconditional; the underlying free(NULL) is a no-op.
// ============================================================
void LHFree(void *p)
{
    g_heapTable.free(p);
}

// ============================================================
//  LHFreeCore  (0x401090 - 0x40109B)  -- the engine-.text game heap free
//  [NOT byte-identical] placement-independent, but refs the heap-table
//  pointer global (0x02075B24) at the original high VA not present in this
//  build.
//
//  void LHFreeCore(void *p)
//
//  11-byte thunk, byte-identical to LHFree (0x1A032C0): `mov ecx,
//  dword_2075B24; mov edx, [ecx+10h]; jmp edx` -- tail-calls the allocator
//  table's free member with p as the first stack argument. Unconditional;
//  the underlying free(NULL) is a no-op. The core engine .text destructor
//  paths (~110 call sites, e.g. the 0x60c289 / 0x1546a03 / 0x181fb52
//  thiscall idioms) call this directly instead of LHFree.
// ============================================================
void LHFreeCore(void *p)
{
    g_heapTable.free(p);
}

// ============================================================
//  ResetLogicErrorRecord  (0x401340 - 0x401378)  -- the logic_error-family
//  record reset: free a heap-grown nested string, reset the string to SSO
//  and the record to the base stdext::exception vftable
//  [NOT byte-identical] placement-dependent (the indirect call through the
//  heap table dispatched via dword_2075B24, and the high-VA logic_error
//  vftable (0x1AE58D4, ??_7logic_error@std@@6B@) and stdext::exception
//  vftable (0x1AE58A8, ??_7exception@stdext@@6B@) not present in this build),
//  so C++ reimplementation.
//
//  thiscall (obj in ECX, no stack args, void result; the callee cleans
//  nothing -- plain retn); result in EAX = 0 (ignored by the callers).
//
//  Body (faithful to the original):
//    1. *this = &std::logic_error::`vftable'
//    2. if the nested-string cap (at this+0x20) >= 0x10: push the heap
//       pointer at this+0x0C onto the stack and call the heap table's free
//       slot ([dword_2075B24+0x10], cdecl) -- free the heap-grown buffer
//    3. cap = 0x0F (back to SSO), len (at this+0x1C) = 0, buffer[0] (at
//       this+0x0C) = 0
//    4. *this = &stdext::exception::`vftable'
//  returns 0.
//
//  The shared base-subobject cleanup of the logic_error family: the sole
//  callers are the invalid_argument record thunks sub_15196B8 (a jmp thunk:
//  sets the invalid_argument vftable then tail-jumps here) and sub_15196C3
//  (calls here, then frees the object via the heap table's free slot when
//  the free-flag bit is set) in the engine .text cluster -- no direct call
//  sites in this build. The nested string is the same F3NestedString layout
//  the InitLogicErrorObject writer (0x401300) seeds.
// ============================================================
void ResetLogicErrorRecord(void *obj)
{
    char *p = (char *)obj;
    ((void **)p)[0] = (void *)g_LogicErrorVftable;
    F3NestedString *s = (F3NestedString *)(p + 8);
    if (s->cap >= 0x10u)
        LHFreeCore((void *)s->u.ptr);   // the original's [dword_2075B24+0x10] indirect free
    s->cap = 0x0F;
    s->len = 0;
    s->u.buf[0] = 0;
    ((void **)p)[0] = (void *)g_ExceptionVftable;
}

// ==================================================================================
//  ResetLengthErrorRecord  (0x401440 - 0x401478)  -- the length_error-family
//  record reset: the byte-identical twin of ResetLogicErrorRecord (0x401340)
//  [NOT byte-identical] placement-dependent (the indirect call through the
//  heap table dispatched via dword_2075B24, and the high-VA logic_error
//  vftable (0x1AE58D4, ??_7logic_error@std@@6B@) and stdext::exception
//  vftable (0x1AE58A8, ??_7exception@stdext@@6B@) not present in this build),
//  so C++ reimplementation.
//
//  thiscall (obj in ECX, no stack args, void result; the callee cleans
//  nothing -- plain retn); result in EAX = 0 (ignored by the callers).
//
//  The body is byte-identical to ResetLogicErrorRecord (0x401340) - the
//  same 56 bytes: install the logic_error vftable, free a heap-grown
//  nested string (cap >= 0x10) through the heap table's free slot,
//  reset the nested 28-byte string to SSO (cap = 0x0F, len = 0,
//  buffer[0] = 0), then re-install the stdext::exception vftable.
//
//  The length_error family's counterpart of ResetLogicErrorRecord: the
//  sole callers in the original are the 13 "list<T> bad splice" writers
//  in the engine .text cluster (sub_540380 / sub_540830 / sub_547940 /
//  sub_59F474 / sub_5AD540 / sub_655B70 / sub_B71900 / sub_C02660 /
//  sub_C02850 / sub_D2E250 / sub_F6DAC0 / sub_F6E600 / sub_1042C10), each
//  building the record with InitLengthErrorObject, throwing it via
//  ThrowException, then resetting the record here (the nested string is
//  the same F3NestedString layout the InitLengthErrorObject writer
//  (0x401400) seeds). No direct call sites in this build.
// ==================================================================================
void ResetLengthErrorRecord(void *obj)
{
    ResetLogicErrorRecord(obj);   // byte-identical twin (same 56-byte body)
}

// ==================================================================================
//  LogicErrorDeletingDtor  (0x4013A0 - 0x4013F1)  -- the logic_error-family
//  deleting-destructor writer
//  [NOT byte-identical] placement-dependent (the indirect call through the
//  heap table dispatched via dword_2075B24, and the high-VA logic_error
//  vftable (0x1AE58D4, ??_7logic_error@std@@6B@) and stdext::exception
//  vftable (0x1AE58A8, ??_7exception@stdext@@6B@) not present in this build),
//  so C++ reimplementation.
//
//  thiscall (obj in ECX, one stack arg -- the free flag; callee-cleanup
//  retn 4; result in EAX (the object pointer)).
//
//  Body (faithful to the original):
//    1. *this = &std::logic_error::`vftable'
//    2. if the nested-string cap (at this+0x20) >= 0x10: push the heap
//       pointer at this+0x0C onto the stack and call the heap table's free
//       slot ([dword_2075B24+0x10], cdecl) -- free the heap-grown buffer
//    3. eax = 0
//    4. if the free flag bit (bit 0 of the stack arg) is set: after resetting
//       the record, push this onto the stack and call the heap table's free
//       slot ([dword_2075B24+0x10], cdecl) -- free the object itself
//    5. cap = 0x0F (back to SSO), len (at this+0x1C) = 0, buffer[0] (at
//       this+0x0C) = 0
//    6. *this = &stdext::exception::`vftable'
//    7. returns this
//
//  The logic_error-family sibling of BadAllocDeletingDtor (0x4011B0) /
//  ExceptionDeletingDtor (0x401140): installs the base logic_error vftable,
//  cleans up the heap-grown nested string, then re-installs the base
//  stdext::exception vftable and (optionally) frees the object through the
//  heap table's free slot when the free-flag bit is set. Byte-identical body
//  to the length_error-family sibling LengthErrorDeletingDtor (0x401490) (same .rdata vftable slot);
//  its sole references are the slot 0 of the logic_error and length_error
//  vtables (the .rdata exception vtables, which are not modeled). No direct
//  call sites in this build.
// ==================================================================================
void *LogicErrorDeletingDtor(void *obj, int freeIt)
{
    char *p = (char *)obj;
    ((void **)p)[0] = (void *)g_LogicErrorVftable;
    F3NestedString *s = (F3NestedString *)(p + 8);
    if (s->cap >= 0x10u)
        LHFreeCore((void *)s->u.ptr);   // the original's [dword_2075B24+0x10] indirect free
    s->cap = 0x0F;
    s->len = 0;
    s->u.buf[0] = 0;
    ((void **)p)[0] = (void *)g_ExceptionVftable;
    if (freeIt & 1)
        LHFreeCore(obj);   // the original's [dword_2075B24+0x10] indirect free of the object
    return obj;
}

// ===============================================================
//  LengthErrorDeletingDtor  (0x401490 - 0x4014E1)  -- the length_error-family
//  deleting-destructor writer (the length_error counterpart of
//  LogicErrorDeletingDtor / 0x4013A0)
//  [NOT byte-identical] placement-dependent (the indirect call through the
//  heap table dispatched via dword_2075B24, and the high-VA logic_error
//  vftable (0x1AE58D4, ??_7logic_error@std@@6B@) and stdext::exception
//  vftable (0x1AE58A8, ??_7exception@stdext@@6B@) not present in this build),
//  so C++ reimplementation.
//
//  thiscall (obj in ECX, one stack arg -- the free flag; callee-cleanup
//  retn 4; result in EAX (the object pointer)).
//
//  Body (faithful to the original): identical to LogicErrorDeletingDtor
//  (0x4013A0) - install the logic_error vftable, free a heap-grown nested
//  string buffer (cap >= 0x10) through the heap table's free slot, reset the
//  nested string to SSO (cap = 0x0F, len = 0, buffer[0] = 0), re-install the
//  stdext::exception vftable, then when the free-flag bit is set, free the
//  object itself through the same heap table free slot, and return obj.
//
//  The length_error-family counterpart of LogicErrorDeletingDtor: the sole
//  references are the slot 0 of the logic_error and length_error vtables
//  (the .rdata exception vtables, which are not modeled). Byte-identical
//  body to LogicErrorDeletingDtor (same instruction sequence, same .rdata
//  vftable slot). No direct call sites in this build.
// ============================================================
void *LengthErrorDeletingDtor(void *obj, int freeIt)
{
    char *p = (char *)obj;
    ((void **)p)[0] = (void *)g_LogicErrorVftable;
    F3NestedString *s = (F3NestedString *)(p + 8);
    if (s->cap >= 0x10u)
        LHFreeCore((void *)s->u.ptr);   // the original's [dword_2075B24+0x10] indirect free
    s->cap = 0x0F;
    s->len = 0;
    s->u.buf[0] = 0;
    ((void **)p)[0] = (void *)g_ExceptionVftable;
    if (freeIt & 1)
        LHFreeCore(obj);   // the original's [dword_2075B24+0x10] indirect free of the object
    return obj;
}

// ============================================================
//  ExceptionWhat  (0x401380 - 0x40138A)  -- the std-exception what() accessor
//  (the nested 28-byte string's message string, inline or heap)
//  [BYTE-IDENTICAL] no E8 calls / no E9 jumps / no 0F 8x long conditionals /
//  no high-VA globals or IAT refs -- the body is the original's exact
//  instruction sequence (cmp [ecx+20h],10h / jb short / mov eax,[ecx+0Ch] /
//  retn / lea eax,[ecx+0Ch] / retn), emitted as naked asm so it matches the
//  original 14 bytes exactly.
//
//  thiscall (obj in ECX, no stack args, result in EAX): the what() accessor
//  for the logic_error-family records (the std::logic_error / std::length_error
//  / std::out_of_range / std::invalid_argument vftable slot for what()).
//  Reads the nested F3NestedString at this+8 (the same layout the
//  InitLogicErrorObject writer seeds): when its cap (the dword at this+0x20,
//  this+8) is below the heap threshold (0x10), the string is stored inline in
//  the buffer at this+0x0C (this+3) and this returns the inline buffer
//  pointer (this+3); otherwise the string lives in a heap buffer at this+0x0C
//  and this returns the heap pointer (*(this+3)). No direct call sites in this
//  build (its sole references are the four vftable slots for what() in the
//  .rdata exception vtables, which are not modeled).
// ============================================================
__declspec(naked) void *ExceptionWhat(void *obj)
{
    __asm {
        cmp     dword ptr [ecx+20h], 10h
        jb      short f3_exw_inline
        mov     eax, [ecx+0Ch]
        retn
        f3_exw_inline:
        lea     eax, [ecx+0Ch]
        retn
    }
}

// ============================================================
//  LogicErrorThrow  (0x401390 - 0x401396)  -- the logic_error-family throw
//  thunk (the logic_error counterpart of BadAllocThrow / ThrowException)
//  [NOT byte-identical] placement-dependent (the E8 call to std::_Throw
//  (0x1519612), which is not modeled).
//
//  void __thiscall __noreturn LogicErrorThrow(struct exception *this)
//
//  6-byte thiscall noreturn thunk: push the exception record (this) onto the
//  stack and call std::_Throw, which calls what() (the logic_error-family
//  what() accessor), logs "exception: <msg>" via std::_Debug_message and
//  _abort()s. Emulated with a plain C++ throw of the what() message -- the
//  same emulation the sibling throw helpers in this module use; the indirect
//  _Throw tail is not modeled. No direct call sites in this build (the sole
//  reference in the original is the .rdata exception-type table slot for the
//  logic_error family, which is not modeled).
// ============================================================
__declspec(noreturn) void LogicErrorThrow(void *obj)
{
    const char *msg = (const char *)ExceptionWhat(obj);
    throw std::exception(msg ? msg : "unknown exception");
}

// ============================================================
//  LengthErrorThrow  (0x401480 - 0x401486)  -- the length_error-family throw
//  thunk (the length_error counterpart of LogicErrorThrow / BadAllocThrow)
//  [NOT byte-identical] placement-dependent (the E8 call to std::_Throw
//  (0x1519612), which is not modeled).
//
//  void __thiscall __noreturn LengthErrorThrow(struct exception *this)
//
//  6-byte thiscall noreturn thunk: push the exception record (this) onto the
//  stack and call std::_Throw, which calls what() (the length_error-family
//  what() accessor -- ExceptionWhat above), logs "exception: <msg>" via
//  std::_Debug_message and _abort()s. Emulated with a plain C++ throw of the
//  what() message -- the same emulation the sibling throw helpers in this
//  module use; the indirect _Throw tail is not modeled. No direct call sites
//  in this build (the sole reference in the original is the .rdata
//  exception-type table slot for the length_error family, which is not
//  modeled).
// ============================================================
__declspec(noreturn) void LengthErrorThrow(void *obj)
{
    const char *msg = (const char *)ExceptionWhat(obj);
    throw std::exception(msg ? msg : "unknown exception");
}

// ============================================================
//  SharedBufferAssign  (0x403FE0 - 0x404053)  -- assign (src, len) into the buffer
//  [NOT byte-identical] placement-dependent (relative call to memcpy_s).
// ============================================================
void SharedBufferAssign(F3SharedBuffer *this_, const char *src, unsigned int len)
{
    if (this_->data != 0)
    {
        g_heapTable.free(this_->data);
        this_->data = 0;
    }

    unsigned int aligned = (len + 4) & 0xFFFFFFFCu;
    char *buf = (char *)LHAlloc(aligned);

    this_->capacity = ((aligned ^ this_->capacity) & 0x7FFFFFFFu) ^ this_->capacity;
    this_->data     = buf;
    this_->length   = len;

    if (buf != 0)
    {
        memcpy(buf, src, len);
        buf[len] = 0;
        if (aligned > len + 1)
            memset(buf + len + 1, 0, aligned - (len + 1));
    }
}

// ============================================================
//  SharedBufferAssignWide  (0x404CC0 - 0x404D59)  -- resize a block to len wide
//  code units
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc,
//  memset, and the heap table's free member) plus the heap-table free slot at
//  its original high VA.
//
//  void SharedBufferAssignWide(F3SharedBuffer *this_, unsigned int len)
//
//  The wide-text counterpart of SharedBufferAssign (0x403FE0): instead of
//  copying len bytes from a source it resizes the block to hold len wide code
//  units: free any old payload, allocate (2*len+5)&~3 bytes, space-fill the
//  payload, write the wide null terminator at code unit len, zero the
//  trailing padding, and update capacity (XOR-merge the aligned size, top bit
//  preserved) and length (the wide-char count). The original's space fill is a
//  DWORD/word rep-stos tail (shr ecx,1; rep stosd; adc ecx,ecx; rep stosw)
//  that can overshoot the allocation for larger len; the equivalent
//  2*len-byte fill is used here (the terminal state of the block is the
//  same). userpurge in the original (block in ESI, count in EAX); the primary
//  caller is SharedSlotCloneWide (0x1A00580).
// ============================================================
void SharedBufferAssignWide(F3SharedBuffer *this_, unsigned int len)
{
    if (this_->data != 0)
    {
        g_heapTable.free(this_->data);
        this_->data = 0;
    }

    unsigned int aligned = (2 * len + 5) & 0xFFFFFFFCu;
    char *buf = (char *)LHAlloc(aligned);

    this_->capacity = ((aligned ^ this_->capacity) & 0x7FFFFFFFu) ^ this_->capacity;
    this_->data     = buf;
    this_->length   = len;

    if (buf != 0)
    {
        if (len != 0)
            memset(buf, 0x20, 2 * len);               // the original pre-fills with spaces
        ((WCHAR *)buf)[len] = 0;                      // wide terminator at code unit len
        if (aligned > 2 * len + 2)
            memset(buf + 2 * len + 2, 0, aligned - (2 * len + 2));
    }
}

// ============================================================
//  SharedBufferFree  (0x403820 - 0x40385A)  -- release the counted buffer
//  [NOT byte-identical] placement-independent but references the heap table (0x02075B24)
//  at the original high VA, which is not present in this build.
// ============================================================
void SharedBufferFree(F3SharedBuffer *this_)
{
    if (this_->data != 0)
    {
        g_heapTable.free(this_->data);
        this_->data = 0;
    }
    this_->capacity &= 0x80000000u;
    this_->length   = 0;
    g_heapTable.free(this_);
}

// ============================================================
//  SharedBufferCreate  (0x1A01360 - 0x1A013D3)  -- allocate + fill a counted buffer
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc and
//  SharedBufferAssign).
//
//  F3SharedBuffer * SharedBufferCreate(const char *src, int size)
//
//  Allocate a fresh 16-byte F3SharedBuffer control block (LHAlloc(16)) and fill
//  it from the source byte buffer: zero data / length / capacity, then run
//  SharedBufferAssign(src, len) where len is `size` or, when size == -1
//  (0xFFFFFFFF), the length of the null-terminated src (0 when *src is 0). The
//  new block's refcount is set to 1 and the block is returned (0 on OOM).
//  userpurge in the original (src in EDI, size on the stack); SetSharedSlot
//  (0x1A01CC0) is its primary caller (the original has 6 call sites).
// ============================================================
F3SharedBuffer *SharedBufferCreate(const char *src, int size)
{
    F3SharedBuffer *blk = (F3SharedBuffer *)LHAlloc(16);
    if (blk == 0)
        return 0;

    blk->data     = 0;
    blk->length   = 0;
    blk->capacity = 0;

    unsigned int len;
    if (size == -1)
    {
        len = 0;
        if (src != 0 && *src != 0)
            do { ++len; } while (src[len] != 0);
    }
    else
        len = (unsigned int)size;

    SharedBufferAssign(blk, src, len);
    blk->refcount = 1;
    return blk;
}

// ============================================================
//  InitSharedSlot  (0x1A00C30 - 0x1A00C48)  -- construct a (null) shared slot
//  [NOT byte-identical] placement-independent (no relative calls / long jumps),
//  but refs the high-VA global g_Addend (0x02075C48) and the
//  InterlockedIncrement IAT slot (0x01AD52F8) at original high VAs not present
//  in this build.
//
//  F3SharedBuffer ** __thiscall InitSharedSlot(F3SharedBuffer **obj)
//
//  The shared-slot constructor: null the slot (it holds no buffer yet) and
//  register the slot in the global live-slot count (g_Addend), then return the
//  slot. Called from ~1588 sites in the original to initialize the single-word
//  F3SharedBuffer * slots embedded in classes (e.g. CDebugTraceFable's string
//  member at +4, the global save-path slot) and on the stack. Its matching
//  destructor is ReleaseSharedSlot (sub_1A01320), which releases the buffer and
//  drops the counter. __thiscall in the original: the slot pointer (obj) is in
//  ECX and returned in EAX, with no stack arguments (plain `retn`); declared
//  here as a plain free function to match the project convention for
//  non-byte-identical thiscall methods.
// ============================================================
F3SharedBuffer ** InitSharedSlot(F3SharedBuffer **obj)
{
    *obj = 0;
    InterlockedIncrement(&g_Addend);
    return obj;
}

// ============================================================
//  InitSharedSlotWide  (0x19FF580 - 0x19FF598)  -- the wide null-ctor
//  [NOT byte-identical] placement-independent (no relative calls / long
//  jumps), but refs the high-VA wide live-slot counter g_WideSlotCount
//  (0x02075C4C) and the InterlockedIncrement IAT slot at original high
//  VAs not present in this build.
//
//  F3SharedBuffer ** __thiscall InitSharedSlotWide(F3SharedBuffer **obj)
//
//  The null constructor of the WIDE (WCHAR) shared-slot family (the wide
//  counterpart to InitSharedSlot, 0x1A00C30): null the slot and register it
//  in the wide live-slot counter (g_WideSlotCount). Its matching destructor
//  is ReleaseSharedSlotWide (0x19FFA70). __thiscall in the original (the slot
//  in ECX, plain retn); declared as a plain free function per the project
//  convention.
// ============================================================
F3SharedBuffer ** InitSharedSlotWide(F3SharedBuffer **obj)
{
    *obj = 0;
    InterlockedIncrement(&g_WideSlotCount);
    return obj;
}

// ============================================================
//  RefSharedSlot  (0x1A012C0 - 0x1A012F5)  -- the ANSI shared-slot copy ctor
//  [NOT byte-identical] placement-dependent (relative calls to the
//  InterlockedIncrement / InterlockedDecrement IAT slots and to
//  SharedBufferFree).
//
//  F3SharedBuffer ** RefSharedSlot(F3SharedBuffer **dst, F3SharedBuffer **src)
//
//  The copy constructor of the (ANSI) shared-slot family (the counterpart to
//  InitSharedSlot's null-ctor, 0x1A00C30, and SetSharedSlot's assign,
//  0x1A01CC0). __thiscall in the original (dst slot in ECX, src slot on the
//  stack, retn 4). Nulls the destination slot, registers it in the live-slot
//  count (g_Addend), and -- when src is a different non-empty slot -- shares
//  its block: copies the block pointer in and increments the block's refcount
//  (at +12). Returns the destination slot. The `*dst != 0` release branch is
//  dead on a fresh (just-nulled) destination but kept for fidelity.
// ============================================================
F3SharedBuffer **RefSharedSlot(F3SharedBuffer **this_, F3SharedBuffer **src)
{
    *this_ = 0;
    InterlockedIncrement(&g_Addend);
    if (src != this_)
    {
        if (*this_ != 0)
        {
            if (InterlockedDecrement(&(*this_)->refcount) <= 0 && *this_ != 0)
                SharedBufferFree(*this_);
            *this_ = 0;
        }
        if (*src != 0)
        {
            *this_ = *src;
            InterlockedIncrement(&(*this_)->refcount);
        }
    }
    return this_;
}

// ============================================================
//  ReleaseSharedSlot  (0x1A01320 - 0x1A0135D)  -- destroy a (shared) slot
//  [NOT byte-identical] placement-dependent (relative calls to the
//  InterlockedDecrement IAT slot and to SharedBufferFree).
//
//  long ReleaseSharedSlot(F3SharedBuffer **slot)
//
//  The shared-slot destructor (the counterpart to InitSharedSlot, 0x1A00C30).
//  `slot` points at the single-word F3SharedBuffer * slot. When the slot holds
//  a control block it decrements the block's refcount (at +12); on zero it
//  frees the block via SharedBufferFree (0x403820) and nulls the slot. It then
//  drops the global live-slot count (g_Addend) and returns that new count.
//  __thiscall in the original (slot in ECX, plain `retn`); declared as a plain
//  free function to match the project convention.
// ============================================================
long ReleaseSharedSlot(F3SharedBuffer **slot)
{
    if (*slot != 0)
    {
        if (InterlockedDecrement(&(*slot)->refcount) <= 0 && *slot != 0)
            SharedBufferFree(*slot);
        *slot = 0;
    }
    long result = InterlockedDecrement(&g_Addend);
    *slot = 0;
    return result;
}

// ============================================================
//  ReleaseSharedSlotWide  (0x19FFA70 - 0x19FFAAD)  -- destroy a (wide) shared slot
//  [NOT byte-identical] placement-dependent (relative call to the family's
//  inline buffer-free clone at 0x404370), plus the high-VA wide live-slot
//  counter (0x02075C4C) and the InterlockedDecrement IAT slot.
//
//  long ReleaseSharedSlotWide(F3SharedBuffer **slot)
//
//  The destructor of the wide (WCHAR) shared-slot family -- the counterpart to
//  the wide ctor (sub_19FF580) and the wide analogue of ReleaseSharedSlot
//  (0x1A01320). Byte-for-byte the same control flow as ReleaseSharedSlot but
//  differing in exactly two ways: it drops the wide-family live-slot counter
//  (0x02075C4C) rather than the ANSI-family g_Addend (0x02075C48), and on zero
//  refcount it frees the block through the family's private inline clone of
//  SharedBufferFree (sub_404370, which is byte-identical to 0x403820) rather
//  than SharedBufferFree itself. `slot` points at the single-word
//  F3SharedBuffer * slot; when it holds a control block the block's refcount
//  (at +12) is decremented, on zero the block is freed and the slot nulled,
//  then the wide live-slot counter is dropped and returned. __thiscall in the
//  original (slot in ECX, plain `retn`); declared as a plain free function to
//  match the project convention.
//
//  Original body (61 bytes):
//      53 8B 1D FC 52 AD 01       push ebx; mov ebx, InterlockedDecrement
//      57 8B F8                   push edi; mov edi, ecx
//      8B 07 85 C0 74 1D          mov eax, [edi]; test eax, eax; jz L_globdec
//      83 C0 0C 50 FF D3          add eax, 0Ch; push eax; call ebx
//      85 C0 7F 0D                test eax, eax; jg L_nullslot
//      56 8B 37 85 F6 74 05       push esi; mov esi, [edi]; test esi, esi; jz L_skipfree
//      E8 DA 48 A0 FE             call sub_404370
//      5E                          L_skipfree: pop esi
//      C7 07 00 00 00 00           L_nullslot: mov [edi], 0
//      68 4C 5C 07 02 FF D3        L_globdec: push offset 0x2075C4C; call ebx
//      C7 07 00 00 00 00          mov [edi], 0
//      5F 5B C3                   pop edi; pop ebx; retn
// ============================================================
long ReleaseSharedSlotWide(F3SharedBuffer **slot)
{
    if (*slot != 0)
    {
        if (InterlockedDecrement(&(*slot)->refcount) <= 0 && *slot != 0)
            SharedBufferFree(*slot);   // original: sub_404370 (inline clone of 0x403820)
        *slot = 0;
    }
    long result = InterlockedDecrement(&g_WideSlotCount);
    *slot = 0;
    return result;
}

// ============================================================
//  CopySharedSlotWide  (0x19FFA20 - 0x19FFA65)  -- wide shared-slot copy ctor
//  [NOT byte-identical] placement-dependent (relative call to the family's
//  release clone at sub_19FF9B0) plus the high-VA wide live-slot counter
//  (0x02075C4C) and the InterlockedIncrement IAT slot (0x01AD52F8).
//
//  F3SharedBuffer ** CopySharedSlotWide(F3SharedBuffer **this_, F3SharedBuffer **src)
//
//  The copy constructor of the wide (WCHAR) shared-slot family -- the
//  counterpart to the wide null-ctor (sub_19FF580) and the wide analogue of
//  the ANSI copy (sub_1A012C0 / the project's static CopySharedSlot).
//  thiscall in the original (this_ in ECX, src on the stack, callee cleans
//  via `retn 4`); declared as a plain free function to match the project
//  convention. It is used as a memberwise copy of the single-word slot field
//  at the start of a larger object (e.g. sub_67ED30 copies the slot, then
//  copies the object's trailing DWORDs).
//
//  It nulls the destination slot and registers the fresh slot in the wide
//  live-slot count (g_WideSlotCount, 0x02075C4C). Then, when src is a
//  different, non-empty slot, it releases any block the destination still
//  held (unreachable in practice, since the slot was just nulled -- the
//  original keeps the guard) and, when src holds a block, shares it: it
//  copies the block pointer in and increments that block's refcount (at +12).
//  Returns the destination slot. The sibling copy-ASSIGNMENT (sub_19FF9E0) is
//  byte-for-byte the same body minus the up-front null + counter bump, so
//  assignment reuses an already-registered slot without re-counting it.
// ============================================================
F3SharedBuffer **CopySharedSlotWide(F3SharedBuffer **this_, F3SharedBuffer **src)
{
    *this_ = 0;
    InterlockedIncrement(&g_WideSlotCount);

    if (src != this_ && *src != *this_)
    {
        if (*this_ != 0)
        {
            if (InterlockedDecrement(&(*this_)->refcount) <= 0 && *this_ != 0)
                SharedBufferFree(*this_);   // original: sub_19FF9B0 (wide release)
            *this_ = 0;
        }
        if (*src != 0)
        {
            *this_ = *src;
            InterlockedIncrement(&(*src)->refcount);
        }
    }
    return this_;
}

// ============================================================
//  SetSharedSlot  (0x1A01CC0 - 0x1A01D26)  -- assign (src, size) into a shared slot
//  [NOT byte-identical] placement-dependent (relative calls to SharedBufferCreate
//  and SharedBufferFree), plus the InterlockedIncrement / InterlockedDecrement IAT
//  slots and the high-VA live-slot counter g_Addend (0x02075C48).
//
//  F3SharedBuffer ** SetSharedSlot(F3SharedBuffer **obj, const char *src, int size)
//
//  The engine's general shared-slot setter: thiscall in the original (the slot
//  pointer is in ECX, src and size are the two stack args, the callee cleans via
//  `retn 8`), with ~18,460 call sites across the engine. It nulls the slot, bumps
//  the global live-slot count (g_Addend), then -- when src is a non-empty buffer --
//  builds a fresh counted buffer from (src, size) via SharedBufferCreate (0x1A01360).
//  It releases any block the slot still holds (InterlockedDecrement its refcount at
//  +12; SharedBufferFree on zero) and re-nulls it; the slot was already nulled above,
//  so this branch is a no-op unless the builder touches it. It stores the new block
//  if one was built and returns the slot pointer (this). Declared as a plain free
//  function (first param `obj` = the thiscall slot) to match the project convention.
//  The sibling SetSaveGamePath (0x1A019B0) is the save-path specialization (no size
//  arg, no counter bump, void return).
// ============================================================
F3SharedBuffer **SetSharedSlot(F3SharedBuffer **obj, const char *src, int size)
{
    F3SharedBuffer *v4 = 0;

    *obj = 0;
    InterlockedIncrement(&g_Addend);

    if (src != 0 && *src != 0)
        v4 = SharedBufferCreate(src, size);

    if (*obj != 0)
    {
        if (InterlockedDecrement(&(*obj)->refcount) <= 0 && *obj != 0)
            SharedBufferFree(*obj);
        *obj = 0;
    }

    if (v4 != 0)
        *obj = v4;
    return obj;
}

// 0x01BDFD28: the default wide string returned when a localized-string entry
// is null. In the original it is the (empty) wide string IDA names "Path";
// it lives in .rdata at a high VA not present in this build, so a local empty
// string stands in for it (the value only matters on the null-entry fallback).
static const WCHAR g_defaultLocalizedString[] = L"";

// ============================================================
//  GetLocalizedString  (0x019FF570 - 0x019FF57F)  -- localized-string getter
//  [NOT byte-identical] placement-independent (no calls / relative jumps),
//  but refs the default "Path" wide-string global (0x01BDFD28) at its original
//  high VA, which is not present in this build.
//
//  const WCHAR * GetLocalizedString(const WCHAR ***obj)
//
//  thiscall accessor for a per-LCID localized-string entry (obj is the this
//  pointer, no stack args, plain `retn`). obj points to a word holding the
//  current-locale string pointer P (a `const WCHAR **`). If P is non-null it
//  returns *P (the wide string); otherwise it returns the default (the empty
//  wide string, the original "Path" global at 0x01BDFD28). The entries are the
//  per-LCID string tables selected by GetLocaleEntry (sub_6195C0).
//
//  Original body (15 bytes, 8B 01 85 C0 75 06 B8 28 FD BD 01 C3 8B 00 C3):
//      mov eax, [ecx]        ; eax = P        = *obj
//      test eax, eax
//      jnz  L_ret            ; if P != 0
//      mov eax, offset Path  ; else return the default (0x01BDFD28)
//      retn
//  L_ret:
//      mov eax, [eax]        ; eax = *P       = the wide string
//      retn
// ============================================================
const WCHAR *GetLocalizedString(const WCHAR ***obj)
{
    const WCHAR **p = *obj;
    if (p != 0)
        return *p;
    return g_defaultLocalizedString;
}

// ============================================================
//  GetSharedSlotWide  (0x019FF560 - 0x019FF56F)  -- wide shared-slot string
//  getter  [NOT byte-identical] placement-independent (no calls / relative
//  jumps), but refs the default "Path" wide-string global (0x01BDFD28) at its
//  original high VA, which is not present in this build.
//
//  const WCHAR * GetSharedSlotWide(F3SharedBuffer **slot)
//
//  The wide-string getter for the WIDE (WCHAR) shared-slot family -- the
//  accessor counterpart to the wide null-ctor (sub_19FF580), the wide copy
//  ctor CopySharedSlotWide (0x19FFA20) and the wide dtor
//  ReleaseSharedSlotWide (0x19FFA70). thiscall in the original (the slot
//  pointer in ECX, no stack args, plain `retn`); declared here as a plain free
//  function (first param = the slot, the thiscall `this`). `slot` is a pointer
//  to a wide slot (an `F3SharedBuffer *` block whose data member is the wide
//  string). If the slot holds a block it returns block->data (the wide
//  string); otherwise it returns the default empty wide string (the original
//  "Path" global at 0x01BDFD28). Byte-identical body to GetLocalizedString
//  (0x19FF570), which does the same "read the string out of a slot, defaulting
//  to empty" for a per-LCID locale entry.
//
//  Original body (15 bytes, 8B 01 85 C0 75 06 B8 28 FD BD 01 C3 8B 00 C3):
//      mov eax, [ecx]        ; eax = *slot    = the block
//      test eax, eax
//      jnz  L_ret            ; if block != 0
//      mov eax, offset Path  ; else return the default (0x01BDFD28)
//      retn
//  L_ret:
//      mov eax, [eax]        ; eax = block->data = the wide string
//      retn
// ============================================================
const WCHAR *GetSharedSlotWide(F3SharedBuffer **slot)
{
    if (*slot != 0)
        return (const WCHAR *)(*slot)->data;
    return g_defaultLocalizedString;
}

// ============================================================
//  Per-LCID localized-string tables (0x01DBD120.., .data)
//
//  GetLocaleEntry (0x6195C0) maps (key, current user LCID) -> a pointer into
//  one of thirteen 9-entry per-locale string tables. Each table entry is a
//  `const WCHAR **` (the current locale's wide-string pointer) consumed by
//  GetLocalizedString (0x19FF570). The key table (dword_1DBD2F4, 9 dwords) is
//  searched to find the entry index; all values are 0xFFFFFFFF in the binary
//  (the tables are filled in at runtime by the save/load path).
//
//  Original layout (each table is 0x24 bytes = 9 dwords):
//    0x1DBD120  default (English-US fallback)   0x1DBD1B0  Spanish
//    0x1DBD144  English                         0x1DBD1D4  Italian
//    0x1DBD168  German                          0x1DBD1F8  Dutch
//    0x1DBD18C  French                          0x1DBD21C  Norwegian
//                                              0x1DBD240  Swedish
//    0x1DBD264  Turkish                         0x1DBD288  Polish
//    0x1DBD2AC  Finnish                         0x1DBD2D0  Russian
//    0x1DBD2F4  key table (dword_1DBD2F4)
//  The not-found default table is at 0x20B6078 (dword_20B6078).
// ============================================================
#define F3_LOCALE_TABLE_INIT \
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, \
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF

static DWORD g_localeTable_1DBD120[9] = { F3_LOCALE_TABLE_INIT };  // default / English-US fallback
static DWORD g_localeTable_1DBD144[9] = { F3_LOCALE_TABLE_INIT };  // English
static DWORD g_localeTable_1DBD168[9] = { F3_LOCALE_TABLE_INIT };  // German
static DWORD g_localeTable_1DBD18C[9] = { F3_LOCALE_TABLE_INIT };  // French
static DWORD g_localeTable_1DBD1B0[9] = { F3_LOCALE_TABLE_INIT };  // Spanish
static DWORD g_localeTable_1DBD1D4[9] = { F3_LOCALE_TABLE_INIT };  // Italian
static DWORD g_localeTable_1DBD1F8[9] = { F3_LOCALE_TABLE_INIT };  // Dutch
static DWORD g_localeTable_1DBD21C[9] = { F3_LOCALE_TABLE_INIT };  // Norwegian
static DWORD g_localeTable_1DBD240[9] = { F3_LOCALE_TABLE_INIT };  // Swedish
static DWORD g_localeTable_1DBD264[9] = { F3_LOCALE_TABLE_INIT };  // Turkish
static DWORD g_localeTable_1DBD288[9] = { F3_LOCALE_TABLE_INIT };  // Polish
static DWORD g_localeTable_1DBD2AC[9] = { F3_LOCALE_TABLE_INIT };  // Finnish
static DWORD g_localeTable_1DBD2D0[9] = { F3_LOCALE_TABLE_INIT };  // Russian
static DWORD g_localeKeys[9]          = { F3_LOCALE_TABLE_INIT };  // 0x1DBD2F4: key table
static DWORD g_localeDefault[9]       = { F3_LOCALE_TABLE_INIT };  // 0x20B6078: not-found default

#undef F3_LOCALE_TABLE_INIT

// ---------------------------------------------------------------------------
//  g_dword_1DBD010 / g_dword_1DBD014   (0x1DBD010 / 0x1DBD014, .data)
//
//  The two localized-string ID keys for the "wrong executable" message box
//  (title = _1DBD010, body = _1DBD014). .data-initialized to 0xFFFFFFFF (the
//  runtime "not yet set" sentinel) and filled in at static-init time by the
//  LocaleInit object below. The original does this in the static constructors
//  sub_1A5B5F0 / sub_1A5B620, which the CRT's __initterm runs before
//  main/WinMain (see locale_static_ctor_callpath.md). External linkage so this
//  stub can write them; consumed by GameThread (engine/gamethread.cpp).
// ---------------------------------------------------------------------------
DWORD g_dword_1DBD010 = 0xFFFFFFFF;   // 0x1DBD010
DWORD g_dword_1DBD014 = 0xFFFFFFFF;   // 0x1DBD014

// ---------------------------------------------------------------------------
//  LocaleInit -- static global constructor  (see locale_static_ctor_callpath.md)
//
//  In the original, the per-LCID localized-string tables + the 9-entry key
//  table + the per-message ID keys are all filled in by C-style static global
//  constructors that the CRT's __initterm walks at process start, *before*
//  main/WinMain. A namespace-scope object with a non-trivial constructor
//  reproduces exactly that timing in this build: its constructor runs during
//  static initialization (before WinMain), so the tables are populated before
//  any GetLocaleEntry/GetLocalizedString call can read them.
//
//  STUB -- populates just enough to render the "wrong executable" box:
//    * the key table (g_localeKeys, 0x1DBD2F4) with the 9 string-name hashes
//    * the two "wrong executable" ID keys (g_dword_1DBD010 / g_dword_1DBD014)
//    * every per-LCID string table + the not-found default, all pointed at the
//      same English strings (so any user LCID returns a valid entry)
//  TODO (add afterwards): the other per-message ID globals (dword_1DBDA8x /
//  0x20FC8Ex, ...) and the real per-locale wide string blocks (the sub_1A00310
//  shared-slot blocks written by sub_1A5BE60/sub_1A5BF10/...). Those are still
//  the 0xFFFFFFFF sentinel.
// ---------------------------------------------------------------------------
static DWORD LocaleNameHash(const char *s)   // seed 0x811C9DC5, prime 0x01000193
{
    DWORD v0 = 0x811C9DC5u;
    for (; *s; ++s)
        v0 = (DWORD)(unsigned char)*s ^ (0x01000193u * v0);
    return v0;
}

// English strings for the 9 key-table entries (sub_1A5BDB0, table 0x1DBD120).
// The original "Games for Windows \u2013 LIVE" uses an en-dash (U+2013); kept
// ASCII here as a stub.
static const WCHAR *const g_localeStrings_ENUS[9] = {
    L"OK",
    L"Quit",
    L"Sign in required",
    L"To play this game, you must be signed in to Games for Windows - LIVE. Do you want to sign in?",
    L"Improper shutdown detected - if this persists, please check the readme file.",
    L"Error",
    L"Direct3D failed to initialise. Please check your system settings and video drivers.",
    L"Wrong executable",
    L"You cannot run the game directly from Fable3.exe. Please use FableLauncher.exe in the install directory to launch the game.",
};

static void LocaleInit_Run()
{
    // Key table dword_1DBD2F4 (sub_1A5BC00): the 9 string-name hashes.
    static const char *const keys[9] = {
        "GUI_OK", "GUI_QUIT", "GUI_SIGN_IN_REQUIRED_TITLE", "GUI_SIGN_IN_REQUIRED",
        "GUI_IMPROPER_SHUTDOWN_ERROR", "GUI_ERROR", "GUI_DIRECTX_INITIALISE_ERROR",
        "GUI_WRONG_EXECUTABLE_NAME", "GUI_WRONG_EXECUTABLE_DESC",
    };
    for (int i = 0; i < 9; ++i)
        g_localeKeys[i] = LocaleNameHash(keys[i]);

    // "wrong executable" message-box ID keys (sub_1A5B5F0 / sub_1A5B620).
    g_dword_1DBD010 = g_localeKeys[7];   // GUI_WRONG_EXECUTABLE_NAME
    g_dword_1DBD014 = g_localeKeys[8];   // GUI_WRONG_EXECUTABLE_DESC

    // Point every per-LCID string table + the not-found default at the same
    // English strings so GetLocaleEntry returns a valid entry for any LCID.
    // GetLocalizedString reads *cell then *(that); each cell is therefore the
    // address of a `const WCHAR *` slot, not the string pointer itself.
    static DWORD *const tables[] = {
        (DWORD *)g_localeTable_1DBD120, (DWORD *)g_localeTable_1DBD144,
        (DWORD *)g_localeTable_1DBD168, (DWORD *)g_localeTable_1DBD18C,
        (DWORD *)g_localeTable_1DBD1B0, (DWORD *)g_localeTable_1DBD1D4,
        (DWORD *)g_localeTable_1DBD1F8, (DWORD *)g_localeTable_1DBD21C,
        (DWORD *)g_localeTable_1DBD240, (DWORD *)g_localeTable_1DBD264,
        (DWORD *)g_localeTable_1DBD288, (DWORD *)g_localeTable_1DBD2AC,
        (DWORD *)g_localeTable_1DBD2D0, (DWORD *)g_localeDefault,
    };
    for (unsigned t = 0; t < sizeof(tables) / sizeof(tables[0]); ++t)
        for (int i = 0; i < 9; ++i)
            tables[t][i] = (DWORD)&g_localeStrings_ENUS[i];
}

namespace {
struct LocaleInit {
    LocaleInit() { LocaleInit_Run(); }
};
LocaleInit g_localeInit;   // <- constructor runs at static init, before main/WinMain
}

// ============================================================
//  GetLocaleEntry  (0x006195C0 - 0x00619850)  -- per-LCID localized-string
//  entry lookup
//  [NOT byte-identical] refs the .data locale/key tables (0x01DBD120..0x01DBD2F4)
//  and the not-found default table (0x020B6078) at their original high VAs
//  (not present in this build), plus an indirect IAT call to
//  GetUserDefaultLCID (0x01AD...) and MSVC switch jump tables.
//
//  int * GetLocaleEntry(int key)
//
//  Search the 9-entry key table (dword_1DBD2F4) for `key`; if absent, return
//  the default entry table (dword_20B6078). Otherwise pick one of 13 per-LCID
//  string tables by the current user locale (GetUserDefaultLCID) and return a
//  pointer into that table at the matched entry (table + index). The returned
//  entry is a `const WCHAR **` consumed by GetLocalizedString (0x19FF570).
//
//  The LCID -> table decision tree below is a faithful transcription of the
//  original cmp/switch ladder (verified against the disassembly). `table` is
//  initialized to the default table so every LCID resolves to a valid entry.
// ============================================================
int *GetLocaleEntry(int key)
{
    int i = 0;
    while (key != g_localeKeys[i])
    {
        if ((unsigned int)++i >= 9)
            return (int *)g_localeDefault;    // 0x20B6078
    }

    DWORD           lcid   = GetUserDefaultLCID();
    const DWORD    *table  = g_localeTable_1DBD120;   // default fallback

    if (lcid <= 0x804)
    {
        if (lcid != 2052)                                  // 0x0804
        {
            switch (lcid)
            {
            case 0x404:  table = g_localeTable_1DBD144; break;
            case 0x405:  table = g_localeTable_1DBD168; break;
            case 0x407:  table = g_localeTable_1DBD1B0; break;
            case 0x40A:  table = g_localeTable_1DBD2AC; break;
            case 0x40C:  table = g_localeTable_1DBD18C; break;
            case 0x40E:  table = g_localeTable_1DBD1D4; break;
            case 0x410:  table = g_localeTable_1DBD1F8; break;
            case 0x411:  table = g_localeTable_1DBD21C; break;
            case 0x412:  table = g_localeTable_1DBD240; break;
            case 0x415:  table = g_localeTable_1DBD264; break;
            case 0x419:  table = g_localeTable_1DBD288; break;
            default:     table = g_localeTable_1DBD120; break;
            }
        }
        else
            table = g_localeTable_1DBD144;                 // 0x0804 -> English
    }
    else if (lcid > 0x200C)
    {
        if (lcid > 0x380C)
        {
            if (lcid > 0x4C0A)
            {
                if (lcid <= 0x580A)
                {
                    if (lcid != 22538 && lcid != 20490 && lcid != 21514)   // 0x580A/0x500A/0x540A
                        table = g_localeTable_1DBD120;
                    else
                        table = g_localeTable_1DBD2D0;
                }
                else    // lcid > 0x580A
                    table = (lcid == 58380) ? g_localeTable_1DBD18C   // 0xE40C
                                            : g_localeTable_1DBD120;
            }
            else        // 0x380C < lcid <= 0x4C0A
            {
                if (lcid == 19466)                                 // 0x4C0A
                    table = g_localeTable_1DBD2D0;
                else if (lcid > 0x400A)
                {
                    if (lcid != 17418 && lcid != 18442)            // 0x440A/0x480A
                        table = g_localeTable_1DBD120;
                    else
                        table = g_localeTable_1DBD2D0;
                }
                else        // 0x380C < lcid <= 0x400A
                {
                    if (lcid == 16394 || lcid - 15370 == 0)        // 0x400A / 0x3C0A
                        table = g_localeTable_1DBD2D0;
                    else
                        table = (lcid - 15370 == 2) ? g_localeTable_1DBD18C  // 0x3C0C
                                                    : g_localeTable_1DBD120;
                }
            }
        }
        else        // 0x200C < lcid <= 0x380C
        {
            if (lcid == 14348)                                     // 0x380C
                table = g_localeTable_1DBD18C;
            else if (lcid > 0x2C0C)
            {
                if (lcid > 0x340A)
                {
                    if (lcid == 13324)                             // 0x340C
                        table = g_localeTable_1DBD18C;
                    else if (lcid != 14346)                        // 0x380A
                        table = g_localeTable_1DBD120;
                    else
                        table = g_localeTable_1DBD2D0;
                }
                else        // 0x2C0C < lcid <= 0x340A
                {
                    if (lcid == 13322 || lcid - 12298 == 0)        // 0x340A / 0x300A
                        table = g_localeTable_1DBD2D0;
                    else
                        table = (lcid - 12298 == 2) ? g_localeTable_1DBD18C  // 0x300C
                                                    : g_localeTable_1DBD120;
                }
            }
            else        // 0x200C < lcid <= 0x2C0C
            {
                if (lcid == 11276)                                 // 0x2C0C
                    table = g_localeTable_1DBD18C;
                else if (lcid > 0x280A)
                {
                    if (lcid == 10252)                             // 0x280C
                        table = g_localeTable_1DBD18C;
                    else if (lcid != 11274)                        // 0x2C0A
                        table = g_localeTable_1DBD120;
                    else
                        table = g_localeTable_1DBD2D0;
                }
                else        // 0x200C < lcid <= 0x280A
                {
                    if (lcid == 10250 || lcid - 9226 == 0)         // 0x280A / 0x240A
                        table = g_localeTable_1DBD2D0;
                    else
                        table = (lcid - 9226 == 2) ? g_localeTable_1DBD18C   // 0x240C
                                                   : g_localeTable_1DBD120;
                }
            }
        }
    }
    else        // 0x804 < lcid <= 0x200C
    {
        if (lcid == 8204)                                          // 0x200C
            table = g_localeTable_1DBD18C;
        else if (lcid > 0x100A)
        {
            if (lcid > 0x180A)
            {
                if (lcid > 0x1C0C)
                {
                    if (lcid != 8202)                              // 0x200A
                        table = g_localeTable_1DBD120;
                    else
                        table = g_localeTable_1DBD2D0;
                }
                else        // 0x180A < lcid <= 0x1C0C
                {
                    if (lcid == 7180 || lcid == 6156)              // 0x1C0C/0x180C
                        table = g_localeTable_1DBD18C;
                    else if (lcid != 7178)                         // 0x1C0A
                        table = g_localeTable_1DBD120;
                    else
                        table = g_localeTable_1DBD2D0;
                }
            }
            else if (lcid != 6154)                                 // 0x180A
            {
                if (lcid <= 0x1407)
                {
                    switch (lcid)
                    {
                    case 0x1407: table = g_localeTable_1DBD1B0; break;
                    case 0x100C: table = g_localeTable_1DBD18C; break;
                    case 0x1404: table = g_localeTable_1DBD144; break;
                    default:     table = g_localeTable_1DBD120; break;
                    }
                }
                else        // 0x1407 < lcid < 0x180A
                {
                    if (lcid == 5130)                              // 0x140A
                        table = g_localeTable_1DBD2D0;
                    else
                        table = (lcid - 5130 == 2) ? g_localeTable_1DBD18C   // 0x140C
                                                   : g_localeTable_1DBD120;
                }
            }
            else            // lcid == 0x180A
                table = g_localeTable_1DBD2D0;
        }
        else if (lcid == 4106)                                     // 0x100A
            table = g_localeTable_1DBD2D0;
        else if (lcid > 0xC04)
        {
            if (lcid <= 0xC0C)
            {
                if (lcid != 3084)                                  // 0xC0C
                {
                    if (lcid == 3079)                              // 0xC07
                        table = g_localeTable_1DBD1B0;
                    else if (lcid - 3079 == 3)                     // 0xC0A
                        table = g_localeTable_1DBD2AC;
                    else
                        table = g_localeTable_1DBD120;
                }
                else
                    table = g_localeTable_1DBD18C;                 // 0xC0C
            }
            else        // 0xC0C < lcid <= 0x100A
            {
                if (lcid == 4100)                                  // 0x1004
                    table = g_localeTable_1DBD144;
                else if (lcid - 4100 == 3)                         // 0x1007
                    table = g_localeTable_1DBD1B0;
                else
                    table = g_localeTable_1DBD120;
            }
        }
        else if (lcid == 3076)                                     // 0xC04
            table = g_localeTable_1DBD144;
        else        // 0x804 < lcid < 0xC04
        {
            switch (lcid)
            {
            case 0x807: table = g_localeTable_1DBD1B0; break;
            case 0x80A: table = g_localeTable_1DBD2D0; break;
            case 0x80C: table = g_localeTable_1DBD18C; break;
            case 0x810: table = g_localeTable_1DBD1F8; break;
            case 0x819: table = g_localeTable_1DBD288; break;
            default:    table = g_localeTable_1DBD120; break;
            }
        }
    }

    return (int *)(table + i);
}
