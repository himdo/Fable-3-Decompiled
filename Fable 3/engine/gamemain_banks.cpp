// =============================================================
//  Fable 3 (Fable3.exe) - frontend run module (RunFrontEnd, 0x61CB70)
//
//  This file is part of the gamemain.cpp split: each file owns one
//  functional area (see engine/gamemain.h for the public API).
// =============================================================


#include <stdio.h>
#include "gamemain.h"
#include "gamemain_internal.h"
#include "luavm.h"
#include "xlip.h"
#include "banktree.h"
#include "namemap.h"
#include "subnode.h"
#include "common/common.h"
#include "engine/engine.h"
#include "gameengine.h"
#include "gamethread.h"
#include "manager.h"
#include "netinit.h"
#include "save/save.h"
#include "worker.h"
#include "xlive.h"
#include <windows.h>
#include <objbase.h>
#include <process.h>
#include <wchar.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <setjmp.h>
#include <wctype.h>
#include <mbstring.h>
#include <stdlib.h>
#include <math.h>
#include <float.h>
#include <intrin.h>
#include <time.h>
#include <direct.h>
#include <stdexcept>
#include <d3d9.h>


// ============================================================
//  Forward declarations for helpers defined further down in this file that
//  the Permanent Bank Mounter thread (MountPermanentBanks, below) drives:
//  the 36-byte F3WString heap-buffer drop idiom, the global file-subsystem
//  getter (sub_1801C20), the VFS-config load (sub_1801580), and the
//  placeholder vtable slot-0 release (the stub-constructed member objects).
// ============================================================
extern void  F3WStringFree(F3WString *s);

extern void  FileSubsysLoadVfsConfig(void *fs, void *path);

extern void  F3StubRelease(void *obj, int freeIt);


//  CsGuardAcquire  (0x1A22460 pair: 0x1A22480 - 0x1A224B6)  -- enter a
//  critical section into a local guard: store the section, then either
//  TryEnterCriticalSection (the held flag = success) or the blocking
//  EnterCriticalSection (the held flag = 1).  The original is thiscall +
//  retn 8 (guard in ECX, section + flag on the stack); here a plain free
//  function per project convention.  [NOT byte-identical] refs the
//  Enter / TryEnter IAT slots at their original high VAs.
extern F3CsGuard CsGuardAcquire(F3CsGuard *g, CRITICAL_SECTION *cs, char tryIt)
{
    g->cs = cs;
    if (tryIt != 0)
        g->held = (TryEnterCriticalSection(cs) != 0);
    else
    {
        EnterCriticalSection(cs);
        g->held = 1;
    }
    return *g;
}


//  CsGuardRelease  (0x1A22460 - 0x1A22478)  -- leave the guard's section
//  when the held flag is set and clear the flag.  [NOT byte-identical]
//  refs the Leave IAT slot at its original high VA.
extern void CsGuardRelease(F3CsGuard *g)
{
    if (g->held != 0)
    {
        LeaveCriticalSection(g->cs);
        g->held = 0;
    }
}


//  CsGuardLeave  (sub_1_1A22430, 0x1A22440 - 0x1A22458, 24 B)  -- the
//  byte-twin of CsGuardRelease (0x1A22460): leave the guard's section when
//  the held flag is set and clear the flag.  The EngineLockWorkerJoin
//  engine-lock worker-join step drops the caller's guard through this slot
//  before blocking on the worker's join event (and re-enters through
//  CsGuardEnter below).  [NOT byte-identical] refs the Leave IAT slot at its
//  original high VA.  IDA renamed sub_1_1A22430 -> CsGuardLeave.
extern void CsGuardLeave(F3CsGuard *g)
{
    if (g->held != 0)
    {
        LeaveCriticalSection(g->cs);
        g->held = 0;
    }
}


//  CsGuardEnter  (sub_1_1A22410, 0x1A22420 - 0x1A22438, 24 B)  -- the
//  blocking re-enter of an existing guard: when the held flag is clear,
//  EnterCriticalSection the guard's section and set the flag (the
//  CsGuardAcquire blocking path without the section store / tryIt flag).
//  EngineLockWorkerJoin re-enters the caller's guard through it after its
//  WaitForSingleObject join returns.  [NOT byte-identical] refs the Enter
//  IAT slot at its original high VA.  IDA renamed sub_1_1A22410 ->
//  CsGuardEnter.
extern void CsGuardEnter(F3CsGuard *g)
{
    if (g->held == 0)
    {
        EnterCriticalSection(g->cs);
        g->held = 1;
    }
}


//  SlotPairSet  (0x61FDE0 - 0x61FE34)  -- atomically swap the 8-byte
//  { value, 12-byte wrapper } slot pair: drop a reference on the current
//  wrapper (running its { refcount, dtor, obj } destructor block + LHFree
//  when the last reference goes), store the new pair, and take a reference
//  on the new wrapper.  The original is thiscall + retn 4 (the slot in
//  ECX, the { value, wrapper } pointer on the stack); here a plain free
//  function.  [NOT byte-identical] refs the InterlockedDecrement /
//  InterlockedIncrement IAT slots at their original high VAs.
static void *SlotPairSet(void *slot, void **pair)
{
    void *value    = pair[0];
    void *wrapper  = pair[1];
    void *curWrap  = *(void **)((char *)slot + 4);
    if (curWrap != wrapper)
    {
        if (curWrap != 0 && InterlockedDecrement((volatile LONG *)curWrap) == 0)
        {
            (*(void (*)(void *))(*(void **)((char *)curWrap + 4)))(
                *(void **)((char *)curWrap + 8));
            LHFree(curWrap);
        }
        *(void **)slot          = value;
        *(void **)((char *)slot + 4) = wrapper;
        if (wrapper != 0)
            InterlockedIncrement((volatile LONG *)wrapper);
    }
    return slot;
}


// F3InvalidParam (defined lower, in the sorted-map cluster) is the no-op
// stand-in for the original's CRT __invalid_parameter_noinfo() debug-iterator
// checks; forward-declare it so the bank string-collection destructor below
// can use it.
void F3InvalidParam(void);


//  BankStringsDtor  (0x624B10 - 0x624BEC)  -- the bank container's +0x1C
//  string-collection destructor (the InitBankStringCollection init counterpart).  Frees
//  every non-null element of the element array (each element's +0x0C data
//  buffer first, then the element itself), then the element array, the +0x1C
//  self-tag block, the +0x10 block, and the +0x04 self-tag block, zeroing the
//  array / block fields.  thiscall (obj in ECX).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to LHFree
//  and the __invalid_parameter_noinfo IAT slot).
//
//  void BankStringsDtor(void *obj)
//
//  obj (the +0x1C member, 0x3C bytes) is the MSVC debug-mode dynamic array:
//  +0x04 a self-referencing 4-byte tag block (freed unconditionally), +0x10..
//  +0x18 a block (freed when non-null, then zeroed), +0x1C a self-referencing
//  4-byte tag block (freed unconditionally, the array-manager deref in the
//  per-element bounds checks), +0x28 / +0x2C the element-array start / end,
//  +0x30 zeroed.  Each element (a DWORD in the array) is a pointer to a heap
//  object whose +0x0C holds a separately-allocated data buffer.
static void BankStringsDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;

    // The element-array bounds (a debug-iterator invariant; the original
    // __invalid_parameter_noinfo's and continues on a violation).
    if (o[0x28 / 4] > o[0x2C / 4])
        F3InvalidParam();

    DWORD arrStart = o[0x28 / 4];
    DWORD arrEnd   = o[0x2C / 4];
    DWORD tag      = o[0x1C / 4];       // the self-tag block, captured at entry

    for (DWORD i = arrStart; ; i += 4)
    {
        if (o[0x28 / 4] > o[0x2C / 4])
            F3InvalidParam();
        if (tag == 0 || tag != o[0x1C / 4])
            F3InvalidParam();
        if (i == arrEnd)
            break;

        // The tag-block deref (the null branch is the error path).
        DWORD m;
        if (tag != 0)
            m = *(DWORD *)tag;
        else
        {
            F3InvalidParam();
            m = 0;
        }
        if (i >= *(DWORD *)(m + 0x10))
            F3InvalidParam();

        DWORD el = *(DWORD *)i;
        if (el != 0)
        {
            LHFree((void *)(*(DWORD *)(el + 0x0C)));   // the element's data buffer
            LHFree((void *)el);
        }

        DWORD m2;
        if (tag != 0)
            m2 = *(DWORD *)tag;
        else
        {
            F3InvalidParam();
            m2 = 0;
        }
        if (i >= *(DWORD *)(m2 + 0x10))
            F3InvalidParam();
    }

    if (arrStart != 0)
        LHFree((void *)arrStart);
    o[0x28 / 4] = 0;
    o[0x2C / 4] = 0;
    o[0x30 / 4] = 0;
    LHFree((void *)o[0x1C / 4]);       // the self-tag block (unconditional)

    DWORD block = o[0x10 / 4];
    if (block != 0)
        LHFree((void *)block);
    o[0x10 / 4] = 0;
    o[0x14 / 4] = 0;
    o[0x18 / 4] = 0;

    LHFree((void *)o[0x04 / 4]);       // the +0x04 self-tag block (unconditional)
}


//  DestroyBankContainer  (0x626EF0 - 0x62700C)  -- the 240-byte bank
//  container's destructor (the InitBankContainer counterpart): reset the
//  three word-collections (+0xCC via BankTreeEraseRange, +0x94 via
//  NameMapEraseRange, +0x74 via SubNodeEraseRange), each followed by the LHFree of
//  the +0x18 sentinel node + the +0x0 head node and the +0x18 / +0x1C zero; DeleteCritical
//  Section the +0xB4 section; free the +0x68 word (when non-null) and zero
//  +0x68 / +0x6C / +0x70; free the +0x5C back-reference node; clear the
//  +0x1C string collection (BankStringsDtor); free the +0x04 string buffer
//  when +0x18 >= 0x10, and reset +0x14 = 0 / +0x18 = 0x0F / the +0x04 flag = 0.
//  thiscall (obj in ECX).  [NOT byte-identical] placement-dependent (the
//  E8 calls) and refs the LHFree / DeleteCriticalSection high-VA slots.
extern void DestroyBankContainer(void *obj)
{
    char *o = (char *)obj;
    DWORD *w = (DWORD *)o;

    // +0xCC word-collection (the bank-tree range erase, cleared to empty).
    {
        DWORD tmp[2];
        void *head = *(void **)(o + 0xCC);          // the tree's head node
        void *sent = *(void **)(o + 0xE4);          // the tree's sentinel node
        BankTreeEraseRange(o + 0xCC, tmp, head, *(void **)(sent), head, sent);
        LHFree((void *)w[0xE4 / 4]);
        LHFree((void *)w[0xCC / 4]);
        w[0xE4 / 4] = 0;
        w[0xE8 / 4] = 0;
    }
    DeleteCriticalSection((CRITICAL_SECTION *)(o + 0xB4));

    // +0x94 word-collection (the u32 -> name map range erase, cleared to
    // empty).
    {
        DWORD tmp[2];
        void *head = *(void **)(o + 0x94);          // the tree's head node
        void *sent = *(void **)(o + 0xAC);          // the tree's sentinel node
        NameMapEraseRange(o + 0x94, tmp, head, *(void **)(sent), head, sent);
        LHFree((void *)w[0xAC / 4]);
        LHFree((void *)w[0x94 / 4]);
        w[0xAC / 4] = 0;
        w[0xB0 / 4] = 0;
    }

    // +0x74 word-collection (the SubNode range erase, cleared to empty).
    {
        DWORD tmp[2];
        void *head = *(void **)(o + 0x74);          // the tree's head node
        void *sent = *(void **)(o + 0x8C);          // the tree's sentinel node
        SubNodeEraseRange(o + 0x74, tmp, head, *(void **)(sent), head, sent);
        LHFree((void *)w[0x8C / 4]);
        LHFree((void *)w[0x74 / 4]);
        w[0x8C / 4] = 0;
        w[0x90 / 4] = 0;
    }

    if (w[0x68 / 4] != 0)
        LHFree((void *)w[0x68 / 4]);
    w[0x68 / 4] = 0;
    w[0x6C / 4] = 0;
    w[0x70 / 4] = 0;
    LHFree((void *)w[0x5C / 4]);

    BankStringsDtor(o + 0x1C);
    if (w[0x18 / 4] >= 0x10u)
        LHFree((void *)w[4 / 4]);
    w[0x14 / 4] = 0;
    w[0x18 / 4] = 0x0F;
    o[4] = 0;
}


//  ReleaseBankObject  (0x627060 - 0x62707B)  -- the 12-byte wrapper block's
//  stored destructor for the bank container: destroy the container
//  (DestroyBankContainer) and LHFree it.  cdecl (the container pointer on
//  the stack).
static void ReleaseBankObject(void *obj)
{
    if (obj != 0)
    {
        DestroyBankContainer(obj);
        LHFree(obj);
    }
}


// ============================================================
//  LHSFS::CLegacyMemoryFile (16 bytes: { vtable, wide-path slot, open-file
//  handle, +0xC word }) -- the ctor (sub_17FE8B0), the open-setup
//  (sub_17FE290, vtable slot 1), the deleting dtor (sub_18004B0, vtable
//  slot 0), and the LHVFS file-system singletons / object classes they
//  reach.  The deep IFile resolve/read chain (the CFileSystem singletons,
//  sub_18A9440, the wrapper's vt[4] path resolve) is out of scope and
//  stubbed below -- the resolve stub hands back a null source, so the file
//  handle stays unset (the video never opens, as before).
// ============================================================

// 0x1E2D7B0: the global file-system object's init flag (bit 0 = first use).
extern BYTE  g_FileSystemFlags = 0;


//  __stdcall like every other g_CFileDataInputStreamVtable slot (crash #24:
//  the cdecl form ended in a bare `retn`, so the two pushed arguments of the
//  ReadMarkerFloat vt[1] dispatch were never popped and the function's final
//  `retn` consumed a stack local as the return address, jumping into the stack).
static unsigned int __stdcall StreamWindowAdvance(void *stream, unsigned int a2);


//  FileDataInputStreamCounter  (0x502580 - 0x502583) -- the stream object's
//  vtable slot 2: return the +0x04 byte counter (thiscall in the original,
//  result in EAX).  The refill / give-up slots below read their position
//  through it, so it is spelled out here rather than re-read inline.
static int WINAPI FileDataInputStreamCounter(void *self)
{
    return (int)((DWORD *)self)[1];                       // +0x04
}


//  FileDataInputStreamRefill  (0x1891260 - 0x18912B5) -- the stream object's
//  vtable slot 7, the refill step behind StreamBufferRead's refill loop.  It
//  takes the current +0x04 counter position, computes how many bytes are left
//  in the source window (+0x08 minus the position) and clamps that against the
//  +0x24 buffer size, handing the result back through the out-count param and
//  the buffer pointer through the out-data param (which is the +0x20 buffer the
//  ctor allocated).  Both halves go through the legacy-file object stored at
//  +0x1C: its vtable slot 5 (offset 0x14, CLegacyMemoryFileSetCounter) seeks to
//  the position, then its vtable slot 3 (offset 0x0C, CLegacyMemoryFileReadChunk)
//  fills the buffer.  Returns the buffer pointer.
//
//  Convention: like Win32FileSystemOpen in engine/gamemain_filesys.cpp the slot
//  takes the object as its first argument and is WINAPI (stdcall), so the
//  vtable below is dispatched with stdcall pointers rather than the original's
//  __thiscall -- the same form FileDataInputStreamDtor already uses for vt[2].
static int WINAPI FileDataInputStreamRefill(void *self, DWORD **outData, int *outCount)
{
    DWORD *o   = (DWORD *)self;
    int    pos = FileDataInputStreamCounter(self);        // vt[2]: the +0x04 counter
    int    avail = (int)o[2] - pos;                       // +0x08 - position
    int    count;

    if (avail < (int)o[9])                                // fits inside the +0x24 window
        count = avail;
    else
        count = (int)o[9];
    *outCount = count;

    void *file = (void *)o[7];                            // the +0x1C legacy-file object
    ((void (__thiscall *)(void *, int))F3_VT(file)[5])(file, pos);          // SetCounter
    ((void (__thiscall *)(void *, DWORD *, int, int))F3_VT(file)[3])(file,
            (DWORD *)o[8], count, 0);                     // ReadChunk

    DWORD data = (DWORD)o[8];                             // +0x20: the read buffer
    *outData = (DWORD *)data;
    return (int)data;
}


//  FileDataInputStreamRequestFits  (0x1891040 - 0x502588) -- the stream object's
//  vtable slot 8, the request-check slot StreamBufferRead consults before it
//  refills: the request must fit the +0x24 buffer size.
static int WINAPI FileDataInputStreamRequestFits(void *self, int request)
{
    return (request < (int)((DWORD *)self)[9]) ? 1 : 0;
}


//  FileDataInputStreamGiveUp  (0x1891230 - 0x1891260) -- the stream object's
//  vtable slot 9, invoked when the request-check slot says the request cannot
//  be served from the window: seek the legacy-file object to the current
//  position and read straight into the caller's destination buffer, bypassing
//  the internal window entirely.  Returns the read slot's result.
static int WINAPI FileDataInputStreamGiveUp(void *self, void *dst, int count)
{
    DWORD *o    = (DWORD *)self;
    int    pos  = FileDataInputStreamCounter(self);       // vt[2]
    void  *file = (void *)o[7];

    ((void (__thiscall *)(void *, int))F3_VT(file)[5])(file, pos);          // SetCounter
    return ((int (__thiscall *)(void *, void *, int, int))F3_VT(file)[3])(file,
            dst, count, 0);                                            // ReadChunk
}


// The NFile::CFileDataInputStream vftable (0x1BF90CC).  Slots 1-3 and 7-9 are
// the ones the stream actually dispatches (StreamBufferRead drives 7/8/9 and
// the ctor drives the legacy file's 9/7 directly); slots 0 and 4-6 belong to
// the deep stream-object chain (sub_5C6F50 / sub_1893FB0 / sub_1893560 /
// sub_18938C0); the chain's sub_1893DA0 member is implemented as
// PumpStreamChunksToMemoryOutput (engine/gamemain_gui.cpp).
//
// Convention: every slot takes the object as its first argument and is WINAPI
// (stdcall) -- see the FileDataInputStreamRefill note -- so StreamBufferRead
// dispatches through stdcall pointers rather than the original's __thiscall.
static void *g_CFileDataInputStreamVtable[10] =
{
    0,                              // 0  sub_5C6F50 (scalar deleting dtor) -- unused
    (void *)StreamWindowAdvance,    // 1  0x1891170
    (void *)FileDataInputStreamCounter,        // 2  0x502580
    (void *)FileDataInputStreamDtor,           // 3  0x18917A0
    0,                              // 4  sub_1893FB0 -- deep chain, stubbed
    0,                              // 5  sub_1893560 -- deep chain, stubbed
    0,                              // 6  sub_18938C0 -- deep chain, stubbed
    (void *)FileDataInputStreamRefill,         // 7  0x1891260
    (void *)FileDataInputStreamRequestFits,    // 8  0x1891040
    (void *)FileDataInputStreamGiveUp          // 9  0x1891230
};

static void *g_NToolsCBaseClassVtable[10]    = { 0 };    // 0x1AF6E74


//  StreamWindowAdvance  (0x1891170 - 0x18911BF)  -- the stream-window advance
//  over the 40-byte NFile::CFileDataInputStream object (the window-reset
//  idiom): given a new absolute offset a2, either shifts the stream window
//  forward -- the data pointer (+0x0C) advances by (a2 - the +0x04 counter),
//  the remaining count (+0x14) shrinks, and the counter (+0x04) becomes a2 --
//  when the buffer is non-null and a2 lies within [+0x10, +0x04 + +0x14], or
//  resets the window (+0x0C / +0x10 / +0x14 -> 0, +0x04 -> a2) otherwise.
//  Returns the pre-call +0x0C (the buffer pointer, or the new data pointer in
//  the accept branch); the caller drops it.  [NOT byte-identical] (the C++
//  body's operand order / register allocation differs from the original prologue
//  and refs no high-VA globals beyond the object layout).  __stdcall: vtable
//  slot 1 is dispatched through stdcall casts (the original is thiscall with
//  `retn 4`; crash #24 made the cdecl form leak the two pushed arguments).
static unsigned int __stdcall StreamWindowAdvance(void *stream, unsigned int a2)
{
    DWORD *o = (DWORD *)stream;
    unsigned int result = o[3];                                     // +0x0C: the data pointer
    if (result != 0 && a2 >= o[4] && a2 <= o[1] + o[5])             // +0x10 <= a2 <= +0x04 + +0x14
    {
        unsigned int v3 = o[1];                                     // +0x04: the counter
        unsigned int v4 = v3 + o[5];                                // the window end
        o[5] = v4 - a2;                                            // +0x14: the remaining count
        result = a2 + result - v3;                                  // +0x0C: the new data pointer
        o[3] = result;                                              // +0x0C
        o[1] = a2;                                                  // +0x04: the new counter
    }
    else
    {
        o[3] = 0;                                                   // +0x0C
        o[4] = 0;                                                   // +0x10
        o[5] = 0;                                                   // +0x14
        o[1] = a2;                                                  // +0x04
    }
    return result;
}


//  FileDataInputStreamCtor  (0x1892420 - 0x1892496)  -- the NFile::CFileDataInputStream
//  read-buffer ctor: zero the object, install the CFileDataInputStream vftable
//  and the legacy-file object pointer (+0x1C), and -- when size > 0 -- allocate
//  the size-byte read buffer through LHAlloc, store it at +0x20 / +0x24, dispatch
//  the legacy-file object's vtable slot 9 (offset 0x24) and store the result at
//  +0x08, point +0x0C at the new buffer, reset the +0x04/+0x10/+0x14 counters,
//  and hand the legacy-file object's vtable slot 7 (offset 0x1C) result to
//  StreamWindowAdvance.  The stream object is discarded at the end of
//  OpenDataStreamFile (the wide-load + finalize steps run against it).
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc, the two
//  vt[9]/vt[7] thiscall dispatches, and the StreamWindowAdvance call) + refs
//  the CFileDataInputStream vftable placeholder at its .rdata VA.
static void *FileDataInputStreamCtor(void *stream, void *legacyFile, int size)
{
    DWORD *o = (DWORD *)stream;
    o[1] = 0;                                                       // +0x04
    o[2] = 0;                                                       // +0x08
    o[3] = 0;                                                       // +0x0C
    o[4] = 0;                                                       // +0x10
    o[5] = 0;                                                       // +0x14
    *(BYTE *)((BYTE *)stream + 24) = 0;                             // +0x18
    o[0] = (DWORD)g_CFileDataInputStreamVtable;                     // +0x00
    o[7] = (DWORD)legacyFile;                                       // +0x1C
    o[8] = 0;                                                       // +0x20
    o[9] = 0;                                                       // +0x24
    if (size > 0)
    {
        void *buffer = LHAlloc((unsigned int)size);                 // LHAlloc(size)
        o[8] = (DWORD)buffer;                                       // +0x20
        o[9] = (DWORD)size;                                         // +0x24
        // vt[9] is CLegacyMemoryFileGetLength (sub_17FDD50), a naked
        // thiscall (`mov ecx,[ecx+8]` first): the object must arrive in ECX,
        // so the slot is dispatched through a __thiscall pointer, not a
        // stdcall one -- a stdcall call leaves ECX undefined and the naked
        // body then dereferences stack garbage.
        // vt[9] (CLegacyMemoryFileGetLength, sub_17FDD50) is the one slot of
        // this vtable with no null guard: `mov ecx,[ecx+8] / mov eax,[ecx]`
        // walks straight into the inner CMemoryFile.  Slot 7 already tests its
        // own +8, so only this one needs the guard -- when the disk open found
        // nothing (no file-system root path on the wrapper, and the file is
        // not in the tree) the legacy file keeps its zeroed handle and the
        // length is simply 0, which is what an empty CMemoryFile would return.
        int v4 = (((DWORD *)legacyFile)[2] != 0)
                   ? (int)((int (__thiscall *)(void *))F3_VT(legacyFile)[9])(legacyFile)
                   : 0;
        o[3] = o[8];                                               // +0x0C = the buffer
        o[2] = (DWORD)v4;                                          // +0x08
        o[1] = 0;                                                   // +0x04
        o[4] = 0;                                                   // +0x10
        o[5] = 0;                                                   // +0x14
        // vt[7] is CLegacyMemoryFileGetCounter (sub_17FDD40), the same naked
        // thiscall reading ECX.
        int v5 = (int)((int (__thiscall *)(void *))F3_VT(legacyFile)[7])(legacyFile);   // vt[7] slice
        StreamWindowAdvance(stream, (unsigned int)v5);
    }
    return stream;
}



// OpenDataStreamFile  (0x1926050 - 0x1926119)  -- open the settings-directory
// "particle_bank.bnk" path (the slot's block data) as a data-stream file:
// build the ANSI shared slot from the path (or the empty default string when
// the slot is null), open it as an LHSFS::CLegacyMemoryFile (CLegacyMemoryFileCtor,
// sub_17FE8B0, mode 1 + flag 2), drop the local slot reference (the
// InterlockedDecrement-to-zero -> SharedBufferFree idiom), drop the global
// live-slot counter, then release the legacy-file object (ReleaseLegacyMemoryFile,
// sub_17FDE20) and return its result.  The stream-build step (FileDataInputStreamCtor,
// 0x1892420) is implemented here -- the 40-byte NFile::CFileDataInputStream object,
// the 0x8000-byte LHAlloc read buffer, and the vt[9] / vt[7] thiscall dispatches
// over the legacy-file object (vt[9] -> CLegacyMemoryFileGetLength, byte-identical,
// returns the inner file's +0x20 length -- 0 for the empty CMemoryFile this build
// constructs; vt[7] -> CLegacyMemoryFileGetCounter, byte-identical, returns +0xC) and
// the StreamWindowAdvance
// window-advance helper (0x1891170).  The wide-load step (WideLoadStream, 0x1922280)
// is implemented
// here -- its deep dispatch chain (BuildWideLoadBlock -- implemented over the
// stream pump sub_1893DA0 / StreamBufferRead /
// ReadMarkerFloat / WideLoadElementDispatch / WideLoadElementDispatch2 / WideLoadElementDispatch4 / WideLoadElementDispatch3 / OwnerListDestroy)
// keeps the stream-consuming path dormant.  The stream-object finalize
// step (FileDataInputStreamDtor, 0x18917A0) is implemented.  The stream object is
// local and discarded at the end of
// the function, so the stubs keep the call graph honest without fabricating
// the file reads.  The caller (MountPermanentBanks) discards the return value.
// [NOT byte-identical] placement-dependent (the E8 calls + the Interlocked
// Decrement IAT slot + the high-VA global g_Addend).
static LONG OpenDataStreamFile(F3SharedBuffer **pathSlot)
{
    const char *src = (*pathSlot != 0) ? (*pathSlot)->data : g_ShapeSpawnDefaultStr;   // empty default

    F3SharedBuffer *slot = 0;
    SetSharedSlot(&slot, src, -1);                                                     // sub_1A01CC0

    CLegacyMemoryFile v4;                                                               // the 16-byte object
    CLegacyMemoryFileCtor(&v4, &slot, 1, 2);                                            // sub_17FE8B0

    if (slot != 0)
    {
        if (InterlockedDecrement((volatile LONG *)&slot->refcount) <= 0 && slot != 0)
            SharedBufferFree(slot);
        slot = 0;
    }
    InterlockedDecrement(&g_Addend);                                                    // (0x2075C48)

    DWORD stream[10];                                                                   // the 40-byte stream object (discarded)
    FileDataInputStreamCtor(&stream, &v4, 0x8000);                                   // 0x1892420
    WideLoadStream(&stream);                                                             // 0x1922280
    stream[0] = (DWORD)g_CFileDataInputStreamVtable;                                     // the CFileDataInputStream vftable
    FileDataInputStreamDtor(&stream);                                                 // 0x18917A0
    stream[0] = (DWORD)g_NToolsCBaseClassVtable;                                         // the CBaseClass vftable (dead write)

    return ReleaseLegacyMemoryFile(&v4);                                                 // sub_17FDE20
}


//  FindBankCacheEntry  (0x622E70 - 0x622F16)  -- the bank-cache lookup over the
//  engine's +0xC8 sub-object (the 44-byte sentinel/head block + 4-byte head node +
//  the +0x1C count, the hash-keyed red-black tree the UpdateBankCacheEntry /
//  UpdateBankCacheSlot update side descends into): walks the tree keyed by the wide-string hash
//  (the dword at +0x0C of each node; the tree is empty at this point, so the
//  sentinel -- flagged by byte at +0x29 -- terminates the loop immediately) and
//  writes the {node, block} pair it finds into *out.  The mount path
//  (MountLipsyncBank) gates its work on that pair: out[0] must equal the +0xC8
//  node and out[1] must equal the block pointer.  [NOT byte-identical]
//  placement-dependent (the relative calls to F3InvalidParam / the tree walk).
static DWORD *FindBankCacheEntry(void *obj, DWORD *out, const int *hash)
{
    DWORD *sub = (DWORD *)obj;                  // the +0xC8 sub-object
    DWORD *block = (DWORD *)sub[6];             // the 44-byte sentinel block (+0x18)
    DWORD *node = block;                        // v6: the node this lookup last visited
    DWORD *cur = (DWORD *)(block[1]);           // v5: the second dword of the block (the sentinel, self-ref)

    while (*(BYTE *)((BYTE *)cur + 0x29) == 0)
    {
        if ((unsigned int)cur[3] >= (unsigned int)*hash)
        {
            node = cur;
            cur = (DWORD *)cur[0];
        }
        else
        {
            cur = (DWORD *)cur[2];
        }
    }

    DWORD v7 = sub[0];                           // the +0xC8 node (back-referencing)
    if (v7 == 0)
        F3InvalidParam();                        // original: __invalid_parameter_noinfo (no return)

    DWORD v13[2] = { v7, (DWORD)block };
    DWORD v14[2] = { v7, (DWORD)node };
    DWORD *v9;

    if (node == block || (unsigned int)*hash < (unsigned int)node[3])
        v9 = v13;
    else
        v9 = v14;

    out[0] = v9[0];
    out[1] = v9[1];
    return out;
}


//  BankCacheSlotReinit (0x571BB0) is defined below this block (the bank-cache
//  slot helper cluster); forward-declare it for the capacity reset.
static char BankCacheSlotReinit(DWORD *obj, unsigned int count);


//  BankCacheNodeCopy  (0x621AD0 - 0x621B0E)  -- the bank-cache node range copy:
//  for each source element (src .. srcEnd), store the pointer into the
//  destination and AddRef it through its vtable slot 1 (vt+4).  The (src == srcEnd)
//  early-out returns the destination unchanged.  Faithful to the disasm: dest may
//  be null (the copy is skipped, only the counters advance).  [NOT
//  byte-identical] placement-dependent (the relative E8 calls to the vt[1]
//  dispatch).
static DWORD *BankCacheNodeCopy(DWORD *src, DWORD *srcEnd, DWORD *dest)
{
    DWORD *v3 = src;
    if (v3 == srcEnd)
        return dest;
    DWORD *v4 = dest;
    do
    {
        if (v4 != 0)
        {
            DWORD v5 = *v3;
            *v4 = v5;
            if (v5 != 0)
                ((void (WINAPI *)(void *))F3_VT((void *)v5)[1])((void *)v5);   // AddRef the source
        }
        ++v3;
        ++v4;
    }
    while (v3 != srcEnd);
    return v4;
}


//  BankCacheNodeInit  (0x624FA0 - 0x625019)  -- the bank-cache node init: the
//  LHAlloc(4) self-ref block (block[0] = this, this[0] = block; NULL -> this[0] = 0),
//  the BankCacheSlotReinit capacity reset over the (src[4] - src[3]) >> 2 count,
//  the validity checks on the (src[3], src[4]) range, and the BankCacheNodeCopy
//  node copy over the range.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls to LHAlloc / BankCacheSlotReinit / BankCacheNodeCopy / the
//  F3InvalidParam dispatch).
static DWORD *BankCacheNodeInit(DWORD *this_block, DWORD *src)
{
    DWORD *block = (DWORD *)LHAlloc(4);
    if (block != 0)
    {
        block[0] = (DWORD)this_block;
        this_block[0] = (DWORD)block;
    }
    else
    {
        this_block[0] = 0;
    }

    DWORD srcStart = src[3];
    DWORD srcEnd = src[4];
    unsigned int count = (unsigned int)(srcEnd - srcStart) >> 2;
    if (BankCacheSlotReinit(this_block, count) != 0)
    {
        if (srcStart > srcEnd)
            F3InvalidParam();
        if (srcStart > srcEnd)
            F3InvalidParam();
        this_block[4] = (DWORD)BankCacheNodeCopy((DWORD *)srcStart, (DWORD *)srcEnd, (DWORD *)this_block[3]);
    }
    return this_block;
}


// ============================================================
//  The bank-cache hash-keyed red-black tree helpers (the 0x61DFC0 -
//  0x626C35 cluster behind the BankCacheTreeInsertHinted node build).  Layout:
//
//  Bank-cache tree object (the +0xC8 sub-object, 0x20 bytes):
//    +0x00  head    -- the 4-byte back-reference block (block[0] = the
//                     sub-object; obj+0x00, carried into the out-iterator)
//    +0x18  H       -- the 44-byte head/sentinel block (see below)
//    +0x1C  count   -- the node count
//
//  Head block H (44 bytes, the tree's sentinel node):
//    +0x00  leftmost -- the leftmost node (self when empty)
//    +0x04  root     -- the root node (self when empty)
//    +0x08  rightmost-- the rightmost node (self when empty)
//    +0x28  color byte
//    +0x29  sentinel flag (1 -- terminates the tree walks)
//
//  Tree node (44 bytes, LHAlloc(44)):
//    +0x00  left    -- left child (the head block when empty)
//    +0x04  parent
//    +0x08  right   -- right child (the head block when empty)
//    +0x0C  key     -- the hash key
//    +0x10  payload -- the 24-byte BankCacheNodeInit sub-object
//    +0x28  color byte
//    +0x29  sentinel flag (0)
//
//  Iterators are adjacent {tag, node} dword pairs: the tag must equal the
//  tree's obj+0x00 head (the __invalid_parameter_noinfo guards), and the
//  node is the {tag, node} slot the in-place advance helpers rewrite.
// ============================================================

//  BankCacheTreeRotateLeft  (0x620380 - 0x6203CE)  -- red-black rotate-left
//  [NOT byte-identical] placement-dependent (the relative calls / the H
//  root-slot indirection).
//
//  void BankCacheTreeRotateLeft(void *obj, void *x)   -- thiscall + retn 4
//
//  Standard MSVC _Rb_tree rotate-left of node `x` (y = x->right): y takes x's
//  place (including the H[1] root slot / the parent-child relink), x becomes
//  y's left child.
// ============================================================
static void BankCacheTreeRotateLeft(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = *(char **)(X + 8);              // y = x->right
    char *yl = *(char **)Y;                   // y->left

    *(char **)(X + 8) = yl;                   // x->right = y->left
    if (*(BYTE *)(yl + 0x29) == 0)
        *(char **)(yl + 4) = X;               // y->left->parent = x

    char *xp = *(char **)(X + 4);             // x->parent
    *(char **)(Y + 4) = xp;                   // y->parent = x->parent

    char *H = *(char **)((char *)obj + 0x18);
    if (X == *(char **)(H + 4))               // x was the root
        *(char **)(H + 4) = Y;                // root = y
    else if (X == *(char **)xp)               // x was the left child
        *(char **)xp = Y;
    else
        *(char **)(xp + 8) = Y;               // x was the right child

    *(char **)Y = X;                          // y->left = x
    *(char **)(X + 4) = Y;                    // x->parent = y
}

// ============================================================
//  BankCacheTreeRotateRight  (0x61DFC0 - 0x61E012)  -- red-black rotate-right
//  [NOT byte-identical] placement-dependent (the same H indirection).
//
//  void BankCacheTreeRotateRight(void *obj, void *x)   -- thiscall + retn 4
//
//  Mirror of BankCacheTreeRotateLeft (y = x->left).
// ============================================================
static void BankCacheTreeRotateRight(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = *(char **)X;                    // y = x->left
    char *yr = *(char **)(Y + 8);             // y->right

    *(char **)X = yr;                         // x->left = y->right
    if (*(BYTE *)(yr + 0x29) == 0)
        *(char **)(yr + 4) = X;               // y->right->parent = x

    char *xp = *(char **)(X + 4);             // x->parent
    *(char **)(Y + 4) = xp;                   // y->parent = x->parent

    char *H = *(char **)((char *)obj + 0x18);
    if (X == *(char **)(H + 4))               // x was the root
        *(char **)(H + 4) = Y;
    else if (X == *(char **)(xp + 8))         // x was the right child
        *(char **)(xp + 8) = Y;
    else
        *(char **)xp = Y;

    *(char **)(Y + 8) = X;                    // y->right = x
    *(char **)(X + 4) = Y;                    // x->parent = y
}

// ============================================================
//  BankCacheTreeTooLong  (the 0x626510 overflow throw)  -- noreturn.
//
//  The original builds a std::length_error("map/set<T> too long") record over
//  the CRT source-string machinery (F3AStringAssign + sub_401BD0 + the
//  dword_1DDCF88 report hook + the vftable slot-+8 dtor + std::_Throw).
//  The count guard (>= 0x9249248) is never reached in this build, so a plain
//  std::length_error throw is functionally equivalent.
// ============================================================
static __declspec(noreturn) void BankCacheTreeTooLong(void)
{
    throw std::length_error("map/set<T> too long");
}

// ============================================================
//  BankCacheTreeInsert  (0x626510 - 0x62676F)  -- the workhorse insert:
//  allocate the 44-byte node, link it under `parent` (or rebuild the H
//  triple when the tree was empty), run the insert fix-up, force the root
//  color, and write {head, node} to the out-iterator.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  LHAlloc / BankCacheNodeInit / the rotate helpers / BankCacheTreeTooLong).
//
//  void *BankCacheTreeInsert(void *obj, void *out, int side, void *parent,
//                            void *keyp)
//  Original: thiscall + retn 0x10.  `side` picks the child slot when the
//  parent is a real node (1 = left, 0 = right); `keyp` is the key pointer
//  (the node key is *keyp, and the node payload is BankCacheNodeInit'd over
//  keyp+1).  The disasm's fix-up loop is the standard MSVC red-black insert
//  fix-up (uncle-red recolor + climb, else the rotate pair), with the
//  original's "i = parent" trick before each rotate pair preserved.
// ============================================================
static void *BankCacheTreeInsert(void *obj, void *out, int side,
                                 void *parent, void *keyp)
{
    char *m = (char *)obj;
    char *H = *(char **)(m + 0x18);

    if ((unsigned int)*(DWORD *)(m + 0x1C) >= 0x9249248u)
        BankCacheTreeTooLong();               // throws; does not return

    char *node = (char *)LHAlloc(44);
    if (node != 0)
    {
        *(char **)node = H;                   // left = the head block
        *(char **)(node + 4) = (char *)parent;
        *(char **)(node + 8) = H;             // right = the head block
        *(int *)(node + 0xC) = *(int *)keyp;  // the key
        BankCacheNodeInit((DWORD *)(node + 0x10), (DWORD *)keyp + 1);
        *(BYTE *)(node + 0x28) = 0;
        *(BYTE *)(node + 0x29) = 0;
    }

    *(DWORD *)(m + 0x1C) += 1;

    if (parent == (void *)H)
    {
        *(char **)(H + 4) = node;             // root
        *(char **)H = node;                   // leftmost
        *(char **)(H + 8) = node;             // rightmost
    }
    else if (side == 0)
    {
        *(char **)((char *)parent + 8) = node; // parent->right
        if (parent == *(void **)(H + 8))
            *(void **)(H + 8) = node;         // the rightmost grew
    }
    else
    {
        *(char **)parent = node;              // parent->left
        if (parent == *(void **)H)
            *(void **)H = node;               // the leftmost grew
    }

    // ---- the insert fix-up (the disasm's rebalance loop) ----
    char *i = node;
    while (*(BYTE *)(*(char **)(i + 4) + 0x28) == 0)   // the parent is red
    {
        char *P = *(char **)(i + 4);           // the parent
        char *G = *(char **)(P + 4);           // the grandparent
        if (P == *(char **)G)                  // P == G->left
        {
            char *uncle = *(char **)(G + 8);
            if (*(BYTE *)(uncle + 0x28) == 0)  // uncle is red: recolor + climb
            {
                *(BYTE *)(P + 0x28) = 1;
                *(BYTE *)(uncle + 0x28) = 1;
                *(BYTE *)(G + 0x28) = 0;
                i = G;
                continue;
            }
            if (i == *(char **)(P + 8))        // i == P->right
            {
                i = P;                         // the original's trick: the
                BankCacheTreeRotateLeft(obj, P); // recolor targets G below
            }
            *(BYTE *)(*(char **)(i + 4) + 0x28) = 1;
            *(BYTE *)(*(char **)(*(char **)(i + 4) + 4) + 0x28) = 0;
            BankCacheTreeRotateRight(obj, *(char **)(*(char **)(i + 4) + 4));
        }
        else                                   // P == G->right
        {
            char *uncle = *(char **)G;
            if (*(BYTE *)(uncle + 0x28) == 0)  // uncle is red: recolor + climb
            {
                *(BYTE *)(P + 0x28) = 1;
                *(BYTE *)(uncle + 0x28) = 1;
                *(BYTE *)(G + 0x28) = 0;
                i = G;
                continue;
            }
            if (i == *(char **)P)              // i == P->left
            {
                i = P;
                BankCacheTreeRotateRight(obj, P);
            }
            *(BYTE *)(*(char **)(i + 4) + 0x28) = 1;
            *(BYTE *)(*(char **)(*(char **)(i + 4) + 4) + 0x28) = 0;
            BankCacheTreeRotateLeft(obj, *(char **)(*(char **)(i + 4) + 4));
        }
    }
    *(BYTE *)(*(char **)(H + 4) + 0x28) = 1;   // the root is forced

    *(void **)((char *)out + 4) = node;        // out[1] = the new node
    *(void **)out = *(void **)m;               // out[0] = the head
    return out;
}

// ============================================================
//  BankCacheTreeIterNext  (0x61E430 - 0x61E493)  -- advance a tree
//  in-order iterator to its successor (in place)
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot calls).
//
//  void BankCacheTreeIterNext(void *iter)   -- thiscall, plain retn
//
//  `iter` is the adjacent {tag, node} pair.  The tag must be non-zero and
//  the node must not be the head block.  With a real right child the
//  successor is the leftmost node of that right subtree; otherwise it climbs
//  the parent chain (+0x04) while the node is the parent's right child.
// ============================================================
static void BankCacheTreeIterNext(void *iter)
{
    void **it = (void **)iter;
    if (it[0] == 0)
        F3InvalidParam();                     // original: no return
    char *node = (char *)it[1];
    if (*(BYTE *)(node + 0x29) != 0)          // the node is the head block
    {
        F3InvalidParam();
        return;
    }

    char *right = *(char **)(node + 8);
    if (*(BYTE *)(right + 0x29) == 0)         // a real right child
    {
        char *cur = right;
        for (;;)
        {
            char *left = *(char **)cur;
            if (*(BYTE *)(left + 0x29) != 0)
                break;
            cur = left;
        }
        it[1] = cur;                          // successor = leftmost(right)
        return;
    }

    // Climb: while X == Y->right: X = Y, Y = Y->parent.
    char *y = *(char **)(node + 4);
    for (;;)
    {
        if (*(BYTE *)(y + 0x29) != 0)
            break;                            // y is the head block
        if (it[1] != *(char **)(y + 8))
            break;                            // the node is not the right child
        it[1] = y;
        y = *(char **)(y + 4);
    }
    it[1] = y;
}

// ============================================================
//  BankCacheTreeIterPrev  (0x61E610 - 0x61E699)  -- advance a tree
//  in-order iterator to its predecessor (in place)
//  [NOT byte-identical] placement-dependent (the same IAT-slot calls).
//
//  void BankCacheTreeIterPrev(void *iter)   -- thiscall, plain retn
//
//  From the head block the predecessor wraps to the rightmost node (an
//  invalid-parameter when the tree is empty).  Otherwise: with a real left
//  child the predecessor is the rightmost node of that left subtree;
//  otherwise it climbs the parent chain while the node is the parent's
//  left child.
// ============================================================
static void BankCacheTreeIterPrev(void *iter)
{
    void **it = (void **)iter;
    if (it[0] == 0)
        F3InvalidParam();                     // original: no return
    char *node = (char *)it[1];
    if (*(BYTE *)(node + 0x29) != 0)          // the node is the head block
    {
        char *rm = *(char **)(node + 8);      // the rightmost (H[2])
        it[1] = rm;
        if (*(BYTE *)(rm + 0x29) != 0)
            F3InvalidParam();                 // the empty tree
        return;
    }

    char *left = *(char **)node;
    if (*(BYTE *)(left + 0x29) != 0)          // no left child: climb
    {
        char *y = *(char **)(node + 4);
        for (;;)
        {
            if (*(BYTE *)(y + 0x29) != 0)
                break;                        // y is the head block
            if (it[1] != *(char **)y)
                break;                        // the node is not the left child
            it[1] = y;
            y = *(char **)(y + 4);
        }
        if (*(BYTE *)((char *)it[1] + 0x29) != 0)
        {
            F3InvalidParam();
            return;
        }
        it[1] = y;
        return;
    }

    // Predecessor = rightmost(left subtree).
    char *cur = left;
    for (;;)
    {
        char *right = *(char **)(cur + 8);
        if (*(BYTE *)(right + 0x29) != 0)
            break;
        cur = right;
    }
    it[1] = cur;
}

// ============================================================
//  BankCacheTreeIterEq  (0x61E160 - 0x61E189)  -- in-order iterator equality
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot call).
//
//  int BankCacheTreeIterEq(void *it0, void *it1)   -- thiscall + retn 4
//
//  Both tags must be non-zero and equal (the head); the result is whether
//  the two node slots are equal.
// ============================================================
static int BankCacheTreeIterEq(void *it0, void *it1)
{
    if (*(void **)it0 == 0 || *(void **)it0 != *(void **)it1)
        F3InvalidParam();                     // original: no return
    return *(void **)((char *)it0 + 4) == *(void **)((char *)it1 + 4);
}

// ============================================================
//  BankCacheTreeLocateOrInsert  (0x626910 - 0x6269E8)  -- the root-walk
//  locate-or-insert (the hintless half of the node build)
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  BankCacheTreeInsert / BankCacheTreeIterPrev and the F3InvalidParam
//  dispatch).
//
//  void *BankCacheTreeLocateOrInsert(void *obj, void *out, void *keyp)
//  Original: thiscall + retn 8.  `out` is the 12-byte {node, node, byte}
//  record: the head, the located/inserted node, and the inserted flag.
//
//  Walks the key down from the root (the head-block flag terminates it);
//  the last visited node plus the last descent direction pick the outcome:
//  an equal key (the predecessor / the node itself when the walk bottomed
//  out on the right) returns {head, node, 0}, otherwise BankCacheTreeInsert
//  links the new node with the last-descent hint and the result is
//  {head, new node, 1}.
// ============================================================
static void *BankCacheTreeLocateOrInsert(void *obj, void *out, void *keyp)
{
    char *m = (char *)obj;
    char *H = *(char **)(m + 0x18);
    char *node = H;                           // the last visited node
    char *cur = *(char **)(H + 4);            // the root
    int wentLeft = 1;                         // the last descent went left
    int hint = 1;                             // the insert hint side

    if (*(BYTE *)(cur + 0x29) == 0)           // the root is real
    {
        int key = *(int *)keyp;
        do
        {
            node = cur;
            wentLeft = key < *(int *)(cur + 0xC);
            hint = wentLeft;
            cur = wentLeft ? *(char **)cur : *(char **)(cur + 8);
        } while (*(BYTE *)(cur + 0x29) == 0);
    }

    void *head = *(void **)m;
    void *v8 = head;
    char *v9 = node;

    if (wentLeft)
    {
        if (head == 0)
            F3InvalidParam();
        if ((void *)node == *(void **)H)      // node == the leftmost
        {
            void *scratch[2];
            void **r = (void **)BankCacheTreeInsert(obj, scratch, 1, node, keyp);
            *(void **)out = r[0];
            *(void **)((char *)out + 4) = r[1];
            *(BYTE *)((char *)out + 8) = 1;
            return out;
        }
        void *it[2];                          // the {tag, node} pair
        it[0] = head;
        it[1] = node;
        BankCacheTreeIterPrev(it);
        v9 = (char *)it[1];                   // the predecessor
        v8 = head;
    }

    if (*(int *)(v9 + 0xC) >= *(int *)keyp)   // an equal key was located
    {
        *(void **)out = v8;
        *(BYTE *)((char *)out + 8) = 0;
        *(void **)((char *)out + 4) = v9;
        return out;
    }

    {
        void *scratch[2];
        void **r = (void **)BankCacheTreeInsert(obj, scratch, hint, node, keyp);
        *(void **)out = r[0];
        *(void **)((char *)out + 4) = r[1];
        *(BYTE *)((char *)out + 8) = 1;
    }
    return out;
}

// ============================================================
//  BankCacheTreeInsertHinted  (0x626AA0 - 0x626C35)  -- the bank-cache node
//  build (the target): the hinted insert-or-locate entry over the +0xC8
//  sub-object tree.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  BankCacheTreeInsert / BankCacheTreeLocateOrInsert / the iterator helpers
//  + the __security_cookie prologue and the retn 0x10).
//
//  void *BankCacheTreeInsertHinted(void *obj, void *out, void *tag,
//                                  void *hint, void *keyp)
//  Original: thiscall + retn 0x10.  `tag` must be the tree's obj+0x00 head
//  (the iterator-tag guard, checked twice as in the original), `hint` is
//  the caller's tree-walk node (the head block included), and `keyp` is the
//  key pointer.  Writes the {head, node} pair to `out` and returns it.
//
//  The empty tree inserts directly under the head block.  Otherwise the
//  hint's position picks the outcome: an equal key (or a key the neighbors
//  bracket) falls through to BankCacheTreeLocateOrInsert, and the insert
//  path links the new node directly under the hint / its predecessor /
//  its successor with the matching side flag.
// ============================================================
static void *BankCacheTreeInsertHinted(void *obj, void *out, void *tag,
                                       void *hint, void *keyp)
{
    char *m = (char *)obj;
    char *H = *(char **)(m + 0x18);
    void *head = *(void **)m;
    int key = *(int *)keyp;

    if (*(DWORD *)(m + 0x1C) == 0)            // the empty tree
    {
        BankCacheTreeInsert(obj, out, 1, H, keyp);
        return out;
    }

    if (tag == 0 || tag != head)
        F3InvalidParam();                     // the iterator-tag guard

    if (hint == *(void **)H)                  // hint == the leftmost
    {
        if (key >= *(int *)((char *)hint + 0xC))
            goto locate;
        BankCacheTreeInsert(obj, out, 1, hint, keyp);
        return out;
    }

    if (tag == 0 || tag != head)              // the original repeats the guard
        F3InvalidParam();

    if (hint == (void *)H)                    // hint == the head block
    {
        char *rm = *(char **)(H + 8);         // the rightmost
        if (*(int *)(rm + 0xC) >= key)
            goto locate;
        BankCacheTreeInsert(obj, out, 0, rm, keyp);
        return out;
    }

    if (*(int *)((char *)hint + 0xC) > key)   // hint->key > key
    {
        void *it[2];
        it[0] = tag;
        it[1] = hint;
        BankCacheTreeIterPrev(it);
        char *pred = (char *)it[1];
        if (*(int *)(pred + 0xC) >= key)
            goto locate;
        if (*(BYTE *)(pred + 8 + 0x29) == 0)  // pred->right is real
            BankCacheTreeInsert(obj, out, 0, pred, keyp);
        else
            BankCacheTreeInsert(obj, out, 1, hint, keyp);
        return out;
    }

    if (*(int *)((char *)hint + 0xC) >= key)  // hint->key == key
        goto locate;

    // hint->key < key: the successor side.
    {
        void *it[2];
        it[0] = tag;
        it[1] = hint;
        BankCacheTreeIterNext(it);
        char *succ = (char *)it[1];
        void *cmpPair[2];                     // the original's {head, H} pair
        cmpPair[0] = head;
        cmpPair[1] = H;
        if (!BankCacheTreeIterEq(it, cmpPair) && key >= *(int *)(succ + 0xC))
            goto locate;
        if (*(BYTE *)((char *)hint + 8 + 0x29) == 0) // hint->right is real
            BankCacheTreeInsert(obj, out, 0, hint, keyp);
        else
            BankCacheTreeInsert(obj, out, 1, succ, keyp);
        return out;
    }

locate:
    {
        DWORD v16[3];
        BankCacheTreeLocateOrInsert(obj, v16, keyp);
        DWORD *outD = (DWORD *)out;
        outD[0] = v16[0];
        outD[1] = v16[1];
    }
    return out;
}


//  UpdateBankCacheEntry  (0x626D20 - 0x626EB2)  -- the bank-cache update (the
//  +0xC8 sub-object tree insert: the 4-byte owner wrapper, the BankCacheNodeInit node
//  init, the BankCacheTreeInsertHinted node build, the BankCacheRangeRelease + LHFree release
//  idioms).  The write-side sibling of FindBankCacheEntry (0x622E70): walks the
//  wide-string hash over the hash-keyed red-black tree (the dword at +0x0C of each
//  node; the sentinel -- flagged by byte at +0x29 -- terminates the walk
//  immediately when the tree is empty) and, when the walk lands on the block or
//  the hash does not fit the current use, rebuilds the cache node: the 4-byte
//  owner wrapper (LHAlloc(4), *wrapper = &v16, v16[0] = wrapper, self-referenced,
//  freed at the end), the BankCacheNodeInit node init, the BankCacheTreeInsertHinted
//  node build, the re-zero + LHFree idioms, and the final validity checks.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to LHAlloc /
//  LHFree / BankCacheRangeRelease / BankCacheNodeInit / BankCacheTreeInsertHinted
//  + the __security_cookie prologue).
static DWORD *UpdateBankCacheEntry(void *obj, DWORD *hash_ptr)
{
    DWORD *sub = (DWORD *)obj;                  // the +0xC8 sub-object
    DWORD *block = (DWORD *)sub[6];             // the 44-byte sentinel block (+0x18)
    DWORD *node = block;                         // the node this walk last visited
    DWORD *cur = (DWORD *)block[1];             // the sentinel node (self-ref)
    int hash = *(int *)hash_ptr;                 // the wide-string hash

    while (*(BYTE *)((BYTE *)cur + 0x29) == 0)
    {
        if ((unsigned int)cur[3] >= (unsigned int)hash)
        {
            node = cur;
            cur = (DWORD *)cur[0];
        }
        else
        {
            cur = (DWORD *)cur[2];
        }
    }

    DWORD *v7 = (DWORD *)sub[0];                // the +0xC8 node (back-referencing)
    if (v7 == 0)
        F3InvalidParam();                       // original: __invalid_parameter_noinfo (no return)

    DWORD *v25 = (DWORD *)node;                  // the tree-walk node

    if (node == block || (unsigned int)hash < (unsigned int)node[3])
    {
        // === the owner wrapper (the 4-byte self-ref block, freed at the end) ===
        DWORD v16[5] = { 0, 0, 0, 0, 0 };
        DWORD *v9 = (DWORD *)LHAlloc(4);
        if (v9 != 0)
        {
            *(DWORD **)v9 = (DWORD *)v16;
            v16[0] = (DWORD)v9;
        }

        // === the key slot + the this block: the original lays these out as ONE
        // contiguous pair -- the key slot (the disasm's var_30) sits immediately
        // BELOW the 24-byte BankCacheNodeInit block (var_2C) -- so the node
        // build's `keyp + 1` payload read lands on the this block's range words,
        // which the node init below zeroed (an empty range).  Separate
        // declarations let MSVC 2008 /O2 scatter them: keySlot+4 then read the
        // wrapper pointer as a range start and a huge element count reached
        // BankCacheNodeCopy (crash #42).  The union pins the adjacency. ===
        union
        {
            struct { DWORD keySlot; DWORD thisBlock[6]; } pair;
            DWORD pad[8];
        } slotPair;
        slotPair.pad[7] = 0;
        slotPair.pair.keySlot = hash;
        slotPair.pair.thisBlock[0] = 0;
        slotPair.pair.thisBlock[1] = 0;
        slotPair.pair.thisBlock[2] = 0;
        DWORD *thisBlock = slotPair.pair.thisBlock;

        BankCacheNodeInit(thisBlock, v16);              // the node init

        DWORD outBlock[2] = { 0, 0 };            // the out-block (a1) -- overwritten by the node build
        BankCacheTreeInsertHinted(sub, outBlock, v7, node, &slotPair.pair.keySlot);  // the node build

        v7 = (DWORD *)outBlock[0];
        v25 = (DWORD *)outBlock[1];

        // === the release idioms (the disasm's release-and-free sequence) ===
        if (thisBlock[2] != 0)
        {
            BankCacheRangeRelease((DWORD *)thisBlock[2], (DWORD *)thisBlock[3]);
            LHFree((void *)thisBlock[2]);
        }
        thisBlock[3] = 0;
        thisBlock[4] = 0;
        thisBlock[5] = 0;

        // === the node-init block free (crash #28): the original's second
        // LHFree frees var_2C's contents -- the LHAlloc(4) self-ref block that
        // BankCacheNodeInit stored into thisBlock[0] -- not the hash integer
        // (the old hashSlot free passed the raw hash to LHFree, and the next
        // heap operation raised the c0000374 critical error).
        LHFree((void *)thisBlock[0]);

        // === the owner wrapper free ===
        if (v16[0] != 0)
            LHFree((void *)v16[0]);
    }

    if (v7 != 0)
        v7 = (DWORD *)*v7;                       // deref the out-block's "this"-ish pointer
    else
        F3InvalidParam();

    if (v25 == (DWORD *)v7[6])
        F3InvalidParam();

    return v25 + 4;                              // the original returns v14 + 4 (the disasm: +0x10)
}



//  BankCacheRangeRelease  (0x573390 - 0x5733BA)  -- release a range of DWORD
//  slots: for each non-null element, call its vtable slot 2 (vt+8, Release)
//  with the element pointer (a stdcall wrapper in the original, kept as a free
//  function).  [NOT byte-identical] placement-dependent (the relative E8 call
//  to the vt[2] dispatch).
extern void BankCacheRangeRelease(DWORD *start, DWORD *end)
{
    for (DWORD *p = start; p != end; ++p)
    {
        if (*p != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)*p)[2])((void *)*p);
    }
}


//  BankCacheCopyRange  (0x61F940 - 0x61F98A)  -- the range copy with ownership
//  transfer: AddRef each source element through its vtable slot 1 (vt+4),
//  Release the old destination element through slot 2 (vt+8), then store the
//  pointer into the destination.  Returns the new destination end.  [NOT
//  byte-identical] placement-dependent (the relative E8 calls to the vt[1] /
//  vt[2] dispatches).
static DWORD *BankCacheCopyRange(const DWORD *src, const DWORD *srcEnd, DWORD *dest)
{
    DWORD *v3 = (DWORD *)src;
    if (v3 == (DWORD *)srcEnd)
        return dest;
    DWORD *v4 = dest;
    do
    {
        if (*v3 != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)*v3)[1])((void *)*v3);   // AddRef the source
        if (*v4 != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)*v4)[2])((void *)*v4);   // Release the old dest slot
        *v4++ = *v3++;
    }
    while (v3 != (DWORD *)srcEnd);
    return v4;
}


//  BankCacheCopyRangeEnd  (0x621870 - 0x6218B5)  -- copy the range into the
//  destination and return the new end (the original returns dest + 4 *
//  ((srcEnd - src) >> 2) with byte-based addresses; for a DWORD-aligned range
//  that is dest + element count).  [NOT byte-identical]
//  placement-dependent (the relative E8 call to BankCacheCopyRange).
static DWORD *BankCacheCopyRangeEnd(const DWORD *src, const DWORD *srcEnd, DWORD *dest)
{
    BankCacheCopyRange(src, srcEnd, dest);
    return dest + (srcEnd - src);
}


//  BankCacheAppendRange  (0x5772D0 - 0x57730E)  -- append a range of element
//  pointers into a destination block at the end of the current use: for each
//  source element, store it into the slot and AddRef it through its vtable
//  slot 1 (vt+4).  Returns the new end.  [NOT byte-identical]
//  placement-dependent (the relative E8 call to the vt[1] dispatch).
static DWORD *BankCacheAppendRange(const DWORD *src, const DWORD *srcEnd, DWORD *dest)
{
    DWORD *v3 = (DWORD *)src;
    DWORD *v4 = dest;
    if (v3 == (DWORD *)srcEnd)
        return v4;
    do
    {
        if (v4 != 0)                                             // defensive: dest is always non-null here
        {
            DWORD v5 = *v3;
            *v4 = v5;
            if (v5 != 0)
                ((void (WINAPI *)(void *))F3_VT((void *)v5)[1])((void *)v5);  // AddRef the source
        }
        ++v3;
        ++v4;
    }
    while (v3 != (DWORD *)srcEnd);
    return v4;
}


//  BankCacheAppendBlock  (0x622A10 - 0x622A3C)  -- the stdcall shallow wrapper
//  over BankCacheAppendRange (a1, a2, a3) -> new end.  [NOT byte-identical]
//  placement-dependent (the relative E8 call).
static DWORD *BankCacheAppendBlock(const DWORD *src, const DWORD *srcEnd, DWORD *dest)
{
    return BankCacheAppendRange(src, srcEnd, dest);
}


//  BankCacheAllocElements  (0x575A00 - 0x575A6E)  -- allocate 4 * count bytes
//  through the game heap; the original throws stdext::bad_alloc when the size
//  overflows (0xFFFFFFFF / count < 4).  Unreachable for sane bank slots;
//  emulated with a plain C++ throw.
static int BankCacheAllocElements(unsigned int count)
{
    unsigned int v1 = count;
    if (count != 0)
    {
        if (0xFFFFFFFFu / count < 4u)
            throw 1;   // the original throws stdext::bad_alloc
    }
    else
    {
        v1 = 0;
    }
    return (int)LHAlloc(4 * v1);
}


// ============================================================
//  The record-array insert / growth chain -- the deep callees of
//  RecordArrayAppend (sub_56FB30, engine/gamemain_gui.cpp) and of the
//  record-array slots (+0x0C begin / +0x10 end / +0x14 capacity end, with
//  +0x00 = the inner bounds-object pointer).  The chain is dormant in this
//  build (the bank handle is 0, so RecordArrayAppend's overflow path never
//  fires), but it is implemented per IDA so the append is complete.
//
//  IDA note: the cluster carries the project's `sub_1_XXXXXX` names, which
//  sit 0x10 below the real function addresses (sub_1_5733B0 = 0x5733C0 and
//  so on); the renames below use the real addresses.
// ============================================================


//  ThrowVectorTooLong  (sub_1_5735F0, 0x573600 - 0x573689)  -- the record-
//  array growth chain's length_error throw: builds the std::length_error
//  record over "vector<T> too long" (the logic_error -> length_error vftable
//  swap idiom, the same shape as common.cpp's string-too-long throw) and
//  throws it.  noreturn in the original.  Shared by the growth chain and by
//  BankCacheSlotReinit (the 0x571BD6 call site).
//  [NOT byte-identical] placement-dependent (the AStringAssignRange /
//  _Throw calls + the high-VA vftable slots).
static void ThrowVectorTooLong()
{
    throw std::length_error("vector<T> too long");
}


//  VtableRefAssign  (sub_1_574860, 0x574870 - 0x57488D)  -- the counted-slot
//  assign through the vtable: `*dst = *src` and, when the new pointer is
//  non-null, AddRef it through its vtable slot 1 (vt+4).  The vtable-
//  dispatch sibling of gamemain_gui.cpp's CountedRefAssign (which uses the
//  InterlockedIncrement idiom instead).  thiscall + retn 4 in the original
//  (dst in ECX, src on the stack); a plain free function here.
//  [NOT byte-identical] placement-dependent (the relative call to the vt[1]
//  dispatch).
static void VtableRefAssign(void *dst, void *src)
{
    void *p = *(void **)src;
    *(void **)dst = p;
    if (p != 0)
        ((void (WINAPI *)(void *))F3_VT(p)[1])(p);
}


//  BankCacheAppendRangeSlot  (sub_1_575940, 0x575950 - 0x57597C)  -- the
//  stdcall shallow wrapper over BankCacheAppendRange (a1, a2, a3) -> the new
//  end (retn 0Ch in the original).  [NOT byte-identical] placement-dependent
//  (the relative E8 call).
static DWORD *BankCacheAppendRangeSlot(const DWORD *src, const DWORD *srcEnd, DWORD *dest)
{
    return BankCacheAppendRange(src, srcEnd, dest);
}


//  BankCacheMoveRangeBack  (sub_1_577010, 0x577020 - 0x57706B)  -- the
//  backward range move: copy the [a1, a2) element range so that it ENDS at
//  a3 (the destination block [a3 - 4 * count, a3)), walking the range from
//  the top down so an overlapping shift-right is safe: AddRef each source
//  element through its vtable slot 1, Release the old destination occupant
//  through slot 2, then store the pointer.  An empty range is a no-op.
//  Returns the destination start (a3, or the adjusted a3 for the empty
//  range).  [NOT byte-identical] placement-dependent (the relative calls to
//  the vt[1] / vt[2] dispatches).
static DWORD *BankCacheMoveRangeBack(const DWORD *src, const DWORD *srcEnd, DWORD *destEnd)
{
    if (src == srcEnd)
        return destEnd;
    const DWORD *s = srcEnd;
    DWORD *d = destEnd;
    for (;;)
    {
        s -= 1;
        d -= 1;
        if (*s != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)*s)[1])((void *)*s);   // AddRef the source
        if (*d != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)*d)[2])((void *)*d);   // Release the old dest slot
        *d = *s;
        if (s == src)
            break;
    }
    return d;   // the destination start (destEnd - 4 * count)
}


//  BankCacheMoveRangeEnd  (sub_1_575990, 0x5759A0 - 0x5759EA)  -- the
//  anchor form of BankCacheMoveRangeBack: move the [a1, a2) range so that it
//  ends at a3 and return the destination start (a3 - (a2 - a1)).  The
//  insert-at-position shift leaf of RecordArrayInsertN.  [NOT byte-identical]
//  placement-dependent (the relative E8 call).
static DWORD *BankCacheMoveRangeEnd(const DWORD *src, const DWORD *srcEnd, DWORD *destEnd)
{
    BankCacheMoveRangeBack(src, srcEnd, destEnd);
    return destEnd - (srcEnd - src);
}


//  BankCacheFillValueRange  (sub_1_576330, 0x576340 - 0x57637E)  -- fill the
//  [a1, a2) element range with the value at *a3: per slot, AddRef the value
//  through its vtable slot 1, Release the old occupant through slot 2, then
//  store the value pointer.  (The value is re-AddRef'd per slot in the
//  original -- faithful here.)  [NOT byte-identical] placement-dependent
//  (the relative calls to the vt[1] / vt[2] dispatches).
static void BankCacheFillValueRange(DWORD *dest, DWORD *destEnd, DWORD *value)
{
    for (DWORD *p = dest; p != destEnd; ++p)
    {
        if (*value != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)*value)[1])((void *)*value);
        if (*p != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)*p)[2])((void *)*p);
        *p = *value;
    }
}


//  VectorValueFill  (sub_1_5761C0, 0x5761D0 - 0x576203)  -- the fresh-memory
//  value fill: store the value pointer into each of `count` destination
//  slots and AddRef it through its vtable slot 1 (no Release of an old
//  occupant -- the BankCacheFillValueRange sibling for uninitialized slots).
//  A null dest is a no-op check in the original (a dead forward jump); the
//  loop runs `count` times.  [NOT byte-identical] placement-dependent (the
//  relative call to the vt[1] dispatch).
static void VectorValueFill(DWORD *dest, unsigned int count, DWORD *value)
{
    DWORD v = *value;
    for (unsigned int i = 0; i < count; ++i)
    {
        dest[i] = v;
        if (v != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)v)[1])((void *)v);
    }
}


//  VectorValueFillEnd  (sub_1_571C30, 0x571C40 - 0x571C76)  -- the stdcall
//  wrapper over VectorValueFill: fill [dest, dest + 4 * count) with *value
//  and return the new end (dest + 4 * count).  retn 0Ch in the original.
//  [NOT byte-identical] placement-dependent (the relative E8 call).
static DWORD *VectorValueFillEnd(DWORD *dest, int count, DWORD *value)
{
    if (count > 0)
        VectorValueFill(dest, (unsigned int)count, value);
    return dest + count;
}


//  VectorDescEndAdvance  (sub_1_5752B0, 0x5752C0 - 0x57530B)  -- the
//  descriptor end-advance: the {inner, end} descriptor pair in ECX; validate
//  `inner` (non-null) and resolve its bounds object (*inner, the vector-like
//  block with the +0x0C start / +0x10 end words), then require the advanced
//  end (end + 4 * amount) within [bounds + 0xC, bounds + 0x10]
//  (__invalid_parameter_noinfo otherwise); on success advance the descriptor's
//  end word and return the descriptor.  thiscall + retn 4.  [NOT byte-identical]
//  placement-dependent (the F3InvalidParam dispatch).
static DWORD *VectorDescEndAdvance(DWORD *desc, int amount)
{
    DWORD inner = desc[0];
    if (inner == 0)
        F3InvalidParam();
    DWORD *bounds = *(DWORD **)inner;      // the inner bounds object
    DWORD newEnd = desc[1] + 4 * amount;
    if (newEnd > bounds[4])            // +0x10: the bounds object's end
        F3InvalidParam();
    if (newEnd < bounds[3])            // +0x0C: the bounds object's start
        F3InvalidParam();
    desc[1] = newEnd;
    return desc;
}


//  VectorDescPairPublish  (sub_1_573B00, 0x573B10 - 0x573B61)  -- copy the
//  {inner, end} descriptor pair into a local, advance its end word through
//  VectorDescEndAdvance (the original's call result is unused), and publish
//  the advanced pair {inner, end'} through the out slot.  thiscall + retn 8
//  (the descriptor in ECX, the out slot + amount on the stack); a plain free
//  function here.  [NOT byte-identical] placement-dependent (the relative E8
//  call + the __security_cookie prologue).
static DWORD *VectorDescPairPublish(DWORD *desc, DWORD *out, int amount)
{
    DWORD pair[2];
    pair[0] = desc[0];
    pair[1] = desc[1];
    VectorDescEndAdvance(pair, amount);
    out[0] = pair[0];
    out[1] = pair[1];
    return out;
}


//  RecordArrayInsertN  (sub_1_5733B0, 0x5733C0 - 0x5735FD)  -- the record-
//  array insert core: insert `n` copies of *value at the `pos` element slot
//  (the `first` argument is validated by the caller only -- the body never
//  reads it).  Three paths:
//    - the insertion fits the current capacity and pos + n <= end: RefAssign
//      a temp value copy, shift the last n elements up to [end, end + 4n),
//      advance the end word, backward-move [pos, end - 4n) up to end at the
//      old end, fill [pos, pos + n) with the temp, release the temp;
//    - fits the capacity but pos + n > end (insert at / past the end): shift
//      [pos, end) up to [pos + 4n, ...), fill the [end, pos + 4n) gap with
//      the temp, advance the end word by 4n, fill [pos, end) with the temp,
//      release the temp;
//    - the capacity is short: grow to max(1.5 * capacity, count + n) (the
//      0x3FFFFFFF half-overflow guard clamps to count + n), allocate the
//      fresh buffer, fill the n hole slots with *value, copy [begin, pos) and
//      [pos, end) around the hole, Release the old range + free the old
//      buffer (the original frees through the dword_2075AE4 slot-4 heap-free
//      dispatch, i.e. LHFree), then rebind begin / end / capacity-end.
//  thiscall (the record array in ECX).  [NOT byte-identical] placement-
//  dependent (the relative calls to the chain leaves + the __security_cookie
//  prologue).
static void RecordArrayInsertN(DWORD *vec, DWORD *first, DWORD *pos, unsigned int n, DWORD *value)
{
    (void)first;   // the original body never reads the first argument

    DWORD *begin = (DWORD *)vec[3];                    // +0x0C
    unsigned int cap = 0;
    if (begin != 0)
        cap = ((DWORD *)vec[5] - begin) >> 2;          // +0x14
    if (n == 0)
        return;
    unsigned int count = ((DWORD *)vec[4] - begin) >> 2;   // +0x10
    if (0x3FFFFFFF - count < n)
        ThrowVectorTooLong();

    if (cap >= count + n)
    {
        DWORD *endOld = (DWORD *)vec[4];
        if ((unsigned int)(((DWORD *)vec[4] - pos) >> 2) >= n)
        {
            //  the insertion fits and pos + n <= end: shift the tail right
            DWORD tmp;
            VtableRefAssign(&tmp, value);                              // tmp = *value, AddRef
            vec[4] = (DWORD)BankCacheAppendRangeSlot(endOld - n, endOld, endOld);
            BankCacheMoveRangeEnd(pos, endOld - n, endOld);
            BankCacheFillValueRange(pos, pos + n, &tmp);
            if (tmp != 0)
                ((void (WINAPI *)(void *))F3_VT((void *)tmp)[2])((void *)tmp);
        }
        else
        {
            //  fits the capacity but pos + n > end: insert at / past the end
            DWORD tmp;
            VtableRefAssign(&tmp, value);                              // tmp = *value, AddRef
            BankCacheAppendRangeSlot(pos, endOld, pos + n);            // shift [pos, endOld) up
            VectorValueFillEnd(endOld, (int)(n - ((endOld - pos) >> 2)), &tmp);
            vec[4] = (DWORD)(endOld + 4 * n);
            BankCacheFillValueRange(pos, endOld, &tmp);
            if (tmp != 0)
                ((void (WINAPI *)(void *))F3_VT((void *)tmp)[2])((void *)tmp);
        }
    }
    else
    {
        //  the capacity is short: grow to max(1.5 * capacity, count + n)
        unsigned int newCap;
        if (0x3FFFFFFF - (cap >> 1) >= cap)
            newCap = (cap >> 1) + cap;
        else
            newCap = 0;
        if (newCap < count + n)
            newCap = count + n;
        DWORD *newBuf = (DWORD *)BankCacheAllocElements(newCap);
        unsigned int idx = (pos - begin) >> 2;
        VectorValueFillEnd(newBuf + idx, (int)n, value);               // fill the hole with *value
        BankCacheAppendRangeSlot(begin, pos, newBuf);                  // copy [begin, pos)
        BankCacheAppendRangeSlot(pos, (DWORD *)vec[4], newBuf + idx + n);   // copy [pos, end)
        unsigned int newCount = (((DWORD *)vec[4] - begin) >> 2) + n;
        if (begin != 0)
        {
            BankCacheRangeRelease(begin, (DWORD *)vec[4]);
            LHFree((void *)begin);   // the original: the dword_2075AE4 slot-4 free dispatch
        }
        vec[3] = (DWORD)newBuf;
        vec[5] = (DWORD)(newBuf + newCap);
        vec[4] = (DWORD)(newBuf + 4 * newCount);
    }
}


//  RecordArrayInsertOne  (BankCacheSlotReinit_0, 0x571B10 - 0x571BAC)  --
//  the record-array insert-one entry (RecordArrayAppend's overflow path):
//  validate the write position against the begin/end words (the `first`
//  argument must be null or the record's +0x00 inner pointer), compute the
//  element index ((pos - begin) >> 2), insert one copy of *value through
//  RecordArrayInsertN, then publish the {rec[0], begin + 4 * index} pair
//  through the out slot (VectorDescPairPublish) and return the out slot.
//  The original returns the caller's own 8-byte local block (so the record-
//  array append's overflow result is a stack pointer in the caller frame).
//  thiscall + retn 0x10 (the out slot, first, pos and value on the stack).
//  Exported through engine/gamemain_internal.h for RecordArrayAppend
//  (engine/gamemain_gui.cpp).
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  F3InvalidParam dispatches).
extern DWORD *RecordArrayInsertOne(DWORD *vec, DWORD *outSlot, DWORD *first, DWORD *pos, DWORD *value)
{
    DWORD *begin = (DWORD *)vec[3];
    DWORD *end = (DWORD *)vec[4];
    unsigned int index = 0;
    if (((end - begin) & 0xFFFFFFFCu) != 0)            // the array is non-empty
    {
        if (begin > end)
            F3InvalidParam();
        if (first == 0 || first != (DWORD *)vec[0])
            F3InvalidParam();
        index = (unsigned int)((pos - begin) >> 2);
    }
    RecordArrayInsertN(vec, first, pos, 1, value);
    begin = (DWORD *)vec[3];
    end = (DWORD *)vec[4];
    if (begin > end)
        F3InvalidParam();
    DWORD pair[2];
    pair[0] = vec[0];
    pair[1] = (DWORD)begin;
    VectorDescPairPublish(pair, outSlot, (int)index);
    return outSlot;
}


//  BankCacheSlotReinit  (0x571BB0 - 0x571BFF)  -- reset the slot's capacity
//  block: zero the +0x0C/+0x10/+0x14 list words, then bind the slot to a fresh
//  4-byte-per-element buffer of `count` elements (this + 4 * count = the new
//  end).  Returns 0 when count == 0, 1 on success.  The original's
//  length_error path (count > 0x3FFFFFFF) and the bad_alloc overflow are
//  emulated with a plain C++ throw.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls to BankCacheAllocElements + the
//  LHAlloc dispatch).
static char BankCacheSlotReinit(DWORD *obj, unsigned int count)
{
    obj[3] = 0;
    obj[4] = 0;
    obj[5] = 0;
    if (count == 0)
        return 0;
    if (count > 0x3FFFFFFFu)
        ThrowVectorTooLong();   // sub_1_5735F0: std::length_error("vector<T> too long")
    DWORD v4 = (DWORD)BankCacheAllocElements(count);
    obj[3] = v4;
    obj[4] = v4;
    obj[5] = v4 + 4 * count;
    return 1;
}


//  BankCacheSlotReset  (0x623420 - 0x62345F)  -- reset the slot to the empty
//  state: validate (obj, obj+0, obj+3, obj+4), then, when the current range
//  is non-empty, Release the elements over [obj+3, obj+4) and point the end
//  word at the start.  The original folds in the sub_622FF0 idiom (the dead
//  8-byte out-param is discarded by its only caller, so it carries no
//  observable state).  [NOT byte-identical] placement-dependent (the relative
//  E8 call to BankCacheRangeRelease).
static DWORD *BankCacheSlotReset(DWORD *obj)
{
    if (obj == 0 || obj[3] > obj[4])
        F3InvalidParam();                        // original: __invalid_parameter_noinfo
    if (obj[0] == 0)
        F3InvalidParam();                        // original: __invalid_parameter_noinfo
    if (obj[3] != obj[4])
    {
        BankCacheRangeRelease(obj + 3, obj + 4);
        obj[4] = obj[3];
    }
    return obj;
}


//  UpdateBankCacheSlot  (0x6254B0 - 0x6255B4)  -- the bank-cache slot helper:
//  the dest/source copy-or-grow over the +0x0C/+0x10/+0x14 list words
//  (+0x0C start / +0x10 end / +0x14 capacity end).  When the new source range
//  is empty, reset the slot; when it fits the current use, copy the new range
//  and Release the old tail; when it fits the remaining capacity, copy the
//  prefix and append the remainder; otherwise Release and free the old range,
//  re-bind the slot to a fresh allocation, and append the full range.  [NOT
//  byte-identical] placement-dependent (the relative E8 calls to
//  BankCacheRangeRelease / BankCacheCopyRangeEnd / BankCacheAppendBlock /
//  BankCacheSlotReinit / BankCacheSlotReset / LHFree).
static DWORD *UpdateBankCacheSlot(DWORD *obj, DWORD *srcList)
{
    if (obj == srcList)
        return obj;

    DWORD srcStart = srcList[3];
    DWORD srcEnd = srcList[4];
    DWORD newCount = (srcEnd - srcStart) >> 2;

    if (newCount == 0)
    {
        BankCacheSlotReset(obj);
        return obj;
    }

    DWORD curStart = obj[3];
    DWORD curCount = (obj[4] - obj[3]) >> 2;

    if (newCount <= curCount)
    {
        DWORD *newEnd = BankCacheCopyRangeEnd((const DWORD *)srcStart, (const DWORD *)srcEnd, obj + 3);
        BankCacheRangeRelease(newEnd, obj + 4);
        obj[4] = obj[3] + 4 * newCount;
        return obj;
    }

    DWORD capacity;
    if (curStart != 0)
        capacity = (obj[5] - curStart) >> 2;
    else
        capacity = 0;

    if (newCount <= capacity)
    {
        DWORD srcSplit = srcStart + 4 * curCount;
        BankCacheCopyRangeEnd((const DWORD *)srcStart, (const DWORD *)srcSplit, obj + 3);
        obj[4] = (DWORD)BankCacheAppendBlock((const DWORD *)srcSplit, (const DWORD *)srcEnd, obj + 4);
        return obj;
    }

    if (curStart != 0)
    {
        BankCacheRangeRelease(obj + 3, obj + 4);
        LHFree((void *)(obj + 3));
    }

    if (BankCacheSlotReinit(obj, (unsigned int)newCount) != 0)
        obj[4] = (DWORD)BankCacheAppendBlock((const DWORD *)srcStart, (const DWORD *)srcEnd, obj + 3);

    return obj;
}


//  MountLipsyncBank  (0x61C170 - 0x61C236)  -- mount one .bnk speech / lipsync bank
//  over the engine's +0xC8 sub-object: the GetWideStringHash cache lookup
//  (FindBankCacheEntry), the OutBlockInit wide-string build, the file-subsystem
//  FileSubsysMountCollection (0x1801620) mount with the AnimsBankMount
//  callback, the entry vtable slot 2 dispatch, and the cache update
//  (UpdateBankCacheEntry / UpdateBankCacheSlot).  The deep dependency chain
//  (AnimsBankMount's stubbed leaves) remains stubbed; the out-block dtor runs
//  as the OutBlockDtor implemented above.  [NOT byte-identical] placement-dependent
//  (the relative E8 calls to GetWideStringHash / FindBankCacheEntry / GetFileSubsystem
//  / OutBlockInit / FileSubsysMountCollection / UpdateBankCacheEntry / UpdateBankCacheSlot /
//  OutBlockDtor + the entry vtable slot 2 dispatch + the __security_cookie prologue).
static void MountLipsyncBank(void *obj, F3WString *ws, int a3)
{
    CGameEngine *g = (CGameEngine *)obj;
    char *base = (char *)obj;

    int hash = GetWideStringHash(ws);            // sub_56DFD0

    DWORD v9[2] = { 0, 0 };
    FindBankCacheEntry(base + 0xC8, v9, &hash);   // 0x622E70

    if (v9[0] == 0 || v9[0] != (DWORD)g->sub0xC8Node)
        F3InvalidParam();                         // original: __invalid_parameter_noinfo (no return)

    if (v9[1] == (DWORD)g->sub0xE0Block)
    {
        void *fs = GetFileSubsystem((void *)v9[0]);   // sub_1801C20
        char outblock[64];                              // the 64-byte out block (v10)
        memset(outblock, 0, 64);
        OutBlockInit((F3WString *)outblock, ws, a3);    // 0x625D10 -> OutBlockInit

        FileSubsysMountCollection(fs, (void **)&v9[0],
                                  (unsigned char (__cdecl *)(int, int))AnimsBankMount,
                                  (int)outblock);        // sub_1801620

        if (v9[0] != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)v9[0])[2])((void *)v9[0]);  // the entry's vtable slot 2 (stdcall)

        void *cacheNode = UpdateBankCacheEntry(base + 0xC8, (DWORD *)&hash);   // 0x626D20
        BYTE v11[24];                                       // the uninitialized 24-byte source block (dead)
        memset(v11, 0, 24);
        UpdateBankCacheSlot((DWORD *)cacheNode, (DWORD *)v11);   // 0x6254B0

        OutBlockDtor(outblock);                                // the out-block dtor
    }
}


//  VfsEntryLoad  (0x180D3F0 - 0x180D571)  -- the per-entry VFS load: hash the
//  path (GetWideStringHash / sub_56DFD0), look the entry up in the archive
//  collection (VfsCollectionTreeSearch / sub_180F0E0 tree search), and -- when
//  the entry matches a data entry -- dispatch the matched provider's reload
//  (the archive-manager vtable slot 12, thiscall: (archive, wide-string)) with
//  the provider's own ref handling (the archive handle is AddRef'd through
//  GetArchiveSlot and released through vtable slot 2).  The reload writes the
//  wide string into the out block and returns the out pointer; every other
//  path falls through to the shared wide-string tail (the SSO-layout reset +
//  SpeechBankWideAssign + the e1/e2 copy).  IDA renamed sub_180D3F0 ->
//  VfsEntryLoad.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  GetWideStringHash / VfsCollectionTreeSearch / GetFileSubsystem /
//  FileSubsysEntrySearch / GetArchiveSlot / SpeechBankWideAssign + the vtable
//  dispatches + the __security_cookie prologue of the callee).
//  forward declarations -- VfsCollectionTreeSearch (sub_180F0E0) and
//  FileSubsysEntrySearch (sub_18014F0) are defined further down the file.
extern void *VfsCollectionTreeSearch(void *collection, DWORD *out, int *hash);

extern int FileSubsysEntrySearch(void *fileSubsystem, void *entry);


static void *VfsEntryWriteWideString(void *out, F3WString *src);


//  VfsEntryWriteWideString  (0x56E080 - 0x56E0B8)  -- the per-entry VFS load's
//  wide-string writer: reset the SSO layout (cap 7 / len 0 / SSO word 0),
//  assign the source wide string into the out block (SpeechBankWideAssign),
//  copy the source's e1/e2 words (+0x1C / +0x20) into the block, and return
//  the out pointer.  IDA renamed sub_56E080 -> VfsEntryWriteWideString.
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  SpeechBankWideAssign).
static void *VfsEntryWriteWideString(void *out, F3WString *src)
{
    DWORD *o = (DWORD *)out;
    o[0x18 / 4] = 7;                            // cap = 7
    o[0x14 / 4] = 0;                            // len = 0
    *(WORD *)((BYTE *)o + 0x04) = 0;            // the SSO buffer word = 0
    SpeechBankWideAssign((F3WString *)out, src, 0, 0xFFFFFFFFu);
    o[0x1C / 4] = ((DWORD *)src)[7];            // e1
    o[0x20 / 4] = ((DWORD *)src)[8];            // e2
    return out;
}


extern void *VfsEntryLoad(void *collection, void **out, int a2, F3WString *path)
{
    int hash = GetWideStringHash(path);            // sub_56DFD0

    // the tree search (sub_180F0E0): the root wrapper in slot 0, the found node
    // (or the sentinel) in slot 1
    DWORD search[2] = { 0, 0 };
    VfsCollectionTreeSearch(collection, search, &hash);   // sub_180F0E0

    DWORD *wrapper = (DWORD *)((DWORD *)collection)[0];
    if (search[0] == 0 || search[0] != (DWORD)wrapper)
        F3InvalidParam();                         // __invalid_parameter_noinfo (no return)

    DWORD *found = (DWORD *)search[1];
    DWORD *sentinel = (DWORD *)((DWORD *)collection)[6];

    F3WString *v4 = path;

    if (found != sentinel)
    {
        // slow path -- the tree search found a node
        DWORD *v7 = (DWORD *)search[0];
        if (v7 == 0)
            F3InvalidParam();
        v7 = (DWORD *)*v7;     // the root wrapper's content = the collection pointer
        if (found == (DWORD *)v7[6])
            F3InvalidParam();  // found == sentinel (unreachable)

        void *FileSubsystem = GetFileSubsystem(found);   // sub_1801C20
        int v13 = FileSubsysEntrySearch(FileSubsystem, (void *)(DWORD)a2);   // sub_18014F0

        if (v13 != 0)
        {
            // the matching data entry: bound check, then the reload dispatch
            unsigned int v12 = (unsigned int)((DWORD *)found)[7];   // the wide-string address
            if (v12 > ((DWORD *)found)[8])
                F3InvalidParam();
            DWORD *v13p = (DWORD *)((DWORD *)found)[4];
            if (v13p == 0)
                F3InvalidParam();
            v13p = (DWORD *)*v13p;
            if (v12 >= v13p[4])
                F3InvalidParam();
            F3SharedBuffer **slot = GetArchiveSlot((F3SharedBuffer **)&a2);   // sub_180AC90
            DWORD archive = *(DWORD *)slot;      // the archive handle written into a2
            typedef int (__thiscall *EntryReload12Fn)(void *self, unsigned int idx);
            int v15 = ((EntryReload12Fn)F3_VT((void *)archive)[12])((void *)archive, v12);
            if (a2 != 0)
                ((void (__stdcall *)(int))F3_VT((void *)(DWORD)a2)[2])(a2);   // the archive's slot 2 (stdcall)
            if (v15 != 0)
            {
                return VfsEntryWriteWideString((void *)out, (F3WString *)(DWORD)v12);  // sub_56E080(out, v12)
            }
        }
        else
        {
            // the not-found path: the 36-byte per-index walk
            v4 = (F3WString *)(DWORD)((DWORD *)found)[7];
            if ((unsigned int)v4 > ((DWORD *)found)[8])
                F3InvalidParam();
            DWORD *v17 = (DWORD *)((DWORD *)found)[4];
            for (;;)
            {
                DWORD *v18 = (DWORD *)((DWORD *)found)[8];
                if ((DWORD)((DWORD *)found)[7] > (DWORD)v18)
                    F3InvalidParam();
                DWORD *v19 = (DWORD *)((DWORD *)found)[4];
                if (v17 == 0 || v17 != v19)
                    F3InvalidParam();
                if ((DWORD)v4 == (DWORD)v18)
                {
                    v4 = path;
                    goto tail;
                }
                F3SharedBuffer **slot = GetArchiveSlot((F3SharedBuffer **)&a2);   // sub_180AC90
                DWORD archive = *(DWORD *)slot;
                DWORD *v21 = v17;
                if (v21 == 0)
                    F3InvalidParam();
                v21 = (DWORD *)*v21;
                if ((unsigned int)v4 >= v21[4])
                    F3InvalidParam();
                typedef int (__thiscall *EntryReload12Fn)(void *self, F3WString *src);
                int v22 = ((EntryReload12Fn)F3_VT((void *)archive)[12])((void *)archive, v4);
                if (a2 != 0)
                    ((void (__stdcall *)(int))F3_VT((void *)(DWORD)a2)[2])(a2);   // the archive's slot 2 (stdcall)
                if (v22 != 0)
                    break;
                if (v17 == 0)
                    F3InvalidParam();
                v21 = (DWORD *)*v17;
                if ((unsigned int)v4 >= v21[4])
                    F3InvalidParam();
                v4 = (F3WString *)((BYTE *)v4 + 36);   // v4 += 18 wchars
            }
            // the break: the reload matched
            if (v17 == 0)
                F3InvalidParam();
            DWORD *v17p = (DWORD *)*v17;
            if ((unsigned int)v4 >= v17p[4])
                F3InvalidParam();
        }
    }
tail:
    return VfsEntryWriteWideString((void *)out, v4);
}


//  CCompositeFileSystemAddRef  (0x5AFB70 - 0x5AFBAB)  -- forward declaration
//  (the record vtable's slot 1; defined next to the vtable).
static int WINAPI CCompositeFileSystemAddRef(void *obj);


//  CCompositeFileSystem::`vftable' (0x1BF79F8 in the original) -- the vtable
//  the +0x00 slot of the 60-byte record out-block carries.  The original is a
//  10-slot vtable; only slot 1 (AddRef) is implemented in this build and it is
//  the only slot RecordAllocBlock dispatches through.
static void *g_CCompositeFileSystemVtable[10] = {
    0,                                         // slot 0  (sub_5AFC10)
    (void *)CCompositeFileSystemAddRef,        // slot 1  (sub_5AFB70)
    0, 0, 0, 0, 0, 0, 0, 0                     // slots 2-9 (sub_5AFBB0 / sub_18A4F80 / sub_18A5110 / ...)
};


//  CCompositeFileSystemAddRef  (0x5AFB70 - 0x5AFBAB)  -- the record vtable's
//  slot 1: the refcount increment at +0x04 (stdcall, one int arg, returns the
//  new count).  Reproduced without the __security_cookie prologue (this build
//  runs no stack-cookie check); the dispatch in RecordAllocBlock ignores the
//  return value.
static int WINAPI CCompositeFileSystemAddRef(void *obj)
{
    return (int)InterlockedIncrement((volatile LONG *)((DWORD *)obj + 1));
}


//  RecordBlockInit  (sub_18A53A0, 0x18A53A0 - 0x18A5405)  -- the block fill:
//  installs the CCompositeFileSystem vftable at +0x00 (the original first
//  stores the base CAddRelQueryImp<IFileSystem,...> vftable, which is
//  immediately overwritten before any use -- not reproduced), zeroes +0x04,
//  allocates a 4-byte self-referencing sub-block at +0x08 (its content is the
//  address of the +0x08 slot), zeroes +0x14 / +0x18 / +0x1C, allocates a second
//  4-byte self-referencing sub-block at +0x20 (its content is the address of
//  the +0x20 slot), zeroes +0x2C / +0x30 / +0x34, stores a2 at +0x38, and
//  returns the block.  __userpurge convention in the original (esi = the
//  block, a2 on the stack, callee cleans 4); cdecl here.  [NOT byte-identical]
//  placement-dependent (the high-VA vftable ref).
static DWORD *RecordBlockInit(DWORD *block, int a2)
{
    block[0] = (DWORD)g_CCompositeFileSystemVtable;   // the final vftable
    block[1] = 0;
    block[2] = 0;
    {
        DWORD *w = (DWORD *)LHAlloc(4);
        if (w != 0)
        {
            *w = (DWORD)(block + 2);
            block[2] = (DWORD)w;
        }
    }
    block[5] = 0;
    block[6] = 0;
    block[7] = 0;
    block[8] = 0;
    {
        DWORD *w = (DWORD *)LHAlloc(4);
        if (w != 0)
        {
            *w = (DWORD)(block + 8);
            block[8] = (DWORD)w;
        }
    }
    block[11] = 0;
    block[12] = 0;
    block[13] = 0;
    block[14] = (DWORD)a2;
    return block;
}


//  RecordAllocBlock  (sub_18A5490, 0x18A5490 - 0x18A54C5)  -- the 60-byte
//  record out-block builder: LHAlloc(60), then the block fill (RecordBlockInit),
//  then the vtable-slot-1 dispatch on the result (+0x04, stdcall: (result)).
//  cdecl in the original; returns the out-pointer.  [NOT byte-identical]
//  placement-dependent (the relative call to RecordBlockInit + the
//  __security_cookie prologue of the callee).
static void *RecordAllocBlock(void **out, int a2)
{
    DWORD *block = (DWORD *)LHAlloc(60);
    if (block != 0)
        block = RecordBlockInit(block, a2);
    else
        block = 0;
    *out = (void *)block;
    if (block != 0)
        ((int (WINAPI *)(void *))F3_VT(block)[1])(block);   // the record's vtable slot 1
    return out;
}


// =============================================================
//  The record-table pair-vector chain  (sub_5BB220 / sub_5BA3A0 /
//  sub_5BA540 / sub_5B8130 / sub_5B9F20 / sub_5BB020 / sub_5B9E80 /
//  sub_5B9EC0 / sub_5B99E0 / sub_5B8150 / sub_5B7150) -- the
//  std::vector-style machinery that RecordTableOp (sub_5B6670) drives.
//  The record table is the {begin, cursor, capacityEnd} triple living at
//  the record block's +0x0C / +0x10 / +0x14 (i.e. at table+0 / +4 / +8
//  once the caller has passed block + 8); its elements are 8-byte
//  refcounted pairs {void *handle, int index} whose vtable slot 1
//  (offset 4) is AddRef and slot 2 (offset 8) is Release.
//
//  This is the 8-byte twin of the 4-byte record-array growth chain lower
//  down this file (sub_71B980 / sub_71AAA0 / sub_71AFA0 / sub_71B2C0 /
//  sub_71ACC0 / sub_71B3B0 / sub_71B440 / sub_71B630) -- same shape, same
//  "vector<T> too long" throw, but an 8-byte element stride and a
//  pair-copying leaf set, so it is reimplemented here rather than shared.
//  The originals are a mix of __userpurge / __fastcall shapes (the
//  container and the cursors travel in EAX / ECX / EDI / ESI); every one
//  is declared here as a plain free function with the register-carried
//  inputs written as the leading parameters, per the project convention.
//  [NOT byte-identical] for all of them: the relative E8 calls, the
//  vtable slot dispatches, the high-VA globals (the heap table at
//  dword_2075B24) and the placement.
// =============================================================

//  The shared "vector<T> too long" throw, defined further down this file
//  (sub_71B980, 0x71B980 - 0x71B9A8) for the 4-byte record-array chain;
//  sub_5B8390 is the byte-for-byte equivalent for this chain.
static __declspec(noreturn) void sub_71B980(void);


//  RecordTableCopyRange  (0x5BB220 - 0x5BB25A)  -- the forward range
//  copy: walk [src, srcEnd) in 8-byte pair steps and copy each pair into
//  [dest, ...), AddRef'ing the copied handle (vtable slot 1, offset 4,
//  stdcall) once per pair.  A null dest pointer skips the stores but
//  keeps the walk alive.  __userpurge in the original (dest in EAX, src
//  in ECX, srcEnd on the stack); returns the final dest cursor.  cdecl
//  here.
static DWORD *RecordTableCopyRange(DWORD *dest, DWORD *src, DWORD *srcEnd)
{
    DWORD *s = src;
    DWORD *d = dest;
    for (; s != srcEnd; s += 2, d += 2)
    {
        if (d != 0)
        {
            DWORD v = *s;
            *d = v;
            if (v != 0)
                ((int (WINAPI *)(void *))F3_VT((void *)v)[1])((void *)v);   // vt[1] (offset 4)
            d[1] = s[1];
        }
    }
    return d;
}


//  RecordTableFillRange  (0x5BA3A0 - 0x5BA3D6)  -- the fill helper:
//  write `count` copies of the pair at src into [dest, ...), AddRef'ing
//  the handle (vtable slot 1) once per copy.  __usercall in the original
//  (count in EAX, dest in ECX, src on the stack); cdecl here.
static void RecordTableFillRange(DWORD *dest, const DWORD *src, unsigned int count)
{
    DWORD *d = dest;
    while (count != 0)
    {
        if (d != 0)
        {
            DWORD v = *src;
            *d = v;
            if (v != 0)
                ((int (WINAPI *)(void *))F3_VT((void *)v)[1])((void *)v);   // vt[1] (offset 4)
            d[1] = src[1];
        }
        d += 2;
        --count;
    }
}


//  RecordTableAssignRange  (0x5BA540 - 0x5BA580)  -- the assign helper:
//  for each slot in [dest, destEnd), AddRef the source handle (vtable
//  slot 1), Release the outgoing handle (vtable slot 2) and overwrite the
//  slot with the source pair.  __usercall in the original (dest in EAX,
//  src in EDI, destEnd on the stack); cdecl here.
static void RecordTableAssignRange(DWORD *dest, DWORD *destEnd, const DWORD *src)
{
    for (DWORD *d = dest; d != destEnd; d += 2)
    {
        if (*src != 0)
            ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)*src)[1])((void *)(DWORD)*src);   // vt[1] (offset 4)
        if (*d != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)*d)[2])((void *)(DWORD)*d);      // vt[2] (offset 8)
        *d = *src;
        d[1] = src[1];
    }
}


//  RecordTableDestroyRange  (0x5B8130 - 0x5B814D)  -- the range release:
//  Release every non-null handle in [first, last) through vtable slot 2
//  (offset 8, stdcall).  __usercall in the original (first in ECX, last
//  in EDI); a plain free function here.
static void RecordTableDestroyRange(DWORD *first, DWORD *last)
{
    for (DWORD *i = first; i != last; ++i)
    {
        if (*i != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)*i)[2])((void *)(DWORD)*i);   // vt[2] (offset 8)
    }
}


//  RecordTableAllocElements  (0x5B9F20 - 0x5B9F8B)  -- the LHAlloc wrapper
//  with the bad_alloc throw: when the element count is non-zero and the
//  unsigned 0xFFFFFFFF / count is < 8 (the addressable-limit guard),
//  build the stdext::bad_alloc record and std::_Throw it; otherwise
//  LHAlloc(8 * count).  __usercall in the original (the count in EAX);
//  cdecl here.  The original inlines the bad_alloc record + throw; the
//  project models that as a plain throw (see sub_71AAA0 below).
static DWORD *RecordTableAllocElements(unsigned int count)
{
    if (count != 0 && (unsigned int)(0xFFFFFFFFu / count) < 8)
        throw std::bad_alloc();
    return (DWORD *)LHAlloc(8 * count);
}


//  RecordTableCopyRangeBackward  (0x5BB020 - 0x5BB066)  -- the reverse
//  range copy: walk [srcStart, srcEnd) and [dest-, destEnd) downwards in
//  lockstep, AddRef'ing each incoming handle (vtable slot 1) and
//  Release'ing each outgoing one (vtable slot 2) before overwriting the
//  slot.  Returns the final dest cursor.  __usercall in the original
//  (destEnd in EAX, srcEnd in ECX, srcStart on the stack); cdecl here.
static DWORD *RecordTableCopyRangeBackward(DWORD *destEnd, DWORD *srcEnd, DWORD *srcStart)
{
    DWORD *s = srcEnd;
    DWORD *d = destEnd;
    if (srcStart == srcEnd)
        return d;
    do
    {
        DWORD v = *--s;
        --d;
        if (v != 0)
            ((int (WINAPI *)(void *))F3_VT((void *)v)[1])((void *)v);   // vt[1] (offset 4)
        if (*d != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)*d)[2])((void *)(DWORD)*d);  // vt[2] (offset 8)
        *d = *s;
        d[1] = s[1];
    } while (s != srcStart);
    return d;
}


//  RecordTableShiftUp  (0x5B9E80 - 0x5B9E9F)  -- the shift-up mover:
//  copy [src, rangeEnd) one pair up onto [dest, ...), i.e. make room at
//  src for a new element.  Returns the new dest cursor (the shifted
//  array's end).  The original is a 6-instruction trampoline: it reloads
//  both stack args into ECX / EAX, pushes the caller's live EDX as the
//  third (range-end) argument and tail-calls RecordTableCopyRange with
//  callee cleanup (retn 8).  EDX therefore carries the range end here as
//  an implicit third input -- both call sites load it with the table's
//  cursor immediately before the call.
static DWORD *RecordTableShiftUp(DWORD *src, DWORD *dest, DWORD *rangeEnd)
{
    return RecordTableCopyRange(dest, src, rangeEnd);
}


//  RecordTableShiftDown  (0x5B9EC0 - 0x5B9F01)  -- the shift-down mover:
//  run the reverse copy over [srcStart, srcEnd) onto the dest cursor and
//  return the dest cursor shrunk by the moved region (destEnd -
//  8 * ((srcEnd - srcStart) >> 3)).  __usercall in the original (srcEnd
//  in EAX, destEnd in EDI, srcStart on the stack, plain retn); a plain
//  free function here.
static DWORD RecordTableShiftDown(DWORD *srcEnd, DWORD *destEnd, DWORD *srcStart)
{
    RecordTableCopyRangeBackward(destEnd, srcEnd, srcStart);
    return (DWORD)((int)destEnd - 8 * ((int)(srcEnd - srcStart) >> 3));
}


//  RecordTableAdvanceCursor  (0x5B99E0 - 0x5B9A26)  -- the bounds-checked
//  cursor bump: validate `cursor + 8 * count` against the record block's
//  own window -- the floor is table[3] (+0x0C, the array start) and the
//  ceiling is table[4] (+0x10, the cursor), both read through the anchor
//  at cursor[0] (**(cursor[0])) -- then add 8 * count to the cursor slot.
//  Returns the pair.  __userpurge in the original (the pair in ESI, count
//  on the stack, retn 4); a plain free function here.  The two bounds
//  come from the same object, so the anchor's null path reads the
//  low-identity page exactly like the original.
static DWORD *RecordTableAdvanceCursor(DWORD *pair, int count)
{
    DWORD *anchor = (DWORD *)pair[0];
    DWORD *win;
    if (anchor != 0)
        win = (DWORD *)*anchor;
    else
    {
        F3InvalidParam();
        anchor = (DWORD *)pair[0];
        win = (anchor != 0) ? (DWORD *)*anchor : 0;
    }
    DWORD next = (DWORD)(8 * count + (int)pair[1]);
    if (next > *(DWORD *)((char *)win + 16) || next < *(DWORD *)((char *)win + 12))
        F3InvalidParam();
    pair[1] = (DWORD)((int)pair[1] + 8 * count);
    return pair;
}


//  RecordTableInsertAt  (0x5B8150 - 0x5B8381)  -- the grow-or-insert
//  helper: the capacity / size bookkeeping (the element stride is 8), the
//  0x1FFFFFFF "vector<T> too long" guard, then either an in-place insert
//  at `pos` (shifting the tail up or down and assigning the new pair)
//  or a full reallocate-and-rebuild.  __userpurge in the original (the
//  table in EAX; the value pair, an unused slot and `pos` on the stack,
//  callee cleanup retn 0Ch).  The EAX result the original leaves behind is
//  dead -- the sole caller ignores it -- so this returns void.
//  [NOT byte-identical] placement-dependent.
static void RecordTableInsertAt(DWORD *table, DWORD *value, DWORD *anchorUnused, DWORD *pos)
{
    (void)anchorUnused;                   // sub_5B8150's arg_4: the table's +0x08 anchor, never read
    DWORD *begin   = table + 3;                                // +0x0C the array start
    DWORD *cursor  = table + 4;                                // +0x10 the live cursor
    DWORD *capEnd  = table + 5;                                // +0x14 the capacity end
    unsigned int capSize = (*begin != 0) ? ((unsigned int)(*capEnd - *begin) >> 3) : 0;
    unsigned int size    = (unsigned int)(*cursor - *begin) >> 3;
    if (0x1FFFFFFFu - size < 1u)
        sub_71B980();                                          // noreturn
    unsigned int need = size + 1;

    if (capSize >= need)
    {
        // ---- in-place insert: there is spare capacity ----
        DWORD v15 = value[0];
        DWORD tmp[2];                                          // the AddRef'd copy of the value
        if (((unsigned int)((int)*cursor - (int)pos) >> 3) != 0)
        {
            // `pos` is short of the cursor: shift the tail up one pair,
            // close the gap the shift opened, then assign the new pair.
            tmp[0] = v15;
            if (v15 != 0)
                ((int (WINAPI *)(void *))F3_VT((void *)v15)[1])((void *)v15);   // vt[1] (offset 4)
            tmp[1] = value[1];
            *cursor = (DWORD)RecordTableShiftUp((DWORD *)(DWORD)*cursor - 2, (DWORD *)(DWORD)*cursor,
                                                (DWORD *)(DWORD)*cursor);
            RecordTableShiftDown((DWORD *)(DWORD)*cursor - 2, (DWORD *)(DWORD)*cursor, pos);
            RecordTableAssignRange(pos, pos + 2, tmp);
        }
        else
        {
            // appending at the cursor: make room (a no-op here), fill the
            // new tail slot, bump the cursor and re-assign the last slot.
            tmp[0] = v15;
            if (v15 != 0)
                ((int (WINAPI *)(void *))F3_VT((void *)v15)[1])((void *)v15);   // vt[1] (offset 4)
            tmp[1] = value[1];
            RecordTableShiftUp(pos, pos + 2, (DWORD *)(DWORD)*cursor);
            RecordTableFillRange((DWORD *)(DWORD)*cursor, tmp,
                                   1u - ((unsigned int)((int)*cursor - (int)pos) >> 3));
            *cursor = (DWORD)((int)*cursor + 8);
            RecordTableAssignRange(pos, (DWORD *)(DWORD)*cursor - 2, tmp);
        }
        if (v15 != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)v15)[2])((void *)v15);      // vt[2] (offset 8)
        return;
    }

    // ---- grow: a fresh buffer, a full rebuild, then release the old one ----
    {
        unsigned int half   = capSize >> 1;
        unsigned int newCap;
        if (0x1FFFFFFFu - half >= capSize)
            newCap = half + capSize;                 // the 1.5x growth
        else
            newCap = 0;
        if (newCap < need)
            newCap = need;

        DWORD *buf = (DWORD *)RecordTableAllocElements(newCap);
        unsigned int idx = (unsigned int)((int)pos - (int)(DWORD)*begin) >> 3;   // the insert index
        RecordTableFillRange(buf + idx, value, 1);                     // the new pair
        RecordTableCopyRange(buf, (DWORD *)(DWORD)*begin, pos);                // before the insert point
        RecordTableCopyRange(buf + idx + 2, pos, (DWORD *)(DWORD)*cursor);     // after the insert point
        unsigned int newSize = ((unsigned int)(*cursor - *begin) >> 3) + 1;
        if (*begin != 0)
        {
            RecordTableDestroyRange((DWORD *)(DWORD)*begin, (DWORD *)(DWORD)*cursor);
            LHFreeCore((void *)(DWORD)*begin);   // the original's [dword_2075B24+0x10] free slot
        }
        *capEnd = (DWORD)(buf + newCap * 2);
        *cursor = (DWORD)(buf + newSize * 2);
        *begin  = (DWORD)buf;
    }
}


//  RecordTableInsertHinted  (0x5B7150 - 0x5B71E6)  -- the hinted-insert
//  wrapper: derive the hint index from the cursor (the iterator range
//  sanity checks fire only when the cursor is not a whole number of pairs
//  past the array start, which never happens with an 8-byte element, so
//  the hint is always 0 in practice), run RecordTableInsertAt, then write
//  the out pair {the table's anchor slot, the (advanced) array start}.
//  __userpurge in the original (the table in EAX; the out pair, the value,
//  the hint and the cursor on the stack, retn 10h); a plain free function
//  here.  [NOT byte-identical] placement-dependent.
static DWORD *RecordTableInsertHinted(DWORD *table, DWORD *out, DWORD *value, DWORD *pos, DWORD cursor)
{
    DWORD begin = table[3];
    DWORD hint;
    if (((cursor - begin) & 0xFFFFFFF8) != 0)
    {
        if (begin > cursor)
            F3InvalidParam();
        if (pos != 0 && pos != (DWORD *)(DWORD)table[0])
            F3InvalidParam();
        hint = (DWORD)((int)(cursor - begin) >> 3);
    }
    else
        hint = 0;

    // sub_5B7150 forwards (value, a4, a5) -- the insert position sub_5B8150
    // actually uses is a5 (the cursor); a4 (the table's +0x08 anchor) is dead.
    RecordTableInsertAt(table, value, pos, (DWORD *)(DWORD)cursor);

    begin = table[3];
    if (begin > table[4])
        F3InvalidParam();
    DWORD pair[2];
    pair[0] = table[0];                     // the anchor (the record block's +0x08 slot)
    pair[1] = begin;
    RecordTableAdvanceCursor(pair, (int)hint);
    out[1] = pair[1];
    out[0] = pair[0];
    return out;
}


//  RecordTableOp  (0x5B6670 - 0x5B66E1)  -- the record-table helper:
//  push the {handle, index} pair at `value` onto the record table living
//  at the record block's +0x08 slot (the caller passes block + 8).  When
//  the table has spare capacity the pair is appended inline (the handle
//  AddRef'd through vtable slot 1) and the cursor advances by 8; when it
//  is full the whole hinted-insert chain takes over.  The EAX result is
//  the appended index on the inline path and the insert helper's out
//  pointer on the growth path -- the caller (RecordCollectionOp) ignores
//  it.  __userpurge in the original (the table in EDI, the pair on the
//  stack, retn 4); a plain free function here.
//  [NOT byte-identical] placement-dependent (the E8 call to
//  RecordTableInsertHinted + the vtable slot-1 dispatch).
static unsigned int RecordTableOp(DWORD *table, DWORD *value)
{
    DWORD *begin  = table + 3;                                 // +0x0C the array start
    DWORD *capEnd = table + 5;                                 // +0x14 the capacity end
    DWORD *cursor = table + 4;                                 // +0x10 the live cursor
    unsigned int capSize = (*begin != 0) ? ((unsigned int)(*capEnd - *begin) >> 3) : 0;
    unsigned int size = (unsigned int)(*cursor - *begin) >> 3;

    if (size >= capSize)
    {
        if (*begin > *cursor)
            F3InvalidParam();
        DWORD out[2];                                          // the insert helper's out pair (unused)
        return (DWORD)RecordTableInsertHinted(table, out, value, (DWORD *)(DWORD)table[0], *cursor);
    }

    unsigned int result = capSize;
    if (*cursor != 0)
    {
        DWORD v = value[0];
        *cursor = v;
        if (v != 0)
            ((int (WINAPI *)(void *))F3_VT((void *)v)[1])((void *)v);   // vt[1] (offset 4)
        result = value[1];
        cursor[1] = value[1];
    }
    *cursor = (DWORD)((int)*cursor + 8);
    return result;
}


//  WordSwapWrite  (0x5B6320 - 0x5B6397)  -- the flag-gated word write: the
//  write-side twin of ObjectFlagCodec (sub_4C5CF0, engine/gamemain_gui.cpp),
//  but dispatched through the stream's vtable slot 4 (the write slot) instead
//  of slot 3, and with the reversal applied to a COPY of the word before the
//  dispatch (the caller's word is never written back).  When the object's +0x05
//  flag byte is set, the word is byte-reversed (the 4-byte reverse leaf
//  sub_5B63B0 -- byte-identical to Swap4Bytes sub_4C6770 apart from the
//  __security_check_cookie displacement; inlined here exactly as
//  ObjectFlagCodec / ContainerDecodeCodec inline it) and handed to the slot
//  through the {&swapped, 0} byref; when the byte is clear the caller's own
//  word pointer is handed over as is.  Either way the slot runs once with 4
//  bytes and the function returns (result == 0) -- the byte its caller stores
//  back at its own +0x04 flag slot.  __thiscall in the original (the object in
//  ECX, the word pointer as the single stack arg, `retn 4`); declared
//  object-first here.  [NOT byte-identical] placement-dependent (the E8 call to
//  the reversal site + the indirect FF D0 vt[4] call).  IDA: sub_1_5B6310 ->
//  WordSwapWrite / sub_1_5B63A0 -> Swap4Bytes_1 (the duplicate 4-byte reverse).
//  Made non-static for PayloadSyncSwap (sub_727570) in engine/gamemain_gui.cpp.
char WordSwapWrite(BYTE *obj, int *word)
{
    DWORD stream = *(DWORD *)obj;                    // the vt[4] this (the inner stream object)
    int byref[2];
    int swapped;
    if (*(BYTE *)(obj + 5) != 0)
    {
        swapped = *word;                             // the reversal works on a copy (the original's var_4)
        BYTE *b = (BYTE *)&swapped;                  // Swap4Bytes_1 (sub_5B63B0) -- the 4-byte reverse
        BYTE t0 = b[0], t1 = b[1], t2 = b[2], t3 = b[3];
        b[0] = t3; b[1] = t2; b[2] = t1; b[3] = t0;
        byref[0] = (int)&swapped;
    }
    else
    {
        byref[0] = (int)word;                        // the caller's own word, un-reversed
    }
    byref[1] = 0;
    //  the vt[4] slot dispatch (thiscall -- the inner object, the byref, 4)
    return (char)(((int (__thiscall *)(DWORD, int *, int))F3_VT((void *)stream)[4])(stream, byref, 4) == 0);
}


//  RecordCollectionOp  (0x18A5410 - 0x18A5484)  -- the record-collection op:
//  the region-bound sanity check on the record block (this[12] - this[11] must
//  be a multiple of 28, else return 0 -- the magic-multiply division 0x92492493
//  is the signed /28 idiom), the a2 == 0 trap (int 3 / debugbreak, return 0), the
//  vtable-slot-1 (AddRef) dispatch on the bank handle a2 (stdcall: (bank)), the
//  2-DWORD stack out-slot (+0x00 = the bank handle a2, stored before the
//  slot-1 dispatch; +0x04 = the third argument a3, stored after), the
//  record-table helper (RecordTableOp, sub_5B6670 -- edi = the block's +0x08
//  slot, which pushes the {bank, a3} pair onto the record block's pair vector
//  at +0x0C..+0x14; implemented together with the whole sub_5B7150 / sub_5B8150
//  / sub_5B9F20 / sub_5BB220 / ... leaf chain -- see the record-table
//  pair-vector chain block above), the vtable-slot-2 (Release) dispatch on the
//  surviving record handle, and returns 1.  RecordTableOp writes its own out
//  pair into its own frame, so this function's out-slot still holds the
//  original bank handle after the call: the slot-2 release below drops the
//  caller's reference while the vector keeps its own AddRef'd one.
//  __thiscall in the original (this in ECX, two stack args: a2 / a3, retn 8);
//  declared object-first here.  [NOT byte-identical] placement-dependent (the
//  E8 call to sub_5B6670 + the vtable slot-1 / slot-2 dispatches + the
//  __security_cookie prologue).
static char RecordCollectionOp(DWORD *obj, int a2, int a3)
{
    DWORD region = obj[12] - obj[11];
    if ((int)region / 28 != 0)                          // the magic /28 idiom
        return 0;
    if (a2 == 0)
    {
        __debugbreak();                                 // int 3
        return 0;
    }
    DWORD v5[2];              // the 2-DWORD out-slot (v5[0] = the bank handle, v5[1] = the third arg)
    v5[0] = (DWORD)a2;        // the bank handle -- stored BEFORE the slot-1 dispatch (this + 0x00)
    ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)a2)[1])((void *)(DWORD)a2);   // the bank's vtable slot 1
    v5[1] = (DWORD)a3;        // the third arg -- stored AFTER the slot-1 dispatch (this + 0x04)
    RecordTableOp(obj + 2, (DWORD *)v5);   // 0x5B6670 -- the table's +0x0C..+0x14 vector
    if (v5[0] != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)v5[0])[2])((void *)(DWORD)v5[0]);   // the slot-2 (Release)
    return 1;
}


// =============================================================
//  The record-array growth chain  (sub_71B980 / sub_71B8C0 /
//  sub_71B3B0 / sub_71ACC0 / sub_71AFA0 / sub_71B630 /
//  sub_71B2C0 / sub_71AAA0 / sub_71B670 / sub_71BAB0 /
//  sub_71B0F0 / sub_71BD50) -- the deep MSVC debug-array
//  growth chain behind RecordArrayWalk: the guarded
//  reallocate/copy helper (sub_71BAB0), the out-slot writer
//  (sub_71B0F0), the LHAlloc wrapper with the bad_alloc throw
//  (sub_71AAA0), the length_error throw (sub_71B980, noreturn), the
//  release/shift/insert leaves, and the growth chain head (sub_71BD50)
//  which re-enters the array growth when the array is full.
//  The original is __thiscall in most shapes (this in ECX); here a plain
//  free function per project convention.  [NOT byte-identical]
//  placement-dependent (the E8 calls + the vtable slot-1/2 dispatches +
//  the __security_cookie prologue).
// =============================================================

//  sub_71B670  (0x71B670 - 0x71B6B3)  -- the per-entry release helper:
//  walk the [a1, a2) range and release each non-null entry through its
//  vtable slot 2 (offset 8) -- stdcall((void *)(unsigned int)obj).
static void sub_71B670(DWORD *a1, DWORD *a2)
{
    for (DWORD *i = a1; i != a2; ++i)
    {
        if (*i != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)*i)[2])((void *)(DWORD)*i);   // vt[2] (offset 8)
    }
}


//  sub_71AFA0  (0x71AFA0 - 0x71B0EF)  -- the insert helper: for each slot in
//  [a1, a2), AddRef the new value (vtable slot 1, offset 4, stdcall),
//  release the old value (vtable slot 2, offset 8) and overwrite the slot
//  with the new value.  cdecl, 3 stack args.
static void sub_71AFA0(DWORD *a1, DWORD *a2, DWORD *a3)
{
    for (DWORD *i = a1; i != a2; ++i)
    {
        if (*a3 != 0)
            ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)*a3)[1])((void *)(DWORD)*a3);   // vt[1] (offset 4)
        if (*i != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)*i)[2])((void *)(DWORD)*i);      // vt[2] (offset 8)
        *i = *a3;
    }
}


//  sub_71B2C0  (0x71B2C0 - 0x71B2F7)  -- the memmove+release helper: copy
//  the [a1, a2) region into [a3, ...), AddRef'ing each old value through
//  vtable slot 1 (offset 4, stdcall).  If a1 == a2, return a3 as-is.
//  cdecl, 3 stack args, returns the new target pointer.
static DWORD *sub_71B2C0(DWORD *a1, DWORD *a2, DWORD *a3)
{
    DWORD *v3 = a1;
    if (a1 == a2)
        return a3;
    DWORD *v4 = a3;
    for (;;)
    {
        if (v4 != NULL)
        {
            DWORD v5 = *v3;
            *v4 = *v3;
            if (v5 != 0)
                ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)v5)[1])((void *)(DWORD)v5);   // vt[1] (offset 4)
        }
        ++v3;
        ++v4;
        if (v3 == a2)
            break;
    }
    return v4;
}


//  sub_71B8C0  (0x71B8C0 - 0x71B8E9)  -- the memmove+release thunk
//  (returns sub_71B2C0(a1, a2, a3)).  stdcall, 3 stack args.
static DWORD sub_71B8C0(DWORD a1, DWORD a2, DWORD a3)
{
    return (DWORD)sub_71B2C0((DWORD *)a1, (DWORD *)a2, (DWORD *)a3);
}


//  sub_71ACC0  (0x71ACC0 - 0x71B01F)  -- the reverse shift-back helper:
//  walk [a1, a2) in reverse, releasing the live entries through vtable
//  slot 1 (offset 4, stdcall) and releasing the old values at the target
//  slots through vtable slot 2 (offset 8).  Returns the final target.
//  cdecl, 3 stack args.
static DWORD *sub_71ACC0(DWORD *a1, DWORD *a2, DWORD *a3)
{
    DWORD *v3 = a2;
    if (a1 == a2)
        return a3;
    DWORD *v4 = a3;
    for (;;)
    {
        DWORD v5 = *--v3;
        --v4;
        if (v5 != 0)
            ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)v5)[1])((void *)(DWORD)v5);   // vt[1] (offset 4)
        if (*v4 != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)*v4)[2])((void *)(DWORD)*v4);  // vt[2] (offset 8)
        *v4 = *v3;
        if (v3 == a1)
            break;
    }
    return v4;
}


//  sub_71B3B0  (0x71B3B0 - 0x71B3FA)  -- the reverse shift-back wrapper:
//  run the reverse shift-back, then return the cursor with the size of
//  the shifted region subtracted (4 * ((a2 - a1) >> 2)).
//  cdecl, 3 stack args.
static DWORD sub_71B3B0(DWORD a1, DWORD a2, DWORD a3)
{
    sub_71ACC0((DWORD *)a1, (DWORD *)a2, (DWORD *)a3);
    return (DWORD)((int)a3 - 4 * ((int)(a2 - a1) >> 2));
}


//  sub_71B440  (0x71B440 - 0x71B464)  -- the copy helper: write the new
//  value into [a1, a1 + 4*a2), AddRef'ing it (vt slot 1, offset 4) once
//  per slot.  cdecl, 3 stack args.
static void sub_71B440(DWORD *a1, int a2, DWORD *a3)
{
    for (int i = a2; i != 0; ++a1)
    {
        if (a1 != NULL)
        {
            DWORD v5 = *a3;
            *a1 = *a3;
            if (v5 != 0)
                ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)v5)[1])((void *)(DWORD)v5);   // vt[1] (offset 4)
        }
        --i;
    }
}


//  sub_71B630  (0x71B630 - 0x71B663)  -- the copy wrapper: run the copy
//  helper, then return the new cursor (a1 + 4 * a2).
//  stdcall, 3 stack args.
static DWORD sub_71B630(DWORD *a1, int a2, DWORD *a3)
{
    sub_71B440(a1, a2, a3);
    return (DWORD)((int)a1 + 4 * a2);
}


//  sub_71AAA0  (0x71AAA0 - 0x71AB0E)  -- the LHAlloc wrapper with the
//  bad_alloc throw: if the element count is non-zero and the unsigned
//  0xFFFFFFFF / count is < 4 (the addressable-limit guard), throw
//  std::bad_alloc; otherwise LHAlloc(4 * count).  cdecl, 1 stack arg.
static DWORD sub_71AAA0(unsigned int a1)
{
    if (a1 != 0 && (unsigned int)(0xFFFFFFFFu / a1) < 4)
        throw std::bad_alloc();
    return (DWORD)LHAlloc(4 * a1);
}


//  sub_71B980  (0x71B980 - 0x71B9A8)  -- the length_error throw (noreturn):
//  the "vector<T> too long" throw fired when the growth would exceed the
//  addressable capacity.  Throw std::length_error with the same message.
static __declspec(noreturn) void sub_71B980(void)
{
    throw std::length_error("vector<T> too long");
}


//  sub_71B0F0  (0x71B0F0 - 0x71B14F)  -- the out-slot writer: validate the
//  new cursor against the record-array ceiling (the +0x10 dword of the
//  object at this_[0]) and the floor (the +0x0C dword of this_[0]), then
//  write the out slot's two DWORDS -- slot[0] = the this_[0] pointer,
//  slot[1] = the new cursor.  __thiscall in the original (this in ECX);
//  here a plain free function.  [NOT byte-identical] placement-dependent.
static DWORD *sub_71B0F0(void *this_, DWORD *a2, int a3)
{
    DWORD *v3 = (DWORD *)*(DWORD **)this_;       // block[0] = this_[0]
    int v4  = (int)*(DWORD **)((char *)this_ + 4);  // block[1] = the NEW array start
    int v5;
    if (*(DWORD **)this_ != NULL)
        v5 = (int)*v3;                           // v5 = *(this_[0])
    else
    {
        F3InvalidParam();
        v5 = 0;
    }
    DWORD v6 = (DWORD)(v4 + 4 * a3);              // the new cursor
    if (v6 > *((DWORD *)(v5 + 16)) ||
        (v3 == NULL
            ? (DWORD)0 < *((DWORD *)12)             // v7 = 0, v6 < *((DWORD *)12)
            : (v6 < *((DWORD *)(v5 + 12)))))        // v7 = *v3, v6 < *((DWORD *)(v7 + 12))
        F3InvalidParam();
    a2[1] = v6;                                   // the out slot's SECOND dword = the new cursor
    *a2 = (DWORD)v3;                              // the out slot's FIRST dword = this_[0]
    return (DWORD *)a2;
}


//  sub_71BAB0  (0x71BAB0 - 0x71BDE6)  -- the reallocate/copy helper behind
//  the growth chain: validate the bounds, grow or insert-in-place.
//  __thiscall in the original (this in ECX); here a plain free function.
//  [NOT byte-identical] placement-dependent (the E8 calls + the vtable
//  slot-1/2 dispatches + the __security_cookie prologue).
static void sub_71BAB0(DWORD *this_, DWORD a2, DWORD a3, unsigned int a4, DWORD *a5)
{
    (void)a2;                                     // the 1st explicit arg (unused)
    DWORD v6 = this_[3];                            // the array start
    unsigned int v7 = 0;
    if (v6 != 0)
        v7 = (unsigned int)((int)(this_[5] - v6) >> 2);   // the capacity in elements
    if (a4 != 0)
    {
        DWORD v8 = this_[4];                        // the cursor
        int   v9 = (int)((int)v8 - (int)v6) >> 2;   // the current entry count
        if (0x3FFFFFFFu - (unsigned int)v9 < a4)
            sub_71B980();                            // throws length_error (noreturn)
        unsigned int v10 = a4 + (unsigned int)v9;   // the new capacity (in elements)
        if (v7 >= v10)
        {
            // in-place insert: spare capacity exists
            DWORD v17 = a3;                          // the cursor (the 2nd explicit arg)
            if ((unsigned int)((int)v8 - (int)a3) >> 2 >= a4)
            {
                DWORD v19 = *a5;                     // the new value
                DWORD v22 = v19;
                if (v19 != 0)
                    ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)v19)[1])((void *)(DWORD)v19);   // vt[1] (offset 4)
                DWORD v20 = this_[4];                // the cursor
                DWORD v21 = (DWORD)((int)v20 - 4 * (int)a4);
                this_[4] = (DWORD)(sub_71B8C0(v21, v20, v20));
                sub_71B3B0(a3, v21, v20);
                sub_71AFA0((DWORD *)a3, (DWORD *)((int)a3 + 4 * (int)a4), &v22);
                if (v22 != 0)
                    ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)v22)[2])((void *)(DWORD)v22);   // vt[2] (offset 8)
            }
            else
            {
                DWORD v18 = *a5;
                DWORD v22 = v18;
                if (v18 != 0)
                {
                    ((int (WINAPI *)(void *))F3_VT((void *)(DWORD)v18)[1])((void *)(DWORD)v18);   // vt[1] (offset 4)
                    v17 = a3;
                }
                this_[4] = (DWORD)(sub_71B8C0(v17, this_[4], (DWORD)(4 * (int)a4 + (int)v17)));
                sub_71B630((DWORD *)this_[4], (int)(a4 - ((int)(this_[4] - a3) >> 2)), &v22);
                this_[4] = (DWORD)((int)this_[4] + 4 * (int)a4);
                sub_71AFA0((DWORD *)a3, (DWORD *)((int)this_[4] - 4 * (int)a4), &v22);
                if (v18 != 0)
                    ((void (WINAPI *)(void *))F3_VT((void *)(DWORD)v18)[2])((void *)(DWORD)v18);   // vt[2] (offset 8)
            }
        }
        else
        {
            // grow the array: the capacity is < the new capacity
            unsigned int v11, v22;
            if (0x3FFFFFFFu - (v7 >> 1) >= v7)
            {
                v11 = (v7 >> 1) + v7;                // the 1.5x growth
                v22 = v11;
            }
            else
            {
                v22 = 0;
                v11 = 0;
            }
            if (v11 < v10)
            {
                v22 = v10;
                v11 = v10;
            }
            DWORD v12 = sub_71AAA0(v11);             // the new buffer
            int   v13 = (int)((int)a3 - (int)v6) >> 2;   // the current entry count (in elements)
            sub_71B630((DWORD *)(v12 + 4 * v13), a4, a5);
            sub_71B2C0((DWORD *)v6, (DWORD *)a3, (DWORD *)v12);
            sub_71B2C0((DWORD *)a3, (DWORD *)this_[4], (DWORD *)(v12 + 4 * ((int)a4 + (int)v13)));
            DWORD v14 = this_[3];                    // the old start
            int   v15 = (int)((int)this_[4] - (int)v14) >> 2;   // the new count (before adding)
            v15 = v15 + (int)a4;
            if (v14 != 0)
            {
                sub_71B670((DWORD *)v14, (DWORD *)this_[4]);
                LHFree((void *)v14);
            }
            DWORD v16 = (DWORD)((int)v12 + 4 * (int)v22);   // the new limit
            this_[3] = v12;                         // the new start
            this_[5] = v16;                         // the new limit
            this_[4] = (DWORD)((int)v12 + 4 * v15); // the new cursor
        }
    }
}


//  sub_71BD50  (0x71BD50 - 0x71BDE6)  -- the record-array growth chain
//  head: guard the array, grow it (sub_71BAB0), then run the out-slot
//  writer (sub_71B0F0).  The original is __thiscall (this in ECX = the
//  array object; four stack args = the internal 8-byte out-slot buffer,
//  the owner pointer (this_[0]), the cursor, the caller's out slot);
//  here a plain free function returning the DWORD the original leaves
//  in EAX.
//  [NOT byte-identical] placement-dependent (the E8 calls).
static DWORD sub_71BD50(DWORD *this_, DWORD *a2, DWORD a3, DWORD a4, DWORD a5)
{
    DWORD v6 = this_[3];                            // the array start
    DWORD v7 = 0;
    if (((DWORD)(this_[4] - v6) & 0xFFFFFFFCu) != 0u)  // (cursor - start) & ~3 != 0
    {
        if (v6 > this_[4])
            F3InvalidParam();
        if (a3 == 0 || a3 != this_[0])
            F3InvalidParam();
        v7 = (DWORD)((int)(a4 - v6) >> 2);          // the current entry count
    }
    sub_71BAB0(this_, a3, a4, 1u, (DWORD *)(DWORD)a5);
    if (this_[3] > this_[4])
        F3InvalidParam();
    // the local 8-byte buffer passed as sub_71B0F0's this: [0] = the owner
    // pointer (this_[0]), [1] = the NEW array start (this_[3] after growth)
    DWORD buf[2];
    buf[0] = this_[0];
    buf[1] = this_[3];
    sub_71B0F0((void *)buf, a2, (int)v7);
    return (DWORD)a2;
}


//  RecordArrayWalk  (sub_71BDF0, 0x71BDF0 - 0x71BE64) -- the record-array
//  walk: take the record out-slot (&outSlot), and walk the [start, limit)
//  range of 4-byte entries at +0x0C / +0x14 of the record array object
//  under the +0x10 write cursor.  When the live entry count ((cursor -
//  start) >> 2) is below the capacity ((limit - start) >> 2), the walk path
//  runs: the record handle is stored into the array slot, the record is
//  AddRef'd (vtable slot 1, stdcall) and the cursor is advanced in place.
//  When the array is full, the guarded re-entry of the growth chain
//  (sub_71BD50 -- implemented: the guarded reallocate/copy chain
//  sub_71B980 / sub_71BAB0 / sub_71B0F0 + the release/shift/insert leaves)
//  is made.  The __invalid_parameter_noinfo guard (start > cursor, unsigned)
//  is kept.
//  [NOT byte-identical] placement-dependent (the E8 call to sub_71BD50 +
//  the stdcall vtable slot-1 dispatch + the __security_cookie prologue of
//  the original).
static DWORD RecordArrayWalk(DWORD *this_, DWORD *outSlot)
{
    DWORD start = this_[3];                            // [+0x0C] the array start
    DWORD result = 0;
    if (start != 0)
        result = (DWORD)((int)(this_[5] - start) >> 2);     // ([+0x14] - start) >> 2
    DWORD *cursor = (DWORD *)this_[4];                 // [+0x10] the write cursor
    int diff = (int)((int)cursor - (int)start) >> 2;   // current entry count
    if ((unsigned int)diff >= result)
    {
        // The array is full: guard against a corrupt start cursor and
        // re-enter the growth chain (sub_71BD50).
        if (start > (DWORD)cursor)
            F3InvalidParam();
        DWORD v7[2] = { 0, 0 };
        return sub_71BD50(this_, (DWORD *)v7, this_[0], (DWORD)cursor, (DWORD)outSlot);
    }
    // The walk path: the record handle is stored into the slot, the record
    // is AddRef'd (vtable slot 1) and the cursor is advanced in place.
    // The original skips the store / AddRef when the slot pointer is null.
    if (cursor != NULL)
    {
        result = *outSlot;
        *cursor = *outSlot;
        if (result != 0)
            result = (DWORD)((int (WINAPI *)(void *))F3_VT((void *)result)[1])((void *)result);   // the record's vtable slot 1
    }
    this_[4] = (DWORD)(cursor + 1);
    return result;
}


//  LookupBnk  (sub_1806060, 0x1806060 - 0x180610B)  -- the bank lookup: the
//  per-entry "levels.bnk" / "streaming.bnk" rdata wide string opened through
//  the query object's vt[4] and handed to the bank open chain.  Declared here
//  (defined in engine/gamemain_filesys.cpp) so the SpeechCallback cluster can
//  call it.  Its BankFileSystemOpen chain (sub_1805950 + ~12 leaf helpers) is
//  implemented in engine/gamemain_filesys.cpp; the 1,655 B CBankFileSystem
//  clone ctor (sub_1804D40) and its leaf family are implemented too.
extern void *LookupBnk(void *out, void *queryObj, void *nameBuf, int flags);

extern F3SharedBuffer **GetArchiveSlot(F3SharedBuffer **out);


//  SpeechCallback  (0x719A00 - 0x719C7D)  -- the global speech callback:
//  rebuilds the speech / gui state by loading the
//  "language/gui/gui_texture_headers.bnk" and "language/gui/gui_textures.bnk"
//  archives over the engine's VFS archive collection (F3WStringFromAnsi +
//  GetVfsArchiveCollection + VfsEntryLoad + the cap >= 8 LHFree idiom for
//  each build), then registers each entry with the bank lookup (LookupBnk,
//  sub_1806060) -- the returned bank handle is AddRef'd (vtable slot 1)
//  and released (vtable slot 2).  When BOTH banks resolve (bank1 && bank2
//  non-null): allocate the 60-byte record out-block (RecordAllocBlock), run
//  the record-collection op on each bank (RecordCollectionOp), take the archive
//  manager handle from its slot (GetArchiveSlot, AddRef'd) and dispatch the
//  slot-10 ("add archive") thiscall method (archive, record, &wide string, 2, 1)
//  -- then reset the wide string to the empty SSO layout (cap 7 / len 0 / first
//  wchar 0), release the archive handle (vtable slot 2), walk the record array
//  (RecordArrayWalk) and release it (vtable slot 2), then release each bank
//  handle (vtable slot 2) and return 0.  Otherwise (either bank missing):
//  release the resolvable bank handle(s) and return 1.  The end-of-block SSO
//  teardown (blocks A and B) is reproduced inline but never fires in this build
//  (the stubbed callees never allocate, so the caps are always 7/0).  The
//  slot-10 dispatch is dead in this build (the archive slot is null, the
//  success path is never reached) -- it is reproduced faithfully but would
//  crash on a null manager handle exactly like the original.
//  [remaining stubs]: FileSubsysMountCollection (the LookupBnk chain /
//  BankFileSystemOpen / the CBankFileSystem clone ctor sub_1804D40 and its
//  leaf family are implemented; the record-array growth chain is implemented).
//  [NOT byte-identical] placement-dependent (the E8 calls to F3WStringFromAnsi /
//  GetVfsArchiveCollection / VfsEntryLoad / LookupBnk / RecordAllocBlock /
//  RecordCollectionOp / GetArchiveSlot / RecordArrayWalk + the vtable dispatches
//  + the __security_cookie prologue of the callee).
//  CALLING CONVENTION (crash #39): this is invoked through FileSubsysInvokeCallback's
//  `char (__thiscall *)(void *, int, int)` slot, so the FIRST parameter must
//  arrive in ECX -- the walk's tag word -- with a2 / a3 as the two stack words
//  (the locked collection entry, then the data word) and the callee cleaning 8.
//  Declared as a plain function it read its first parameter off the stack instead,
//  shifting every parameter by one (this_ got the entry, a2 got the data word, a3
//  a stale slot) and leaving the two pushed words uncleaned.  VS2008 rejects
//  __thiscall on a free function ("error C3865: '__thiscall' : can only be used
//  on native member functions"), so the callback body lives on F3SpeechCallbackObj:
//  a base-less class, whose member-function pointer converts to that
//  function-pointer type, putting the tag word in ECX as `this`.
typedef char (__thiscall *F3SpeechCallbackFn)(void *, int, int);

struct F3SpeechCallbackObj
{
    char Run(int a2, int a3);
};

//  MSVC 2008 will not C-style-cast a member-function pointer straight to a
//  function pointer (error C2440), so the conversion goes through a union -- the
//  base-less class's member-function pointer is already just the code address.
typedef char (F3SpeechCallbackObj::*F3SpeechCallbackMemFn)(int, int);

union F3SpeechCallbackCast
{
    F3SpeechCallbackFn    fn;
    F3SpeechCallbackMemFn mem;
};

char F3SpeechCallbackObj::Run(int a2, int a3)
{
    void *this_ = (void *)this;                     // the walk's tag word (ECX)
    (void)a3;

    F3WString ws;                                   // the wide string (headers + textures)
    F3WString entry1;                               // the per-entry out slot (headers)
    F3WString entry2;                               // the per-entry out slot (textures)
    DWORD bank1 = 0;                                // the per-bank out slot (headers)
    DWORD bank2 = 0;                                // the per-bank out slot (textures)
    DWORD record = 0;                               // the 60-byte out-block (RecordAllocBlock's out)
    DWORD archive = 0;                              // the archive handle (GetArchiveSlot's out)
    DWORD thisSlot = (DWORD)this_;                  // the v7[1] this-slot
    DWORD v7[2] = { 0, thisSlot };                  // the 8-byte out-block: v7[0] = handle, v7[1] = this

    memset(&entry1, 0, sizeof(entry1));   // the per-entry out slots (headers + textures)
    memset(&entry2, 0, sizeof(entry2));

    // block A / block B -- the end-of-block SSO-like out-blocks (never
    // allocated in this build -- the stubbed callees never write them).
    DWORD blockACap = 7, blockALen = 0, blockAPtr = 0;
    DWORD blockBCap = 0, blockBPtr = 0;

    // --- build 1: "language/gui/gui_texture_headers.bnk" ---
    F3WStringFromAnsi(&ws, "language/gui/gui_texture_headers.bnk");
    GetVfsArchiveCollection();
    VfsEntryLoad(GetVfsArchiveCollection(), (void **)&entry1, a2, &ws);   // sub_180D3F0
    if (entry1.cap >= 8)                                                  // the cap >= 8 LHFree idiom
        LHFree((void *)entry1.u.ptr);

    // --- build 2: "language/gui/gui_textures.bnk" ---
    F3WStringFromAnsi(&ws, "language/gui/gui_textures.bnk");
    GetVfsArchiveCollection();
    VfsEntryLoad(GetVfsArchiveCollection(), (void **)&entry2, a2, &ws);   // sub_180D3F0
    if (entry2.cap >= 8)                                                  // the cap >= 8 LHFree idiom
        LHFree((void *)entry2.u.ptr);

    // --- the bank lookup for each entry ---
    // sub_1806060: the handle comes back through the out slot and the original
    // dereferences the returned slot (0x719AAB: `mov edi,[eax]`) -- the bank
    // variables hold the handle itself, never the slot address.
    LookupBnk(&bank1, (void *)(DWORD)a2, (void *)(DWORD)&entry1, 0);
    if (bank1 != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)bank1)[1])((void *)bank1);          // the bank's vtable slot 1 (AddRef)
    if (bank1 != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)bank1)[2])((void *)bank1);          // the bank's vtable slot 2 (Release)
    LookupBnk(&bank2, (void *)(DWORD)a2, (void *)(DWORD)&entry2, 0);
    if (bank2 != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)bank2)[1])((void *)bank2);          // the bank's vtable slot 1 (AddRef)
    if (bank2 != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)bank2)[2])((void *)bank2);          // the bank's vtable slot 2 (Release)

    if (bank1 != 0)
    {
        if (bank2 != 0)
        {
            RecordAllocBlock((void **)&record, 0);        // sub_18A5490
            RecordCollectionOp((DWORD *)record, (int)bank1, 0);  // RecordCollectionOp (0x18A5410)
            RecordCollectionOp((DWORD *)record, (int)bank2, 0);  // RecordCollectionOp (0x18A5410)

            archive = (DWORD)(*GetArchiveSlot((F3SharedBuffer **)v7));    // sub_180AC90

            // the reset idiom: empty SSO layout (cap 7 / len 0 / first wchar 0)
            ws.cap = 7; ws.len = 0; ws.u.buf[0] = 0;

            // the slot-10 ("add archive") thiscall dispatch on the archive
            // manager -- dead in this build (the archive slot is null)
            {
                typedef void (__thiscall *F3ArchiveAddArchiveFn)(void *this_, DWORD handle, F3WString *name, int f1, int f2);
                F3ArchiveAddArchiveFn fn = (F3ArchiveAddArchiveFn)F3_VT((void *)archive)[10];
                fn((void *)(DWORD)archive, record, &ws, 2, 1);
            }

            if (ws.cap >= 8)                               // the cap >= 8 LHFree idiom
                LHFree((void *)ws.u.ptr);
            ws.cap = 7; ws.len = 0; ws.u.buf[0] = 0;       // the reset idiom again

            if (v7[0] != 0)
                ((void (WINAPI *)(void *))F3_VT((void *)v7[0])[2])((void *)v7[0]);   // the archive handle's vtable slot 2

            RecordArrayWalk((DWORD *)this_, (DWORD *)&record);   // sub_71BDF0 -- implemented (growth chain = implemented)
            if (record != 0)
                ((void (WINAPI *)(void *))F3_VT((void *)record)[2])((void *)record);   // the record's vtable slot 2

            ((void (WINAPI *)(void *))F3_VT((void *)bank2)[2])((void *)bank2);         // the bank's vtable slot 2
            ((void (WINAPI *)(void *))F3_VT((void *)bank1)[2])((void *)bank1);         // the bank's vtable slot 2

            // the end-of-block SSO reset idiom (blocks A and B) -- dead in this
            // build (the stubbed callees never allocate, so cap is 7/0)
            if (blockACap >= 8)
                LHFree((void *)blockAPtr);
            blockACap = 7; blockALen = 0; blockAPtr = blockAPtr & 0xFFFF0000u;
            if (blockBCap >= 8)
                LHFree((void *)blockBPtr);

            return 0;
        }
    }
    else if (bank2 != 0)
    {
        ((void (WINAPI *)(void *))F3_VT((void *)bank2)[2])((void *)bank2);             // the bank's vtable slot 2
    }

    if (bank1 != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)bank1)[2])((void *)bank1);             // the bank's vtable slot 2

    // the end-of-block SSO reset idiom (blocks A and B) -- dead in this build
    if (blockACap >= 8)
        LHFree((void *)blockAPtr);
    blockACap = 7; blockALen = 0; blockAPtr = blockAPtr & 0xFFFF0000u;
    if (blockBCap >= 8)
        LHFree((void *)blockBPtr);

    return 1;
}


//  FileSubsysInvokeCallback  (0x71B6A0 - 0x71B78B)  -- the file-subsystem
//  collection callback walk: iterate the [begin, end) range at +0x58 / +0x5C
//  of the 0x8C-byte file-subsystem object under the +0x4C self-tag block,
//  locking each entry (vtable slot 1, AddRef), invoking the callback over
//  it (thiscall: ECX = the tag, the locked entry + the data word on the
//  stack), and releasing the entry (vtable slot 2).  A callback return of 0
//  releases the entry and returns; a non-zero return releases the entry and
//  continues the walk.  The MSVC debug-iterator bounds checks (the live
//  begin/end words and the self-tag block at +0x4C) are reproduced as
//  F3InvalidParam calls, matching the original __invalid_parameter_noinfo
//  sequence.  The wrapper at +0x4C is the "tag" kept live for the whole walk.
extern DWORD *GetDword1DC27D4(void);   // 0x717C20 (defined below, after MountPermanentBanks)


static void FileSubsysInvokeCallback(void *fs, int tag, char (__thiscall *callback)(void *, int, int), int data)
{
    DWORD *o = (DWORD *)fs;
    DWORD begin = o[0x58 / 4];
    DWORD end = o[0x5C / 4];
    if (begin > end)
        F3InvalidParam();

    DWORD wrapper0 = o[0x4C / 4];
    for (DWORD i = begin; ; i += 4)
    {
        end = o[0x5C / 4];
        if (o[0x58 / 4] > end)
            F3InvalidParam();
        DWORD wrapper = o[0x4C / 4];
        if (wrapper0 == 0 || wrapper0 != wrapper)
            F3InvalidParam();
        if (i == end)
            break;

        DWORD m = *(DWORD *)wrapper;                 // the wrapper's pointee: fs + 0x4C
        if ((DWORD)i >= *(DWORD *)(m + 0x10))        // i >= end (dead in practice)
            F3InvalidParam();

        DWORD element = *(DWORD *)i;
        if (element != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)element)[1])((void *)element);  // vtable slot 1 (Lock)
        if (callback((void *)tag, (int)element, data) == 0)
        {
            if (element != 0)
                ((void (WINAPI *)(void *))F3_VT((void *)element)[2])((void *)element);  // vtable slot 2 (Release)
            return;
        }
        if (element != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)element)[2])((void *)element);  // vtable slot 2 (Release)

        if ((DWORD)i >= *(DWORD *)(m + 0x10))
            F3InvalidParam();
    }
}


//  RegisterSpeechCallback  (0x719C80 - 0x719C9C)  -- the global speech
//  callback registration driver: ensure the global file subsystem is
//  initialized (GetFileSubsystem, 0x1801C20), then invoke the collection
//  callback over the [+0x58, +0x5C) collection with the dword_1DC27D4 state
//  as the tag and data, and the speech callback (SpeechCallback, the
//  sub_719A00 stand-in).  Returns 0 (the original's return slot is left
//  holding whatever the collection walk leaves behind -- the caller
//  discards it).  [NOT byte-identical] placement-dependent (the E8 calls
//  to GetFileSubsystem / the collection walk + the __security_cookie
//  prologue of the callee).
static F3SpeechCallbackFn F3SpeechCbRun(void)
{
    F3SpeechCallbackCast c;
    c.mem = &F3SpeechCallbackObj::Run;
    return c.fn;
}

static int RegisterSpeechCallback(void)
{
    void *fs = GetFileSubsystem(0);           // sub_1801C20
    FileSubsysInvokeCallback(fs, (int)GetDword1DC27D4(),
                            F3SpeechCbRun(),
                            (int)GetDword1DC27D4());
    return 0;
}


// 0x1DBD0F8 / 0x1DBD0FC: the speech-bank record-array bounds (the [start,
// end) range of 36-byte records SpeechBankTablePass walks).  .bss (both 0
// in this build, so the loop is dead).
static DWORD g_dword_1DBD0F8 = 0;   // 0x1DBD0F8

static DWORD g_dword_1DBD0FC = 0;   // 0x1DBD0FC

// 0x1DDC830: the main (80/4096) allocation-cache object (0x58: the +0x18
// init flag / +0x34 critical section / the +0x10/+0x14 fields).  The SpeechBank
// record-reload chain (SpeechBankRecordReloadAudioBank) references this
// cache before InitVirtualFileSystem runs, so it is declared up here with
// the other speech-bank globals.
extern BYTE  g_unk_1DDC830[0x58] = {0};// 0x1DDC830

// 0x1D6A6E8: the audio-comms LoadAudioBank counter (read + incremented by
// the SpeechBankRecordReloadAudioBank chain; the reload writes the
// pre-increment value into the record's +0x08 word).
static DWORD g_dword_1D6A6E8 = 0;   // 0x1D6A6E8

// 0x1C86C50: the "speech-bank table pass" flag byte read by the
// SpeechBankFlagRead prologue.  .rdata-ish; 1 in the original, 0 here (the read is discarded
// by the caller anyway).
static char  g_byte_1C86C50 = 0;    // 0x1C86C50


// SpeechBankFlagRead (0x616650, formerly sub_616650) -- the flag reader: returns byte_1C86C50.
static char SpeechBankFlagRead(void) { return g_byte_1C86C50; }


// SpeechBankStrCompare (0x403F10, formerly sub_403F10) -- the generic byte-wise
// C string compare: 0 equal / -1 less / 1 greater (signed 8-bit bytes
// compared pairwise, length is not part of the comparison).
extern int SpeechBankStrCompare(const char *a1, const char *a2)
{
    while (1)
    {
        char v4 = *a1;
        if (*a1 == 0 && *a2 == 0)
            return 0;
        if (v4 < *a2)
            return -1;
        if (v4 > *a2)
            break;
        ++a1;
        ++a2;
    }
    return 1;
}


// SpeechBankPrefixTest (0x1A00E00, formerly sub_1A00E00) -- the per-record prefix test: ECX is the record's
// +4 slot address (holding the address of the name char*); when the slot
// holds an address the test compares the record's name string against the
// argument, else it compares the argument against the empty string
// (byte_1BCE523, len 0).  Non-static: gamemain_gui.cpp externs it for the
// InteractionObjectStep 0x10907D3 prefix gate.
char SpeechBankPrefixTest(const char **nameSlotAddr, const char *a2)
{
    if (*nameSlotAddr != 0)
        return (char)(SpeechBankStrCompare(*(const char **)*nameSlotAddr, a2) != 0);
    return (char)(strcmp(a2, "") != 0);
}


//  0x1DBE2B4 / 0x1DBDA70: the two shared slots SpeechBankMount concats
//  into the speech-bank mount path (SharedSlotConcat, 0x1A02260).  .bss;
//  both null in this build (the original's static initializers do not
//  run here).
static F3SharedBuffer *g_dword_1DBE2B4 = 0;   // 0x1DBE2B4

static F3SharedBuffer *g_dword_1DBDA70 = 0;   // 0x1DBDA70


//  forward decl for a file-local helper defined below this point.
extern F3SharedBuffer **SharedSlotAppendSlot(F3SharedBuffer **dst, F3SharedBuffer **src);


//  TruncateSharedBlockTo  (sub_403A70, 0x403A70 - 0x403AE6)  -- truncate a
//  counted block to a shorter payload in place.  The original: when the new
//  length is smaller than the block's current length, allocate a fresh
//  aligned payload ((len + 4) & ~3), memcpy_s the first newLength bytes,
//  null-terminate, free the old payload through the heap-table free slot
//  (dword_2075B24+0x10), flip the capacity flag pair ((old & 0x80000000) |
//  (new & 0x7FFFFFFF)), then re-terminate and zero the tail padding
//  (memset(new + newLen + 1, 0, aligned - (newLen + 1))).  [NOT byte-identical]
//  placement-dependent (relative calls to LHAlloc / memcpy_s / memset / LHFree).
static void TruncateSharedBlockTo(unsigned int newLen, F3SharedBuffer *blk)
{
    if (newLen >= blk->length)
        return;

    unsigned int aligned = (newLen + 4u) & ~3u;
    char *newData = (char *)LHAlloc(aligned);
    memcpy_s(newData, newLen, blk->data, newLen);
    newData[newLen] = 0;

    if (blk->data != 0)
    {
        LHFree(blk->data);               // the heap-table free slot (dword_2075B24+0x10)
        blk->data = 0;
    }

    blk->capacity ^= (aligned ^ blk->capacity) & 0x7FFFFFFFu;
    blk->data   = newData;
    blk->length = newLen;
    newData[newLen] = 0;
    unsigned int pad = aligned - (newLen + 1u);
    if (pad != 0)
        memset(newData + newLen + 1, 0, pad);
}


//  DetachToUpperSharedSlot  (sub_1A01B80, 0x1A01B80 - 0x1A01BD7)  -- the
//  ANSI shared-slot "private copy + upcase": RefSharedSlot into out,
//  DetachSharedSlot (a private copy), then toupper (0x80) the payload in
//  place.  Returns the out slot.  Used by NormalizeSpeechPath to build the
//  uppercase hash suffixes, and by PauseDebugRecordHashUppercase (sub_1473A60,
//  engine/gamemain_manager.cpp) for the pause-debug record name hash.  extern
//  (declared in engine/gamemain_internal.h).  [NOT byte-identical]
//  placement-dependent (relative calls to RefSharedSlot / DetachSharedSlot /
//  toupper).
F3SharedBuffer **DetachToUpperSharedSlot(F3SharedBuffer **src,
                                         F3SharedBuffer **out)
{
    RefSharedSlot(out, src);
    DetachSharedSlot(out);
    F3SharedBuffer *b = *out;
    if (b == 0)
        return out;
    for (unsigned int i = 0; i < b->length; i++)
        if ((unsigned char)b->data[i] < 0x80u)
            b->data[i] = (char)toupper((unsigned char)b->data[i]);
    return out;
}


//  NormalizeSpeechPath  (sub_18C4AE0, 0x18C4AE0 - 0x18C4F1E)  -- the
//  speech-bank mount path normalizer: split the lowercased source slot into
//  the three parts of the final mount path -- the prefix (the drive +
//  "data\" root, or just "data\" for a data-rooted path), the directory
//  (everything up to and including the last backslash) and the filename
//  (everything after it) -- and concat them into the destination slot.
//  a1 = the destination slot, a2 = the source slot.  When the filename is
//  longer than 40 chars it is truncated to 32 and an uppercase 8-hex-digit
//  FNV-32 hash of the whole (lowercased) source string is appended to it.
//  [NOT byte-identical] placement-dependent (relative calls to
//  SubstringSharedSlot / CopySharedSlot / ReleaseSharedSlot /
//  SetSaveGamePath / AppendSharedSlot / DetachSharedSlot /
//  SharedSlotAppendSlot / sprintf_s + the Interlocked IAT slots).
static F3SharedBuffer **NormalizeSpeechPath(F3SharedBuffer **a1,
                                            F3SharedBuffer **a2)
{
    F3SharedBuffer *slot36 = 0;   // v36: the lowercased source (private copy)
    DetachToLowerSharedSlot(a2, &slot36);

    F3SharedBuffer *slot39 = 0;   // v39: the prefix slot
    SetSharedSlot(&slot39, "", -1);

    const char *v3 = (slot36 != 0) ? slot36->data : "";

    if (strncmp(v3, "data\\", 5u) == 0)
    {
        // the data-rooted case: strip the "data\" prefix
        unsigned int len = (slot36 != 0) ? slot36->length : 0;
        F3SharedBuffer *slot33 = 0;
        SubstringSharedSlot(&slot36, &slot33, 5, (int)len);
        CopySharedSlot(&slot36, &slot33);
        if (slot33 != 0)
        {
            if (InterlockedDecrement(&slot33->refcount) <= 0 && slot33 != 0)
                SharedBufferFree(slot33);
            slot33 = 0;
        }
        InterlockedDecrement(&g_Addend);
        SetSaveGamePath(&slot39, "data\\");
    }
    else
    {
        const char *v6 = v3;   // the whole (lowercased) string
        const char *v7 = strchr(v6, ':');
        if (v7 != 0)
        {
            int v8 = (int)(v7 - v6);   // the drive offset
            F3SharedBuffer *slot34 = 0;
            if (strstr(v7, ":\\data\\") != 0)
            {
                int v9 = v8 + 7;
                SubstringSharedSlot(&slot36, &slot34, 0, v9);
                CopySharedSlot(&slot39, &slot34);
                ReleaseSharedSlot(&slot34);
                unsigned int len = (slot36 != 0) ? slot36->length : 0;
                SubstringSharedSlot(&slot36, &slot34, v9, (int)len);
            }
            else
            {
                int v12 = v8 + 2;
                SubstringSharedSlot(&slot36, &slot34, 0, v12);
                CopySharedSlot(&slot39, &slot34);
                ReleaseSharedSlot(&slot34);
                unsigned int len = (slot36 != 0) ? slot36->length : 0;
                SubstringSharedSlot(&slot36, &slot34, v12, (int)len);
            }
            CopySharedSlot(&slot36, &slot34);
            ReleaseSharedSlot(&slot34);
        }
    }

    // the strrchr section -- the dir / filename split
    const char *v15 = (slot36 != 0) ? slot36->data : "";
    const char *v16 = strrchr(v15, '\\');

    F3SharedBuffer *slot37 = 0;   // v37: the dir slot
    SetSharedSlot(&slot37, "", -1);

    F3SharedBuffer *slot38 = 0;   // v38: the filename slot
    RefSharedSlot(&slot38, &slot36);

    if (v16 != 0)
    {
        int v17 = (int)(v16 - v15);   // the dir offset (the backslash position)

        CopySharedSlot(&slot37, &slot36);
        unsigned int v18len = (slot37 != 0) ? slot37->length : 0;
        if ((int)v18len > v17)
        {
            if (v17 != 0)
            {
                DetachSharedSlot(&slot37);
                TruncateSharedBlockTo((unsigned int)v17, slot37);
            }
            else
            {
                SetSaveGamePath(&slot37, "");
            }
        }
        AppendSharedSlot(&slot37, "\\");
        SetSaveGamePath(&slot38, &v15[v17 + 1]);
    }

    F3SharedBuffer *v19 = slot38;
    if (slot38 != 0 && slot38->length > 0x28u)
    {
        // the long-filename case: truncate to 32, hash the source string
        if (slot38->length > 32u)
        {
            DetachSharedSlot(&slot38);
            TruncateSharedBlockTo(32u, slot38);
        }
        const char *src = (slot36 != 0) ? slot36->data : "";
        DWORD hash = 0x811C9DC5u;
        while (*src != 0)
        {
            hash = (hash * 16777619u) ^ (DWORD)(unsigned char)*src;
            ++src;
        }
        char buf[12];
        sprintf_s(buf, sizeof(buf), "%08x", hash);
        F3SharedBuffer *slot34 = 0;
        SetSharedSlot(&slot34, buf, -1);
        F3SharedBuffer *slot33 = 0;   // v33: the uppercase hash slot
        DetachToUpperSharedSlot(&slot34, &slot33);
        SharedSlotAppendSlot(&slot38, &slot33);
        if (slot33 != 0)
        {
            if (InterlockedDecrement(&slot33->refcount) <= 0 && slot33 != 0)
                SharedBufferFree(slot33);
            slot33 = 0;
        }
        InterlockedDecrement(&g_Addend);
        if (slot34 != 0)
        {
            if (InterlockedDecrement(&slot34->refcount) <= 0 && slot34 != 0)
                SharedBufferFree(slot34);
            slot34 = 0;
        }
        InterlockedDecrement(&g_Addend);
        v19 = slot38;
    }

    // the final (prefix + dir + filename) assembly
    F3SharedBuffer *slot33 = 0;   // v33: the concat slot
    InterlockedIncrement(&g_Addend);
    CopySharedSlot(&slot33, &slot39);
    SharedSlotAppendSlot(&slot33, &slot37);
    *a1 = 0;
    InterlockedIncrement(&g_Addend);
    CopySharedSlot(a1, &slot33);
    SharedSlotAppendSlot(a1, &slot38);

    if (slot33 != 0)
    {
        if (InterlockedDecrement(&slot33->refcount) <= 0 && slot33 != 0)
            SharedBufferFree(slot33);
        slot33 = 0;
    }
    InterlockedDecrement(&g_Addend);
    if (v19 != 0)
    {
        if (InterlockedDecrement(&v19->refcount) <= 0 && v19 != 0)
            SharedBufferFree(v19);
        v19 = 0;
    }
    InterlockedDecrement(&g_Addend);
    if (slot37 != 0)
    {
        if (InterlockedDecrement(&slot37->refcount) <= 0 && slot37 != 0)
            SharedBufferFree(slot37);
        slot37 = 0;
    }
    InterlockedDecrement(&g_Addend);
    if (slot39 != 0)
    {
        if (InterlockedDecrement(&slot39->refcount) <= 0 && slot39 != 0)
            SharedBufferFree(slot39);
        slot39 = 0;
    }
    InterlockedDecrement(&g_Addend);
    if (slot36 != 0)
    {
        if (InterlockedDecrement(&slot36->refcount) <= 0 && slot36 != 0)
            SharedBufferFree(slot36);
        slot36 = 0;
    }
    InterlockedDecrement(&g_Addend);

    return a1;
}


//  SpeechBankMountReportError  (0x616660 - 0x61669A)  -- the speech-bank
//  mount error report: builds the "Lua DLC startup script has an error in
//  it" slot, dispatches the shared Lua-module script error report
//  (ReportLuaScriptError, sub_6281C0 -- engine/luavm.cpp: the value-depth
//  snapshot, the "@"-prefixed chunk-name build over the 0x1DBE290
//  script-directory slot + the path slot, the Sub604CF0 run/format leaf
//  (sub_604CF0 -- a documented remaining stub in luavm.cpp), the
//  KoreFormatValue / KoreHashTableInsert dispatches and the sub_407440 depth
//  restore) and releases the slot.  The report's own result is discarded; the
//  function returns ReleaseSharedSlot's result.
//  The original carries no /GS cookie here: its 59 bytes are
//  `push ecx` / push the -1 + the literal / `lea ecx,[esp+8]` (the msg slot is
//  the pushed-ecx slot itself) / the three E8 calls / `pop ecx` / `retn`.
//  [NOT byte-identical] placement-dependent -- the only variable parts are the
//  three relative E8 calls (SetSharedSlot 0x1A01CC0 / ReportLuaScriptError
//  0x6281C0 / ReleaseSharedSlot 0x1A01320); the /GL link additionally inlines
//  SetSharedSlot + ReleaseSharedSlot away, so the emitted body is not a
//  re-encoding of the original's.
static long SpeechBankMountReportError(size_t Size, int a2, int a3, F3SharedBuffer **a4)
{
    F3SharedBuffer *msg = 0;   // var_4
    SetSharedSlot(&msg, "Lua DLC startup script has an error in it", -1);
    ReportLuaScriptError((int)Size, a2, a3, a4, &msg);
    return ReleaseSharedSlot(&msg);
}


//  SpeechBankMount  (0x61ACA0 - 0x61AE6B)  -- the file-subsystem mount callback for the
//  speech-bank table pass: concat the two speech-bank path slots (SharedSlotConcat),
//  normalize the combined path through NormalizedCopySlot (sub_18AED30) +
//  NormalizeSpeechPath (sub_18C4AE0), RefSharedSlot it, then -- for a
//  "data\"-rooted path -- strip the prefix.  The path is converted to wide
//  (SharedSlotToWide + GetLocalizedString + sub_5AF180) and dispatched through
//  the entry's vtable slot 4 (the mount); when the mount wrote an entry,
//  the entry's slot 7 (thiscall) reads the write size, the entry's slot 3
//  (thiscall) writes the mount buffer (LHAlloc'd), the entry's slot 2
//  (stdcall) releases it.  Returns 1 unconditionally.
//  [NOT byte-identical] placement-dependent (E8 calls + the __security_cookie
//  prologue + the vtable dispatches).
static unsigned char SpeechBankMount(int entry, int data)
{
    if (entry != 0)
    {
        // the path slot: concat the two speech-bank slots
        F3SharedBuffer *slotConcat = 0;   // v15
        SharedSlotConcat(&slotConcat, &g_dword_1DBE2B4, &g_dword_1DBDA70);

        // normalize the combined path (sub_18AED30 + sub_18C4AE0)
        F3SharedBuffer *slotNorm = 0;     // v14
        NormalizedCopySlot(&slotNorm, &slotConcat);

        F3SharedBuffer *slotPath = 0;     // v12
        NormalizeSpeechPath(&slotPath, &slotNorm);

        F3SharedBuffer *slotPath10 = 0;   // v10
        RefSharedSlot(&slotPath10, &slotPath);

        const char *v2 = GetSlotString(&slotPath10);

        if (strncmp(v2, "data\\", 5u) == 0)
        {
            unsigned int len = (slotPath10 != 0) ? slotPath10->length : 0;
            F3SharedBuffer *slot13 = 0;
            SubstringSharedSlot(&slotPath10, &slot13, 5, (int)len);
            CopySharedSlot(&slotPath10, &slot13);
            ReleaseSharedSlot(&slot13);
        }

        // build the wide path string (SharedSlotToWide + GetLocalizedString + sub_5AF180)
        F3SharedBuffer *wideSlot = 0;
        SharedSlotToWide(&slotPath10, &wideSlot);
        const WCHAR *localized = GetLocalizedString((const WCHAR ***)&wideSlot);
        F3WString wstr;
        F3WStringReset(&wstr);
        F3WStringAssign(&wstr, localized, (unsigned int)wcslen(localized));
        F3WStringNormalizeSeparators(&wstr);
        ReleaseSharedSlotWide(&wideSlot);

        // the mount dispatch: the entry's vtable slot 4.  [DEVIATION] the
        // original is a thiscall with three stack arguments (the slot function
        // ends `retn 0Ch`); the rebuild's slot function (VirtualFileSystemOpen)
        // is a 4-argument stdcall under the project's "self is the first stdcall
        // argument" vtable convention, so the dispatch must push four.  The old
        // thiscall typedef pushed three and put the entry in ECX: the callee
        // then read the flag (1) as the `name` argument (the first-chance AV at
        // `cmp [esi+18h],8` with esi = 1, crash #42) and cleaned 16 bytes where
        // the call site expected 12 -- the 4-byte ESP drift of crash #40.
        typedef void (__stdcall *EntryMountFn)(int self, int **outSlot, F3WString *wide, int flag);
        int v11 = 0;
        ((EntryMountFn)F3_VT((void *)entry)[4])(entry, (int **)&v11, &wstr, 1);

        if (v11 != 0)
        {
            // the entry's slot 7 (thiscall): the write size
            typedef int (__thiscall *EntrySizeFn)(int self);
            int v7 = ((EntrySizeFn)F3_VT((void *)v11)[7])(v11);

            if (v7 > 0)
            {
                // heap the mount buffer (v7 + 1) bytes
                void *v8 = LHAlloc((unsigned int)(v7 + 1));
                DWORD blockPair[2];
                blockPair[0] = (DWORD)v8;
                blockPair[1] = 0;

                // the entry's slot 3 (thiscall): the write
                typedef int (__thiscall *EntryWriteFn)(int self, DWORD **block, DWORD, DWORD, int, DWORD);
                if ((int)((EntryWriteFn)F3_VT((void *)v11)[3])(v11, (DWORD **)blockPair, 0, 0, v7, 0) == 0)
                    SpeechBankMountReportError((size_t)data, (int)v8, v7, (F3SharedBuffer **)&slotPath);
                LHFree(v8);
            }

            if (v11 != 0)
            {
                // the entry's slot 2 (stdcall): release
                typedef void (__stdcall *EntryReleaseFn)(int self);
                ((EntryReleaseFn)F3_VT((void *)v11)[2])(v11);
            }
        }

        // the wide-string cleanup: the free idiom + the reset idiom
        if (wstr.cap >= 8)
            LHFree((void *)wstr.u.ptr);
        F3WStringReset(&wstr);
        ReleaseSharedSlot(&slotPath10);
        ReleaseSharedSlot(&slotPath);
        ReleaseSharedSlot(&slotNorm);
        ReleaseSharedSlot(&slotConcat);
    }
    return 1;
}


// SpeechBankRecordMountCallback  (sub_61B920, 0x61B920 - 0x61B981) -- the file-subsystem
// collection mount callback for the speech-bank record mount: reload the mounted
// entry through the VFS archive collection (GetVfsArchiveCollection + VfsReloadFileEntry)
// and, on a successful match, release the entry (vtable slot 2, stdcall).  The
// per-record entry update (sub_626240 -- a 44-byte entry-array sync via sub_625720 /
// sub_625020 / sub_621300, all deep-chain stubs) is a no-op in this build: the VFS
// reload never matches a provider, so outEntry is always null and the branch never runs.
// The original is cdecl with a __security_cookie prologue.
static unsigned char SpeechBankRecordMountCallback(int entry, int data)
{
    void *collection = GetVfsArchiveCollection();                       // sub_180D9B0
    void *outEntry = 0;
    VfsReloadFileEntry(collection, &outEntry, (void *)entry, (void *)data);   // sub_180D220
    if (outEntry != 0)
    {
        // sub_626240(this: (unsigned int *)(data + 36), a2: (unsigned int *)&outEntry);
        // -- the per-record entry update (deep-chain stub: sub_625720 -- sub_625020 --
        // sub_621300); never executed in this build (outEntry is always null here).
        if (outEntry != 0)
            ((void (__stdcall *)(int))(*(DWORD *)outEntry + 8))((int)outEntry);   // vtable slot 2 (stdcall) release
    }
    return 1;
}


// SpeechBankWideResize  (sub_436730, 0x436730 - 0x4367E8, 184 B) -- the 36-byte
// F3WString grow (the shared SSO resize core of the whole wide-string family).
// The original is __thiscall + `retn 8`: the string in ECX plus TWO stack args,
// (newCap, curLen) -- every one of its 7 call sites (SpeechBankWideAssign
// 0x435B84 / F3WStringAssign 0x435C85 / sub_4363D0 0x4364A9 /
// WideStringAppendSlice 0x436676 / sub_436840 0x436873 / WideStringAppendRaw
// 0x436A9B / WideStringInsert 0x726780) pushes the required capacity first and
// then the string's CURRENT length, and each only calls it when cap < newCap,
// so curLen == s->len on every path and the helper takes the single argument.
// Body, in the original's order:
//   - cap = newLen | 7; when newLen|7 <= 0x7FFFFFFE and cap/3 < oldCap>>1 and
//     oldCap <= 0x7FFFFFFE - (oldCap>>1) the capacity becomes oldCap + oldCap>>1
//     instead (the 1.5x growth heuristic -- the 0xAAAAAAAB magic multiply is the
//     compiler's /3); above 0x7FFFFFFE the capacity stays exactly newLen;
//   - the fresh buffer comes from WcharArrayAlloc(cap + 1) (sub_405560,
//     0x405560 -- the `new wchar_t[n]` helper: LHAlloc(2*n), with a
//     stdext::bad_alloc throw when 2*n would overflow -- unreachable here),
//     i.e. LHAlloc(2*(cap + 1));
//   - memcpy_s(cap + 1 code units of room, the SSO inline buffer when the old
//     cap < 8 else the heap pointer, 2*curLen source bytes) -- skipped entirely
//     when curLen == 0;
//   - release the outgoing heap buffer through the heap-manager table slot
//     (dword_2075AE4 + 16, modelled as LHFree) when the old cap >= 8;
//   - publish the new pointer / cap / len (+0x04 / +0x18 / +0x14) and NUL-terminate
//     at index curLen -- inside the new buffer when cap >= 8, otherwise in the
//     string's own SSO array (the +0x04 word, which s->u.ptr aliases).
// [NOT byte-identical] placement-dependent (the relative E8 calls to the
// WcharArrayAlloc helper / _memcpy_s / the heap-table free slot, the 1.5x
// grow branch and the original's two-exit epilogue).
// Same body as the gamemain_filesys.cpp / gamemain_gui.cpp copies of this
// file-local helper.
//  [c0000374 write-site probe] report caps for the dangling-writer hunt: when
//  a resize/assign lands on a block whose cap field still reads the UAF poison
//  (0xDDDDDDDD), the F3WString* it was handed dangles at a freed block and this
//  IS the dangling write -- [ebp+4] (the caller) names the writer.  The wsprintfA
//  buffer below forces the frame pointer so [ebp+4] is the return address.
static int g_f3UafResizeReports = 0;
static int g_f3UafAssignReports = 0;

__declspec(noinline) static void SpeechBankWideResize(F3WString *s, unsigned int newLen)
{
    if (s->cap == 0xDDDDDDDDu && g_f3UafResizeReports < 40)
    {
        char  m[176];
        void *caller;
        ++g_f3UafResizeReports;
        __asm mov eax, [ebp+4]
        __asm mov caller, eax
        wsprintfA(m, "[Fable3] UAF-WRITER Resize: s=%p newLen=%u caller=%p\n",
                  (void *)s, newLen, caller);
        OutputDebugStringA(m);
    }
    unsigned int cap = newLen | 7u;
    if (cap <= 0x7FFFFFFEu)
    {
        unsigned int half = s->cap >> 1;
        if (cap / 3u < half && s->cap <= 2147483646u - half)
            cap = half + s->cap;       // the original's 1.5x grow
    }
    else
    {
        cap = newLen;
    }
    wchar_t *newBuf = (wchar_t *)LHAlloc(2u * (cap + 1u));
    if (s->len != 0)
        memcpy_s(newBuf, 2u * (cap + 1u), F3WStringData(s), 2u * s->len);
    if (s->cap >= 8)
        LHFree((void *)s->u.ptr);
    s->u.ptr = (DWORD)newBuf;
    s->cap = cap;
    newBuf[s->len] = 0;
}


// SpeechBankWideAssign  (sub_435B20, 0x435B20 - 0x435C0D) -- the wide-string assign
// core: copy `count` wide chars (starting at `offset`) from the source wide string
// into the destination wide string.  The original is __thiscall + retn 0Ch (the
// string in ECX, the source/offset/count on the stack).  The self-assign path
// (dst == src) is never taken here (the destination is always a fresh empty
// wide string) and is documented as a no-op.
extern __declspec(noinline) F3WString *SpeechBankWideAssign(F3WString *dst, const F3WString *src,
                                       unsigned int offset, unsigned int count)
{
    //  [c0000374 write-site probe] a stale dst (cap == the UAF poison) means the
    //  caller handed us a dangling F3WString* -- [ebp+4] names that writer.
    if (dst->cap == 0xDDDDDDDDu && g_f3UafAssignReports < 40)
    {
        char  m[176];
        void *caller;
        ++g_f3UafAssignReports;
        __asm mov eax, [ebp+4]
        __asm mov caller, eax
        wsprintfA(m, "[Fable3] UAF-WRITER Assign: dst=%p caller=%p\n",
                  (void *)dst, caller);
        OutputDebugStringA(m);
    }
    if (src->len < offset)
        F3InvalidParam();                       // the original's sub_1519722 (out-of-range offset)
    unsigned int v5 = src->len - offset;
    if (count < v5)
        v5 = count;

    if (dst == src)
    {
        // the self-assign path (WideStringErase(offset + v5, -1) + WideStringErase(0, offset)):
        // truncate the string to `offset + v5` chars.  Never taken here; documented.
        return dst;
    }
    if (v5 > 0x7FFFFFFEu)
        F3InvalidParam();                       // the original's sub_15196EA (overflow)

    if (dst->cap >= v5)
    {
        if (v5 == 0)
        {
            dst->len = 0;
            if (dst->cap < 8)
                dst->u.buf[0] = 0;
            else
                *(wchar_t *)dst->u.ptr = 0;
            return dst;
        }
    }
    else
    {
        SpeechBankWideResize(dst, v5);
    }
    if (v5 != 0)
    {
        const wchar_t *srcData = (const wchar_t *)F3WStringData((F3WString *)src);
        wchar_t *dstData = F3WStringData(dst);
        memcpy_s(dstData, 2u * dst->cap, srcData + offset, 2u * v5);
        dst->len = v5;
        dstData[v5] = 0;
    }
    return dst;
}


// SpeechBankRecordMountFinalize  (sub_624A10, 0x624A10 - 0x624A72) -- the wide-string
// finalize: release the self-ref wrapper block (the 4-byte LHAlloc(4) block: the
// original releases it unconditionally -- LHFree(0) is a no-op) and the wide string's
// heap buffer (if cap >= 8), then reset the string to the empty SSO layout.
// The dead per-element loop's three iterator slots (v38/v39/v40 -- begin / end /
// the third iterator, always 0 in this build) and the entry-release loop
// (sub_6230B0) are no-ops; the conditional LHFree of the begin iterator can never
// fire here.
static void SpeechBankRecordMountFinalize(F3WString *v34, DWORD *selfRef)
{
    if (selfRef != 0)
        LHFree((void *)selfRef);                     // the self-ref wrapper block (v37)
    if (v34->cap >= 8)
        LHFree((void *)v34->u.ptr);                  // the wide string's heap buffer
    v34->len = 0;
    v34->cap = 7;
    v34->u.buf[0] = 0;
}


// 0x1D6A6E4: the audio-document counter -- AudioDocumentRegister passes its
// pre-increment value to the RegisterAudioDocumentCommand stage and returns it
// as the document index (then increments).
static DWORD g_dword_1D6A6E4 = 0;   // 0x1D6A6E4


//  CSourceComponentTablesInit  (sub_149AAE0, 0x149AAF0 - 0x149ABAA) -- the
//  180-byte audio-tables block initialiser (thiscall): zero every dword of the
//  block, then install the CSourceComponentTables vftable at +0x18 and the
//  CEffectComponentTables vftable at +0x2C, and self-link the two list heads
//  (+0x28 = +0x3C = the block itself).  Returns the block.
//  [NOT byte-identical] placement-dependent (the flat store run is emitted as
//  one memset-shaped sequence here; the original's individual mov slots and
//  the vftable high-VA refs).
static void *CSourceComponentTablesInit(void *obj)
{
    DWORD *o = (DWORD *)obj;
    memset(o, 0, 180);
    o[6]  = 0x01B71E48;   // &NLHAudio::NFramework::CSourceComponentTables::`vftable'
    o[11] = 0x01B71E58;   // &NLHAudio::NFramework::CEffectComponentTables::`vftable'
    o[10] = (DWORD)obj;   // the +0x28 list head self-link
    o[15] = (DWORD)obj;   // the +0x3C list head self-link
    return obj;
}


// =============================================================
//  NSupport::Containers::Flexible teardown family -- the audio tables
//
//  The 180-byte audio-tables block (CSourceComponentTablesInit, 0x149AAF0)
//  embeds eleven NSupport::Containers::Flexible containers directly plus one
//  inside each of the two component-table sub-objects (+0x18 source /
//  +0x2C effect), twenty-two in all.  Every container is a 12-byte
//  { void *data (+0x00); DWORD capacity (+0x04); DWORD size (+0x08) } vector,
//  and the teardown runs each one through the same pair of template
//  instantiations:
//
//    * the "_CManipulateDestroyer" step (the sub_14A0370 / sub_14A1070 /
//      sub_14A10D0 / ... family) hands the container's buffer over to a
//      zeroed 16-byte stack destroyer -- FlexibleVectorMoveInto below;
//    * the "_CAutoDeleteDestroyer" step (the sub_14A2E10 / sub_14A2EF0 /
//      sub_14A2F70 / ... family) compacts the destroyer's element array
//      (dropping the null slots), destroys every remaining element and frees
//      the buffer -- FlexibleDestroyerDestroy below.
//
//  All twenty-two instantiations have identical bodies; only the
//  element-destroy step and the two vftable role stamps differ per container,
//  so the family is modelled here as one generic pair of helpers plus the
//  per-container row table g_FlexibleAudioTableSlots.  The grow / append
//  leaves they call (the sub_149C4E0 / sub_149D330 / ... reserve family and
//  the sub_149D3B0 / sub_149DE70 / ... append family) are likewise identical
//  instantiations, collapsed into FlexibleVectorReserve /
//  FlexibleVectorAppendInto.
// =============================================================

typedef struct F3FlexibleVector
{
    void *data;        // +0x00 the element array
    DWORD capacity;    // +0x04 the allocated element count
    DWORD size;        // +0x08 the live element count
} F3FlexibleVector;

// The 16-byte stack destroyer: the role vftable stamp plus the vector payload
// the Manipulate step swaps into.  The Manipulate step is handed the payload
// by address-of-payload-data (the original pushes &var_C, i.e. the three
// trailing words), which is why the call below passes (F3FlexibleVector *)
// &destroyer.data.
typedef struct F3FlexibleDestroyer
{
    void *vftable;     // +0x00 the role stamp (auto-delete / manipulate)
    void *data;        // +0x04
    DWORD capacity;    // +0x08
    DWORD size;        // +0x0C
} F3FlexibleDestroyer;

// The per-container element-destroy kinds (the _CAutoDeleteDestroyer body).
enum
{
    F3_FLEX_ELEMENT_FREE = 0,           // LHFree(e) -- no null test
    F3_FLEX_ELEMENT_FREE_NULLCHECK,     // if (e) LHFree(e)
    F3_FLEX_ELEMENT_RELEASE_SLOT,       // if (e) { ReleaseSharedSlot(e); LHFree(e); }
    F3_FLEX_ELEMENT_RELEASE_SLOT_4,     // if (e) { ReleaseSharedSlot(e + 4); LHFree(e); }
    F3_FLEX_ELEMENT_RELEASE_SLOT_PAIR,  // CDocumentTrigger: e + 0x14 then e + 0x10
    F3_FLEX_ELEMENT_RELEASE_SUBOBJECT,  // CDocumentEnvironmentalZone: the +0x3C sub-object
    F3_FLEX_ELEMENT_VT0_RELEASE         // the source / effect table rows: vt[0](e, 1)
};

// One row per container of the 180-byte block, in CDocumentTablesDtor's own
// teardown order -- note the original runs the +0x98 source->effect link pair
// *before* the +0x80 / +0x8C export pairs, and that the two export containers
// share one pair of instantiations.
typedef struct F3FlexibleAudioTableSlot
{
    int   offset;              // the vector's offset inside the block
    DWORD manipulateVftable;   // _CManipulateDestroyer<...>::`vftable'
    DWORD autoDeleteVftable;   // _CAutoDeleteDestroyer<...>::`vftable'
    int   elementKind;
} F3FlexibleAudioTableSlot;

static const F3FlexibleAudioTableSlot g_FlexibleAudioTableSlots[] =
{
    { 0x00, 0x01B71C18, 0x01B71F0C, F3_FLEX_ELEMENT_RELEASE_SLOT_PAIR }, // CDocumentTrigger
    { 0x0C, 0x01B71C20, 0x01B71F14, F3_FLEX_ELEMENT_RELEASE_SLOT },      // CDocumentBank
    { 0x40, 0x01B71B90, 0x01B71DE0, F3_FLEX_ELEMENT_FREE },              // CSourceToSourceComponentEntry
    { 0x4C, 0x01B71BA0, 0x01B71DE8, F3_FLEX_ELEMENT_FREE },              // CEffectToEffectComponentEntry
    { 0x5C, 0x01B71C28, 0x01B71F1C, F3_FLEX_ELEMENT_FREE_NULLCHECK },    // CDocumentEnvelope
    { 0x68, 0x01B71C30, 0x01B71F24, F3_FLEX_ELEMENT_RELEASE_SLOT_4 },    // CDocumentFader
    { 0x74, 0x01B71C38, 0x01B71F4C, F3_FLEX_ELEMENT_RELEASE_SUBOBJECT }, // CDocumentEnvironmentalZone
    { 0x98, 0x01B71C40, 0x01B71F2C, F3_FLEX_ELEMENT_FREE },              // CDocumentSourceToEffectLink
    { 0x80, 0x01B71C48, 0x01B71F34, F3_FLEX_ELEMENT_FREE },              // CDocumentExport
    { 0x8C, 0x01B71C48, 0x01B71F34, F3_FLEX_ELEMENT_FREE },              // CDocumentExport (second)
    { 0xA4, 0x01B71C50, 0x01B71F3C, F3_FLEX_ELEMENT_RELEASE_SLOT }       // CDocumentVariable
};

//  FlexibleVectorReserve  (the sub_149C4E0 / sub_149CC50 / sub_149D330 /
//  sub_149D3B0 / ... reserve family, e.g. 0x149D340 - 0x149D3B1) -- grow the
//  container's element array (thiscall + retn 4: the count is a stack arg).
//  When the requested count exceeds the capacity: allocate 4 * count bytes
//  (the original's mul/seto idiom passes ~0 on a >> 30 overflow), copy the
//  live elements over when the old capacity was non-zero, free the old array
//  and re-point the vector.  The size word is never touched.
//  [NOT byte-identical] placement-dependent (the relative LHAlloc / LHFree /
//  _memcpy_s calls).
static void FlexibleVectorReserve(F3FlexibleVector *vec, DWORD want)
{
    if (vec->capacity < want)
    {
        void *fresh = LHAlloc(((want >> 30) != 0) ? 0xFFFFFFFFu : (4u * want));
        if (vec->capacity != 0)
        {
            if (vec->size != 0)
                memcpy_s(fresh, 4u * want, vec->data, 4u * vec->size);
            LHFree(vec->data);
            vec->data = 0;
            vec->capacity = 0;
        }
        vec->data = fresh;
        vec->capacity = want;
    }
}

//  FlexibleVectorAppendInto  (the sub_149DA50 / sub_149DAE0 / sub_149DE70 /
//  ... append family, e.g. 0x149DE80 - 0x149DEDA) -- append `src`'s elements
//  onto `dst` (thiscall + retn 4).  A no-op on an empty source; otherwise it
//  grows `dst` through the original's underflow-guarded "grow by at least the
//  live count" idiom and memcpy_s the block over, then advances dst's size.
//  [NOT byte-identical] placement-dependent (the relative calls above).
static void FlexibleVectorAppendInto(F3FlexibleVector *dst, F3FlexibleVector *src)
{
    DWORD count = src->size;
    if (count != 0)
    {
        DWORD size = dst->size;
        if (dst->capacity - size < count)
        {
            DWORD grow = size - dst->capacity + count;   // wraps, as in the original
            if (grow < size)                             // the original's cmovb
                grow = size;
            FlexibleVectorReserve(dst, size + grow);
        }
        memcpy_s((char *)dst->data + 4u * dst->size, 4u * src->size,
                 src->data, 4u * src->size);
        dst->size += src->size;
    }
}

//  FlexibleVectorMoveInto  (the _CManipulateDestroyer step; the sub_14A0370 /
//  sub_14A08F0 / sub_14A0950 / sub_14A1070 / sub_14A10D0 / sub_14A1130 /
//  sub_14A1190 / sub_14A11F0 / sub_14A1250 / sub_14A12B0 / sub_14A1310
//  family, e.g. 0x14A1080 - 0x14A10DB) -- concat `dst` and `src` keeping the
//  larger buffer (thiscall + retn 4).  Self is a no-op; when dst's capacity is
//  the larger of the two the three words are swapped so the buffer ends up in
//  `src`, and only then does the (now non-empty) dst tail get reserved /
//  appended into src and its size dropped.  With the zeroed destroyer the
//  callers always pass, the swap is what runs and the container ends up empty.
//  [NOT byte-identical] placement-dependent (the relative calls above).
static void FlexibleVectorMoveInto(F3FlexibleVector *dst, F3FlexibleVector *src)
{
    if (src == dst)
        return;
    if (dst->capacity > src->capacity)
    {
        void *data = dst->data;
        DWORD capacity = dst->capacity;
        DWORD size = dst->size;
        dst->data = src->data;
        dst->capacity = src->capacity;
        dst->size = src->size;
        src->data = data;
        src->capacity = capacity;
        src->size = size;
    }
    if (dst->size != 0)
    {
        DWORD total = src->size + dst->size;
        FlexibleVectorReserve(src, total);
        FlexibleVectorAppendInto(src, dst);
        dst->size = 0;
    }
}

//  FlexibleVectorReleaseBuffer -- the trailing per-container free of the block
//  destructor (the 0x149ADF1 / 0x149AE06 / ... sites): LHFree the data word and
//  clear both the data (+0x00) and size (+0x08) words, all inside the null test
//  (the capacity word is deliberately kept).  Dead in practice -- the Manipulate
//  step above has already stolen every non-empty buffer -- but kept faithful.
static void FlexibleVectorReleaseBuffer(F3FlexibleVector *vec)
{
    if (vec->data != 0)
    {
        LHFree(vec->data);
        vec->data = 0;
        vec->size = 0;
    }
}

//  FlexibleDestroyerElement -- one element-destroy step of the
//  _CAutoDeleteDestroyer family (see the F3_FLEX_ELEMENT_* kinds).
static void FlexibleDestroyerElement(int kind, void *element)
{
    switch (kind)
    {
    case F3_FLEX_ELEMENT_FREE:
        LHFree(element);
        break;
    case F3_FLEX_ELEMENT_FREE_NULLCHECK:
        if (element != 0)
            LHFree(element);
        break;
    case F3_FLEX_ELEMENT_RELEASE_SLOT:
        if (element != 0)
        {
            ReleaseSharedSlot((F3SharedBuffer **)element);
            LHFree(element);
        }
        break;
    case F3_FLEX_ELEMENT_RELEASE_SLOT_4:
        if (element != 0)
        {
            ReleaseSharedSlot((F3SharedBuffer **)((char *)element + 4));
            LHFree(element);
        }
        break;
    case F3_FLEX_ELEMENT_RELEASE_SLOT_PAIR:
        if (element != 0)
        {
            ReleaseSharedSlot((F3SharedBuffer **)((char *)element + 0x14));
            ReleaseSharedSlot((F3SharedBuffer **)((char *)element + 0x10));
            LHFree(element);
        }
        break;
    case F3_FLEX_ELEMENT_RELEASE_SUBOBJECT:
        if (element != 0)
        {
            char *e = (char *)element;
            void *sub = *(void **)(e + 0x3C);
            if (sub != 0)
                ((void (__thiscall *)(void *))F3_VT(sub)[1])(sub);
            *(void **)(e + 0x3C) = 0;
            *(void **)(e + 0x38) = 0;
            LHFree(element);
        }
        break;
    default:   // F3_FLEX_ELEMENT_VT0_RELEASE
        if (element != 0)
            ((void (WINAPI *)(void *, int))F3_VT(element)[0])(element, 1);
        break;
    }
}

//  FlexibleDestroyerDestroy  (the _CAutoDeleteDestroyer step; the sub_14A2C70 /
//  sub_14A2D40 / sub_14A2E10 / sub_14A2EF0 / sub_14A2F70 / sub_14A2FF0 /
//  sub_14A30C0 / sub_14A3190 / sub_14A32C0 / sub_14A3390 / sub_14A3460 /
//  sub_14A6320 family, e.g. 0x14A2E20 - 0x14A2EA8) -- run the destroyer: stamp
//  the auto-delete role, compact the element array over the null slots, destroy
//  what is left, then reset the stamp to the manipulate role, drop the size and
//  free the buffer.  [NOT byte-identical] placement-dependent (the table-driven
//  element dispatch + the relative calls above).
static void FlexibleDestroyerDestroy(F3FlexibleDestroyer *destroyer,
                                     DWORD autoDeleteVftable,
                                     DWORD manipulateVftable,
                                     int elementKind)
{
    void **slots = (void **)destroyer->data;
    DWORD read = 0;
    DWORD write = 0;

    destroyer->vftable = (void *)autoDeleteVftable;
    while (read < destroyer->size)
    {
        void *element = slots[read];
        if (element != 0)
            slots[write++] = element;
        ++read;
    }
    destroyer->size = write;

    for (read = 0; read < destroyer->size; ++read)
        FlexibleDestroyerElement(elementKind, slots[read]);

    destroyer->vftable = (void *)manipulateVftable;
    destroyer->size = 0;
    if (destroyer->data != 0)
    {
        LHFree(destroyer->data);
        destroyer->data = 0;
        destroyer->size = 0;
    }
}

//  ITablesVftableReset  (0x146DDB0 - 0x146DDB7) -- the shared 7-byte tail both
//  component-table destructors jump into: reinstall the NLHAudio::NFramework::
//  ITables vftable (0x1B6FC08) over the object.  Reached only through the two
//  destructors below (the sole two xrefs in the image).
//  [NOT byte-identical] trivial body; the original's tail `jmp` is a plain call
//  here.
static void ITablesVftableReset(void *obj)
{
    ((DWORD *)obj)[0] = 0x01B6FC08;   // &NLHAudio::NFramework::ITables::`vftable'
}

//  CSourceComponentTablesDtor  (sub_1_149AA00, 0x149AA10 - 0x149AA75) -- the
//  ~CSourceComponentTables (thiscall): reinstall the CSourceComponentTables
//  vftable (0x1B71E48), run the +0x04 table-name vector through the
//  Manipulate / AutoDelete pair (the CSourceTable / CCharString instantiations
//  0x14A0900 / 0x14A2C80 -- each row is released through its vt[0](row, 1)
//  deleting-dtor slot), free the vector's buffer, then tail-jump into
//  ITablesVftableReset.  Returns the object.
//  [NOT byte-identical] placement-dependent (the flexible-family calls above +
//  the vftable high-VA refs).
static void *CSourceComponentTablesDtor(void *obj)
{
    F3FlexibleVector *vec = (F3FlexibleVector *)((char *)obj + 4);
    F3FlexibleDestroyer destroyer;

    ((DWORD *)obj)[0] = 0x01B71E48;   // &CSourceComponentTables::`vftable'
    destroyer.vftable = (void *)0x01B71BC8;   // _CManipulateDestroyer<CSourceTable, CCharString>
    destroyer.data = 0;
    destroyer.capacity = 0;
    destroyer.size = 0;
    FlexibleVectorMoveInto(vec, (F3FlexibleVector *)&destroyer.data);
    destroyer.vftable = (void *)0x01B71EFC;   // _CAutoDeleteDestroyer<CSourceTable, CCharString>
    FlexibleDestroyerDestroy(&destroyer, 0x01B71EFC, 0x01B71BC8,
                             F3_FLEX_ELEMENT_VT0_RELEASE);
    FlexibleVectorReleaseBuffer(vec);
    ITablesVftableReset(obj);
    return obj;
}

//  CEffectComponentTablesDtor  (sub_1_149AA70, 0x149AA80 - 0x149AAE5) -- the
//  ~CEffectComponentTables: the same shape as CSourceComponentTablesDtor over
//  the CEffectTable / CCharString instantiations (0x14A0960 / 0x14A2D50) and
//  the CEffectComponentTables vftable (0x1B71E58).
//  [NOT byte-identical] placement-dependent (as above).
static void *CEffectComponentTablesDtor(void *obj)
{
    F3FlexibleVector *vec = (F3FlexibleVector *)((char *)obj + 4);
    F3FlexibleDestroyer destroyer;

    ((DWORD *)obj)[0] = 0x01B71E58;   // &CEffectComponentTables::`vftable'
    destroyer.vftable = (void *)0x01B71BD0;   // _CManipulateDestroyer<CEffectTable, CCharString>
    destroyer.data = 0;
    destroyer.capacity = 0;
    destroyer.size = 0;
    FlexibleVectorMoveInto(vec, (F3FlexibleVector *)&destroyer.data);
    destroyer.vftable = (void *)0x01B71F04;   // _CAutoDeleteDestroyer<CEffectTable, CCharString>
    FlexibleDestroyerDestroy(&destroyer, 0x01B71F04, 0x01B71BD0,
                             F3_FLEX_ELEMENT_VT0_RELEASE);
    FlexibleVectorReleaseBuffer(vec);
    ITablesVftableReset(obj);
    return obj;
}


//  CDocumentTablesDtor  (sub_1_149ABA0, 0x149ABB0 - 0x149AF03) -- the 180-byte
//  audio-tables block destructor (thiscall, plain retn): the eleven
//  Flexible-container teardown pairs (the _CManipulateDestroyer / _CAutoDelete-
//  Destroyer family -- see g_FlexibleAudioTableSlots and FlexibleVectorMoveInto
//  / FlexibleDestroyerDestroy above), then the nine embedded-buffer frees
//  (+0xA4, +0x98, +0x8C, +0x80, +0x74, +0x68, +0x5C, +0x4C, +0x40 -- the +0x58
//  owner word is not owned and is never touched), then the +0x2C effect-tables
//  teardown (CEffectComponentTablesDtor, 0x149AA80) and the +0x18 source-tables
//  teardown (CSourceComponentTablesDtor, 0x149AA10), and finally the +0x0C and
//  +0x00 container buffers.  No return value.
//  [NOT byte-identical] placement-dependent (the table-driven dispatch replaces
//  the original's 34 relative E8 calls and the high-VA vftable / vtable refs).
//  In this build the block is only ever zero-initialised
//  (CSourceComponentTablesInit) plus the +0x58 owner word -- the serialisation
//  loader (LoadAudioObjectFromDocument) parses nothing yet (its tag tokenizer
//  and section readers remain [STUB]s) -- so every container and embedded
//  buffer is empty and the whole teardown reduces to the two component-table
//  vftable resets.
static void CDocumentTablesDtor(void *obj)
{
    char *block = (char *)obj;
    unsigned int i;

    for (i = 0; i < (sizeof(g_FlexibleAudioTableSlots) / sizeof(g_FlexibleAudioTableSlots[0])); ++i)
    {
        const F3FlexibleAudioTableSlot *slot = &g_FlexibleAudioTableSlots[i];
        F3FlexibleDestroyer destroyer;

        destroyer.vftable = (void *)slot->manipulateVftable;
        destroyer.data = 0;
        destroyer.capacity = 0;
        destroyer.size = 0;
        FlexibleVectorMoveInto((F3FlexibleVector *)(block + slot->offset),
                               (F3FlexibleVector *)&destroyer.data);
        FlexibleDestroyerDestroy(&destroyer, slot->autoDeleteVftable,
                                 slot->manipulateVftable, slot->elementKind);
    }

    FlexibleVectorReleaseBuffer((F3FlexibleVector *)(block + 0xA4));
    FlexibleVectorReleaseBuffer((F3FlexibleVector *)(block + 0x98));
    FlexibleVectorReleaseBuffer((F3FlexibleVector *)(block + 0x8C));
    FlexibleVectorReleaseBuffer((F3FlexibleVector *)(block + 0x80));
    FlexibleVectorReleaseBuffer((F3FlexibleVector *)(block + 0x74));
    FlexibleVectorReleaseBuffer((F3FlexibleVector *)(block + 0x68));
    FlexibleVectorReleaseBuffer((F3FlexibleVector *)(block + 0x5C));
    FlexibleVectorReleaseBuffer((F3FlexibleVector *)(block + 0x4C));
    FlexibleVectorReleaseBuffer((F3FlexibleVector *)(block + 0x40));

    CEffectComponentTablesDtor(block + 0x2C);
    CSourceComponentTablesDtor(block + 0x18);

    FlexibleVectorReleaseBuffer((F3FlexibleVector *)(block + 0x0C));
    FlexibleVectorReleaseBuffer((F3FlexibleVector *)(block + 0x00));
}


//  CDocumentCtor  (sub_1_146DDD0, 0x146DDE0 - 0x146DE18) -- the CDocument
//  constructor (thiscall): install the CDocument vftable (0x1B6FC24), zero the
//  +4 tables slot, then LHAlloc(180) and CSourceComponentTablesInit over it
//  (the +4 slot takes the initialiser's return; it stays 0 on allocation
//  failure).  Returns the document.
//  [NOT byte-identical] placement-dependent (the LHAlloc / CSourceComponentTablesInit
//  relative calls + the vftable high-VA ref).
static void *CDocumentCtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0x01B6FC24;    // &NLHAudio::NFramework::CDocument::`vftable'
    o[1] = 0;
    void *block = LHAlloc(180);
    o[1] = (block != 0) ? (DWORD)CSourceComponentTablesInit(block) : 0;
    return obj;
}


//  CDocumentSetTablesVfsRef  (sub_1_146DDC0, 0x146DDD0 - 0x146DDDD) -- the
//  one-word tables setter (thiscall + retn 4): store the owner word (the
//  g_dword_1DDC7E4 VFS refcount wrapper) at tables + 0x58 and return the
//  tables pointer (the original returns *(this + 1)).
//  [NOT byte-identical] trivial body, but the original's retn-4 tail is not
//  reproduced.
static void *CDocumentSetTablesVfsRef(void *obj, DWORD owner)
{
    DWORD *tables = *(DWORD **)obj;
    tables[22] = owner;   // + 0x58
    return tables;
}


//  CDocumentDtor  (sub_1_146E1B0, 0x146E1C0 - 0x146E1EB) -- the CDocument
//  destructor (thiscall): reinstall the CDocument vftable, then when the +4
//  tables slot is set run CDocumentTablesDtor over the block and LHFree it,
//  and null the slot.  Returns the document.
//  [NOT byte-identical] placement-dependent (the CDocumentTablesDtor / LHFree
//  relative calls + the vftable high-VA ref).
static void *CDocumentDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    void *block = (void *)o[1];
    o[0] = 0x01B6FC24;    // &NLHAudio::NFramework::CDocument::`vftable'
    if (block != 0)
    {
        CDocumentTablesDtor(block);
        LHFree(block);
    }
    o[1] = 0;
    return obj;
}


// =============================================================
//  NSupport::Serialisation -- the LoadAudioObjectFromDocument family
//
//  Everything the audio-document loader needs: the file-type probe
//  (ProbeAudioFileFormat, sub_1471C20), the CReadXMLLogic / CReadBinaryLogic
//  parser logics (ctors / dtors + the vtable thunks), the intrusive runtime-
//  object map family (sub_150B9A0 .. sub_150C6E0), the CTagCreator tag-tree
//  accessors + the tag tokenizer entry, the CDocument section chain
//  (sub_149B750 / sub_146DE10 / sub_145EE60), the nested-entry zlib copy
//  (LHCompression::CZlibCompressor, sub_18A4xxx / sub_189xxxx) and the
//  serialisation error-reporting CCharString helpers (sub_1463xxx).
//
//  Left as documented [STUB]s per the project's stub-leaf pattern: the eleven
//  big section readers + the five final checks behind sub_149B750.  The four
//  tag-tokenizer internals (sub_150CC00 / sub_150CBB0 / sub_150CC80 /
//  sub_150C960) and the deflate core sub_189DB70 are now implemented -- the
//  tag tree is built by TagCtxParseCore and the deflate core is the
//  ZlibDeflateCore + seven-helper zlib family -- leaving the section readers +
//  checks as this family's remaining dead paths in this build.
// =============================================================

//  SerialisationTopBitIndex / SerialisationEnsureBufferCapacity /
//  SerialisationSlotFormat -- local static copies of the file-static helpers
//  in engine/gamemain_sharedslot.cpp (sub_4040C0 / sub_403DB0) and
//  engine/gamemain_package.cpp (sub_1A01670): the error formatting and
//  SlotAppendChar need them and the originals are not exposed.
static int SerialisationTopBitIndex(unsigned int x)
{
    if (x == 0)
        return -1;
    if (x >= 0x80000000u)
        return 31;
    int r = 0;
    while (x >= 2) { x >>= 1; ++r; }
    return r;
}

static void SerialisationEnsureBufferCapacity(F3SharedBuffer *blk, unsigned int needed)
{
    unsigned int aligned = (needed + 4) & 0xFFFFFFFCu;
    unsigned int cap     = blk->capacity;
    if (aligned <= (cap & 0x7FFFFFFFu))
        return;
    unsigned int newsz;
    if ((cap & 0x80000000u) == 0)
        newsz = aligned;
    else if (aligned == 0)
        newsz = 0;
    else
    {
        unsigned int v = aligned * 2u - 1u;
        newsz = 1u << SerialisationTopBitIndex(v);
    }
    char *newdata = (char *)LHAlloc(newsz);
    unsigned int len  = blk->length;
    unsigned int tail = len + 1;
    unsigned int pad  = ((len + 4) & 0xFFFFFFFCu) - tail;
    if (pad)
        memset(newdata + tail, 0, pad);
    memcpy(newdata, blk->data, len);
    newdata[len] = 0;
    if (blk->data != 0)
    {
        LHFree(blk->data);
        blk->data = 0;
    }
    blk->data = newdata;
    blk->capacity = (cap & 0x80000000u) | (newsz & 0x7FFFFFFFu);
}

static F3SharedBuffer **SerialisationSlotFormat(F3SharedBuffer **out, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int flen = (int)strlen(fmt);
    unsigned char *raw = (unsigned char *)malloc((unsigned)(flen + 1032));
    if (raw != 0)
    {
        *(DWORD *)raw = 56797;
        char *buf = (char *)(raw + 2);
        int written = vsprintf_s(buf, (unsigned)(flen + 1024), fmt, ap);
        if (written <= flen + 1024)
        {
            F3SharedBuffer *nb = 0;
            if (buf != 0 && *buf != 0)
            {
                nb = (F3SharedBuffer *)LHAlloc(16);
                if (nb != 0)
                {
                    nb->data = 0;
                    nb->length = 0;
                    nb->capacity = 0;
                    unsigned int len = 0;
                    while (buf[len] != 0)
                        len++;
                    SharedBufferAssign(nb, buf, len);
                    nb->refcount = 1;
                }
            }
            if (*out != 0)
            {
                if (InterlockedDecrement(&(*out)->refcount) <= 0)
                    SharedBufferFree(*out);
                *out = 0;
            }
            if (nb != 0)
                *out = nb;
        }
        if (*(DWORD *)raw == 56797)
            free(raw);
    }
    va_end(ap);
    return out;
}

//  The serialisation XML text buffer (0x1DDC938 {data, capacity} + the
//  0x1DDC940 init flag): CReadXMLLogicCtor reads every XML document through
//  this growable global buffer and registers the atexit free (sub_1AD1F30).
static DWORD g_SerialisationXmlBuffer[3];

//  The LinkSources gate word (0x1DDCD38) read by CDocumentReadSections' final
//  check block; nothing in this build ever sets it.
static DWORD g_SerialisationLinkFlag;

//  The 16-byte "############" hash token (0x1D6DFD4): the binary-format magic
//  the probe / logic ctors compare against and ReadVersionToken's binary
//  store target.  Mutable in the original (.data) -- WordQuadStoreSwap and
//  the binary read chain overwrite it.
static DWORD g_SerialisationHashToken[4] =
    { 0x23232323, 0x23232323, 0x23232323, 0 };

static void SerialisationBufferAtexit(void)
{
    if (g_SerialisationXmlBuffer[0] != 0)
    {
        LHFree((void *)g_SerialisationXmlBuffer[0]);
        g_SerialisationXmlBuffer[0] = 0;
    }
}

//  nullsub_125 (0x150BCE0) -- the no-op the parser family calls on a map
//  node's parent word before releasing an entry.
static void SerialisationNodeNoop(void *obj)
{
    (void)obj;
}

//  ClearNodeWords  (0x150C560) -- local static copy of the file-static helper
//  in engine/gamemain_audio.cpp: zero words 0, 1, 2 and 4 of a map node.
static void SerialisationClearNodeWords(void *obj)
{
    DWORD *p = (DWORD *)obj;
    p[0] = 0; p[1] = 0; p[2] = 0; p[4] = 0;
}

//  CCharStringAssignAnsi  (sub_1_1463CC0, 0x1463CD0 - 0x1463CE3) -- assign
//  (src) into the CCharString's slot (obj+4) and return obj (thiscall).
static void *CCharStringAssignAnsi(void *obj, const char *src)
{
    SetSaveGamePath((F3SharedBuffer **)((char *)obj + 4), src);
    return obj;
}

//  ErrorAppendSlot / ErrorAppendAnsi / ErrorAppendUint  (sub_1_1463E70 /
//  sub_1_1463E90 / sub_1_1463ED0, 0x1463E80 / 0x1463EA0 / 0x1463EE0) -- the
//  serialisation error-object appenders (all thiscall + retn 4 over the
//  CCharString error object whose slot is at +4).  Each appends and returns
//  the object so the callers chain them.
static void *ErrorAppendSlot(void *obj, F3SharedBuffer **src)
{
    SharedSlotAppendSlot((F3SharedBuffer **)((char *)obj + 4), src);
    return obj;
}

static void *ErrorAppendAnsi(void *obj, const char *src)
{
    AppendSharedSlot((F3SharedBuffer **)((char *)obj + 4), src);
    return obj;
}

//  ErrorAppendChar  (sub_1_1463EB0, 0x1463EC0 - 0x1463ED6) -- append one char
//  to the error object's slot (obj+4) through SlotAppendChar and return the
//  object (thiscall + retn 4) so the callers chain it exactly like the other
//  appenders.  Its only two callers are the tag tokenizer's
//  "Expecting 'x', got 'y'" builder (TagCtxExpectChar below).
static F3SharedBuffer **SlotAppendChar(F3SharedBuffer **slot, char c);

static void *ErrorAppendChar(void *obj, char c)
{
    SlotAppendChar((F3SharedBuffer **)((char *)obj + 4), c);
    return obj;
}

static void *ErrorAppendUint(void *obj, unsigned int value)
{
    F3SharedBuffer *tmpVar = 0;
    F3SharedBuffer **tmp = InitSharedSlot(&tmpVar);
    SerialisationSlotFormat(tmp, "%u", value);
    SharedSlotAppendSlot((F3SharedBuffer **)((char *)obj + 4), tmp);
    ReleaseSharedSlot(tmp);
    return obj;
}

//  SerialisationBufferReserve  (sub_1_1472B40, 0x1472B50 - 0x1472C0F) -- the
//  {data, capacity} descriptor grow (thiscall + retn 4): when the requested
//  capacity differs from the stored one, reallocate (byte-by-byte copy of
//  min(old, new)), free the old buffer and store the new pair.  No null check
//  on the LHAlloc result, exactly as the original.
static void *SerialisationBufferReserve(void *desc, unsigned int capacity)
{
    DWORD *d = (DWORD *)desc;
    if (d[1] == capacity)
        return desc;
    if (capacity == 0)
    {
        if (d[0] != 0)
            LHFree((void *)d[0]);
        d[0] = 0;
        d[1] = 0;
        return desc;
    }
    char *fresh = (char *)LHAlloc(capacity);
    unsigned int keep = d[1];
    if (keep > capacity)
        keep = capacity;
    char *old = (char *)d[0];
    for (unsigned int i = 0; i < keep; ++i)
        fresh[i] = old[i];
    if (old != 0)
        LHFree(old);
    d[0] = (DWORD)fresh;
    d[1] = capacity;
    return desc;
}

//  BufferAllocSet  (sub_1_1472AE0, 0x1472AF0 - 0x1472B13) -- the descriptor
//  alloc (thiscall + retn 4): LHAlloc(size), store the pointer and the size
//  as the capacity, no free of any previous buffer.
static void *BufferAllocSet(void *desc, unsigned int size)
{
    DWORD *d = (DWORD *)desc;
    d[1] = size;
    d[0] = (DWORD)LHAlloc(size);
    return desc;
}

//  BufferRelease  (sub_1_1472B10, 0x1472B20 - 0x1472B3F) -- free the
//  descriptor's buffer (thiscall) and null the pointer word.
static void BufferRelease(void *desc)
{
    char *d = *(char **)desc;
    if (d != 0)
    {
        LHFree(d);
        *(char **)desc = 0;
    }
}

//  SlotAppendChar  (sub_1_1A01780, 0x1A01790 - 0x1A01871) -- append one char
//  to the ANSI shared slot (thiscall + retn 4): detach, grow, store, bump the
//  length, re-terminate and zero the alignment padding.  The null-slot path
//  builds a fresh 16-byte control block around the single char.
static F3SharedBuffer **SlotAppendChar(F3SharedBuffer **slot, char c)
{
    if (*slot != 0)
    {
        DetachSharedSlot(slot);
        F3SharedBuffer *blk = *slot;
        SerialisationEnsureBufferCapacity(blk, blk->length + 1);
        blk->data[blk->length] = c;
        blk->length++;
        blk->data[blk->length] = 0;
        unsigned int pad = ((blk->length + 4) & 0xFFFFFFFCu) - (blk->length + 1);
        memset(blk->data + blk->length + 1, 0, pad);
        return slot;
    }
    F3SharedBuffer *nb = 0;
    if (c != 0)
    {
        nb = (F3SharedBuffer *)LHAlloc(16);
        if (nb != 0)
        {
            nb->data = 0;
            nb->length = 0;
            nb->capacity = 0;
            SharedBufferAssign(nb, &c, 1);
            nb->refcount = 1;
        }
    }
    if (*slot != 0)
    {
        if (InterlockedDecrement(&(*slot)->refcount) <= 0 && *slot != 0)
            SharedBufferFree(*slot);
        *slot = 0;
    }
    if (nb != 0)
        *slot = nb;
    return slot;
}

// ---- the intrusive map family (NSupport::Containers::Intrusive) ----

//  MapFirstNode  (sub_1_150B9A0, 0x150B9B0 - 0x150B9D6) -- the intrusive map's
//  leftmost-key walk (thiscall): follow the word-0 (left) links from the root
//  sentinel's left child until the nil sentinel (mapbase[1]), returning the
//  found node's key object (node word 4) or 0.  Exported: the audio module's
//  block-list teardown walks the same map (see gamemain_internal.h).
extern void *MapFirstNode(void *mapbase)
{
    DWORD *mb = (DWORD *)mapbase;
    DWORD nil = mb[1];
    DWORD *node = (DWORD *)((DWORD *)mb[0])[0];
    if ((DWORD)node == nil)
        return 0;
    while (node[0] != nil)
        node = (DWORD *)node[0];
    if ((DWORD)node == nil)
        return 0;
    return (void *)node[4];
}

//  MapCompareKeys  (sub_1_150BA00, 0x150BA10 - 0x150BA67) -- the comparator
//  dispatch (thiscall): vt[0]/vt[1] primary key extract+compare, then the
//  vt[2]/vt[3] secondary tiebreak.  (The insert / lookup paths inline the
//  same dispatch; this is the shared comparator entry.)
static int MapCompareKeys(void *comparator, void *a2, void *a3)
{
    int v4 = ((int (WINAPI *)(void *, void *))F3_VT(comparator)[0])(comparator, a2);
    int v5 = ((int (WINAPI *)(void *, void *))F3_VT(comparator)[0])(comparator, a3);
    int r = ((int (WINAPI *)(void *, int, int))F3_VT(comparator)[1])(comparator, v4, v5);
    if (r == 0)
    {
        int v7 = ((int (WINAPI *)(void *, void *))F3_VT(comparator)[2])(comparator, a2);
        int v8 = ((int (WINAPI *)(void *, void *))F3_VT(comparator)[2])(comparator, a3);
        return ((int (WINAPI *)(void *, int, int))F3_VT(comparator)[3])(comparator, v7, v8);
    }
    return r;
}

//  MapInsertNode  (sub_1_150BAE0, 0x150BAF0 - 0x150BBC7) -- the BST insert
//  (thiscall): initialise the new node's links to the nil sentinel, descend
//  from the root sentinel's left child comparing vt[0]/vt[1] then vt[2]/vt[3]
//  (<= 0 takes the right child), splice the node under the last visited node
//  and return the final comparison.
static int MapInsertNode(void *mapbase, void *comparator, void *nodeArg)
{
    DWORD *mb = (DWORD *)mapbase;
    DWORD nil = mb[1];
    DWORD *root = (DWORD *)mb[0];
    DWORD *n = (DWORD *)nodeArg;
    n[0] = nil;
    n[1] = nil;
    DWORD *parent = root;
    int result = 0;
    DWORD *v7 = (DWORD *)root[0];
    if ((DWORD)v7 != nil)
    {
        DWORD *v15 = v7;
        do
        {
            int keyA = ((int (WINAPI *)(void *, void *))F3_VT(comparator)[0])(comparator, (void *)v7[4]);
            int keyB = ((int (WINAPI *)(void *, void *))F3_VT(comparator)[0])(comparator, (void *)n[4]);
            result = ((int (WINAPI *)(void *, int, int))F3_VT(comparator)[1])(comparator, keyA, keyB);
            if (result == 0)
            {
                int keyC = ((int (WINAPI *)(void *, void *))F3_VT(comparator)[2])(comparator, (void *)v7[4]);
                int keyD = ((int (WINAPI *)(void *, void *))F3_VT(comparator)[2])(comparator, (void *)n[4]);
                result = ((int (WINAPI *)(void *, int, int))F3_VT(comparator)[3])(comparator, keyC, keyD);
            }
            int goRight = (result <= 0);
            v15 = v7;
            v7 = goRight ? (DWORD *)v7[1] : (DWORD *)v7[0];
        } while ((DWORD)v7 != nil);
        parent = v15;
    }
    n[2] = (DWORD)parent;
    if (parent == root || MapCompareKeys(comparator, (void *)parent[4], (void *)n[4]) > 0)
        parent[0] = (DWORD)n;
    else
        parent[1] = (DWORD)n;
    return result;
}

//  MapNodeSuccessor  (sub_1_150BC20, 0x150BC30 - 0x150BC73) -- the in-order
//  successor (thiscall): the right subtree's leftmost node, else climb the
//  parent links while the node is a right child; the root sentinel yields the
//  nil sentinel.
static void *MapNodeSuccessor(void *mapbase, void *nodeArg)
{
    DWORD *mb = (DWORD *)mapbase;
    DWORD nil = mb[1];
    DWORD *n = (DWORD *)nodeArg;
    DWORD *succ = (DWORD *)n[1];
    if ((DWORD)succ != nil)
    {
        for (DWORD *i = (DWORD *)succ[0]; (DWORD)i != nil; i = (DWORD *)i[0])
            succ = i;
        return succ;
    }
    succ = (DWORD *)n[2];
    if (n == (DWORD *)succ[1])
    {
        for (;;)
        {
            DWORD *prev = succ;
            succ = (DWORD *)prev[2];
            if (prev != (DWORD *)succ[1])
                break;
        }
    }
    if (succ == (DWORD *)mb[0])
        return (void *)nil;
    return succ;
}

//  MapLookupNode  (sub_1_150BD20, 0x150BD30 - 0x150BDAF) -- the map lookup
//  (thiscall): descend comparing (keyA, node key) then (keyB, node key),
//  returning the matching node's key object (node word 4) or 0.
static void *MapLookupNode(void *mapbase, void *comparator, void *keyA, void *keyB)
{
    DWORD *mb = (DWORD *)mapbase;
    DWORD nil = mb[1];
    DWORD *node = (DWORD *)((DWORD *)mb[0])[0];
    if ((DWORD)node == nil)
        return 0;
    for (;;)
    {
        DWORD *nodeKeyObj = (DWORD *)node[4];
        int v6 = ((int (WINAPI *)(void *, void *))F3_VT(comparator)[0])(comparator, nodeKeyObj);
        int v7 = ((int (WINAPI *)(void *, int, int))F3_VT(comparator)[1])(comparator, (int)keyA, v6);
        int goLeft;
        if (v7 == 0)
        {
            int v9 = ((int (WINAPI *)(void *, void *))F3_VT(comparator)[2])(comparator, nodeKeyObj);
            int v10 = ((int (WINAPI *)(void *, int, int))F3_VT(comparator)[3])(comparator, (int)keyB, v9);
            if (v10 == 0)
                break;
            goLeft = (v10 < 0);
        }
        else
            goLeft = (v7 < 0);
        node = goLeft ? (DWORD *)node[0] : (DWORD *)node[1];
        if ((DWORD)node == nil)
            return 0;
    }
    return (void *)node[4];
}

//  MapTreeRotateLeft / MapTreeRotateRight -- the CMap-family red-black
//  rotations over the {left, right, parent, colour, key} node layout (mb =
//  mapbase: word 0 = root sentinel, word 1 = nil sentinel; a node is
//  [0]=left [1]=right [2]=parent [3]=colour [4]=key).  A left rotate lifts
//  x's right child into x's slot (x becomes its left child); the right
//  rotate mirrors it.  Extracted so the 0x150C240 deletion rebalance stays
//  readable.  [NOT byte-identical] -- the original inlines every rotation
//  and reaches them through rel32 jumps; the helper is a literal C++ port
//  of each rotation's instruction sequence.
static void MapTreeRotateLeft(DWORD *x, DWORD nil)
{
    DWORD *y = (DWORD *)x[1];              // y = x->right
    x[1] = y[0];                           // x->right = y->left
    if (y[0] != nil)
        ((DWORD *)y[0])[2] = (DWORD)x;     // y->left->parent = x
    y[2] = x[2];                           // y->parent = x->parent
    DWORD *p = (DWORD *)x[2];
    if ((DWORD)x == p[0])
        p[0] = (DWORD)y;                   // reattach y where x was
    else
        p[1] = (DWORD)y;
    y[0] = (DWORD)x;                       // y->left = x
    x[2] = (DWORD)y;                       // x->parent = y
}

static void MapTreeRotateRight(DWORD *x, DWORD nil)
{
    DWORD *y = (DWORD *)x[0];              // y = x->left
    x[0] = y[1];                           // x->left = y->right
    if (y[1] != nil)
        ((DWORD *)y[1])[2] = (DWORD)x;     // y->right->parent = x
    y[2] = x[2];                           // y->parent = x->parent
    DWORD *p = (DWORD *)x[2];
    if ((DWORD)x == p[0])
        p[0] = (DWORD)y;
    else
        p[1] = (DWORD)y;
    y[1] = (DWORD)x;                       // y->right = x
    x[2] = (DWORD)y;                       // x->parent = y
}

//  MapRebalanceAfterDelete  (sub_1_150C230, 0x150C240 - 0x150C45D) -- the
//  541-byte CMap red-black deletion rebalance (thiscall + retn 4).  `node` is
//  the subtree that spliced in for the unlinking victim (see MapNodeUnlink);
//  while it is black (word 3 == 0) and is not the root, clear the double-black
//  with the standard sibling recolour + rotation cases: a red sibling is
//  recoloured and rotated first, then either a near-nephew-red double rotation
//  (which resets the walk to the root and finishes) or the both-black case
//  (recolour the sibling red and climb to the parent).  The tree root is
//  captured once at entry (mapbase->root->left) and never refreshed -- the
//  far cases reset the walk to that captured root and the loop then breaks,
//  and the final node is recoloured black.  [NOT byte-identical] -- the body
//  mixes rel8/rel32 jumps (0F 8x + E9), so this is a literal C++ port (the
//  same approach as the sibling MapInsertRebalance); the rotations are the
//  MapTreeRotate* helpers above.
static void *MapRebalanceAfterDelete(void *mapbase, void *node)
{
    DWORD *mb = (DWORD *)mapbase;
    DWORD nil = mb[1];
    DWORD *result = (DWORD *)mb[0];         // result = *this (root sentinel)
    DWORD *root = (DWORD *)result[0];       // v22 = **this -- captured once
    DWORD *v3 = (DWORD *)node;

    while (v3[3] == 0)                      // while the node is black
    {
        if (root == v3)                     // reached the root
            break;
        DWORD *parent = (DWORD *)v3[2];
        if (v3 == (DWORD *)parent[0])       // ---- node is a left child ----
        {
            DWORD *sib = (DWORD *)parent[1];         // the sibling
            result = sib;
            if (sib[3] != 0)                // sibling red: recolour + rotate
            {
                sib[3] = 0;
                parent[3] = 1;
                MapTreeRotateLeft(parent, nil);
                parent = (DWORD *)v3[2];
                sib = (DWORD *)parent[1];
                result = sib;
            }
            if (((DWORD *)sib[1])[3] != 0 || ((DWORD *)sib[0])[3] != 0)
            {
                if (((DWORD *)sib[1])[3] == 0)   // near-nephew (sib->left) red
                {
                    ((DWORD *)sib[0])[3] = 0;
                    sib[3] = 1;
                    MapTreeRotateRight(sib, nil);   // lift sib->left up
                    parent = (DWORD *)v3[2];
                    sib = (DWORD *)parent[1];
                    result = sib;
                }
                result = sib;
                sib[3] = parent[3];
                parent[3] = 0;
                ((DWORD *)sib[1])[3] = 0;
                MapTreeRotateLeft(parent, nil);
                v3 = root;                  // reset to the captured root
                continue;
            }
            sib[3] = 1;                     // near case: climb to the parent
            v3 = parent;
        }
        else                                // ---- node is a right child ----
        {
            DWORD *sib = (DWORD *)parent[0];
            result = sib;
            if (sib[3] != 0)
            {
                sib[3] = 0;
                parent[3] = 1;
                MapTreeRotateRight(parent, nil);
                parent = (DWORD *)v3[2];
                sib = (DWORD *)parent[0];
                result = sib;
            }
            if (((DWORD *)sib[1])[3] != 0 || ((DWORD *)sib[0])[3] != 0)
            {
                if (((DWORD *)sib[0])[3] == 0)   // near-nephew (sib->right) red
                {
                    ((DWORD *)sib[1])[3] = 0;
                    sib[3] = 1;
                    MapTreeRotateLeft(sib, nil);    // lift sib->right up
                    parent = (DWORD *)v3[2];
                    sib = (DWORD *)parent[0];
                    result = sib;
                }
                result = sib;
                sib[3] = parent[3];
                parent[3] = 0;
                ((DWORD *)sib[0])[3] = 0;
                MapTreeRotateRight(parent, nil);
                v3 = root;                  // reset to the captured root
                continue;
            }
            sib[3] = 1;
            v3 = parent;
        }
    }
    v3[3] = 0;
    return result;
}

//  MapNodeUnlink  (sub_1_150C450, 0x150C460 - 0x150C539) -- splice a node out
//  of the tree (thiscall + retn 4): replace it by its successor when needed,
//  fix the parent links, and when the unlinking node was black rebalance from
//  the replacement.  When a different node splices in, the victim's links and
//  colour transfer to it.
static void *MapNodeUnlink(void *mapbase, void *victimArg)
{
    DWORD *mb = (DWORD *)mapbase;
    DWORD nil = mb[1];
    DWORD *v = (DWORD *)victimArg;
    DWORD *repl = ((v[0] == nil || v[1] == nil) ? v : (DWORD *)MapNodeSuccessor(mapbase, v));
    DWORD *splice = (DWORD *)repl[0];
    if ((DWORD)splice == nil)
        splice = (DWORD *)repl[1];
    DWORD *parent = (DWORD *)repl[2];
    splice[2] = (DWORD)parent;
    if ((DWORD *)mb[0] == parent)
        ((DWORD *)mb[0])[0] = (DWORD)splice;
    else if (repl == (DWORD *)parent[0])
        parent[0] = (DWORD)splice;
    else
        parent[1] = (DWORD)splice;
    void *result;
    if (repl == v)
    {
        if (repl[3] == 0)
            result = MapRebalanceAfterDelete(mapbase, splice);
        repl[0] = 0; repl[1] = 0; repl[2] = 0; repl[4] = 0;
    }
    else
    {
        repl[0] = v[0]; repl[1] = v[1]; repl[2] = v[2];
        ((DWORD *)v[1])[2] = (DWORD)repl;
        ((DWORD *)v[0])[2] = (DWORD)repl;
        DWORD *vp = (DWORD *)v[2];
        if (v == (DWORD *)vp[0])
            vp[0] = (DWORD)repl;
        else
            vp[1] = (DWORD)repl;
        if (repl[3] != 0)
        {
            result = (void *)v[3];
            repl[3] = v[3];
        }
        else
        {
            repl[3] = v[3];
            result = MapRebalanceAfterDelete(mapbase, splice);
        }
        v[0] = 0; v[1] = 0; v[2] = 0; v[4] = 0;
    }
    return result;
}

//  MapNodeUnlinkPair  (sub_1_150C530, 0x150C540 - 0x150C55F) -- the entry-level
//  unlink (thiscall + retn 8): the comparator's vt[4] yields the key offset;
//  the map node sits at object+keyOff.
static void *MapNodeUnlinkPair(void *mapbase, void *comparator, void *object)
{
    int keyOff = ((int (WINAPI *)(void *))F3_VT(comparator)[4])(comparator);
    return MapNodeUnlink(mapbase, (char *)object + keyOff);
}

//  MapSuccessorEntry  (sub_1_150C1D0, 0x150C1E0 - 0x150C201) -- the entry-level
//  in-order successor (thiscall + retn 8): the comparator's vt[4] yields the key
//  offset (the map node sits at object+keyOff, mirroring MapNodeUnlinkPair);
//  advance to the node's in-order successor via MapNodeSuccessor and return the
//  successor node's owning entry (node word 4) -- the nil sentinel's word 4 when
//  the entry was last.  [NOT byte-identical] -- placement-dependent (the
//  relative E8 call to MapNodeSuccessor).  Exported for the audio module's
//  block-list teardown walk (see gamemain_internal.h).
extern void *MapSuccessorEntry(void *mapbase, void *comparator, void *entry)
{
    int keyOff = ((int (WINAPI *)(void *))F3_VT(comparator)[4])(comparator);
    void *succ = MapNodeSuccessor(mapbase, (char *)entry + keyOff);
    return (void *)((DWORD *)succ)[4];
}

//  MapBufferFree  (sub_1_150C6E0, 0x150C6F0 - 0x150C713) -- free both map
//  sentinel nodes (thiscall).
static void *MapBufferFree(void *mapbase)
{
    DWORD *mb = (DWORD *)mapbase;
    void *a = (void *)mb[1];
    if (a != 0)
        LHFree(a);
    void *b = (void *)mb[0];
    if (b != 0)
        LHFree(b);
    return b;
}

//  MapInsertRebalance  (sub_1_150C050, 0x150C060 - 0x150C1DF) -- the insert
//  rebalance (thiscall): link the node in (MapInsertNode), colour it red (1),
//  then while the parent is black-coloured (word 3 != 0) fix the imbalance
//  with the standard single + double rotations, and recolour the root
//  sentinel black.  Ported literally from the Hex-Rays body.
static void *MapInsertRebalance(void *mapbase, void *comparator, void *entry)
{
    DWORD *mb = (DWORD *)mapbase;
    int keyOff = ((int (WINAPI *)(void *))F3_VT(comparator)[4])(comparator);
    DWORD *v5 = (DWORD *)((char *)entry + keyOff);
    v5[4] = (DWORD)entry;
    MapInsertNode(mapbase, comparator, v5);
    v5[3] = 1;
    DWORD *i;
    for (i = (DWORD *)v5[2]; i[3] != 0; i = (DWORD *)v5[2])
    {
        DWORD *v7 = (DWORD *)i[2];
        DWORD *v8;
        if (i == (DWORD *)v7[0])
        {
            v8 = (DWORD *)v7[1];
            if (v8[3] == 0)
            {
                if (v5 == (DWORD *)i[1])
                {
                    //  rotate left around i
                    v5 = i;
                    DWORD *r = (DWORD *)i[1];
                    v5[1] = r[0];
                    if (r[0] != mb[1])
                        ((DWORD *)r[0])[2] = (DWORD)v5;
                    r[2] = v5[2];
                    DWORD *pr = (DWORD *)v5[2];
                    if (v5 == (DWORD *)pr[0])
                        pr[0] = (DWORD)r;
                    else
                        pr[1] = (DWORD)r;
                    r[0] = (DWORD)v5;
                    v5[2] = (DWORD)r;
                }
                DWORD *pp = (DWORD *)v5[2];
                DWORD *gp = (DWORD *)pp[2];
                pp[3] = 0;
                gp[3] = 1;
                DWORD *v12 = (DWORD *)gp[0];
                gp[0] = v12[1];
                if (v12[1] != mb[1])
                    ((DWORD *)v12[1])[2] = (DWORD)gp;
                v12[2] = gp[2];
                DWORD *v14 = (DWORD *)gp[2];
                if (gp == (DWORD *)v14[0])
                    v14[0] = (DWORD)v12;
                else
                    v14[1] = (DWORD)v12;
                v12[1] = (DWORD)gp;
                gp[2] = (DWORD)v12;
                continue;
            }
        }
        else
        {
            v8 = (DWORD *)v7[0];
            if (v8[3] == 0)
            {
                if (v5 == (DWORD *)i[0])
                {
                    //  rotate right around i
                    v5 = i;
                    DWORD *r = (DWORD *)i[0];
                    v5[0] = r[1];
                    if (r[1] != mb[1])
                        ((DWORD *)r[1])[2] = (DWORD)v5;
                    r[2] = v5[2];
                    DWORD *pr = (DWORD *)v5[2];
                    if (v5 == (DWORD *)pr[0])
                        pr[0] = (DWORD)r;
                    else
                        pr[1] = (DWORD)r;
                    r[1] = (DWORD)v5;
                    v5[2] = (DWORD)r;
                }
                DWORD *pp = (DWORD *)v5[2];
                DWORD *gp = (DWORD *)pp[2];
                pp[3] = 0;
                gp[3] = 1;
                DWORD *v12 = (DWORD *)gp[1];
                gp[1] = v12[0];
                if (v12[0] != mb[1])
                    ((DWORD *)v12[0])[2] = (DWORD)gp;
                v12[2] = gp[2];
                DWORD *v18 = (DWORD *)gp[2];
                if (gp == (DWORD *)v18[0])
                    v18[0] = (DWORD)v12;
                else
                    v18[1] = (DWORD)v12;
                v12[0] = (DWORD)gp;
                gp[2] = (DWORD)v12;
                continue;
            }
        }
        //  the uncle was coloured: recolour up and re-descend
        DWORD *pp = (DWORD *)v5[2];
        pp[3] = 0;
        v8[3] = 0;
        ((DWORD *)pp[2])[3] = 1;
        v5 = (DWORD *)pp[2];
    }
    DWORD *result = (DWORD *)mb[0];
    result[3] = 0;
    return result;
}

//  CMapTestInsert / CMapTestUnlinkPair -- extern test drivers for the
//  intrusive CMap family.  They expose the file-static MapInsertRebalance /
//  MapNodeUnlinkPair so test_engine.cpp's CMapProbe can build a multi-node
//  tree, delete nodes and walk it, exercising the deletion rebalance
//  (MapRebalanceAfterDelete, 0x150C240) on trees deeper than a single entry.
//  See gamemain_internal.h.
extern void *CMapTestInsert(void *mapbase, void *comparator, void *entry)
{
    return MapInsertRebalance(mapbase, comparator, entry);
}

extern void *CMapTestUnlinkPair(void *mapbase, void *comparator, void *object)
{
    return MapNodeUnlinkPair(mapbase, comparator, object);
}

// ---- the version / token helpers ----

//  VersionPrefixParse  (sub_1_146F7C0, 0x146F7D0 - 0x146F819) -- thiscall +
//  retn 4 over the destination block: copy up to 12 chars of the slot string,
//  then sscanf_s ("%u %1s") the tail into block+12 (the original passes the
//  parameter's own stack slot as the %1s target; VS2008's sscanf_s reads a
//  stale size word there, harmless under the width-1 constraint).
static char VersionPrefixParse(void *block, F3SharedBuffer **slot)
{
    const char *s = GetSlotString(slot);
    char *o = (char *)block;
    unsigned int i = 0;
    while (*s != 0)
    {
        o[i++] = *s++;
        if (i >= 12)
        {
            if (*s == 0)
                return 0;
            F3SharedBuffer **scratch = slot;
            return (sscanf_s(s, "%u %1s", (int *)(o + 12), (char *)&scratch) == 1) ? 1 : 0;
        }
    }
    return 0;
}

//  WordQuadLoadSwap / WordQuadStoreSwap  (sub_1_146F640 / sub_1_146F6F0,
//  0x146F650 / 0x146F700) -- the 4-word big-endian pair helpers: LoadSwap
//  copies the block's four words out through the four destination pointers
//  (byte-swapping words 0-2), StoreSwap stores four words into the block
//  byte-swapping words 0-2.
static void WordQuadLoadSwap(const DWORD *src, DWORD *d0, DWORD *d1, DWORD *d2, DWORD *d3)
{
    *d0 = src[0]; *d1 = src[1]; *d2 = src[2]; *d3 = src[3];
    *d0 = ((*d0 << 24) | ((*d0 & 0xFF00) << 8) | ((*d0 >> 8) & 0xFF00) | ((*d0 >> 24) & 0xFF));
    *d1 = ((*d1 << 24) | ((*d1 & 0xFF00) << 8) | ((*d1 >> 8) & 0xFF00) | ((*d1 >> 24) & 0xFF));
    *d2 = ((*d2 << 24) | ((*d2 & 0xFF00) << 8) | ((*d2 >> 8) & 0xFF00) | ((*d2 >> 24) & 0xFF));
}

static void WordQuadStoreSwap(DWORD *block, DWORD w0, DWORD w1, DWORD w2, DWORD w3)
{
    block[0] = w0; block[1] = w1; block[2] = w2; block[3] = w3;
    block[0] = ((block[0] << 24) | ((block[0] & 0xFF00) << 8) | ((block[0] >> 8) & 0xFF00) | ((block[0] >> 24) & 0xFF));
    block[1] = ((block[1] << 24) | ((block[1] & 0xFF00) << 8) | ((block[1] >> 8) & 0xFF00) | ((block[1] >> 24) & 0xFF));
    block[2] = ((block[2] << 24) | ((block[2] & 0xFF00) << 8) | ((block[2] >> 8) & 0xFF00) | ((block[2] >> 24) & 0xFF));
}

//  TokenBlockEquals16  (sub_1_146F5E0, 0x146F5F0 - 0x146F61F) -- thiscall +
//  retn 4: compare exactly four words (16 bytes) of the block against the
//  argument, returning the setz result.
static char TokenBlockEquals16(const DWORD *block, const DWORD *other)
{
    return (block[0] == other[0] && block[1] == other[1]
         && block[2] == other[2] && block[3] == other[3]) ? 1 : 0;
}

// ---- LHCompression::CZlibCompressor (0x18A4xxx / 0x189xxxx) ----

//  ZlibAllocCb / ZlibFreeCb  (sub_1_18A4F00 / sub_1_18A4EE0, 0x18A4F10 /
//  0x18A4EF0) -- the CZlibCompressor's allocator callbacks: LHAlloc(count *
//  size) and the heap-table free (dword_2075B24+0x10, i.e. LHFree).
void *ZlibAllocCb(void *ctx, unsigned int count, unsigned int size)   // non-static: shared with the BankFileSystemClone leaf family (gamemain_filesys.cpp)
{
    (void)ctx;
    return LHAlloc(count * size);
}

void ZlibFreeCb(void *ctx, void *ptr)   // non-static: shared with the BankFileSystemClone leaf family (gamemain_filesys.cpp)
{
    (void)ctx;
    LHFree(ptr);
}

//  ZlibAllocDefault / ZlibFreeDefault  (sub_1_189B860 / sub_1_189B850,
//  0x189B870 / 0x189B860) -- the plain-CRT default allocator pair installed
//  into a zlib stream that has no callbacks of its own.
static void *ZlibAllocDefault(void *ctx, unsigned int count, unsigned int size)
{
    (void)ctx;
    return malloc(count * size);
}

static void ZlibFreeDefault(void *ctx, void *ptr)
{
    (void)ctx;
    free(ptr);
}

//  ZlibStreamStateInit  (sub_1_189D970, 0x189D980 - 0x189D9D9) -- initialise
//  the freshly allocated zlib block's deflate state (fastcall; the first
//  argument is unused): clear the block words, set the 0x8000 window and
//  point the three state pointers at the embedded v2+332 workspace.
static int ZlibStreamStateInit(void *zblock, void *stream)
{
    (void)zblock;
    DWORD *st = (DWORD *)stream;
    DWORD *v2 = (DWORD *)st[7];
    if (v2 == 0)
        return -2;
    v2[7] = 0;
    st[5] = 0;
    st[2] = 0;
    st[6] = 0;
    st[12] = 1;
    *v2 = 0; v2[1] = 0; v2[3] = 0; v2[8] = 0; v2[10] = 0;
    v2[11] = 0; v2[12] = 0; v2[14] = 0; v2[15] = 0;
    v2[5] = 0x8000;
    v2[27] = (DWORD)(v2 + 332);
    v2[20] = (DWORD)(v2 + 332);
    v2[19] = (DWORD)(v2 + 332);
    return 0;
}

//  ZlibStreamInit  (sub_1_189EEE0, 0x189EEF0 - 0x189EF9D) -- the zlib stream
//  init (usercall: the version string in EAX, its length in ECX, the stream
//  block in ESI, the block size on the stack): validate ("1.x" + size 56),
//  install the default allocator pair, allocate the 9520-byte zlib block and
//  tail-jump ZlibStreamStateInit.
static int ZlibStreamInit(const char *ver, int verLen, void *stream, int streamSize)
{
    if (ver == 0 || *ver != '1' || streamSize != 56)
        return -6;
    if (stream != 0)
    {
        DWORD *st = (DWORD *)stream;
        st[6] = 0;
        if (st[8] == 0)
        {
            st[8] = (DWORD)ZlibAllocDefault;
            st[10] = 0;
        }
        if (st[9] == 0)
            st[9] = (DWORD)ZlibFreeDefault;
        void *z = ((void *(__cdecl *)(void *, int, int))st[8])((void *)st[10], 1, 9520);
        if (z == 0)
            return -4;
        st[7] = (DWORD)z;
        ((DWORD *)z)[2] = (verLen >> 4) + 1;
        if (verLen < 48)
            verLen &= 0xF;
        if ((unsigned int)(verLen - 8) <= 7u)
        {
            ((DWORD *)z)[9] = verLen;
            ((DWORD *)z)[13] = 0;
            return ZlibStreamStateInit(z, stream);
        }
        ((void (__cdecl *)(void *, void *))st[9])((void *)st[10], z);
        st[7] = 0;
    }
    return -2;
}

//  ZlibFlushDeflate  (sub_1_189F2B0, 0x189F2C0 - 0x189F388) -- flush + free
//  the deflate stream (usercall: the compressor's +8 sub-block in ESI):
//  validate the zlib block's magic word, free its four buffers and the block
//  itself through the heap free callback, and clear the block pointer.
static unsigned int ZlibFlushDeflate(void *sub)
{
    char *sb = (char *)sub;
    if (sub == 0)
        return (unsigned int)-2;
    DWORD *z = *(DWORD **)(sb + 28);
    if (z == 0)
        return (unsigned int)-2;
    int magic = z[1];
    if (magic != 42 && magic != 69 && magic != 73 && magic != 91
        && magic != 103 && magic != 113 && magic != 666)
        return (unsigned int)-2;
    void (*freeCb)(void *, int) = (void (*)(void *, int))(*(DWORD *)(sb + 36));
    void *ctx = *(void **)(sb + 40);
    if (z[2] != 0)
        freeCb(ctx, (int)z[2]);
    if (z[17] != 0)
        freeCb(ctx, (int)z[17]);
    if (z[16] != 0)
        freeCb(ctx, (int)z[16]);
    if (z[14] != 0)
        freeCb(ctx, (int)z[14]);
    freeCb(ctx, (int)z);
    *(DWORD *)(sb + 28) = 0;
    return (magic != 113) ? 0u : 0xFFFFFFFDu;
}

//  ZlibFlushInflate  (sub_1_189D7C0, 0x189D7D0 - 0x189D811) -- the inflate
//  counterpart (usercall: the +8 sub-block in ESI): free the zlib block's one
//  buffer and the block itself, then clear the block pointer.
static int ZlibFlushInflate(void *sub)
{
    char *sb = (char *)sub;
    if (sub == 0)
        return -2;
    DWORD *z = *(DWORD **)(sb + 28);
    if (z == 0)
        return -2;
    void (*freeCb)(void *, int) = (void (*)(void *, int))(*(DWORD *)(sb + 36));
    if (freeCb == 0)
        return -2;
    void *ctx = *(void **)(sb + 40);
    if (z[13] != 0)
        freeCb(ctx, (int)z[13]);
    freeCb(ctx, (int)z);
    *(DWORD *)(sb + 28) = 0;
    return 0;
}

//  ZlibCompressorInit  (sub_1_18A4F20, 0x18A4F30 - 0x18A4F4F) -- install the
//  CZlibCompressor vftable (0x1BF7A40), clear the state word and install the
//  allocator callbacks (thiscall).  Non-static: shared with the sub_720310
//  bank-text materialize (BankRecordMaterialize, engine/gamemain_gui.cpp) via
//  engine/gamemain_internal.h.
void *ZlibCompressorInit(void *comp)
{
    DWORD *c = (DWORD *)comp;
    c[0] = 0x01BF7A40;    // &LHCompression::CZlibCompressor::`vftable'
    c[1] = 0;
    c[10] = (DWORD)ZlibAllocCb;
    c[11] = (DWORD)ZlibFreeCb;
    c[12] = 0;
    return comp;
}

//  ZlibCompressorReset  (sub_1_18A4CC0, 0x18A4CD0 - 0x18A4CF7) -- reinstall
//  the vftable and flush the stream according to the state word (state 1 ->
//  deflate flush, state 2 -> inflate flush, otherwise the state itself).
//  Non-static: shared with BankRecordMaterialize (engine/gamemain_gui.cpp).
int ZlibCompressorReset(void *comp)
{
    DWORD *c = (DWORD *)comp;
    int state = c[1];
    c[0] = 0x01BF7A40;
    if (state - 1 == 0)
        return (int)ZlibFlushDeflate((char *)comp + 8);
    if (state - 2 == 0)
        return ZlibFlushInflate((char *)comp + 8);
    return state - 2;
}

// ---- the zlib inflate core + its helper family (0x189Bxxx / 0x1898xxx) ----

// The CRC-32 slice-by-4 table quad (the original 0x1BCF558 -- four contiguous
// 256-entry tables, the sub_1_189B110 crc32 lookup block; the IDA item names
// dword_3_1BCF528 / 3_1BCF928 / 3_1BCFD28 / 3_1BD0128 sit 0x30 below their
// byte-verified addresses).
static const DWORD g_ZlibCrc32Tables[1024] =
{
    0x00000000, 0x77073096, 0xEE0E612C, 0x990951BA, 0x076DC419, 0x706AF48F,
    0xE963A535, 0x9E6495A3, 0x0EDB8832, 0x79DCB8A4, 0xE0D5E91E, 0x97D2D988,
    0x09B64C2B, 0x7EB17CBD, 0xE7B82D07, 0x90BF1D91, 0x1DB71064, 0x6AB020F2,
    0xF3B97148, 0x84BE41DE, 0x1ADAD47D, 0x6DDDE4EB, 0xF4D4B551, 0x83D385C7,
    0x136C9856, 0x646BA8C0, 0xFD62F97A, 0x8A65C9EC, 0x14015C4F, 0x63066CD9,
    0xFA0F3D63, 0x8D080DF5, 0x3B6E20C8, 0x4C69105E, 0xD56041E4, 0xA2677172,
    0x3C03E4D1, 0x4B04D447, 0xD20D85FD, 0xA50AB56B, 0x35B5A8FA, 0x42B2986C,
    0xDBBBC9D6, 0xACBCF940, 0x32D86CE3, 0x45DF5C75, 0xDCD60DCF, 0xABD13D59,
    0x26D930AC, 0x51DE003A, 0xC8D75180, 0xBFD06116, 0x21B4F4B5, 0x56B3C423,
    0xCFBA9599, 0xB8BDA50F, 0x2802B89E, 0x5F058808, 0xC60CD9B2, 0xB10BE924,
    0x2F6F7C87, 0x58684C11, 0xC1611DAB, 0xB6662D3D, 0x76DC4190, 0x01DB7106,
    0x98D220BC, 0xEFD5102A, 0x71B18589, 0x06B6B51F, 0x9FBFE4A5, 0xE8B8D433,
    0x7807C9A2, 0x0F00F934, 0x9609A88E, 0xE10E9818, 0x7F6A0DBB, 0x086D3D2D,
    0x91646C97, 0xE6635C01, 0x6B6B51F4, 0x1C6C6162, 0x856530D8, 0xF262004E,
    0x6C0695ED, 0x1B01A57B, 0x8208F4C1, 0xF50FC457, 0x65B0D9C6, 0x12B7E950,
    0x8BBEB8EA, 0xFCB9887C, 0x62DD1DDF, 0x15DA2D49, 0x8CD37CF3, 0xFBD44C65,
    0x4DB26158, 0x3AB551CE, 0xA3BC0074, 0xD4BB30E2, 0x4ADFA541, 0x3DD895D7,
    0xA4D1C46D, 0xD3D6F4FB, 0x4369E96A, 0x346ED9FC, 0xAD678846, 0xDA60B8D0,
    0x44042D73, 0x33031DE5, 0xAA0A4C5F, 0xDD0D7CC9, 0x5005713C, 0x270241AA,
    0xBE0B1010, 0xC90C2086, 0x5768B525, 0x206F85B3, 0xB966D409, 0xCE61E49F,
    0x5EDEF90E, 0x29D9C998, 0xB0D09822, 0xC7D7A8B4, 0x59B33D17, 0x2EB40D81,
    0xB7BD5C3B, 0xC0BA6CAD, 0xEDB88320, 0x9ABFB3B6, 0x03B6E20C, 0x74B1D29A,
    0xEAD54739, 0x9DD277AF, 0x04DB2615, 0x73DC1683, 0xE3630B12, 0x94643B84,
    0x0D6D6A3E, 0x7A6A5AA8, 0xE40ECF0B, 0x9309FF9D, 0x0A00AE27, 0x7D079EB1,
    0xF00F9344, 0x8708A3D2, 0x1E01F268, 0x6906C2FE, 0xF762575D, 0x806567CB,
    0x196C3671, 0x6E6B06E7, 0xFED41B76, 0x89D32BE0, 0x10DA7A5A, 0x67DD4ACC,
    0xF9B9DF6F, 0x8EBEEFF9, 0x17B7BE43, 0x60B08ED5, 0xD6D6A3E8, 0xA1D1937E,
    0x38D8C2C4, 0x4FDFF252, 0xD1BB67F1, 0xA6BC5767, 0x3FB506DD, 0x48B2364B,
    0xD80D2BDA, 0xAF0A1B4C, 0x36034AF6, 0x41047A60, 0xDF60EFC3, 0xA867DF55,
    0x316E8EEF, 0x4669BE79, 0xCB61B38C, 0xBC66831A, 0x256FD2A0, 0x5268E236,
    0xCC0C7795, 0xBB0B4703, 0x220216B9, 0x5505262F, 0xC5BA3BBE, 0xB2BD0B28,
    0x2BB45A92, 0x5CB36A04, 0xC2D7FFA7, 0xB5D0CF31, 0x2CD99E8B, 0x5BDEAE1D,
    0x9B64C2B0, 0xEC63F226, 0x756AA39C, 0x026D930A, 0x9C0906A9, 0xEB0E363F,
    0x72076785, 0x05005713, 0x95BF4A82, 0xE2B87A14, 0x7BB12BAE, 0x0CB61B38,
    0x92D28E9B, 0xE5D5BE0D, 0x7CDCEFB7, 0x0BDBDF21, 0x86D3D2D4, 0xF1D4E242,
    0x68DDB3F8, 0x1FDA836E, 0x81BE16CD, 0xF6B9265B, 0x6FB077E1, 0x18B74777,
    0x88085AE6, 0xFF0F6A70, 0x66063BCA, 0x11010B5C, 0x8F659EFF, 0xF862AE69,
    0x616BFFD3, 0x166CCF45, 0xA00AE278, 0xD70DD2EE, 0x4E048354, 0x3903B3C2,
    0xA7672661, 0xD06016F7, 0x4969474D, 0x3E6E77DB, 0xAED16A4A, 0xD9D65ADC,
    0x40DF0B66, 0x37D83BF0, 0xA9BCAE53, 0xDEBB9EC5, 0x47B2CF7F, 0x30B5FFE9,
    0xBDBDF21C, 0xCABAC28A, 0x53B39330, 0x24B4A3A6, 0xBAD03605, 0xCDD70693,
    0x54DE5729, 0x23D967BF, 0xB3667A2E, 0xC4614AB8, 0x5D681B02, 0x2A6F2B94,
    0xB40BBE37, 0xC30C8EA1, 0x5A05DF1B, 0x2D02EF8D, 0x00000000, 0x191B3141,
    0x32366282, 0x2B2D53C3, 0x646CC504, 0x7D77F445, 0x565AA786, 0x4F4196C7,
    0xC8D98A08, 0xD1C2BB49, 0xFAEFE88A, 0xE3F4D9CB, 0xACB54F0C, 0xB5AE7E4D,
    0x9E832D8E, 0x87981CCF, 0x4AC21251, 0x53D92310, 0x78F470D3, 0x61EF4192,
    0x2EAED755, 0x37B5E614, 0x1C98B5D7, 0x05838496, 0x821B9859, 0x9B00A918,
    0xB02DFADB, 0xA936CB9A, 0xE6775D5D, 0xFF6C6C1C, 0xD4413FDF, 0xCD5A0E9E,
    0x958424A2, 0x8C9F15E3, 0xA7B24620, 0xBEA97761, 0xF1E8E1A6, 0xE8F3D0E7,
    0xC3DE8324, 0xDAC5B265, 0x5D5DAEAA, 0x44469FEB, 0x6F6BCC28, 0x7670FD69,
    0x39316BAE, 0x202A5AEF, 0x0B07092C, 0x121C386D, 0xDF4636F3, 0xC65D07B2,
    0xED705471, 0xF46B6530, 0xBB2AF3F7, 0xA231C2B6, 0x891C9175, 0x9007A034,
    0x179FBCFB, 0x0E848DBA, 0x25A9DE79, 0x3CB2EF38, 0x73F379FF, 0x6AE848BE,
    0x41C51B7D, 0x58DE2A3C, 0xF0794F05, 0xE9627E44, 0xC24F2D87, 0xDB541CC6,
    0x94158A01, 0x8D0EBB40, 0xA623E883, 0xBF38D9C2, 0x38A0C50D, 0x21BBF44C,
    0x0A96A78F, 0x138D96CE, 0x5CCC0009, 0x45D73148, 0x6EFA628B, 0x77E153CA,
    0xBABB5D54, 0xA3A06C15, 0x888D3FD6, 0x91960E97, 0xDED79850, 0xC7CCA911,
    0xECE1FAD2, 0xF5FACB93, 0x7262D75C, 0x6B79E61D, 0x4054B5DE, 0x594F849F,
    0x160E1258, 0x0F152319, 0x243870DA, 0x3D23419B, 0x65FD6BA7, 0x7CE65AE6,
    0x57CB0925, 0x4ED03864, 0x0191AEA3, 0x188A9FE2, 0x33A7CC21, 0x2ABCFD60,
    0xAD24E1AF, 0xB43FD0EE, 0x9F12832D, 0x8609B26C, 0xC94824AB, 0xD05315EA,
    0xFB7E4629, 0xE2657768, 0x2F3F79F6, 0x362448B7, 0x1D091B74, 0x04122A35,
    0x4B53BCF2, 0x52488DB3, 0x7965DE70, 0x607EEF31, 0xE7E6F3FE, 0xFEFDC2BF,
    0xD5D0917C, 0xCCCBA03D, 0x838A36FA, 0x9A9107BB, 0xB1BC5478, 0xA8A76539,
    0x3B83984B, 0x2298A90A, 0x09B5FAC9, 0x10AECB88, 0x5FEF5D4F, 0x46F46C0E,
    0x6DD93FCD, 0x74C20E8C, 0xF35A1243, 0xEA412302, 0xC16C70C1, 0xD8774180,
    0x9736D747, 0x8E2DE606, 0xA500B5C5, 0xBC1B8484, 0x71418A1A, 0x685ABB5B,
    0x4377E898, 0x5A6CD9D9, 0x152D4F1E, 0x0C367E5F, 0x271B2D9C, 0x3E001CDD,
    0xB9980012, 0xA0833153, 0x8BAE6290, 0x92B553D1, 0xDDF4C516, 0xC4EFF457,
    0xEFC2A794, 0xF6D996D5, 0xAE07BCE9, 0xB71C8DA8, 0x9C31DE6B, 0x852AEF2A,
    0xCA6B79ED, 0xD37048AC, 0xF85D1B6F, 0xE1462A2E, 0x66DE36E1, 0x7FC507A0,
    0x54E85463, 0x4DF36522, 0x02B2F3E5, 0x1BA9C2A4, 0x30849167, 0x299FA026,
    0xE4C5AEB8, 0xFDDE9FF9, 0xD6F3CC3A, 0xCFE8FD7B, 0x80A96BBC, 0x99B25AFD,
    0xB29F093E, 0xAB84387F, 0x2C1C24B0, 0x350715F1, 0x1E2A4632, 0x07317773,
    0x4870E1B4, 0x516BD0F5, 0x7A468336, 0x635DB277, 0xCBFAD74E, 0xD2E1E60F,
    0xF9CCB5CC, 0xE0D7848D, 0xAF96124A, 0xB68D230B, 0x9DA070C8, 0x84BB4189,
    0x03235D46, 0x1A386C07, 0x31153FC4, 0x280E0E85, 0x674F9842, 0x7E54A903,
    0x5579FAC0, 0x4C62CB81, 0x8138C51F, 0x9823F45E, 0xB30EA79D, 0xAA1596DC,
    0xE554001B, 0xFC4F315A, 0xD7626299, 0xCE7953D8, 0x49E14F17, 0x50FA7E56,
    0x7BD72D95, 0x62CC1CD4, 0x2D8D8A13, 0x3496BB52, 0x1FBBE891, 0x06A0D9D0,
    0x5E7EF3EC, 0x4765C2AD, 0x6C48916E, 0x7553A02F, 0x3A1236E8, 0x230907A9,
    0x0824546A, 0x113F652B, 0x96A779E4, 0x8FBC48A5, 0xA4911B66, 0xBD8A2A27,
    0xF2CBBCE0, 0xEBD08DA1, 0xC0FDDE62, 0xD9E6EF23, 0x14BCE1BD, 0x0DA7D0FC,
    0x268A833F, 0x3F91B27E, 0x70D024B9, 0x69CB15F8, 0x42E6463B, 0x5BFD777A,
    0xDC656BB5, 0xC57E5AF4, 0xEE530937, 0xF7483876, 0xB809AEB1, 0xA1129FF0,
    0x8A3FCC33, 0x9324FD72, 0x00000000, 0x01C26A37, 0x0384D46E, 0x0246BE59,
    0x0709A8DC, 0x06CBC2EB, 0x048D7CB2, 0x054F1685, 0x0E1351B8, 0x0FD13B8F,
    0x0D9785D6, 0x0C55EFE1, 0x091AF964, 0x08D89353, 0x0A9E2D0A, 0x0B5C473D,
    0x1C26A370, 0x1DE4C947, 0x1FA2771E, 0x1E601D29, 0x1B2F0BAC, 0x1AED619B,
    0x18ABDFC2, 0x1969B5F5, 0x1235F2C8, 0x13F798FF, 0x11B126A6, 0x10734C91,
    0x153C5A14, 0x14FE3023, 0x16B88E7A, 0x177AE44D, 0x384D46E0, 0x398F2CD7,
    0x3BC9928E, 0x3A0BF8B9, 0x3F44EE3C, 0x3E86840B, 0x3CC03A52, 0x3D025065,
    0x365E1758, 0x379C7D6F, 0x35DAC336, 0x3418A901, 0x3157BF84, 0x3095D5B3,
    0x32D36BEA, 0x331101DD, 0x246BE590, 0x25A98FA7, 0x27EF31FE, 0x262D5BC9,
    0x23624D4C, 0x22A0277B, 0x20E69922, 0x2124F315, 0x2A78B428, 0x2BBADE1F,
    0x29FC6046, 0x283E0A71, 0x2D711CF4, 0x2CB376C3, 0x2EF5C89A, 0x2F37A2AD,
    0x709A8DC0, 0x7158E7F7, 0x731E59AE, 0x72DC3399, 0x7793251C, 0x76514F2B,
    0x7417F172, 0x75D59B45, 0x7E89DC78, 0x7F4BB64F, 0x7D0D0816, 0x7CCF6221,
    0x798074A4, 0x78421E93, 0x7A04A0CA, 0x7BC6CAFD, 0x6CBC2EB0, 0x6D7E4487,
    0x6F38FADE, 0x6EFA90E9, 0x6BB5866C, 0x6A77EC5B, 0x68315202, 0x69F33835,
    0x62AF7F08, 0x636D153F, 0x612BAB66, 0x60E9C151, 0x65A6D7D4, 0x6464BDE3,
    0x662203BA, 0x67E0698D, 0x48D7CB20, 0x4915A117, 0x4B531F4E, 0x4A917579,
    0x4FDE63FC, 0x4E1C09CB, 0x4C5AB792, 0x4D98DDA5, 0x46C49A98, 0x4706F0AF,
    0x45404EF6, 0x448224C1, 0x41CD3244, 0x400F5873, 0x4249E62A, 0x438B8C1D,
    0x54F16850, 0x55330267, 0x5775BC3E, 0x56B7D609, 0x53F8C08C, 0x523AAABB,
    0x507C14E2, 0x51BE7ED5, 0x5AE239E8, 0x5B2053DF, 0x5966ED86, 0x58A487B1,
    0x5DEB9134, 0x5C29FB03, 0x5E6F455A, 0x5FAD2F6D, 0xE1351B80, 0xE0F771B7,
    0xE2B1CFEE, 0xE373A5D9, 0xE63CB35C, 0xE7FED96B, 0xE5B86732, 0xE47A0D05,
    0xEF264A38, 0xEEE4200F, 0xECA29E56, 0xED60F461, 0xE82FE2E4, 0xE9ED88D3,
    0xEBAB368A, 0xEA695CBD, 0xFD13B8F0, 0xFCD1D2C7, 0xFE976C9E, 0xFF5506A9,
    0xFA1A102C, 0xFBD87A1B, 0xF99EC442, 0xF85CAE75, 0xF300E948, 0xF2C2837F,
    0xF0843D26, 0xF1465711, 0xF4094194, 0xF5CB2BA3, 0xF78D95FA, 0xF64FFFCD,
    0xD9785D60, 0xD8BA3757, 0xDAFC890E, 0xDB3EE339, 0xDE71F5BC, 0xDFB39F8B,
    0xDDF521D2, 0xDC374BE5, 0xD76B0CD8, 0xD6A966EF, 0xD4EFD8B6, 0xD52DB281,
    0xD062A404, 0xD1A0CE33, 0xD3E6706A, 0xD2241A5D, 0xC55EFE10, 0xC49C9427,
    0xC6DA2A7E, 0xC7184049, 0xC25756CC, 0xC3953CFB, 0xC1D382A2, 0xC011E895,
    0xCB4DAFA8, 0xCA8FC59F, 0xC8C97BC6, 0xC90B11F1, 0xCC440774, 0xCD866D43,
    0xCFC0D31A, 0xCE02B92D, 0x91AF9640, 0x906DFC77, 0x922B422E, 0x93E92819,
    0x96A63E9C, 0x976454AB, 0x9522EAF2, 0x94E080C5, 0x9FBCC7F8, 0x9E7EADCF,
    0x9C381396, 0x9DFA79A1, 0x98B56F24, 0x99770513, 0x9B31BB4A, 0x9AF3D17D,
    0x8D893530, 0x8C4B5F07, 0x8E0DE15E, 0x8FCF8B69, 0x8A809DEC, 0x8B42F7DB,
    0x89044982, 0x88C623B5, 0x839A6488, 0x82580EBF, 0x801EB0E6, 0x81DCDAD1,
    0x8493CC54, 0x8551A663, 0x8717183A, 0x86D5720D, 0xA9E2D0A0, 0xA820BA97,
    0xAA6604CE, 0xABA46EF9, 0xAEEB787C, 0xAF29124B, 0xAD6FAC12, 0xACADC625,
    0xA7F18118, 0xA633EB2F, 0xA4755576, 0xA5B73F41, 0xA0F829C4, 0xA13A43F3,
    0xA37CFDAA, 0xA2BE979D, 0xB5C473D0, 0xB40619E7, 0xB640A7BE, 0xB782CD89,
    0xB2CDDB0C, 0xB30FB13B, 0xB1490F62, 0xB08B6555, 0xBBD72268, 0xBA15485F,
    0xB853F606, 0xB9919C31, 0xBCDE8AB4, 0xBD1CE083, 0xBF5A5EDA, 0xBE9834ED,
    0x00000000, 0xB8BC6765, 0xAA09C88B, 0x12B5AFEE, 0x8F629757, 0x37DEF032,
    0x256B5FDC, 0x9DD738B9, 0xC5B428EF, 0x7D084F8A, 0x6FBDE064, 0xD7018701,
    0x4AD6BFB8, 0xF26AD8DD, 0xE0DF7733, 0x58631056, 0x5019579F, 0xE8A530FA,
    0xFA109F14, 0x42ACF871, 0xDF7BC0C8, 0x67C7A7AD, 0x75720843, 0xCDCE6F26,
    0x95AD7F70, 0x2D111815, 0x3FA4B7FB, 0x8718D09E, 0x1ACFE827, 0xA2738F42,
    0xB0C620AC, 0x087A47C9, 0xA032AF3E, 0x188EC85B, 0x0A3B67B5, 0xB28700D0,
    0x2F503869, 0x97EC5F0C, 0x8559F0E2, 0x3DE59787, 0x658687D1, 0xDD3AE0B4,
    0xCF8F4F5A, 0x7733283F, 0xEAE41086, 0x525877E3, 0x40EDD80D, 0xF851BF68,
    0xF02BF8A1, 0x48979FC4, 0x5A22302A, 0xE29E574F, 0x7F496FF6, 0xC7F50893,
    0xD540A77D, 0x6DFCC018, 0x359FD04E, 0x8D23B72B, 0x9F9618C5, 0x272A7FA0,
    0xBAFD4719, 0x0241207C, 0x10F48F92, 0xA848E8F7, 0x9B14583D, 0x23A83F58,
    0x311D90B6, 0x89A1F7D3, 0x1476CF6A, 0xACCAA80F, 0xBE7F07E1, 0x06C36084,
    0x5EA070D2, 0xE61C17B7, 0xF4A9B859, 0x4C15DF3C, 0xD1C2E785, 0x697E80E0,
    0x7BCB2F0E, 0xC377486B, 0xCB0D0FA2, 0x73B168C7, 0x6104C729, 0xD9B8A04C,
    0x446F98F5, 0xFCD3FF90, 0xEE66507E, 0x56DA371B, 0x0EB9274D, 0xB6054028,
    0xA4B0EFC6, 0x1C0C88A3, 0x81DBB01A, 0x3967D77F, 0x2BD27891, 0x936E1FF4,
    0x3B26F703, 0x839A9066, 0x912F3F88, 0x299358ED, 0xB4446054, 0x0CF80731,
    0x1E4DA8DF, 0xA6F1CFBA, 0xFE92DFEC, 0x462EB889, 0x549B1767, 0xEC277002,
    0x71F048BB, 0xC94C2FDE, 0xDBF98030, 0x6345E755, 0x6B3FA09C, 0xD383C7F9,
    0xC1366817, 0x798A0F72, 0xE45D37CB, 0x5CE150AE, 0x4E54FF40, 0xF6E89825,
    0xAE8B8873, 0x1637EF16, 0x048240F8, 0xBC3E279D, 0x21E91F24, 0x99557841,
    0x8BE0D7AF, 0x335CB0CA, 0xED59B63B, 0x55E5D15E, 0x47507EB0, 0xFFEC19D5,
    0x623B216C, 0xDA874609, 0xC832E9E7, 0x708E8E82, 0x28ED9ED4, 0x9051F9B1,
    0x82E4565F, 0x3A58313A, 0xA78F0983, 0x1F336EE6, 0x0D86C108, 0xB53AA66D,
    0xBD40E1A4, 0x05FC86C1, 0x1749292F, 0xAFF54E4A, 0x322276F3, 0x8A9E1196,
    0x982BBE78, 0x2097D91D, 0x78F4C94B, 0xC048AE2E, 0xD2FD01C0, 0x6A4166A5,
    0xF7965E1C, 0x4F2A3979, 0x5D9F9697, 0xE523F1F2, 0x4D6B1905, 0xF5D77E60,
    0xE762D18E, 0x5FDEB6EB, 0xC2098E52, 0x7AB5E937, 0x680046D9, 0xD0BC21BC,
    0x88DF31EA, 0x3063568F, 0x22D6F961, 0x9A6A9E04, 0x07BDA6BD, 0xBF01C1D8,
    0xADB46E36, 0x15080953, 0x1D724E9A, 0xA5CE29FF, 0xB77B8611, 0x0FC7E174,
    0x9210D9CD, 0x2AACBEA8, 0x38191146, 0x80A57623, 0xD8C66675, 0x607A0110,
    0x72CFAEFE, 0xCA73C99B, 0x57A4F122, 0xEF189647, 0xFDAD39A9, 0x45115ECC,
    0x764DEE06, 0xCEF18963, 0xDC44268D, 0x64F841E8, 0xF92F7951, 0x41931E34,
    0x5326B1DA, 0xEB9AD6BF, 0xB3F9C6E9, 0x0B45A18C, 0x19F00E62, 0xA14C6907,
    0x3C9B51BE, 0x842736DB, 0x96929935, 0x2E2EFE50, 0x2654B999, 0x9EE8DEFC,
    0x8C5D7112, 0x34E11677, 0xA9362ECE, 0x118A49AB, 0x033FE645, 0xBB838120,
    0xE3E09176, 0x5B5CF613, 0x49E959FD, 0xF1553E98, 0x6C820621, 0xD43E6144,
    0xC68BCEAA, 0x7E37A9CF, 0xD67F4138, 0x6EC3265D, 0x7C7689B3, 0xC4CAEED6,
    0x591DD66F, 0xE1A1B10A, 0xF3141EE4, 0x4BA87981, 0x13CB69D7, 0xAB770EB2,
    0xB9C2A15C, 0x017EC639, 0x9CA9FE80, 0x241599E5, 0x36A0360B, 0x8E1C516E,
    0x866616A7, 0x3EDA71C2, 0x2C6FDE2C, 0x94D3B949, 0x090481F0, 0xB1B8E695,
    0xA30D497B, 0x1BB12E1E, 0x43D23E48, 0xFB6E592D, 0xE9DBF6C3, 0x516791A6,
    0xCCB0A91F, 0x740CCE7A, 0x66B96194, 0xDE0506F1
};

// The fixed literal/length Huffman tree (the original 0x1BF8130 -- 512 entries,
// installed by ZlibSetFixedTrees for the BTYPE 1 blocks).
static const DWORD g_ZlibFixedLenCodes[512] =
{
    0x00000760, 0x00500800, 0x00100800, 0x00730814, 0x001F0712, 0x00700800,
    0x00300800, 0x00C00900, 0x000A0710, 0x00600800, 0x00200800, 0x00A00900,
    0x00000800, 0x00800800, 0x00400800, 0x00E00900, 0x00060710, 0x00580800,
    0x00180800, 0x00900900, 0x003B0713, 0x00780800, 0x00380800, 0x00D00900,
    0x00110711, 0x00680800, 0x00280800, 0x00B00900, 0x00080800, 0x00880800,
    0x00480800, 0x00F00900, 0x00040710, 0x00540800, 0x00140800, 0x00E30815,
    0x002B0713, 0x00740800, 0x00340800, 0x00C80900, 0x000D0711, 0x00640800,
    0x00240800, 0x00A80900, 0x00040800, 0x00840800, 0x00440800, 0x00E80900,
    0x00080710, 0x005C0800, 0x001C0800, 0x00980900, 0x00530714, 0x007C0800,
    0x003C0800, 0x00D80900, 0x00170712, 0x006C0800, 0x002C0800, 0x00B80900,
    0x000C0800, 0x008C0800, 0x004C0800, 0x00F80900, 0x00030710, 0x00520800,
    0x00120800, 0x00A30815, 0x00230713, 0x00720800, 0x00320800, 0x00C40900,
    0x000B0711, 0x00620800, 0x00220800, 0x00A40900, 0x00020800, 0x00820800,
    0x00420800, 0x00E40900, 0x00070710, 0x005A0800, 0x001A0800, 0x00940900,
    0x00430714, 0x007A0800, 0x003A0800, 0x00D40900, 0x00130712, 0x006A0800,
    0x002A0800, 0x00B40900, 0x000A0800, 0x008A0800, 0x004A0800, 0x00F40900,
    0x00050710, 0x00560800, 0x00160800, 0x00000840, 0x00330713, 0x00760800,
    0x00360800, 0x00CC0900, 0x000F0711, 0x00660800, 0x00260800, 0x00AC0900,
    0x00060800, 0x00860800, 0x00460800, 0x00EC0900, 0x00090710, 0x005E0800,
    0x001E0800, 0x009C0900, 0x00630714, 0x007E0800, 0x003E0800, 0x00DC0900,
    0x001B0712, 0x006E0800, 0x002E0800, 0x00BC0900, 0x000E0800, 0x008E0800,
    0x004E0800, 0x00FC0900, 0x00000760, 0x00510800, 0x00110800, 0x00830815,
    0x001F0712, 0x00710800, 0x00310800, 0x00C20900, 0x000A0710, 0x00610800,
    0x00210800, 0x00A20900, 0x00010800, 0x00810800, 0x00410800, 0x00E20900,
    0x00060710, 0x00590800, 0x00190800, 0x00920900, 0x003B0713, 0x00790800,
    0x00390800, 0x00D20900, 0x00110711, 0x00690800, 0x00290800, 0x00B20900,
    0x00090800, 0x00890800, 0x00490800, 0x00F20900, 0x00040710, 0x00550800,
    0x00150800, 0x01020810, 0x002B0713, 0x00750800, 0x00350800, 0x00CA0900,
    0x000D0711, 0x00650800, 0x00250800, 0x00AA0900, 0x00050800, 0x00850800,
    0x00450800, 0x00EA0900, 0x00080710, 0x005D0800, 0x001D0800, 0x009A0900,
    0x00530714, 0x007D0800, 0x003D0800, 0x00DA0900, 0x00170712, 0x006D0800,
    0x002D0800, 0x00BA0900, 0x000D0800, 0x008D0800, 0x004D0800, 0x00FA0900,
    0x00030710, 0x00530800, 0x00130800, 0x00C30815, 0x00230713, 0x00730800,
    0x00330800, 0x00C60900, 0x000B0711, 0x00630800, 0x00230800, 0x00A60900,
    0x00030800, 0x00830800, 0x00430800, 0x00E60900, 0x00070710, 0x005B0800,
    0x001B0800, 0x00960900, 0x00430714, 0x007B0800, 0x003B0800, 0x00D60900,
    0x00130712, 0x006B0800, 0x002B0800, 0x00B60900, 0x000B0800, 0x008B0800,
    0x004B0800, 0x00F60900, 0x00050710, 0x00570800, 0x00170800, 0x00000840,
    0x00330713, 0x00770800, 0x00370800, 0x00CE0900, 0x000F0711, 0x00670800,
    0x00270800, 0x00AE0900, 0x00070800, 0x00870800, 0x00470800, 0x00EE0900,
    0x00090710, 0x005F0800, 0x001F0800, 0x009E0900, 0x00630714, 0x007F0800,
    0x003F0800, 0x00DE0900, 0x001B0712, 0x006F0800, 0x002F0800, 0x00BE0900,
    0x000F0800, 0x008F0800, 0x004F0800, 0x00FE0900, 0x00000760, 0x00500800,
    0x00100800, 0x00730814, 0x001F0712, 0x00700800, 0x00300800, 0x00C10900,
    0x000A0710, 0x00600800, 0x00200800, 0x00A10900, 0x00000800, 0x00800800,
    0x00400800, 0x00E10900, 0x00060710, 0x00580800, 0x00180800, 0x00910900,
    0x003B0713, 0x00780800, 0x00380800, 0x00D10900, 0x00110711, 0x00680800,
    0x00280800, 0x00B10900, 0x00080800, 0x00880800, 0x00480800, 0x00F10900,
    0x00040710, 0x00540800, 0x00140800, 0x00E30815, 0x002B0713, 0x00740800,
    0x00340800, 0x00C90900, 0x000D0711, 0x00640800, 0x00240800, 0x00A90900,
    0x00040800, 0x00840800, 0x00440800, 0x00E90900, 0x00080710, 0x005C0800,
    0x001C0800, 0x00990900, 0x00530714, 0x007C0800, 0x003C0800, 0x00D90900,
    0x00170712, 0x006C0800, 0x002C0800, 0x00B90900, 0x000C0800, 0x008C0800,
    0x004C0800, 0x00F90900, 0x00030710, 0x00520800, 0x00120800, 0x00A30815,
    0x00230713, 0x00720800, 0x00320800, 0x00C50900, 0x000B0711, 0x00620800,
    0x00220800, 0x00A50900, 0x00020800, 0x00820800, 0x00420800, 0x00E50900,
    0x00070710, 0x005A0800, 0x001A0800, 0x00950900, 0x00430714, 0x007A0800,
    0x003A0800, 0x00D50900, 0x00130712, 0x006A0800, 0x002A0800, 0x00B50900,
    0x000A0800, 0x008A0800, 0x004A0800, 0x00F50900, 0x00050710, 0x00560800,
    0x00160800, 0x00000840, 0x00330713, 0x00760800, 0x00360800, 0x00CD0900,
    0x000F0711, 0x00660800, 0x00260800, 0x00AD0900, 0x00060800, 0x00860800,
    0x00460800, 0x00ED0900, 0x00090710, 0x005E0800, 0x001E0800, 0x009D0900,
    0x00630714, 0x007E0800, 0x003E0800, 0x00DD0900, 0x001B0712, 0x006E0800,
    0x002E0800, 0x00BD0900, 0x000E0800, 0x008E0800, 0x004E0800, 0x00FD0900,
    0x00000760, 0x00510800, 0x00110800, 0x00830815, 0x001F0712, 0x00710800,
    0x00310800, 0x00C30900, 0x000A0710, 0x00610800, 0x00210800, 0x00A30900,
    0x00010800, 0x00810800, 0x00410800, 0x00E30900, 0x00060710, 0x00590800,
    0x00190800, 0x00930900, 0x003B0713, 0x00790800, 0x00390800, 0x00D30900,
    0x00110711, 0x00690800, 0x00290800, 0x00B30900, 0x00090800, 0x00890800,
    0x00490800, 0x00F30900, 0x00040710, 0x00550800, 0x00150800, 0x01020810,
    0x002B0713, 0x00750800, 0x00350800, 0x00CB0900, 0x000D0711, 0x00650800,
    0x00250800, 0x00AB0900, 0x00050800, 0x00850800, 0x00450800, 0x00EB0900,
    0x00080710, 0x005D0800, 0x001D0800, 0x009B0900, 0x00530714, 0x007D0800,
    0x003D0800, 0x00DB0900, 0x00170712, 0x006D0800, 0x002D0800, 0x00BB0900,
    0x000D0800, 0x008D0800, 0x004D0800, 0x00FB0900, 0x00030710, 0x00530800,
    0x00130800, 0x00C30815, 0x00230713, 0x00730800, 0x00330800, 0x00C70900,
    0x000B0711, 0x00630800, 0x00230800, 0x00A70900, 0x00030800, 0x00830800,
    0x00430800, 0x00E70900, 0x00070710, 0x005B0800, 0x001B0800, 0x00970900,
    0x00430714, 0x007B0800, 0x003B0800, 0x00D70900, 0x00130712, 0x006B0800,
    0x002B0800, 0x00B70900, 0x000B0800, 0x008B0800, 0x004B0800, 0x00F70900,
    0x00050710, 0x00570800, 0x00170800, 0x00000840, 0x00330713, 0x00770800,
    0x00370800, 0x00CF0900, 0x000F0711, 0x00670800, 0x00270800, 0x00AF0900,
    0x00070800, 0x00870800, 0x00470800, 0x00EF0900, 0x00090710, 0x005F0800,
    0x001F0800, 0x009F0900, 0x00630714, 0x007F0800, 0x003F0800, 0x00DF0900,
    0x001B0712, 0x006F0800, 0x002F0800, 0x00BF0900, 0x000F0800, 0x008F0800,
    0x004F0800, 0x00FF0900
};

// The fixed distance Huffman tree (the original 0x1BF8930 -- 32 entries).
static const DWORD g_ZlibFixedDistCodes[32] =
{
    0x00010510, 0x01010517, 0x00110513, 0x1001051B, 0x00050511, 0x04010519,
    0x00410515, 0x4001051D, 0x00030510, 0x02010518, 0x00210514, 0x2001051C,
    0x00090512, 0x0801051A, 0x00810516, 0x00000540, 0x00020510, 0x01810517,
    0x00190513, 0x1801051B, 0x00070511, 0x06010519, 0x00610515, 0x6001051D,
    0x00040510, 0x03010518, 0x00310514, 0x3001051C, 0x000D0512, 0x0C01051A,
    0x00C10516, 0x00000540
};

// The HCLEN code-length order table (the original 0x1BF89B0 -- the IDA item
// word_3_1BF8980 sits at the byte-verified 0x1BF89B0).
static const unsigned short g_ZlibHCLenOrder[19] =
{
    0x0010, 0x0011, 0x0012, 0x0000, 0x0008, 0x0007, 0x0009, 0x0006, 0x000A, 0x0005, 0x000B, 0x0004, 0x000C, 0x0003, 0x000D, 0x0002,
    0x000E, 0x0001, 0x000F
};

// The huft_build length base / flags tables (the original 0x1BF8F0C / 0x1BF8F4C,
// indexed from length symbol 257 -- the original forms v44 = table - 0x202).
static const unsigned short g_ZlibLenBase[32] =
{
    0x0003, 0x0004, 0x0005, 0x0006, 0x0007, 0x0008, 0x0009, 0x000A, 0x000B, 0x000D, 0x000F, 0x0011, 0x0013, 0x0017, 0x001B, 0x001F,
    0x0023, 0x002B, 0x0033, 0x003B, 0x0043, 0x0053, 0x0063, 0x0073, 0x0083, 0x00A3, 0x00C3, 0x00E3, 0x0102, 0x0000, 0x0000, 0x0000
};

static const unsigned short g_ZlibLenFlags[32] =
{
    0x0010, 0x0010, 0x0010, 0x0010, 0x0010, 0x0010, 0x0010, 0x0010, 0x0011, 0x0011, 0x0011, 0x0011, 0x0012, 0x0012, 0x0012, 0x0012,
    0x0013, 0x0013, 0x0013, 0x0013, 0x0014, 0x0014, 0x0014, 0x0014, 0x0015, 0x0015, 0x0015, 0x0015, 0x0010, 0x00C9, 0x00C4, 0x0000
};

// The huft_build distance base / flags tables (the original 0x1BF8F90 / 0x1BF8FD0,
// indexed from distance symbol 0; the flags carry the 0x10 extra-bits marker).
static const unsigned short g_ZlibDistBase[32] =
{
    0x0001, 0x0002, 0x0003, 0x0004, 0x0005, 0x0007, 0x0009, 0x000D, 0x0011, 0x0019, 0x0021, 0x0031, 0x0041, 0x0061, 0x0081, 0x00C1,
    0x0101, 0x0181, 0x0201, 0x0301, 0x0401, 0x0601, 0x0801, 0x0C01, 0x1001, 0x1801, 0x2001, 0x3001, 0x4001, 0x6001, 0x0000, 0x0000
};

static const unsigned short g_ZlibDistFlags[32] =
{
    0x0010, 0x0010, 0x0010, 0x0010, 0x0011, 0x0011, 0x0012, 0x0012, 0x0013, 0x0013, 0x0014, 0x0014, 0x0015, 0x0015, 0x0016, 0x0016,
    0x0017, 0x0017, 0x0018, 0x0018, 0x0019, 0x0019, 0x001A, 0x001A, 0x001B, 0x001B, 0x001C, 0x001C, 0x001D, 0x001D, 0x0040, 0x0040
};
//  ZlibCrc32  (sub_1_189B110, 0x189B120 - 0x189B3FF) -- the slice-by-4 CRC-32
//  (usercall: the running crc in EAX, the buffer in ECX, the length on the
//  stack): the unaligned prologue, the 32-byte octet loop, the 4-byte word
//  loop and the byte tail over the four g_ZlibCrc32Tables tables (the step
//  order is T3 / T0 / T2 / T1), returning ~crc.  Non-static in the original
//  sense only via ZlibCrcUpdate / the 0x189Fxxx deflate-side callers.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  high-VA table addresses).
static unsigned int ZlibCrc32(unsigned int crc, const unsigned char *buf,
                              unsigned int len)
{
    const DWORD *t0 = &g_ZlibCrc32Tables[0];
    const DWORD *t1 = &g_ZlibCrc32Tables[256];
    const DWORD *t2 = &g_ZlibCrc32Tables[512];
    const DWORD *t3 = &g_ZlibCrc32Tables[768];
    unsigned int i;

    i = ~crc;
    while (len != 0)
    {
        if (((DWORD)buf & 3) == 0)
            break;
        i = t0[(unsigned char)(i ^ *buf)] ^ (i >> 8);
        ++buf;
        --len;
    }
    if (len >= 0x20)
    {
        unsigned int n = len >> 5;
        do
        {
            unsigned int x = *(const DWORD *)buf ^ i;
            unsigned int y;
            y = *(const DWORD *)(buf + 4)
                ^ t3[x & 0xFF] ^ t2[(x >> 8) & 0xFF] ^ t1[(x >> 16) & 0xFF]
                ^ t0[x >> 24];
            x = y;
            y = *(const DWORD *)(buf + 8)
                ^ t3[x & 0xFF] ^ t2[(x >> 8) & 0xFF] ^ t1[(x >> 16) & 0xFF]
                ^ t0[x >> 24];
            x = y;
            y = *(const DWORD *)(buf + 12)
                ^ t3[x & 0xFF] ^ t2[(x >> 8) & 0xFF] ^ t1[(x >> 16) & 0xFF]
                ^ t0[x >> 24];
            x = y;
            y = *(const DWORD *)(buf + 16)
                ^ t3[x & 0xFF] ^ t2[(x >> 8) & 0xFF] ^ t1[(x >> 16) & 0xFF]
                ^ t0[x >> 24];
            x = y;
            y = *(const DWORD *)(buf + 20)
                ^ t3[x & 0xFF] ^ t2[(x >> 8) & 0xFF] ^ t1[(x >> 16) & 0xFF]
                ^ t0[x >> 24];
            x = y;
            y = *(const DWORD *)(buf + 24)
                ^ t3[x & 0xFF] ^ t2[(x >> 8) & 0xFF] ^ t1[(x >> 16) & 0xFF]
                ^ t0[x >> 24];
            x = y;
            y = *(const DWORD *)(buf + 28)
                ^ t3[x & 0xFF] ^ t2[(x >> 8) & 0xFF] ^ t1[(x >> 16) & 0xFF]
                ^ t0[x >> 24];
            i = t3[y & 0xFF] ^ t2[(y >> 8) & 0xFF] ^ t1[(y >> 16) & 0xFF]
                ^ t0[y >> 24];
            buf += 32;
            len -= 32;
        } while (--n != 0);
    }
    if (len >= 4)
    {
        unsigned int n = len >> 2;
        do
        {
            unsigned int x = *(const DWORD *)buf ^ i;
            buf += 4;
            len -= 4;
            i = t3[x & 0xFF] ^ t2[(x >> 8) & 0xFF] ^ t1[(x >> 16) & 0xFF]
                ^ t0[x >> 24];
        } while (--n != 0);
    }
    while (len != 0)
    {
        i = t0[(unsigned char)(i ^ *buf)] ^ (i >> 8);
        ++buf;
        --len;
    }
    return ~i;
}

//  ZlibCrcUpdate  (sub_1_189B3F0, 0x189B400 - 0x189B419) -- the null-guarded
//  CRC-32 wrapper the inflate core folds into its copy paths (the running crc
//  and the length on the stack, the buffer in ECX): 0 for a null buffer, else
//  ZlibCrc32(crc, buf, len).
//  [NOT byte-identical] placement-dependent (the relative E8 tail call).
static unsigned int ZlibCrcUpdate(unsigned int crc, unsigned int len,
                                  const unsigned char *buf)
{
    if (buf == 0)
        return 0;
    return ZlibCrc32(crc, buf, len);
}

//  ZlibAdler32  (sub_1_189B5F0, 0x189B600 - 0x189B85E) -- the adler32
//  (usercall: the buffer in EAX, the running adler in ECX, the length on the
//  stack): the single-byte fast path, the 5552-byte block loop and the
//  16-byte unrolled remainder over the 65521 modulus, returning the packed
//  sum1 | sum2 << 16 (1 for a null buffer).
//  [NOT byte-identical] placement-dependent (the relative E8/E9 jumps + the
//  high-VA loop structure).
static unsigned int ZlibAdler32(const unsigned char *buf, unsigned int adler,
                                unsigned int len)
{
    unsigned int lo;
    unsigned int hi;

    hi = adler >> 16;
    lo = adler & 0xFFFF;
    if (len == 1)
    {
        lo = *buf + (unsigned short)lo;
        if (lo >= 0xFFF1)
            lo -= 65521;
        hi += lo;
        if (hi >= 0xFFF1)
            return lo | ((hi - 65521) << 16);
        return lo | (hi << 16);
    }
    if (buf == 0)
        return 1;
    if (len >= 0x10)
    {
        if (len >= 0x15B0)
        {
            unsigned int blocks = len / 0x15B0;
            do
            {
                unsigned int i;
                len -= 5552;
                for (i = 347; i != 0; --i)
                {
                    unsigned int s;
                    s = *buf + lo;        hi += s;  lo = s;
                    s = buf[1] + lo;      hi += s;  lo = s;
                    s = buf[2] + lo;      hi += s;  lo = s;
                    s = buf[3] + lo;      hi += s;  lo = s;
                    s = buf[4] + lo;      hi += s;  lo = s;
                    s = buf[5] + lo;      hi += s;  lo = s;
                    s = buf[6] + lo;      hi += s;  lo = s;
                    s = buf[7] + lo;      hi += s;  lo = s;
                    s = buf[8] + lo;      hi += s;  lo = s;
                    s = buf[9] + lo;      hi += s;  lo = s;
                    s = buf[10] + lo;     hi += s;  lo = s;
                    s = buf[11] + lo;     hi += s;  lo = s;
                    s = buf[12] + lo;     hi += s;  lo = s;
                    s = buf[13] + lo;     hi += s;  lo = s;
                    s = buf[14] + lo;     hi += s;  lo = s;
                    s = buf[15] + lo;     hi += s;  lo = s;
                    buf += 16;
                }
                lo %= 0xFFF1u;
                hi %= 0xFFF1u;
            } while (--blocks != 0);
        }
        if (len != 0)
        {
            if (len >= 0x10)
            {
                unsigned int n = len >> 4;
                do
                {
                    unsigned int s;
                    s = *buf + lo;        hi += s;  lo = s;
                    s = buf[1] + lo;      hi += s;  lo = s;
                    s = buf[2] + lo;      hi += s;  lo = s;
                    s = buf[3] + lo;      hi += s;  lo = s;
                    s = buf[4] + lo;      hi += s;  lo = s;
                    s = buf[5] + lo;      hi += s;  lo = s;
                    s = buf[6] + lo;      hi += s;  lo = s;
                    s = buf[7] + lo;      hi += s;  lo = s;
                    s = buf[8] + lo;      hi += s;  lo = s;
                    s = buf[9] + lo;      hi += s;  lo = s;
                    s = buf[10] + lo;     hi += s;  lo = s;
                    s = buf[11] + lo;     hi += s;  lo = s;
                    s = buf[12] + lo;     hi += s;  lo = s;
                    s = buf[13] + lo;     hi += s;  lo = s;
                    s = buf[14] + lo;     hi += s;  lo = s;
                    s = buf[15] + lo;     hi += s;  lo = s;
                    len -= 16;
                    buf += 16;
                } while (--n != 0);
            }
            for (; len != 0; hi += lo)
            {
                lo += *buf;
                --len;
                ++buf;
            }
            lo %= 0xFFF1u;
            hi %= 0xFFF1u;
        }
        return lo | (hi << 16);
    }
    while (len != 0)
    {
        lo += *buf;
        --len;
        ++buf;
        hi += lo;
    }
    if (lo >= 0xFFF1)
        lo -= 65521;
    return lo | ((hi + 15 * (hi / 0xFFF1)) << 16);
}
//  ZlibHuftBuild  (sub_1_1898CF0, 0x1898D00 - 0x18991EA) -- the canonical
//  Huffman table builder (fastcall: the heap-pointer slot in ECX, the bits
//  slot in EDX, then the type / lens / count / order-table on the stack):
//  counts the code lengths, finds the min/max lengths, runs the over-subscribed
//  Kraft check, sorts the symbols into the order table, then builds the
//  canonical tree in the heap -- growing an extra-bits sub-tree (the v17 / v46
//  marker machinery) when an index collides past maxbits.  type 0 builds the
//  code-lengths tree (maxSym 19, the base tables unused), type 1 the
//  literal/lengths tree (the g_ZlibLenBase/Flags tables indexed from symbol
//  257), type 2 the distances tree (the g_ZlibDistBase/Flags tables).  Returns
//  0 / -1 (over-subscribed) / 1 (the type-1 0x5B0 entry cap).
//  [NOT byte-identical] placement-dependent (the relative E8/E9 calls + the
//  high-VA table addresses + the memset call).
static int ZlibHuftBuild(unsigned int **heapSlot, unsigned int *bitsSlot,
                         int type, const unsigned short *lens, int count,
                         unsigned short *orderTable)
{
    unsigned short cnt[16];
    unsigned short nxt[16];
    unsigned int *tree;
    const unsigned short *baseTab;
    const unsigned short *flagsTab;
    int maxSym;
    unsigned int bitsIn, minLen, maxLen;
    unsigned int v37, v41;
    unsigned int i, k, m;
    unsigned int v18, v17, v38, v42, v46, v43, v51, v49, v52;
    unsigned int v21, v22, v23, v27, v28, v29, v30, v31;
    unsigned int jj;
    const unsigned short *ot;

    memset(cnt, 0, sizeof(cnt));
    for (i = 0; i < (unsigned int)count; ++i)
        ++cnt[lens[i]];

    bitsIn = *bitsSlot;
    v37 = *bitsSlot;
    maxLen = 15;
    while (maxLen != 0)
    {
        if (cnt[maxLen] != 0)
            break;
        --maxLen;
    }
    v41 = maxLen;
    if (bitsIn > maxLen)
    {
        v37 = maxLen;
        bitsIn = maxLen;
    }
    if (maxLen == 0)
    {
        *(*heapSlot)++ = 320;
        *(*heapSlot)++ = 320;
        *bitsSlot = 1;
        return 0;
    }
    minLen = 1;
    while (cnt[minLen] == 0)
    {
        if (cnt[minLen + 1] != 0) { ++minLen; break; }
        if (cnt[minLen + 2] != 0) { minLen += 2; break; }
        if (cnt[minLen + 3] != 0) { minLen += 3; break; }
        if (cnt[minLen + 4] != 0) { minLen += 4; break; }
        minLen += 5;
        if (minLen > 0xF)
            break;
    }
    if (bitsIn < minLen)
        v37 = minLen;
    {
        int kraft = 1;
        for (k = 1; k <= 0xF; ++k)
        {
            kraft = 2 * kraft - (int)cnt[k];
            if (kraft < 0)
                return -1;
        }
        if (kraft > 0 && (type == 0 || v41 != 1))
            return -1;
    }
    nxt[1] = 0;
    for (m = 1; m < 15; )
    {
        nxt[m + 1] = (unsigned short)((unsigned int)cnt[m] + nxt[m]);
        ++m;
    }
    for (i = 0; i < (unsigned int)count; ++i)
        if (lens[i] != 0)
            orderTable[nxt[lens[i]]++] = (unsigned short)i;
    if (type != 0)
    {
        if (type == 1)
        {
            baseTab = g_ZlibLenBase - 257;
            flagsTab = g_ZlibLenFlags - 257;
            maxSym = 256;
        }
        else
        {
            baseTab = g_ZlibDistBase;
            flagsTab = g_ZlibDistFlags;
            maxSym = -1;
        }
    }
    else
    {
        baseTab = orderTable;     // unused: sym <= 18 always takes the first branch
        flagsTab = orderTable;
        maxSym = 19;
    }
    tree = *heapSlot;
    v17 = 0;
    v42 = 0;
    v18 = 1u << v37;
    v38 = minLen;
    v46 = (unsigned int)-1;
    v51 = 1u << v37;
    v43 = 1u << v37;
    v49 = (1u << v37) - 1;
    if (type == 1 && (1u << v37) >= 0x5B0)
        return 1;
    ot = orderTable;
    for (;;)
    {
        unsigned int sym = *ot;
        if ((int)sym < maxSym)
        {
            v21 = (sym << 16) | ((unsigned char)(v38 - v17) << 8);
        }
        else if ((int)sym <= maxSym)
        {
            v21 = ((unsigned char)(v38 - v17) << 8) | 0x60;
        }
        else
        {
            v21 = (baseTab[sym] << 16) |
                  (((unsigned char)(v38 - v17) << 8) |
                   (unsigned char)flagsTab[sym]);
        }
        v22 = v18;
        v23 = 1u << (v38 - v17);
        v52 = v18;
        {
            unsigned int *q = tree + v18 + (v42 >> v17);
            do
            {
                v22 -= v23;
                q -= v23;
                *q = v21;
            } while (v22 != 0);
        }
        for (jj = 1u << (v38 - 1); (jj & v42) != 0; jj >>= 1)
            ;
        if (jj != 0)
            v27 = jj + (v42 & (jj - 1));
        else
            v27 = 0;
        ++ot;
        --cnt[v38];
        v42 = v27;
        if (cnt[v38] == 0)
        {
            if (v38 == v41)
                break;
            v38 = lens[ot[0]];
        }
        v28 = v27 & v49;
        if (v38 <= v37 || v28 == v46)
        {
            v18 = v51;
        }
        else
        {
            if (v17 == 0)
                v17 = v37;
            tree += v52;
            v29 = v38 - v37;
            v30 = v38;
            v31 = 1u << (v38 - v37);
            if (v38 < v41)
            {
                const unsigned short *p = &cnt[v38];
                do
                {
                    int v33 = (int)(v31 - *p);
                    if (v33 <= 0)
                        break;
                    ++v30;
                    ++v29;
                    ++p;
                    v31 = 2u * (unsigned int)v33;
                } while (v30 < v41);
            }
            v18 = 1u << v29;
            v43 += 1u << v29;
            v51 = 1u << v29;
            if (type == 1 && v43 >= 0x5B0)
                return 1;
            {
                unsigned int *mk = *heapSlot;
                mk[v28] = (v29 & 0xFF) | ((v37 & 0xFF) << 8) |
                          ((tree - mk) << 16);
            }
            v46 = v28;
        }
    }
    v21 = ((unsigned char)(v38 - v17) << 8) | 0x40;
    if (v27 != 0)
    {
        unsigned int *p = tree;
        do
        {
            if (v17 != 0 && (v27 & v49) != v46)
            {
                p = *heapSlot;
                v17 = 0;
                v38 = v37;
                v21 = ((unsigned char)v37 << 8) | (v21 & 0xFFFF00FF);
            }
            p[v27 >> v17] = v21;
            for (jj = 1u << (v38 - 1); (jj & v27) != 0; jj >>= 1)
                ;
            if (jj == 0)
                break;
            v27 = jj + (v27 & (jj - 1));
        } while (v27 != 0);
    }
    *heapSlot += v43;
    *bitsSlot = v37;
    return 0;
}

//  ZlibInflateFast  (sub_1_1898880, 0x1898890 - 0x1898CF6) -- the inffast
//  loop (cdecl: the stream block + the original avail_out): the 16-byte refills,
//  the literal/length + distance tree walks with the extra-bits second stage,
//  the window-wrap and direct match copies (3-byte unrolled), then the cursor
//  write-back + the leftover bitbuf/bits.  The v4/v5 cursors point one before
//  the live position (the original's `src - 1` / `dst - 1` convention).
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  high-VA string addresses).
static void ZlibInflateFast(void *stream, unsigned int origAvailOut)
{
    DWORD *st = (DWORD *)stream;
    DWORD *v1 = (DWORD *)st[7];
    unsigned int bits = v1[15];
    unsigned char *src = (unsigned char *)st[0] - 1;
    unsigned int srcLimit = (unsigned int)(src + st[1] - 5);
    unsigned char *srcSave = src;
    unsigned char *dst = (unsigned char *)st[3] - 1;
    unsigned char *dstStart = dst + st[4] - origAvailOut;
    unsigned int dstLimit = (unsigned int)(dst + st[4] - 257);
    unsigned int wsize = v1[10];
    unsigned int winHigh = v1[11];
    unsigned int winLow = v1[12];
    unsigned char *winBuf = (unsigned char *)v1[13];
    unsigned int *lenTree = (unsigned int *)v1[19];
    unsigned int *dstTree = (unsigned int *)v1[20];
    unsigned int bitbuf = v1[14];
    unsigned int lenMask = (1u << v1[21]) - 1;
    unsigned int dstMask = (1u << v1[22]) - 1;

    for (;;)
    {
        unsigned int entry;
        unsigned int length;
        unsigned int dist;
        if (bits < 0xF)
        {
            unsigned int b1 = src[1];
            src += 2;
            srcSave = src;
            bitbuf += ((unsigned int)src[0] << (bits + 8)) + (b1 << bits);
            bits += 16;
        }
        entry = lenTree[bitbuf & lenMask];
        bitbuf >>= (char)(entry >> 8);
        bits -= (entry >> 8) & 0xFF;
        if ((entry & 0xFF) == 0)
        {
            *++dst = (unsigned char)((entry >> 16) & 0xFF);
            goto nextIter;
        }
        while ((entry & 0x10) == 0)
        {
            if ((entry & 0x40) != 0)
            {
                if ((entry & 0x20) != 0)
                {
                    v1[0] = 11;
                    goto done;
                }
                st[6] = (DWORD)"invalid literal/length code";
                v1[0] = 27;
                goto done;
            }
            entry = lenTree[((entry >> 16) & 0xFFFF) +
                            (bitbuf & ((1u << (entry & 0xFF)) - 1))];
            bitbuf >>= (char)(entry >> 8);
            bits -= (entry >> 8) & 0xFF;
            if ((entry & 0xFF) == 0)
            {
                *++dst = (unsigned char)((entry >> 16) & 0xFF);
                goto nextIter;
            }
        }
        {
            unsigned int extra = entry & 0xF;
            length = (entry >> 16) & 0xFFFF;
            if (extra != 0)
            {
                if (bits < extra)
                {
                    unsigned int b = *++src;
                    srcSave = src;
                    bitbuf += b << bits;
                    bits += 8;
                }
                length += bitbuf & ((1u << extra) - 1);
                bitbuf >>= extra;
                bits -= extra;
            }
        }
        if (bits < 0xF)
        {
            unsigned int b1 = src[1];
            unsigned char *p1 = src + 1;
            unsigned int b2 = p1[1];
            src = p1 + 1;
            srcSave = src;
            bitbuf += (b2 << (bits + 8)) + (b1 << bits);
            bits += 16;
        }
        entry = dstTree[bitbuf & dstMask];
        bitbuf >>= (char)(entry >> 8);
        bits -= (entry >> 8) & 0xFF;
        if ((entry & 0x10) == 0)
        {
            while ((entry & 0x40) == 0)
            {
                entry = dstTree[((entry >> 16) & 0xFFFF) +
                                (bitbuf & ((1u << (entry & 0xFF)) - 1))];
                bitbuf >>= (char)(entry >> 8);
                bits -= (entry >> 8) & 0xFF;
                if ((entry & 0x10) != 0)
                    break;
            }
            if ((entry & 0x10) == 0)
            {
                st[6] = (DWORD)"invalid distance code";
                v1[0] = 27;
                goto done;
            }
        }
        {
            unsigned int extra = entry & 0xF;
            dist = (entry >> 16) & 0xFFFF;
            if (bits < extra)
            {
                unsigned int b = *++src;
                bitbuf += b << bits;
                bits += 8;
                srcSave = src;
                if (bits < extra)
                {
                    b = *++src;
                    bitbuf += b << bits;
                    bits += 8;
                    srcSave = src;
                }
            }
            bits -= extra;
            dist += bitbuf & ((1u << extra) - 1);
            bitbuf >>= extra;
        }
        {
            unsigned int written = (unsigned int)(dst - dstStart);
            unsigned char *p;
            if (dist > written)
            {
                unsigned int excess = dist - written;
                if (excess > winHigh)
                {
                    src = srcSave;
                    st[6] = (DWORD)"invalid distance too far back";
                    v1[0] = 27;
                    goto done;
                }
                if (winLow != 0)
                {
                    if (winLow < excess)
                    {
                        unsigned int off = wsize + winLow - excess;
                        unsigned int cnt2 = excess - winLow;
                        p = winBuf + off - 1;
                        if (cnt2 < length)
                        {
                            length -= cnt2;
                            do
                            {
                                unsigned int b = *++p;
                                ++dst;
                                --cnt2;
                                *dst = (unsigned char)b;
                            } while (cnt2 != 0);
                            p = winBuf - 1;
                            if (winLow < length)
                            {
                                length -= winLow;
                                {
                                    unsigned int ii = winLow;
                                    for (; ii != 0; --ii)
                                    {
                                        unsigned int b = *++p;
                                        *++dst = (unsigned char)b;
                                    }
                                }
                                p = dst - dist;
                            }
                        }
                        goto copyRest;
                    }
                    p = winBuf + winLow - excess - 1;
                    if (excess < length)
                    {
                        length -= excess;
                        do
                        {
                            unsigned int b = *++p;
                            ++dst;
                            --excess;
                            *dst = (unsigned char)b;
                        } while (excess != 0);
                        p = dst - dist;
                    }
                }
                else
                {
                    p = winBuf + wsize - excess - 1;
                    if (excess < length)
                    {
                        length -= excess;
                        do
                        {
                            unsigned int b = *++p;
                            ++dst;
                            --excess;
                            *dst = (unsigned char)b;
                        } while (excess != 0);
                        p = dst - dist;
                    }
                }
copyRest:
                if (length > 2)
                {
                    unsigned int n = (length - 3) / 3 + 1;
                    do
                    {
                        unsigned int b1 = p[1];
                        unsigned int b3;
                        unsigned char *p2;
                        unsigned char *d2;
                        length -= 3;
                        p2 = p + 1;
                        d2 = dst + 1;
                        *d2 = (unsigned char)b1;
                        b3 = *++p2;
                        *++d2 = (unsigned char)b3;
                        b3 = p2[1];
                        p = p2 + 1;
                        dst = d2 + 1;
                        --n;
                        *dst = (unsigned char)b3;
                    } while (n != 0);
                }
                if (length != 0)
                {
                    unsigned int b1 = p[1];
                    unsigned char *p2 = p + 1;
                    *++dst = (unsigned char)b1;
                    if (length > 1)
                        *++dst = (unsigned char)p2[1];
                }
                src = srcSave;
                goto nextIter;
            }
            p = dst - dist;
            do
            {
                unsigned int b1 = p[1];
                unsigned int b3;
                unsigned char *p2;
                unsigned char *d2;
                p2 = p + 1;
                dst[1] = (unsigned char)b1;
                b3 = *++p2;
                d2 = dst + 2;
                *d2 = (unsigned char)b3;
                b3 = p2[1];
                p = p2 + 1;
                dst = d2 + 1;
                *dst = (unsigned char)b3;
                length -= 3;
            } while (length > 2);
            if (length != 0)
            {
                unsigned int b1 = p[1];
                unsigned char *p2 = p + 1;
                *++dst = (unsigned char)b1;
                if (length > 1)
                    *++dst = (unsigned char)p2[1];
            }
        }
nextIter:
        if ((unsigned int)src >= srcLimit || (unsigned int)dst >= dstLimit)
            break;
    }
done:
    {
        unsigned char *srcEnd = src - (bits >> 3);
        unsigned int leftover = bits - 8 * (bits >> 3);
        st[0] = (DWORD)(srcEnd + 1);
        st[3] = (DWORD)(dst + 1);
        st[4] = dstLimit - (unsigned int)dst + 257;
        st[1] = srcLimit - (unsigned int)srcEnd + 5;
        v1[14] = ((1u << leftover) - 1) & bitbuf;
        v1[15] = leftover;
    }
}
//  ZlibWindowUpdate  (sub_1_189D810, 0x189D820 - 0x189D90C) -- the inflate
//  window sync (usercall: the written count in EAX, the stream block on the
//  stack): lazily allocates the 1 << wbits window through the stream's z_alloc
//  callback (returning 1 when the allocation fails), initialises the window
//  water marks, then memcpy_s's the last `written - avail_out` output bytes
//  into the circular window (the split tail+head copy when it wraps).
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  _memcpy_s call).
static int ZlibWindowUpdate(unsigned int written, void *stream)
{
    DWORD *st = (DWORD *)stream;
    DWORD *v2 = (DWORD *)st[7];
    unsigned int pos;

    if (v2[13] == 0)
    {
        void *(*allocCb)(void *, unsigned int, unsigned int) =
            (void *(*)(void *, unsigned int, unsigned int))st[8];
        v2[13] = (DWORD)allocCb((void *)st[10], 1u << v2[9], 1);
        if (v2[13] == 0)
            return 1;
    }
    if (v2[10] == 0)
    {
        v2[12] = 0;
        v2[11] = 0;
        v2[10] = 1u << v2[9];
    }
    pos = written - st[4];
    if (pos < v2[10])
    {
        unsigned int wsize = v2[10];
        unsigned int freeTail = wsize - v2[12];
        unsigned int n = freeTail < pos ? freeTail : pos;
        memcpy_s((char *)v2[13] + v2[12], n, (char *)st[3] - pos, n);
        pos -= n;
        if (pos == 0)
        {
            v2[12] += n;
            if (v2[12] == wsize)
                v2[12] = 0;
            if (v2[11] < wsize)
                v2[11] += n;
        }
        else
        {
            memcpy_s((char *)v2[13], pos, (char *)st[3] - pos, pos);
            v2[12] = pos;
            v2[11] = wsize;
        }
        return 0;
    }
    memcpy_s((char *)v2[13], v2[10], (char *)st[3] - v2[10], v2[10]);
    v2[12] = 0;
    v2[11] = v2[10];
    return 0;
}

//  ZlibSetFixedTrees  (sub_1_189D900, 0x189D910 - 0x189D92D) -- install the
//  fixed literal/length + distance Huffman trees (g_ZlibFixedLenCodes at 9
//  bits / g_ZlibFixedDistCodes at 5 bits) for the BTYPE 1 blocks.
static void ZlibSetFixedTrees(DWORD *state)
{
    state[19] = (DWORD)g_ZlibFixedLenCodes;
    state[21] = 9;
    state[20] = (DWORD)g_ZlibFixedDistCodes;
    state[22] = 5;
}
//  ZlibDeflateCore  (sub_1_189DB70, 0x189DB80 - 0x189EE66, 4838 bytes) --
//  the zlib inflate() state machine over the {next_in, avail_in, total_in,
//  next_out, avail_out, total_out, msg, state} stream block (despite the
//  established name: the body is inflate, not deflate -- a 29-state switch
//  over state[0] inside the while(1), the zlib/gzip header parsing, the
//  stored/fixed/dynamic block types, the LEN/DIST decoding with the inffast
//  re-entry, and the trailer checks).  Returns the zlib flush code.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  high-VA string/table addresses).
#define F3_NEEDBITS(n) \
    while (bits < (n)) \
    { \
        unsigned int _f3t; \
        if (availIn == 0) \
            goto f3_need_more; \
        _f3t = *src << bits; \
        --availIn; \
        bits += 8; \
        ++src; \
        bitbuf += _f3t; \
    }

static int ZlibDeflateCore(void *stream)
{
    DWORD *st = (DWORD *)stream;
    DWORD *v1;
    unsigned int availIn;
    unsigned int availOut;
    unsigned int origAvailOut;
    unsigned int initialAvailIn;
    unsigned int bitbuf;
    unsigned int bits;
    unsigned char *src;
    unsigned char *dst;
    int result;

    if (st == 0)
        return -2;
    v1 = (DWORD *)st[7];
    if (v1 == 0 || st[3] == 0 || (*st == 0 && st[1] != 0))
        return -2;
    if (*v1 == 11)
        *v1 = 12;
    availIn = st[1];
    bitbuf = v1[14];
    src = (unsigned char *)*st;
    dst = (unsigned char *)st[3];
    initialAvailIn = availIn;
    availOut = st[4];
    origAvailOut = availOut;
    result = 0;

    for (;;)
    {
        switch (*v1)
        {
        // ---- state 0: the zlib/gzip header ----
        case 0:
            if (v1[2] == 0)
            {
                *v1 = 12;
                goto f3_reenter;
            }
            F3_NEEDBITS(0x10);
            if ((v1[2] & 2) != 0 && bitbuf == 35615)
            {
                // gzip: reset the crc, mode 1
                v1[6] = ZlibCrcUpdate(0, 0, 0);
                bitbuf = 0;
                bits = 0;
                *v1 = 1;
                goto f3_reenter;
            }
            v1[4] = 0;
            {
                DWORD *sub = (DWORD *)v1[8];
                if (sub != 0)
                    sub[12] = (DWORD)-1;      // v1[8]+0x30
            }
            if ((v1[2] & 1) == 0 ||
                (((bitbuf >> 8) + ((unsigned char)bitbuf << 8)) % 0x1F) != 0)
            {
                st[6] = (DWORD)"incorrect header check";
                goto f3_err27;
            }
            if ((bitbuf & 0xF) != 8)
            {
                st[6] = (DWORD)"unknown compression method";
                goto f3_err27;
            }
            {
                unsigned int windowBits;
                bitbuf >>= 4;
                windowBits = (bitbuf & 0xF) + 8;
                bits -= 4;
                if (windowBits > v1[9])
                {
                    st[6] = (DWORD)"invalid window size";
                    goto f3_err27;
                }
                v1[5] = 1u << windowBits;
                v1[6] = ZlibAdler32(0, 0, 0);
                st[12] = v1[6];
                *v1 = (~((bitbuf >> 8) & 0xFF) & 2u) | 9u;
                bitbuf = 0;
                bits = 0;
                goto f3_reenter;
            }

        // ---- state 1: the gzip header ----
        case 1:
            F3_NEEDBITS(0x10);
            v1[4] = bitbuf;
            if ((unsigned char)bitbuf != 8)
            {
                st[6] = (DWORD)"unknown compression method";
                goto f3_err27;
            }
            if ((bitbuf & 0xE000) != 0)
            {
                st[6] = (DWORD)"unknown header flags set";
                goto f3_err27;
            }
            {
                DWORD *sub = (DWORD *)v1[8];
                if (sub != 0)
                    *sub = (bitbuf & 0x100) != 0;
            }
            bitbuf = 0;
            bits = 0;
            *v1 = 2;
            // fall through

        // ---- state 2: the gzip header time ----
        case 2:
            F3_NEEDBITS(0x20);
            {
                DWORD *sub = (DWORD *)v1[8];
                if (sub != 0)
                    sub[1] = bitbuf;          // v1[8]+0x04
            }
            bitbuf = 0;
            bits = 0;
            *v1 = 3;
            // fall through

        // ---- state 3: the gzip extra flags / os ----
        case 3:
            F3_NEEDBITS(0x10);
            {
                DWORD *sub = (DWORD *)v1[8];
                if (sub != 0)
                {
                    sub[2] = (unsigned char)bitbuf;       // v1[8]+0x08
                    sub[3] = (bitbuf >> 8) & 0xFF;        // v1[8]+0x0C
                }
            }
            bitbuf = 0;
            bits = 0;
            *v1 = 4;
            // fall through

        // ---- state 4: the gzip name length ----
        case 4:
            if ((v1[4] & 0x400) != 0)
            {
                F3_NEEDBITS(0x10);
                v1[16] = bitbuf;
                {
                    DWORD *sub = (DWORD *)v1[8];
                    if (sub != 0)
                        sub[5] = bitbuf;      // v1[8]+0x14
                }
                bitbuf = 0;
                bits = 0;
            }
            else
            {
                DWORD *sub = (DWORD *)v1[8];
                if (sub != 0)
                    sub[4] = 0;               // v1[8]+0x10
            }
            *v1 = 5;
            // fall through

        // ---- state 5: the 0x400 comment / extra copy ----
        case 5:
            if ((v1[4] & 0x400) != 0)
            {
                unsigned int n = v1[16];
                unsigned int destSize = n;
                if (n > availIn)
                {
                    n = availIn;
                    destSize = availIn;
                }
                if (n != 0)
                {
                    DWORD *sub = (DWORD *)v1[8];
                    if (sub != 0)
                    {
                        char *buf = (char *)sub[4];       // v1[8]+0x10
                        if (buf != 0)
                        {
                            unsigned int cap = sub[6];    // v1[8]+0x18
                            unsigned int off = sub[5] - v1[16];
                            if (n + off > cap)
                                n = cap - off;
                            memcpy_s(buf + off, n, src, n);
                            n = destSize;
                        }
                    }
                    if ((v1[4] & 0x200) != 0)
                    {
                        v1[6] = ZlibCrcUpdate(v1[6], destSize, src);
                        n = destSize;
                    }
                    availIn -= n;
                    src += n;
                    v1[16] -= n;
                }
                if (v1[16] != 0)
                    goto f3_need_more;
            }
            v1[16] = 0;
            *v1 = 6;
            // fall through

        // ---- state 6: the 0x800 extra field string ----
        case 6:
            if ((v1[4] & 0x800) != 0)
            {
                if (availIn == 0)
                    goto f3_need_more;
                {
                    unsigned int idx = 0;
                    unsigned int consumed;
                    unsigned char lastByte;
                    for (;;)
                    {
                        unsigned char ch = src[idx];
                        consumed = idx + 1;
                        lastByte = ch;
                        {
                            DWORD *sub = (DWORD *)v1[8];
                            if (sub != 0)
                            {
                                char *buf = (char *)sub[7];    // v1[8]+0x1C
                                if (buf != 0)
                                {
                                    unsigned int len = v1[16];
                                    if (len < sub[8])          // v1[8]+0x20
                                    {
                                        buf[len] = (char)ch;
                                        ++v1[16];
                                    }
                                }
                            }
                        }
                        if (lastByte == 0)
                            break;
                        idx = consumed;
                        if (!(consumed < availIn))
                            break;
                    }
                    if ((v1[4] & 0x200) != 0)
                        v1[6] = ZlibCrcUpdate(v1[6], consumed, src);
                    availIn -= consumed;
                    src += consumed;
                    if (lastByte != 0)
                        goto f3_need_more;
                }
            }
            else
            {
                DWORD *sub = (DWORD *)v1[8];
                if (sub != 0)
                    sub[7] = 0;               // v1[8]+0x1C
            }
            v1[16] = 0;
            *v1 = 7;
            // fall through

        // ---- state 7: the 0x1000 file-name string ----
        case 7:
            if ((v1[4] & 0x1000) != 0)
            {
                if (availIn == 0)
                    goto f3_need_more;
                {
                    unsigned int idx = 0;
                    unsigned int consumed;
                    unsigned char lastByte;
                    for (;;)
                    {
                        unsigned char ch = src[idx];
                        consumed = idx + 1;
                        lastByte = ch;
                        {
                            DWORD *sub = (DWORD *)v1[8];
                            if (sub != 0)
                            {
                                char *buf = (char *)sub[9];    // v1[8]+0x24
                                if (buf != 0)
                                {
                                    unsigned int len = v1[16];
                                    if (len < sub[10])         // v1[8]+0x28
                                    {
                                        buf[len] = (char)ch;
                                        ++v1[16];
                                    }
                                }
                            }
                        }
                        if (lastByte == 0)
                            break;
                        idx = consumed;
                        if (!(consumed < availIn))
                            break;
                    }
                    if ((v1[4] & 0x200) != 0)
                        v1[6] = ZlibCrcUpdate(v1[6], consumed, src);
                    availIn -= consumed;
                    src += consumed;
                    if (lastByte != 0)
                        goto f3_need_more;
                }
            }
            else
            {
                DWORD *sub = (DWORD *)v1[8];
                if (sub != 0)
                    sub[9] = 0;               // v1[8]+0x24
            }
            *v1 = 8;
            // fall through

        // ---- state 8: the gzip header crc ----
        case 8:
            if ((v1[4] & 0x200) != 0)
            {
                F3_NEEDBITS(0x10);
                if (bitbuf != (unsigned short)v1[6])
                {
                    st[6] = (DWORD)"header crc mismatch";
                    goto f3_err27;
                }
                bitbuf = 0;
                bits = 0;
            }
            {
                DWORD *sub = (DWORD *)v1[8];
                if (sub != 0)
                {
                    sub[11] = (v1[4] >> 9) & 1;   // v1[8]+0x2C
                    sub[12] = 1;                  // v1[8]+0x30
                }
            }
            v1[6] = ZlibCrcUpdate(0, 0, 0);
            st[12] = v1[6];
            *v1 = 11;
            goto f3_reenter;

        // ---- state 9: the gzip dictionary check word ----
        case 9:
            F3_NEEDBITS(0x20);
            {
                unsigned int check = ((bitbuf >> 8) & 0xFF00) +
                    (((bitbuf << 16) + (bitbuf & 0xFF00)) << 8) +
                    ((bitbuf >> 24) & 0xFF);
                v1[6] = check;
                st[12] = check;
                bitbuf = 0;
                bits = 0;
                *v1 = 10;
            }
            // fall through

        // ---- state 10: the dictionary-check tail ----
        case 10:
            if (v1[3] == 0)
            {
                st[3] = (DWORD)dst;
                st[0] = (DWORD)src;
                st[4] = availOut;
                st[1] = availIn;
                v1[15] = bits;
                v1[14] = bitbuf;
                return 2;
            }
            v1[6] = ZlibAdler32(0, 0, 0);
            st[12] = v1[6];
            *v1 = 11;
            // fall through

        // ---- states 11/12: the block header ----
        case 11:
        case 12:
            if (v1[1] != 0)
            {
                unsigned int drop = bits & 7;
                bitbuf >>= drop;
                bits -= drop;
                *v1 = 24;
                goto f3_reenter;
            }
            F3_NEEDBITS(3);
            {
                unsigned int b = bitbuf;
                unsigned int b1 = bitbuf >> 1;
                unsigned int nb = bits - 1;
                v1[1] = b & 1;
                switch (b1 & 3)
                {
                case 0:
                    bitbuf = b1 >> 2; *v1 = 13; bits = nb - 2;
                    break;
                case 1:
                    ZlibSetFixedTrees(v1);
                    bitbuf = b1 >> 2; *v1 = 18; bits = nb - 2;
                    break;
                case 2:
                    bitbuf = b1 >> 2; *v1 = 15; bits = nb - 2;
                    break;
                default:
                    st[6] = (DWORD)"invalid block type";
                    *v1 = 27; bitbuf = b1 >> 2; bits = nb - 2;
                    break;
                }
            }
            goto f3_reenter;

        // ---- state 13: the stored block lengths ----
        case 13:
            {
                unsigned int drop = bits & 7;
                bits -= drop;
                bitbuf >>= drop;
                F3_NEEDBITS(0x20);
                {
                    unsigned int nlen = bitbuf & 0xFFFF;
                    if (nlen != ((~bitbuf) >> 16))
                    {
                        st[6] = (DWORD)"invalid stored block lengths";
                        goto f3_err27;
                    }
                    bitbuf = 0;
                    v1[16] = nlen;
                    bits = 0;
                    *v1 = 14;
                }
            }
            // fall through

        // ---- state 14: the stored block copy ----
        case 14:
            {
                unsigned int n = v1[16];
                if (n == 0)
                {
                    *v1 = 11;
                    goto f3_reenter;
                }
                if (n > availIn)
                    n = availIn;
                if (n > availOut)
                    n = availOut;
                if (n == 0)
                    goto f3_need_more;
                memcpy_s(dst, n, src, n);
                availIn -= n;
                availOut -= n;
                dst += n;
                src += n;
                v1[16] -= n;
                goto f3_reenter;
            }

        // ---- state 15: the dynamic block header ----
        case 15:
            F3_NEEDBITS(0xE);
            {
                unsigned int hlit = (bitbuf & 0x1F) + 257;
                unsigned int hdist = ((bitbuf >> 5) & 0x1F) + 1;
                unsigned int hclen = ((bitbuf >> 10) & 0xF) + 4;
                v1[24] = hlit;
                v1[25] = hdist;
                v1[23] = hclen;
                bitbuf >>= 14;
                bits -= 14;
                if (hlit > 0x11E || hdist > 0x1E)
                {
                    st[6] = (DWORD)"too many length or distance symbols";
                    goto f3_err27;
                }
                v1[26] = 0;
                *v1 = 16;
            }
            // fall through

        // ---- state 16: the code-lengths tree ----
        case 16:
            {
                const unsigned short *order = g_ZlibHCLenOrder;
                unsigned short *lens = (unsigned short *)(v1 + 28);  // v1+0x70
                if (v1[26] < (unsigned int)v1[23])
                {
                    while (bits >= 3)
                    {
                    f3_lbl155:
                        lens[order[v1[26]++]] = (unsigned short)(bitbuf & 7);
                        bitbuf >>= 3;
                        bits -= 3;
                        if (v1[26] >= (unsigned int)v1[23])
                            goto f3_lbl156;
                    }
                    while (availIn != 0)
                    {
                        unsigned int t = *src << bits;
                        --availIn;
                        bits += 8;
                        ++src;
                        bitbuf += t;
                        if (bits >= 3)
                            goto f3_lbl155;
                    }
                    goto f3_need_more;
                }
            f3_lbl156:
                while ((unsigned int)v1[26] < 0x13)
                    lens[order[v1[26]++]] = 0;
                v1[27] = (DWORD)(v1 + 332);    // heap slot = v1+0x530
                v1[19] = (DWORD)(v1 + 332);    // lencode
                v1[21] = 7;                    // lenbits
                result = ZlibHuftBuild((unsigned int **)&v1[27], (unsigned int *)&v1[21], 0, lens, 19,
                                       (unsigned short *)(v1 + 188));
                if (result != 0)
                {
                    st[6] = (DWORD)"invalid code lengths set";
                    goto f3_err27;
                }
                v1[26] = 0;
                *v1 = 17;
            }
            // fall through

        // ---- state 17: the literal/lengths + distances trees ----
        case 17:
            if (v1[26] < (unsigned int)(v1[24] + v1[25]))
            {
                unsigned short *lens = (unsigned short *)(v1 + 28);  // v1+0x70
                for (;;)
                {
                    unsigned int entry =
                        *(const unsigned int *)((char *)v1[19] +
                            4 * (bitbuf & ((1u << v1[21]) - 1)));
                    while (((entry >> 8) & 0xFF) > bits)
                    {
                        if (availIn == 0)
                            goto f3_need_more;
                        {
                            unsigned int t = *src << bits;
                            --availIn;
                            bits += 8;
                            ++src;
                            bitbuf += t;
                        }
                        entry = *(const unsigned int *)((char *)v1[19] +
                            4 * (bitbuf & ((1u << v1[21]) - 1)));
                    }
                    {
                        unsigned int symbol = (entry >> 16) & 0xFFFF;
                        unsigned int opBits = (entry >> 8) & 0xFF;
                        if (symbol >= 0x10)
                        {
                            unsigned int repeat;
                            unsigned int fill;
                            if (symbol == 16)
                            {
                                unsigned int prevIdx;
                                F3_NEEDBITS(opBits + 2);
                                prevIdx = v1[26];
                                bitbuf >>= opBits;
                                bits -= opBits;
                                if (prevIdx == 0)
                                {
                                    st[6] = (DWORD)"invalid bit length repeat";
                                    goto f3_err27;
                                }
                                fill = lens[prevIdx - 1];
                                repeat = (bitbuf & 3) + 3;
                                bitbuf >>= 2;
                                bits -= 2;
                            }
                            else
                            {
                                unsigned int shifted;
                                unsigned int consume;
                                if (symbol == 17)
                                    consume = 3;
                                else
                                    consume = 7;
                                F3_NEEDBITS(opBits + consume);
                                shifted = bitbuf >> opBits;
                                if (symbol == 17)
                                {
                                    repeat = (shifted & 7) + 3;
                                    bitbuf = shifted >> 3;
                                }
                                else
                                {
                                    repeat = (shifted & 0x7F) + 11;
                                    bitbuf = shifted >> 7;
                                }
                                bits -= opBits + consume;
                                fill = 0;
                            }
                            if (repeat + v1[26] > (unsigned int)(v1[24] + v1[25]))
                            {
                                st[6] = (DWORD)"invalid bit length repeat";
                                goto f3_err27;
                            }
                            for (; repeat != 0; ++v1[26])
                            {
                                --repeat;
                                lens[v1[26]] = (unsigned short)fill;
                            }
                        }
                        else
                        {
                            F3_NEEDBITS(opBits);
                            bitbuf >>= opBits;
                            bits -= opBits;
                            lens[v1[26]++] = (unsigned short)symbol;
                        }
                    }
                    if (v1[26] >= (unsigned int)(v1[24] + v1[25]))
                        break;
                }
            }
            if (*v1 == 27)
                goto f3_reenter;
            v1[27] = (DWORD)(v1 + 332);    // heap slot = v1+0x530
            v1[19] = (DWORD)(v1 + 332);    // lencode
            {
                unsigned int hlit = v1[24];
                v1[21] = 9;                // lenbits
                result = ZlibHuftBuild((unsigned int **)&v1[27], (unsigned int *)&v1[21], 1,
                                       (unsigned short *)(v1 + 28), (int)hlit,
                                       (unsigned short *)(v1 + 188));
                if (result != 0)
                {
                    st[6] = (DWORD)"invalid literal/lengths set";
                    goto f3_err27;
                }
            }
            {
                unsigned int hdist = v1[25];
                const unsigned short *distLens =
                    (const unsigned short *)((char *)v1 + 2 * v1[24] + 112);
                v1[20] = v1[27];           // distcode = the heap slot
                v1[22] = 6;                // distbits
                result = ZlibHuftBuild((unsigned int **)&v1[27], (unsigned int *)&v1[22], 2, distLens,
                                       (int)hdist, (unsigned short *)(v1 + 188));
                if (result != 0)
                {
                    st[6] = (DWORD)"invalid distances set";
                    goto f3_err27;
                }
            }
            *v1 = 18;
            // fall through

        // ---- state 18: the LEN/DIST decode (the inffast re-entry) ----
        case 18:
            if (availIn >= 6 && availOut >= 0x102)
            {
                st[4] = availOut;
                st[3] = (DWORD)dst;
                st[0] = (DWORD)src;
                st[1] = availIn;
                v1[14] = bitbuf;
                v1[15] = bits;
                ZlibInflateFast(st, origAvailOut);
                src = (unsigned char *)st[0];
                bitbuf = v1[14];
                bits = v1[15];
                dst = (unsigned char *)st[3];
                availIn = st[1];
                availOut = st[4];
                goto f3_reenter;
            }
            {
                unsigned int entry =
                    *(const unsigned int *)((char *)v1[19] +
                        4 * (bitbuf & ((1u << v1[21]) - 1)));
                while (((entry >> 8) & 0xFF) > bits)
                {
                    if (availIn == 0)
                        goto f3_need_more;
                    {
                        unsigned int t = *src << bits;
                        --availIn;
                        bits += 8;
                        ++src;
                        bitbuf += t;
                    }
                    entry = *(const unsigned int *)((char *)v1[19] +
                        4 * (bitbuf & ((1u << v1[21]) - 1)));
                }
                if ((entry & 0xFF) != 0 && (entry & 0xF0) == 0)
                {
                    unsigned int flagsOld = entry & 0xFF;
                    unsigned int opBitsOld = (entry >> 8) & 0xFF;
                    unsigned int val = (entry >> 16) & 0xFFFF;
                    unsigned int entry2 =
                        *(const unsigned int *)((char *)v1[19] +
                            4 * (val + ((bitbuf &
                                ((1u << (flagsOld + opBitsOld)) - 1))
                                >> opBitsOld)));
                    while (opBitsOld + ((entry2 >> 8) & 0xFF) > bits)
                    {
                        if (availIn == 0)
                            goto f3_need_more;
                        {
                            unsigned int t = *src << bits;
                            --availIn;
                            bits += 8;
                            ++src;
                            bitbuf += t;
                        }
                        entry2 = *(const unsigned int *)((char *)v1[19] +
                            4 * (val + ((bitbuf &
                                ((1u << (flagsOld + opBitsOld)) - 1))
                                >> opBitsOld)));
                    }
                    entry = entry2;
                    bitbuf >>= opBitsOld;
                    bits -= opBitsOld;
                }
                bitbuf >>= (char)(entry >> 8);
                bits -= (entry >> 8) & 0xFF;
                v1[16] = (entry >> 16) & 0xFFFF;
                if ((entry & 0xFF) == 0)
                {
                    *v1 = 23;
                    goto f3_reenter;
                }
                if ((entry & 0x20) != 0)
                {
                    *v1 = 11;
                    goto f3_reenter;
                }
                if ((entry & 0x40) != 0)
                {
                    st[6] = (DWORD)"invalid literal/length code";
                    goto f3_err27;
                }
                v1[18] = entry & 0xF;
                *v1 = 19;
            }
            goto f3_reenter;

        // ---- state 19: the length extra bits ----
        case 19:
            {
                unsigned int extra = v1[18];
                if (extra != 0)
                {
                    F3_NEEDBITS(extra);
                    v1[16] += bitbuf & ((1u << extra) - 1);
                    bitbuf >>= extra;
                    bits -= extra;
                }
                *v1 = 20;
            }
            goto f3_reenter;

        // ---- state 20: the distance tree ----
        case 20:
            {
                unsigned int entry =
                    *(const unsigned int *)((char *)v1[20] +
                        4 * (bitbuf & ((1u << v1[22]) - 1)));
                while (((entry >> 8) & 0xFF) > bits)
                {
                    if (availIn == 0)
                        goto f3_need_more;
                    {
                        unsigned int t = *src << bits;
                        --availIn;
                        bits += 8;
                        ++src;
                        bitbuf += t;
                    }
                    entry = *(const unsigned int *)((char *)v1[20] +
                        4 * (bitbuf & ((1u << v1[22]) - 1)));
                }
                if ((entry & 0xF0) == 0)
                {
                    unsigned int flagsOld = entry & 0xFF;
                    unsigned int opBitsOld = (entry >> 8) & 0xFF;
                    unsigned int val = (entry >> 16) & 0xFFFF;
                    unsigned int entry2 =
                        *(const unsigned int *)((char *)v1[20] +
                            4 * (val + ((bitbuf &
                                ((1u << (flagsOld + opBitsOld)) - 1))
                                >> opBitsOld)));
                    while (opBitsOld + ((entry2 >> 8) & 0xFF) > bits)
                    {
                        if (availIn == 0)
                            goto f3_need_more;
                        {
                            unsigned int t = *src << bits;
                            --availIn;
                            bits += 8;
                            ++src;
                            bitbuf += t;
                        }
                        entry2 = *(const unsigned int *)((char *)v1[20] +
                            4 * (val + ((bitbuf &
                                ((1u << (flagsOld + opBitsOld)) - 1))
                                >> opBitsOld)));
                    }
                    entry = entry2;
                    bitbuf >>= opBitsOld;
                    bits -= opBitsOld;
                }
                bitbuf >>= (char)(entry >> 8);
                bits -= (entry >> 8) & 0xFF;
                if ((entry & 0x40) != 0)
                {
                    st[6] = (DWORD)"invalid distance code";
                    goto f3_err27;
                }
                v1[17] = (entry >> 16) & 0xFFFF;
                v1[18] = entry & 0xF;
                *v1 = 21;
            }
            goto f3_reenter;

        // ---- state 21: the distance extra bits ----
        case 21:
            {
                unsigned int extra = v1[18];
                if (extra != 0)
                {
                    F3_NEEDBITS(extra);
                    v1[17] += bitbuf & ((1u << extra) - 1);
                    bitbuf >>= extra;
                    bits -= extra;
                }
                if (v1[17] > origAvailOut + v1[11] - availOut)
                {
                    st[6] = (DWORD)"invalid distance too far back";
                    goto f3_err27;
                }
                *v1 = 22;
            }
            goto f3_reenter;

        // ---- state 22: the match copy ----
        case 22:
            if (availOut == 0)
                goto f3_need_more;
            {
                unsigned int dist = v1[17];
                unsigned int written = origAvailOut - availOut;
                unsigned char *p;
                unsigned int copyLen;
                unsigned int lenField;
                if (dist <= written)
                {
                    p = dst - dist;
                    copyLen = v1[16];
                    lenField = v1[16];
                }
                else
                {
                    unsigned int excess = dist - written;
                    unsigned int winLow = v1[12];
                    if (excess <= winLow)
                        p = (unsigned char *)(winLow + v1[13]) - excess;
                    else
                    {
                        excess -= winLow;
                        p = (unsigned char *)(v1[10] + v1[13]) - excess;
                    }
                    lenField = v1[16];
                    copyLen = excess;
                    if (copyLen > lenField)
                        copyLen = lenField;
                }
                if (copyLen > availOut)
                    copyLen = availOut;
                availOut -= copyLen;
                {
                    unsigned int remaining = lenField - copyLen;
                    unsigned char *q = dst;
                    v1[16] = remaining;
                    do
                    {
                        *q++ = *p++;
                    } while (--copyLen != 0);
                    dst = q;
                }
                if (v1[16] == 0)
                    *v1 = 18;
                goto f3_reenter;
            }

        // ---- state 23: the literal output ----
        case 23:
            if (availOut == 0)
                goto f3_need_more;
            *dst = (unsigned char)(v1[16] & 0xFF);
            --availOut;
            ++dst;
            *v1 = 18;
            goto f3_reenter;

        // ---- state 24: the trailer accumulate ----
        case 24:
            if (v1[2] != 0)
            {
                F3_NEEDBITS(0x20);
                st[5] += origAvailOut - availOut;
                v1[7] += origAvailOut - availOut;
                bitbuf = 0;
                if (origAvailOut != availOut)
                {
                    v1[6] = 0;
                    st[12] = 0;
                }
                origAvailOut = availOut;
                bits = 0;
            }
            *v1 = 25;
            // fall through

        // ---- state 25: the length check ----
        case 25:
            if (v1[2] == 0 || v1[4] == 0)
                goto f3_lbl282;
            F3_NEEDBITS(0x20);
            if (bitbuf != v1[7])
            {
                st[6] = (DWORD)"incorrect length check";
                goto f3_err27;
            }
            bitbuf = 0;
            bits = 0;
        f3_lbl282:
            *v1 = 26;
            // fall through

        // ---- state 26: the stream end ----
        case 26:
            result = 1;
            goto f3_need_more;

        // ---- state 27: the error ----
        case 27:
            result = -3;
            goto f3_need_more;

        // ---- state 28: the window-alloc failure ----
        case 28:
            return -4;

        default:
            return -2;
        }
    f3_err27:
        *v1 = 27;
    f3_reenter:
        if ((unsigned int)*v1 > 0x1C)
            return -2;
    }

f3_need_more:
    st[3] = (DWORD)dst;
    st[4] = availOut;
    st[0] = (DWORD)src;
    st[1] = availIn;
    v1[14] = bitbuf;
    v1[15] = bits;
    if ((v1[10] == 0 && (*v1 >= 24 || origAvailOut == st[4])) ||
        ZlibWindowUpdate(origAvailOut, st) == 0)
    {
        unsigned int dIn = initialAvailIn - st[1];
        unsigned int dOut = origAvailOut - st[4];
        st[2] += dIn;
        st[5] += dOut;
        v1[7] += dOut;
        if (v1[2] != 0 && dOut != 0)
        {
            v1[6] = 0;
            st[12] = 0;
        }
        st[11] = v1[15] + (DWORD)(*v1 != 11 ? 0 : 0x80) +
                 (DWORD)(v1[1] != 0 ? 0x40 : 0);
        if (dIn != 0 || dOut != 0)
            return result;
        if (result == 0)
            return -5;
        return result;
    }
    *v1 = 28;
    return -4;
}

//  ZlibCompressorCopy  (sub_1_18A4D60, 0x18A4D70 - 0x18A4E0F) -- the
//  compressor copy (thiscall + retn 0x14): flush + re-init the stream when
//  the state word is not 2, store the src/dst pair, run the deflate core and
//  report the consumed / produced word counts in the out block.
//  Non-static: shared with BankRecordMaterialize (engine/gamemain_gui.cpp).
void *ZlibCompressorCopy(void *comp, void *out, void *srcData, int srcLen,
                         void *dstData, int dstLen)
{
    DWORD *c = (DWORD *)comp;
    int state = c[1];
    if (state != 2)
    {
        if (state - 1 == 0)
            ZlibFlushDeflate((char *)comp + 8);
        else if (state - 2 == 0)
            ZlibFlushInflate((char *)comp + 8);
        ZlibStreamInit("1.2.3", 0x2F, (char *)comp + 8, 0x38);
    }
    c[1] = 2;
    if (srcLen != 0 && dstLen != 0)
    {
        c[2] = (DWORD)srcData;
        c[3] = srcLen;
        c[5] = (DWORD)dstData;
        c[6] = dstLen;
        ZlibDeflateCore((char *)comp + 8);
        ((int *)out)[0] = srcLen - (int)c[3];
        ((int *)out)[1] = dstLen - (int)c[6];
        return out;
    }
    ((int *)out)[0] = 0;
    ((int *)out)[1] = 0;
    return out;
}

// ---- the small vtable thunks (the original's 3-6 byte slots) ----

static int ParserFormatKindBase(void)   { return 2; }   // 0x14734B0: IParser vt[0]
static int ParserFormatKindXml(void)    { return 1; }   // 0x14737D0: CReadXMLLogic vt[0]
static int ParserFormatKindBinary(void) { return 0; }   // 0x1473850: CReadBinaryLogic vt[0]
static int SerialisationSlotZero(void)  { return 0; }   // 0x14734C0..F0 / 0x14737C0 / 0x1473830 / 0x1473840
static void *SerialisationSlotSelf(void *obj) { return obj; }   // 0x14737B0
static void SerialisationNullSlot(void) { }             // nullsub_162 (0x6148C0)

//  0x146F530 / 0x146F540: the binary logic's vt[6] / vt[7] -- both "mov al,1"
//  (every element trivially matches / pops).  0x146F520: the binary vt[16]
//  error object (this+0x14, the embedded CStringStream).
static char WINAPI BinaryReadTagTrue(void *obj, const char *tag)
{
    (void)obj; (void)tag;
    return 1;
}

static char WINAPI BinaryEndTagTrue(void *obj)
{
    (void)obj;
    return 1;
}

static void *BinaryErrorSlot(void *obj)
{
    return (char *)obj + 0x14;
}

// ---- the CReadXMLLogic / CReadBinaryLogic reader methods ----

//  SerialReadTag / SerialEndTag / SerialErrorObject -- the shared vt[6] /
//  vt[7] / vt[16] dispatch helpers the logic methods and the section chain
//  use (the format-kind slot 0 accessor drives ReadVersionToken).
static char SerialReadTag(void *logic, const char *name)
{
    return ((char (WINAPI *)(void *, const char *))F3_VT(logic)[6])(logic, name);
}

static char SerialEndTag(void *logic)
{
    return ((char (WINAPI *)(void *))F3_VT(logic)[7])(logic);
}

static void *SerialErrorObject(void *logic)
{
    return ((void *(WINAPI *)(void *))F3_VT(logic)[16])(logic);
}

static void TagNodeRelease(void *objArg);

//  XmlReadTag  (sub_1_1471790, 0x14717A0 - 0x1471962) -- CReadXMLLogic vt[6]
//  (thiscall + retn 4): descend the CTagCreator's tag tree.  With no current
//  tag it matches (or installs) the root; inside a tag it looks the name up in
//  the current tag's child CMap (the child block's mapbase at +4, the block
//  itself as the comparator) and installs the hit.  The "Could not find" / \
//  "Cannot pop" errors go through vt[16] + the ErrorAppend chain.
static char WINAPI XmlReadTag(void *obj, const char *name)
{
    DWORD *o = (DWORD *)obj;
    DWORD **tc = (DWORD **)(o + 9);              // +0x24: the CTagCreator
    if (tc == 0)
        return 0;
    DWORD *cur = tc[2];                          // the current tag
    if (cur != 0)
    {
        // ---- inside a tag: find the named child ----
        DWORD *childBlock = (DWORD *)cur[8];     // cur + 0x20: the child block
        if (childBlock == 0)
            goto noChildren;
        DWORD *firstNode = (DWORD *)MapFirstNode(childBlock + 1);   // childBlock + 4
        if (firstNode == 0 || firstNode[0] == 0)
            goto noChildren;
        F3SharedBuffer *keySlot = 0;
        SetSharedSlot(&keySlot, name, -1);
        DWORD *found = (DWORD *)MapLookupNode(childBlock + 1, childBlock, &keySlot, &keySlot);
        DWORD *hit = (found != 0) ? (DWORD *)found[0] : 0;
        ReleaseSharedSlot(&keySlot);
        if (hit != 0)
        {
            tc[2] = hit;
            return 1;
        }
        if (o[5] != 0)
        {
            // "Could not find tag '<name>' (first valid child is '<first>')"
            DWORD *first2 = (DWORD *)MapFirstNode(childBlock + 1);
            F3SharedBuffer **firstSlot = (first2 != 0) ? (F3SharedBuffer **)first2[0] : 0;
            void *err = SerialErrorObject(obj);
            ErrorAppendAnsi(err, "Could not find tag '");
            ErrorAppendAnsi(err, name);
            ErrorAppendAnsi(err, "' (first valid child is '");
            ErrorAppendSlot(err, firstSlot);
        }
        return 0;
noChildren:
        if (o[5] != 0)
        {
            void *err = SerialErrorObject(obj);
            ErrorAppendAnsi(err, "Could not find tag '");
            ErrorAppendAnsi(err, name);
            ErrorAppendAnsi(err, "' (No children)");
        }
        return 0;
    }
    // ---- no current tag: the root match ----
    DWORD *root = tc[1];
    if (root == 0)
    {
        tc[2] = 0;
        return 1;
    }
    F3SharedBuffer **nameSlot = (F3SharedBuffer **)root[0];
    const char *rootName = (nameSlot != 0) ? (const char *)*nameSlot : "";
    if (_stricmp(rootName, name) == 0)
    {
        tc[2] = root;
        return 1;
    }
    if (o[5] != 0)
    {
        // "Could not find root tag '<name>' (actual XML root is '<root>')"
        void *err = SerialErrorObject(obj);
        ErrorAppendAnsi(err, "Could not find root tag '");
        ErrorAppendAnsi(err, name);
        ErrorAppendAnsi(err, "' (actual XML root is '");
        ErrorAppendSlot(err, (F3SharedBuffer **)root);
        ErrorAppendAnsi(err, "')");
    }
    return 0;
}

//  XmlEndTag  (sub_1_14727A0, 0x14727B0 - 0x147287C) -- CReadXMLLogic vt[7]
//  (thiscall): pop the current tag -- unless the state byte (logic+0x10) is
//  clear and it still has children ("Cannot pop, still has children" error)
//  -- reinstall the parent as current, release the popped tag and free it.
static char WINAPI XmlEndTag(void *obj)
{
    DWORD *o = (DWORD *)obj;
    if (o[9] == 0)
        return 0;
    DWORD *cur = (DWORD *)((DWORD *)o[9])[2];
    if (cur == 0)
    {
        if (o[5] != 0)
        {
            void *err = SerialErrorObject(obj);
            ErrorAppendAnsi(err, "Internal error in XML parser or serialisation wrapping code");
        }
        return 0;
    }
    if (*((BYTE *)o + 16) == 0)
    {
        DWORD *childBlock = (DWORD *)cur[8];
        if (childBlock != 0)
        {
            DWORD *firstNode = (DWORD *)MapFirstNode(childBlock + 1);
            if (firstNode != 0 && firstNode[0] != 0)
            {
                if (o[5] != 0)
                {
                    DWORD *v7 = (DWORD *)MapFirstNode(childBlock + 1);
                    F3SharedBuffer **firstSlot = (v7 != 0) ? (F3SharedBuffer **)v7[0] : 0;
                    void *err = SerialErrorObject(obj);
                    ErrorAppendAnsi(err, "Cannot pop, still has children (first is '");
                    ErrorAppendSlot(err, firstSlot);
                    ErrorAppendAnsi(err, "')");
                }
                return 0;
            }
        }
    }
    ((DWORD *)o[9])[2] = cur[3];                 // the parent becomes current
    if (cur == (DWORD *)((DWORD *)o[9])[1])
        ((DWORD *)o[9])[1] = 0;                  // popping the root clears it
    TagNodeRelease(cur);
    LHFree(cur);
    return 1;
}

//  XmlReadUnsigned  (sub_1_146FF80, 0x146FF90 - 0x1470055) -- CReadXMLLogic
//  vt[8] (thiscall + retn 4): sscanf_s the current tag's data slot into the
//  out word, reporting "Could not convert '<slot>' into unsigned int".
static char WINAPI XmlReadUnsigned(void *obj, unsigned int *out)
{
    DWORD *o = (DWORD *)obj;
    if (o[9] == 0)
        return 0;
    DWORD *cur = (DWORD *)((DWORD *)o[9])[2];
    if (cur == 0)
    {
        if (o[5] != 0)
        {
            void *err = SerialErrorObject(obj);
            ErrorAppendAnsi(err, "Internal error in XML parser or serialisation wrapping code");
        }
        return 0;
    }
    F3SharedBuffer **dataSlot = (F3SharedBuffer **)(cur + 1);   // &cur[1]
    F3SharedBuffer *blk = (F3SharedBuffer *)cur[1];
    if (blk == 0 || blk->length == 0)
    {
        if (o[5] != 0)
        {
            void *err = SerialErrorObject(obj);
            ErrorAppendAnsi(err, "Could not convert empty data into signed int");
            return 0;
        }
        return 0;
    }
    const char *s = GetSlotString(dataSlot);
    unsigned int *outLocal = out;
    if (sscanf_s(s, "%u %1s", (int *)out, (char *)&outLocal) == 1)
        return 1;
    if (o[5] == 0)
        return 0;
    void *err = SerialErrorObject(obj);
    ErrorAppendAnsi(err, "Could not convert '");
    ErrorAppendSlot(err, dataSlot);
    ErrorAppendAnsi(err, "' into unsigned int");
    return 0;
}

//  XmlReadStringSlot  (sub_1_146F2E0, 0x146F2F0 - 0x146F32F) -- CReadXMLLogic
//  vt[15] (thiscall + retn 4): CopySharedSlot the current tag's data slot.
static char WINAPI XmlReadStringSlot(void *obj, F3SharedBuffer **outSlot)
{
    DWORD *o = (DWORD *)obj;
    if (o[9] == 0)
        return 0;
    DWORD *cur = (DWORD *)((DWORD *)o[9])[2];
    if (cur == 0)
    {
        if (o[5] != 0)
        {
            void *err = SerialErrorObject(obj);
            ErrorAppendAnsi(err, "Internal error in XML parser or serialisation wrapping code");
        }
        return 0;
    }
    CopySharedSlot(outSlot, (F3SharedBuffer **)(cur + 1));
    return 1;
}

//  XmlErrorPosition  (sub_1_146F320, 0x146F330 - 0x146F406) -- CReadXMLLogic
//  vt[16] (thiscall): the error-object accessor -- when the error slot and
//  the tag creator are present it resets the slot and builds the
//  "[Line(n), Char(m), Tag 'x']: " prefix by walking the text slot; the
//  returned object's +4 slot is the append target (the embedded CStringStream
//  at +0x18 when the early bail fires).
static void *XmlErrorPosition(void *obj)
{
    DWORD *o = (DWORD *)obj;
    F3SharedBuffer **errSlot = (F3SharedBuffer **)o[5];
    if (errSlot == 0 || o[9] == 0)
        return (void *)(o + 6);                  // +0x18: the embedded CStringStream
    CCharStringAssignAnsi(errSlot, "");
    DWORD cur = ((DWORD *)o[9])[2];
    if (cur != 0)
    {
        errSlot[2] = (F3SharedBuffer *)((DWORD *)cur)[4];
        const char *p = GetSlotString((F3SharedBuffer **)(o + 8));    // +0x20: the text slot
        unsigned int line = 1, col = 1;
        unsigned int count = (unsigned int)errSlot[2];
        while (count != 0)
        {
            if (*p == 13) { line++; col = 1; }
            else if (*p != 10) { col++; }
            ++p;
            --count;
        }
        void *err = errSlot;
        ErrorAppendAnsi(err, "[Line(");
        ErrorAppendUint(err, line);
        ErrorAppendAnsi(err, "), Char(");
        ErrorAppendUint(err, col);
        ErrorAppendAnsi(err, "), Tag '");
        ErrorAppendSlot(err, (F3SharedBuffer **)errSlot[2]);
        ErrorAppendAnsi(err, "']: ");
        return errSlot;
    }
    errSlot[2] = 0;
    return errSlot;
}

//  BinaryReadUnsigned  (sub_1_1470460, 0x1470470 - 0x14704D6) -- CReadBinaryLogic
//  vt[8] (thiscall + retn 4): read four stream bytes through the stream's vt[3]
//  and byte-reverse the word in place.
static char WINAPI BinaryReadUnsigned(void *obj, unsigned int *out)
{
    DWORD *o = (DWORD *)obj;
    void *stream = (void *)o[1];                 // +0x10: the stream
    unsigned int word = 0;
    struct { char *data; unsigned int off; } rd;
    rd.data = (char *)&word;
    rd.off = 0;
    if (((int (WINAPI *)(void *, void *, unsigned int))F3_VT(stream)[3])(stream, &rd, 4) < 0)
        return 0;
    *out = ((word << 24) | ((word & 0xFF00) << 8) | ((word >> 8) & 0xFF00) | ((word >> 24) & 0xFF));
    return 1;
}

//  BinaryReadStringSlot  (sub_1_1470FB0, 0x1470FC0 - 0x14710EC) --
//  CReadBinaryLogic vt[15] (thiscall + retn 4): read the length word through
//  vt[8], bounds-check it against the stream's remaining size, then read the
//  bytes, NUL-terminate and assign them to the out slot.
static char WINAPI BinaryReadStringSlot(void *obj, F3SharedBuffer **outSlot)
{
    DWORD *o = (DWORD *)obj;
    unsigned int len = 0;
    if (((char (WINAPI *)(void *, unsigned int *))F3_VT(obj)[8])(obj, &len) == 0)
        return 0;
    void *stream = (void *)o[1];
    int pos = ((int (WINAPI *)(void *))F3_VT(stream)[6])(stream);
    int end = ((int (WINAPI *)(void *))F3_VT(stream)[7])(stream);
    if (len > (unsigned int)(end - pos))
    {
        int pos2 = ((int (WINAPI *)(void *))F3_VT(stream)[6])(stream);
        unsigned int remain = (unsigned int)(end - pos2);
        void *err = SerialErrorObject(obj);
        ErrorAppendAnsi(err, "A string of ");
        ErrorAppendUint(err, len);
        ErrorAppendAnsi(err, " is in excess of the length of the stream (");
        ErrorAppendUint(err, remain);
        return 0;
    }
    if (len == 0)
    {
        SetSaveGamePath(outSlot, "");
        return 1;
    }
    char *buf = (char *)LHAlloc(len + 1);
    struct { char *data; unsigned int off; } rd;
    rd.data = buf;
    rd.off = 0;
    if (((int (WINAPI *)(void *, void *, unsigned int))F3_VT(stream)[3])(stream, &rd, len) >= 0)
    {
        buf[len] = 0;
        SetSaveGamePath(outSlot, buf);
        if (buf != 0)
            LHFree(buf);
        return 1;
    }
    if (buf != 0)
        LHFree(buf);
    return 0;
}

// ---- the tag-tree family ----

//  ListPairUnlink  (sub_1_1472CA0, 0x1472CB0 - 0x1472D1C) -- the doubly-linked
//  list unlink (thiscall): the node's {prev@+20, next@+24, owner@+28} words
//  are spliced out of the list headed by the object's +0/+4 words, but only
//  when the node's owner word points at the list header.
static void ListPairUnlink(void *obj, void *nodeArg)
{
    DWORD *o = (DWORD *)obj;
    DWORD *n = (DWORD *)nodeArg;
    if (n[7] != (DWORD)o)
        return;
    DWORD *prev = (DWORD *)n[5];
    DWORD *next = (DWORD *)n[6];
    if (prev != 0)
    {
        if (next != 0)
        {
            prev[6] = (DWORD)next;
            next[5] = (DWORD)prev;
        }
        else
        {
            o[1] = (DWORD)prev;
            prev[5] = 0;
        }
        n[5] = 0; n[6] = 0; n[7] = 0;
    }
    else
    {
        if (next != 0)
        {
            o[0] = (DWORD)next;
            next[6] = 0;
        }
        else
        {
            o[0] = 0;
            o[1] = 0;
        }
        n[5] = 0; n[6] = 0; n[7] = 0;
    }
}

//  TagParentUnlink  (sub_1_1473650, 0x1473660 - 0x14736B5) -- unlink a tag
//  node from its parent's child map (thiscall + retn 4): look the node up in
//  the parent's mapbase (the parent+4 CMap header), splice it out and free the
//  wrapper when the links match.
static void TagParentUnlink(void *obj, void *a2)
{
    DWORD *o = (DWORD *)obj;
    DWORD *found = (DWORD *)MapLookupNode(o + 1, o, (void *)a2, (void *)a2);
    if (found[0] == found[1])
    {
        MapNodeUnlinkPair(o + 1, o, found);
        ListPairUnlink(found, a2);
        SerialisationNodeNoop(found + 2);
    }
    LHFree(found);
}

//  TagNodeRelease  (sub_1_1471E80, 0x1471E90 - 0x1471EE1) -- release a tag
//  node (thiscall): clear + free its child map block, unlink it from the
//  parent, and release its three shared slots.
static void TagNodeRelease(void *objArg);

static void TagMapClear(void *obj)
{
    DWORD **o = (DWORD **)obj;
    DWORD **mapbase = o + 1;
    DWORD *first = (DWORD *)MapFirstNode(mapbase);
    if (first != 0)
    {
        DWORD *v4 = (DWORD *)first[0];
        if (v4 != 0)
        {
            do
            {
                TagNodeRelease((void *)v4);
                LHFree(v4);
                DWORD *next = (DWORD *)MapFirstNode(mapbase);
                if (next == 0)
                    break;
                v4 = (DWORD *)next[0];
            } while (v4 != 0);
        }
    }
    o[0] = (DWORD *)0x01B6FF04;                  // &CBase vftable
    MapBufferFree(mapbase);
}

static void TagNodeRelease(void *objArg)
{
    DWORD *o = (DWORD *)objArg;
    if (o[8] != 0)
    {
        TagMapClear((void *)o[8]);
        LHFree((void *)o[8]);
        o[8] = 0;
    }
    if (o[3] != 0)
    {
        TagParentUnlink((void *)((DWORD *)o[3])[8], objArg);
        o[3] = 0;
    }
    ReleaseSharedSlot((F3SharedBuffer **)(o + 2));
    ReleaseSharedSlot((F3SharedBuffer **)(o + 1));
    ReleaseSharedSlot((F3SharedBuffer **)o);
}

// ---- the tag tokenizer ----

//  The four tokenizer internals all live together below `TagCtxExpectChar`:
//  `TagCtxSkipProlog` (sub_150CC00), `TagCtxSkipSpace` (sub_150CBB0),
//  `TagCtxReadChar` / `TagCtxReadName` / `TagCtxReadQuoted` (sub_150C940 /
//  sub_150CA50 / sub_150CB20) and the 1053-byte `TagCtxParseCore`
//  (sub_150CC80), which need the two functions defined here first.

//  TagCtxSkipComments  (sub_1_150C740, 0x150C750 - 0x150C7B3) -- step the
//  parse cursor over every "<!-- ... -->" comment it sits on (thiscall, no
//  stack args).  Bails straight out on end of text (before the ebx push),
//  otherwise, while the cursor is on a "<!--" opener: skip the four-byte
//  opener, then walk forward one char at a time to the "-->" terminator and
//  step over those three chars (running off the end of the text instead
//  records the cursor in the position word, ctx word 3, and stops).  The
//  cursor is re-tested afterwards, so a run of back-to-back comments is
//  skipped in one call.  [BYTE-IDENTICAL] -- no E8 call, no E9 jmp, no 0F 8x
//  long conditional and no absolute / high-VA ref; every branch is a short
//  rel8, so the naked-asm body below reproduces the original's exact 99 bytes
//  (the no-op `lea ecx,[ecx+0]` is emitted raw as the original's three-byte
//  8D 49 00 -- ml would fold it to the two-byte 8D 09 -- which also puts the
//  leading jz's rel8 back on 5Ah).
static __declspec(naked) void TagCtxSkipComments(void)
{
    __asm {
        mov     eax, [ecx+8]
        cmp     byte ptr [eax], 0
        jz      short TCS_out
        push    ebx
        mov     dl, 2Dh                     // '-'
        mov     bl, 3Eh                     // '>'
        _emit   8Dh                         ; the original's 3-byte alignment nop:
        _emit   49h                         ; lea ecx, [ecx + 0] -- ml folds the
        _emit   00h                         ; zero-displacement lea to 8D 09 otherwise
    TCS_loop:
        mov     eax, [ecx+8]
        cmp     byte ptr [eax], 3Ch         // '<'
        jnz     short TCS_pop
        cmp     byte ptr [eax+1], 21h       // '!'
        jnz     short TCS_pop
        cmp     [eax+2], dl
        jnz     short TCS_pop
        cmp     [eax+3], dl
        jnz     short TCS_pop
        add     eax, 4                      // step over "<!--"
        mov     [ecx+8], eax
        cmp     byte ptr [eax], 0
        jz      short TCS_mark
    TCS_scan:
        mov     eax, [ecx+8]
        cmp     [eax], dl
        jnz     short TCS_step
        cmp     [eax+1], dl
        jnz     short TCS_step
        cmp     [eax+2], bl
        jz      short TCS_close
    TCS_step:
        inc     eax
        mov     [ecx+8], eax
        cmp     byte ptr [eax], 0
        jnz     short TCS_scan
    TCS_mark:
        mov     eax, [ecx+8]
        mov     [ecx+0Ch], eax              // the text ran out inside a comment
        jmp     short TCS_retest
    TCS_close:
        add     dword ptr [ecx+8], 3        // step over "-->"
    TCS_retest:
        mov     eax, [ecx+8]
        cmp     byte ptr [eax], 0
        jnz     short TCS_loop
    TCS_pop:
        pop     ebx
    TCS_out:
        ret                                 // (the end-of-text bail skips the pop)
    }
}

//  TagCtxSkipCommentsAt -- the thiscall entry point over the naked body above.
//  A naked `void f(void)` gets no argument set up, so calling it directly leaves
//  ECX holding whatever the preceding CRT call left (the char being consumed, in
//  most of the tokenizer internals) instead of the parse context; dispatching
//  through a __thiscall pointer makes the compiler load the context into ECX at
//  every call site, which is what the original's thiscall body expects.
static void TagCtxSkipCommentsAt(void *obj)
{
    ((void (__thiscall *)(void *))TagCtxSkipComments)(obj);
}

//  TagCtxExpectChar  (sub_1_150C960, 0x150C970 - 0x150CA15) -- consume the
//  character the parse cursor sits on and require it to be `c` (thiscall +
//  retn 4; the parse context in ECX, the expected char on the stack).
//  ctx = {tagCreator, text, text, pos, errorObject}.
//  At end of text nothing is consumed: the error object is reset and rebuilt
//  as "Expecting '<c>', got EOF", the cursor is recorded in the position word
//  (ctx word 3) and 0 is returned.  Otherwise the char is consumed, the cursor
//  advanced and any comments it uncovers skipped (TagCtxSkipComments); a
//  mismatch resets the error object to "Expecting '<c>', got '<x>'" (the
//  position recorded, 0 returned) while a match returns 1.
//  [NOT byte-identical] placement-dependent -- the four relative E8 calls to
//  CCharStringAssignAnsi / ErrorAppendAnsi / ErrorAppendChar and the
//  TagCtxSkipComments call are rebased, and the error strings live at high VAs.
static char TagCtxExpectChar(void *obj, char c)
{
    DWORD *ctx = (DWORD *)obj;
    const char *p = (const char *)ctx[2];
    char got = *p;
    if (got == 0)
    {
        void *err = (void *)ctx[4];
        CCharStringAssignAnsi(err, "");
        ErrorAppendAnsi(err, "Expecting '");
        ErrorAppendChar(err, c);
        ErrorAppendAnsi(err, "', got EOF");
        ctx[3] = ctx[2];
        return 0;
    }
    ctx[2] = (DWORD)(p + 1);
    TagCtxSkipCommentsAt(obj);
    if (got == c)
        return 1;
    {
        void *err = (void *)ctx[4];
        CCharStringAssignAnsi(err, "");
        ErrorAppendAnsi(err, "Expecting '");
        ErrorAppendChar(err, c);
        ErrorAppendAnsi(err, "', got '");
        ErrorAppendChar(err, got);
        ErrorAppendAnsi(err, "'");
        ctx[3] = ctx[2];
    }
    return 0;
}

//  SlotSubstringIndex  (sub_1A00D20, 0x1A00D20 - 0x1A00D5F) -- local static
//  copy of the file-static helper in engine/gamemain_gui.cpp: the slot string's
//  first occurrence index of `sub` (thiscall: the slot in ECX, strstr semantics,
//  -1 when absent).  The tag prolog skipper needs it.
//  [NOT byte-identical] placement-dependent (the relative strstr E8 call).
static int SlotSubstringIndex(F3SharedBuffer **slot, const char *sub)
{
    const char *s = GetSlotString(slot);
    const char *p = (s != NULL) ? strstr(s, sub) : NULL;
    return (p != NULL) ? (int)(p - s) : -1;
}

//  TagCtxSkipSpace  (sub_1_150CBB0, 0x150CBC0 - 0x150CC07) -- step the parse
//  cursor over a run of blanks (thiscall, no stack args).  Inert once an error
//  position (ctx word 3) has been recorded -- the original tests that word
//  before the ebx push.  Otherwise, while the cursor sits on a CRT isspace()
//  blank or an explicit '\n' / '\r', step over the char and skip any comments
//  it uncovers (`TagCtxSkipComments`); the NUL re-test in front of the step is
//  dead (a blank is never NUL) and merely re-enters the loop head, which then
//  falls out.  [NOT byte-identical] placement-dependent -- the relative E8 calls
//  to _isspace and TagCtxSkipComments are rebased.
static void TagCtxSkipSpace(void *obj)
{
    DWORD *ctx = (DWORD *)obj;
    while (ctx[3] == 0)
    {
        char c = *(const char *)ctx[2];
        if (isspace(c) == 0 && c != 10 && c != 13)
            break;
        ctx[2] = (DWORD)((const char *)ctx[2] + 1);
        TagCtxSkipCommentsAt(obj);
    }
}

//  TagCtxSkipProlog  (sub_1_150CC00, 0x150CC10 - 0x150CC87) -- step the parse
//  cursor over the document prolog / processing instruction (thiscall, no
//  stack args; the former `TagCtxScanA` stub).  Runs the inlined strlen first:
//  with at least two chars of text left and either the first char a '<' or the
//  second a '?', the text from the third char on is copied into a scratch slot
//  (SetSharedSlot, size -1) and searched for "?>" -- on a hit the cursor jumps
//  past the terminator (the hit index + 4).  The original's five exits are NOT
//  uniform: the three no-prolog exits (null text, fewer than two chars, neither
//  marker) and the hit exit all fall into the shared 0x150CC74 tail block that
//  runs `TagCtxSkipSpace` then releases the scratch slot, whereas the
//  "?>"-miss exit returns early at 0x150CC6B having only recorded the cursor in
//  the position word -- no blank step there.  The scratch slot is released on
//  every path (uninitialised on the no-prolog ones, modelled null here).
//  [NOT byte-identical] placement-dependent -- the relative E8 calls to
//  SetSharedSlot / SlotSubstringIndex / TagCtxSkipSpace / ReleaseSharedSlot and
//  the 0x1B744A4 "?>" literal.
static void TagCtxSkipProlog(void *obj)
{
    DWORD *ctx = (DWORD *)obj;
    const char *text = (const char *)ctx[2];
    F3SharedBuffer *scratchVar = 0;
    F3SharedBuffer **scratch = &scratchVar;

    if (text == NULL || (int)strlen(text) < 2 || (text[0] != '<' && text[1] != '?'))
    {
        TagCtxSkipSpace(obj);                   // the shared no-prolog tail
        ReleaseSharedSlot(scratch);
        return;
    }

    SetSharedSlot(scratch, text + 2, -1);
    int idx = SlotSubstringIndex(scratch, "?>");
    if (idx < 0)
    {
        ctx[3] = ctx[2];                        // record the miss, no blank step
        ReleaseSharedSlot(scratch);
        return;
    }

    ctx[2] = (DWORD)(text + idx + 4);           // step past the "?>" terminator
    TagCtxSkipSpace(obj);
    ReleaseSharedSlot(scratch);
}

//  TagCtxReadChar  (sub_1_150C940, 0x150C950 - 0x150C967) -- consume the
//  character the parse cursor sits on and return it (thiscall).  At end of
//  text nothing is consumed and 0 comes back; otherwise the cursor advances
//  and any comments the char uncovers are skipped.
//  [NOT byte-identical] placement-dependent -- the relative E8 call to
//  TagCtxSkipComments plus the ebx save.
static char TagCtxReadChar(void *obj)
{
    DWORD *ctx = (DWORD *)obj;
    const char *p = (const char *)ctx[2];
    char c = *p;
    if (c != 0)
    {
        ctx[2] = (DWORD)(p + 1);
        TagCtxSkipCommentsAt(obj);
    }
    return c;
}

//  TagCtxReadName  (sub_1_150CA50, 0x150CA60 - 0x150CAF2) -- read an
//  identifier (thiscall + retn 4: the parse context in ECX, the destination
//  slot on the stack).  Clears the slot, then appends every [A-Za-z0-9_] char
//  the cursor sits on -- stepping over the comments each char uncovers -- and
//  returns 1 when at least one char was taken (the slot's buffer length is the
//  test).  An empty result resets the error object to "Zero length alphanumeric
//  symbol name", records the cursor in the position word and returns 0.
//  [NOT byte-identical] placement-dependent -- the relative E8 calls to
//  SetSaveGamePath / _isalpha / _isdigit / TagCtxSkipComments / SlotAppendChar /
//  CCharStringAssignAnsi plus the 0x1B7446C literal and the ebx / esi / edi
//  saves.
static char TagCtxReadName(void *obj, F3SharedBuffer **outSlot)
{
    DWORD *ctx = (DWORD *)obj;
    SetSaveGamePath(outSlot, "");
    for (;;)
    {
        char c = *(const char *)ctx[2];
        if (isalpha(c) == 0 && isdigit(c) == 0 && c != '_')
            break;
        const char *p = (const char *)ctx[2];
        if (p != NULL)
        {
            ctx[2] = (DWORD)(p + 1);
            TagCtxSkipCommentsAt(obj);
        }
        SlotAppendChar(outSlot, c);
    }
    if (*outSlot != NULL && (*outSlot)->length != 0)
        return 1;
    CCharStringAssignAnsi((void *)ctx[4], "Zero length alphanumeric symbol name");
    ctx[3] = ctx[2];
    return 0;
}

//  TagCtxReadQuoted  (sub_1_150CB20, 0x150CB30 - 0x150CBA0) -- read a quoted
//  run (thiscall + retn 8: the parse context in ECX, the destination slot and
//  the quote char on the stack).  Clears the slot, consumes the opening quote
//  through `TagCtxExpectChar` (0 straight back on a mismatch), then appends
//  every char up to the next occurrence of the quote char (or end of text)
//  before consuming the closing quote the same way -- the return value is
//  whether both quotes were there.  The inner NUL test is the tokenizer's usual
//  dead guard (the loop already stops on the quote).
//  [NOT byte-identical] placement-dependent -- the relative E8 calls to
//  SetSaveGamePath / TagCtxExpectChar x2 / TagCtxSkipComments / SlotAppendChar
//  plus the ebx / esi / edi saves and the setnz tail.
static char TagCtxReadQuoted(void *obj, F3SharedBuffer **outSlot, char quote)
{
    DWORD *ctx = (DWORD *)obj;
    SetSaveGamePath(outSlot, "");
    if (TagCtxExpectChar(obj, quote) == 0)
        return 0;
    while (*(const char *)ctx[2] != quote)
    {
        const char *p = (const char *)ctx[2];
        char c = *p;
        if (c == 0)
            break;
        ctx[2] = (DWORD)(p + 1);
        TagCtxSkipCommentsAt(obj);
        SlotAppendChar(outSlot, c);
    }
    return TagCtxExpectChar(obj, quote) != 0 ? 1 : 0;
}

//  SlotTrimRight  (sub_1_1A02290, 0x1A022A0 - 0x1A02344) -- strip the
//  trailing blanks off a shared slot in place (thiscall).  A null slot or a
//  zero-length block returns untouched; a run that is entirely blanks
//  (' ', '\t', '\r', '\n') is replaced by the empty string; anything else is cut
//  back through SubstringSharedSlot over [0, trimmed) with the usual
//  release-old / keep-new assign dance.  `TagCtxParseCore` runs it over the
//  element text before publishing it, so the tag text carries no trailing
//  whitespace.  [NOT byte-identical] placement-dependent -- the relative E8
//  calls to SetSaveGamePath / SubstringSharedSlot / SharedBufferFree /
//  ReleaseSharedSlot, the InterlockedDecrement / InterlockedIncrement IAT slots
//  and the 0x1BCE523 empty-string literal.
static void SlotTrimRight(F3SharedBuffer **slot)
{
    F3SharedBuffer *buf = *slot;
    unsigned int len;
    int end;

    if (buf == NULL)
        return;
    len = buf->length;
    if (len == 0)
        return;

    end = (int)len;
    while (end > 0)
    {
        char c = buf->data[end - 1];
        if (c != ' ' && c != 9 && c != 13 && c != 10)
            break;
        --end;
    }
    if (end <= 0)
    {
        SetSaveGamePath(slot, "");
        return;
    }
    if (end >= (int)len)
        return;

    {
        F3SharedBuffer *tmpVar = 0;
        F3SharedBuffer **tmp = SubstringSharedSlot(slot, &tmpVar, 0, end);
        if (buf != NULL)
        {
            if (InterlockedDecrement(&buf->refcount) <= 0 && buf != NULL)
                SharedBufferFree(buf);
            *slot = NULL;
        }
        if (tmpVar != NULL)
        {
            *slot = tmpVar;
            InterlockedIncrement(&tmpVar->refcount);
        }
        ReleaseSharedSlot(tmp);
    }
}

//  TagCtxParseCore  (sub_1_150CC80, 0x150CC90 - 0x150D0AD, 1053 B) -- the tag
//  tree builder (thiscall over the 20-byte parse context; ctx = {tagCreator,
//  textBase, cursor, errorPos, errorObject}).  Builds one start tag and its
//  whole element body, recursing over nested elements:
//    (1) skip the blanks, measure the tag name's offset from the text base and
//        read the name (`TagCtxReadName`) into a fresh slot -- 0 back on a
//        zero-length name; then CTagCreator vt[0](creator, name, offset) pushes
//        the new tag node (0x14726A0: a 36-byte CTag with the name slot and the
//        +0x10 offset word, the lazily built child map, parented onto the
//        current node).
//    (2) the attribute loop: skip the blanks, then a NUL is "Unexpected EOF",
//        a '/' closes the start tag (consume two chars -- the second must be
//        '>', else `Expecting '\>'` -- and pop through vt[2]), a '>' ends the
//        list, and anything else is one attribute: read the name, skip blanks,
//        expect '=', skip blanks, then read the value as a `'` / `"` quoted run
//        (`TagCtxReadQuoted`) or a bare word (`TagCtxReadName`) before
//        CTagCreator vt[1](creator, name, value, offset) attaches it (0x146FA10:
//        the +4 value slot, plus the +8 type slot when the name is "Type") and
//        `TagCtxSkipSpace` runs before the two slots are released.
//    (3) the element body: consume the '>' (bailing out on a recorded error),
//        then loop while no error position is set -- skip the blanks, and on
//        '<' step over it and any comments: a '/' reads the close tag's name and
//        checks it against the open one (case-insensitively; `Expecting tag
//        close (` / `Open/Close tag name mismatch (` on a failure, then
//        TagCtxSkipSpace + TagCtxExpectChar('>') + the vt[2] pop), any other
//        '<' recurses into this function for the nested element, and a text run
//        accumulates every char up to the next '<' into a scratch slot which
//        `SlotTrimRight` cuts back before CTagCreator vt[3](creator, text)
//        (0x146F2D0) stores it in the current node's +4 slot.  Leaving the loop
//        with an error position rewrites the error as "Unexpected EOF" at the
//        cursor, exactly as the original's shared tail block does.
//  [NOT byte-identical] placement-dependent -- the relative E8 calls to
//  TagCtxSkipSpace x4 / TagCtxReadName x3 / InitSharedSlot x4 /
//  TagCtxReadChar x3 / TagCtxExpectChar x2 / CCharStringAssignAnsi x4 /
//  ErrorAppendAnsi / ErrorAppendSlot / SlotTrimRight / SlotAppendChar /
//  TagCtxSkipComments / ReleaseSharedSlot / GetSlotString / _stricmp, the three
//  stdcall vtable dispatches, the recursion at 0x150CEA6 and the high-VA error
//  literals (0x1B74494 / 0x1B744A8 / 0x1B744C8 / 0x1B744E0 / 0x1BE77B4 /
//  0x1BCE523).  The original's three stack slots are modelled as three zeroed
//  locals; the two paths that release a slot the original never initialised
//  (0x150CD4C's value slot, the 0x150CD4C EOF tail) therefore release null here.
static void TagCtxParseCore(void *obj)
{
    DWORD *ctx = (DWORD *)obj;
    void *creator = (void *)ctx[0];
    void **vt = F3_VT(creator);
    F3SharedBuffer *nameVar = 0;
    F3SharedBuffer *attrNameVar = 0;
    F3SharedBuffer *attrValVar = 0;
    F3SharedBuffer *closeNameVar = 0;

    TagCtxSkipSpace(obj);
    {
        int nameOffset = (int)(DWORD)ctx[2] - (int)(DWORD)ctx[1];
        F3SharedBuffer **nameSlot = InitSharedSlot(&nameVar);
        char c;

        if (TagCtxReadName(obj, nameSlot) == 0)
        {
            ReleaseSharedSlot(nameSlot);
            return;
        }
        ((void (__thiscall *)(void *, const char *, int))vt[0])(creator, GetSlotString(nameSlot), nameOffset);

        // ---- (2) the attribute list ----
        for (;;)
        {
            F3SharedBuffer **attrName;
            F3SharedBuffer **attrVal;
            int attrOffset;
            char quote;
            char have;

            TagCtxSkipSpace(obj);
            c = *(const char *)ctx[2];
            if (c == 0)
            {
                CCharStringAssignAnsi((void *)ctx[4], "Unexpected EOF");
                ctx[3] = ctx[2];
                ReleaseSharedSlot(nameSlot);
                return;
            }
            if (c == '/')
            {
                TagCtxReadChar(obj);
                if (TagCtxReadChar(obj) == '>')
                    ((void (__thiscall *)(void *))vt[2])(creator);
                else
                {
                    CCharStringAssignAnsi((void *)ctx[4], "Expecting '\\>'");
                    ctx[3] = ctx[2];
                }
                ReleaseSharedSlot(nameSlot);
                return;
            }
            if (c == '>')
                break;

            attrName = InitSharedSlot(&attrNameVar);
            attrOffset = (int)(DWORD)ctx[2] - (int)(DWORD)ctx[1];
            if (TagCtxReadName(obj, attrName) == 0)
            {
                ReleaseSharedSlot(attrName);
                ReleaseSharedSlot(nameSlot);
                return;
            }
            TagCtxSkipSpace(obj);
            if (TagCtxExpectChar(obj, '=') == 0)
            {
                ReleaseSharedSlot(attrName);
                ReleaseSharedSlot(nameSlot);
                return;
            }
            TagCtxSkipSpace(obj);
            if (*(const char *)ctx[2] == 0)
            {
                CCharStringAssignAnsi((void *)ctx[4], "Unexpected EOF");
                ctx[3] = ctx[2];
                ReleaseSharedSlot(&attrValVar);
                ReleaseSharedSlot(attrName);
                ReleaseSharedSlot(nameSlot);
                return;
            }
            attrVal = InitSharedSlot(&attrValVar);
            quote = *(const char *)ctx[2];
            if (quote == '\'')
                have = TagCtxReadQuoted(obj, attrVal, '\'');
            else if (quote == '"')
                have = TagCtxReadQuoted(obj, attrVal, '"');
            else
                have = TagCtxReadName(obj, attrVal);
            if (have == 0)
            {
                ReleaseSharedSlot(attrVal);
                ReleaseSharedSlot(attrName);
                ReleaseSharedSlot(nameSlot);
                return;
            }
            ((void (__thiscall *)(void *, const char *, const char *, int))vt[1])(
                creator, GetSlotString(attrName), GetSlotString(attrVal), attrOffset);
            TagCtxSkipSpace(obj);
            ReleaseSharedSlot(attrVal);
            ReleaseSharedSlot(attrName);
        }

        // ---- (3) the element body ----
        TagCtxReadChar(obj);                    // consume the '>'
        if (ctx[3] == 0)
        {
            for (;;)
            {
                const char *p;

                TagCtxSkipSpace(obj);
                p = (const char *)ctx[2];
                if (*p == 0)
                {
                    CCharStringAssignAnsi((void *)ctx[4], "Unexpected EOF");
                    ctx[3] = ctx[2];
                    ReleaseSharedSlot(nameSlot);
                    return;
                }
                if (*p != '<')
                {
                    F3SharedBuffer **text = InitSharedSlot(&attrValVar);

                    while (*(const char *)ctx[2] != 0)
                    {
                        const char *q = (const char *)ctx[2];
                        char ch = *q;
                        if (ch == '<')
                            break;
                        if (ch != 0)
                        {
                            ctx[2] = (DWORD)(q + 1);
                            TagCtxSkipCommentsAt(obj);
                        }
                        SlotAppendChar(text, ch);
                    }
                    if (*(const char *)ctx[2] == 0)
                    {
                        CCharStringAssignAnsi((void *)ctx[4], "Unexpected EOF");
                        ctx[3] = ctx[2];
                        ReleaseSharedSlot(text);
                        ReleaseSharedSlot(nameSlot);
                        return;
                    }
                    SlotTrimRight(text);
                    ((void (__thiscall *)(void *, const char *))vt[3])(creator, GetSlotString(text));
                    ReleaseSharedSlot(text);
                }
                else
                {
                    F3SharedBuffer **closeName;
                    void *err;

                    ctx[2] = (DWORD)(p + 1);
                    TagCtxSkipCommentsAt(obj);
                    if (*(const char *)ctx[2] != '/')
                    {
                        TagCtxParseCore(obj);       // the nested element
                    }
                    else
                    {
                        TagCtxReadChar(obj);        // consume the '/'
                        closeName = InitSharedSlot(&closeNameVar);
                        if (TagCtxReadName(obj, closeName) == 0)
                        {
                            err = CCharStringAssignAnsi((void *)ctx[4], "");
                            err = ErrorAppendAnsi(err, "Expecting tag close (");
                            err = ErrorAppendSlot(err, nameSlot);
                            ErrorAppendAnsi(err, ")");
                            ctx[3] = ctx[2];
                        }
                        else if (_stricmp(GetSlotString(nameSlot), GetSlotString(closeName)) == 0)
                        {
                            TagCtxSkipSpace(obj);
                            if (TagCtxExpectChar(obj, '>') != 0)
                                ((void (__thiscall *)(void *))vt[2])(creator);
                        }
                        else
                        {
                            err = CCharStringAssignAnsi((void *)ctx[4], "");
                            err = ErrorAppendAnsi(err, "Open/Close tag name mismatch (");
                            err = ErrorAppendSlot(err, nameSlot);
                            err = ErrorAppendAnsi(err, ", ");
                            err = ErrorAppendSlot(err, closeName);
                            ErrorAppendAnsi(err, ")");
                            ctx[3] = ctx[2];
                        }
                        ReleaseSharedSlot(closeName);
                        ReleaseSharedSlot(nameSlot);
                        return;
                    }
                }
                if (ctx[3] != 0)
                {
                    CCharStringAssignAnsi((void *)ctx[4], "Unexpected EOF");
                    ctx[3] = ctx[2];
                    ReleaseSharedSlot(nameSlot);
                    return;
                }
            }
        }
        ReleaseSharedSlot(nameSlot);
    }
}

//  TagCtxInit  (sub_1_150D0C0, 0x150D0D0 - 0x150D129) -- the parse-context
//  init (thiscall + retn 0Ch): store {tagCreator, text, text, 0, stream},
//  reset the stream, run the prolog scan pass and -- while no error position
//  (ctx word 3) was recorded -- the blank scan plus the '<' expect-char check
//  and the 1053-byte TagCtxParseCore.
static void *TagCtxInit(void *ctx, const char *text, void *tagCreator, void *stream)
{
    DWORD *c = (DWORD *)ctx;
    c[0] = (DWORD)tagCreator;
    c[1] = (DWORD)text;
    c[2] = (DWORD)text;
    c[3] = 0;
    c[4] = (DWORD)stream;
    CCharStringAssignAnsi(stream, "");
    TagCtxSkipProlog(ctx);
    if (c[3] == 0)
    {
        TagCtxSkipSpace(ctx);
        if (TagCtxExpectChar(ctx, 0x3C) != 0)
            TagCtxParseCore(ctx);
    }
    return ctx;
}

//  CTagSlotInit  (sub_1_150C850, 0x150C860 - 0x150C876) -- initialise the
//  TagCreatorParse out block: {slotPtr, 0, 0, 0} (thiscall + retn 4).
static void *CTagSlotInit(void *out, F3SharedBuffer **slot)
{
    DWORD *o = (DWORD *)out;
    o[0] = (DWORD)slot;
    o[1] = 0;
    o[2] = 0;
    o[3] = 0;
    return out;
}

//  TagCreatorParse  (sub_1_150C870, 0x150C880 - 0x150C94F) -- the tag-creator
//  parse (cdecl): run TagCtxInit over the text slot with a local CStringStream
//  + 20-byte context; on success (no error position) return 1, otherwise copy
//  the stream's error text into out[0] and report the remaining byte count and
//  the line / column of the error position in out[1..3].
static void *CStringStreamInit(void *obj);
static void CStringStreamReset(void *obj);

static char TagCreatorParse(F3SharedBuffer **textSlot, void *tagCreator, unsigned int *out)
{
    char stream[8];                    // the NSupport::CStringStream {vtable, slot}
    char ctx[20];                      // {tagCreator, text, text, errPos, stream}
    CStringStreamInit(stream);
    const char *text = GetSlotString(textSlot);
    TagCtxInit(ctx, text, tagCreator, stream);
    if ((DWORD)ctx[3] != 0)            // the errPos word
    {
        if (out != 0)
        {
            F3SharedBuffer **streamSlot = (F3SharedBuffer **)(stream + 4);   // sub_1464050
            F3SharedBuffer *tmpVar = 0;
            F3SharedBuffer **tmp = RefSharedSlot(&tmpVar, streamSlot);
            CopySharedSlot((F3SharedBuffer **)out[0], tmp);
            ReleaseSharedSlot(tmp);
            const char *p = GetSlotString(textSlot);
            int remaining = (int)(DWORD)(DWORD)ctx[3] - (int)(DWORD)p;
            out[1] = (unsigned int)remaining;
            out[2] = 1;
            out[3] = 1;
            for (int i = 0; i < remaining; ++i)
            {
                if (*p == 10) { out[2]++; out[3] = 1; }
                else out[3]++;
                ++p;
            }
        }
        CStringStreamReset(stream);
        return 0;
    }
    CStringStreamReset(stream);
    return 1;
}

// ---- the NSupport::CStringStream helpers ----

//  CStringStreamInit  (sub_1_1463C70, 0x1463C80 - 0x1463C95) -- install the
//  CStringStream vftable (0x1B6FA98) and init the +4 slot (thiscall).
static void *CStringStreamInit(void *obj)
{
    *(DWORD *)obj = 0x01B6FA98;    // &NSupport::CStringStream::`vftable'
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 4));
    return obj;
}

//  CStringStreamReset  (sub_1_1463C90, 0x1463CA0 - 0x1463CB3) -- reinstall
//  the vftable and release the +4 slot (thiscall, tail-jumps ReleaseSharedSlot).
static void CStringStreamReset(void *obj)
{
    *(DWORD *)obj = 0x01B6FA98;
    ReleaseSharedSlot((F3SharedBuffer **)((char *)obj + 4));
}

// ---- the vtable arrays ----

static void *WINAPI ParserDeletingDtor(void *obj, int flag);

//  0x1B70224: NSupport::Serialisation::IParser vftable
static void *g_SerialisationIParserVtable[18] =
{
    (void *)ParserFormatKindBase,     // [0]
    (void *)SerialisationSlotZero,    // [1]
    (void *)SerialisationSlotZero,    // [2]
    (void *)SerialisationSlotZero,    // [3]
    (void *)SerialisationSlotZero,    // [4]
    (void *)SerialisationNullSlot,    // [5]
    (void *)SerialisationNullSlot,    // [6]
    (void *)SerialisationNullSlot,    // [7]
    (void *)SerialisationNullSlot,    // [8]
    (void *)SerialisationNullSlot,    // [9]
    (void *)SerialisationNullSlot,    // [10]
    (void *)SerialisationNullSlot,    // [11]
    (void *)SerialisationNullSlot,    // [12]
    (void *)SerialisationNullSlot,    // [13]
    (void *)SerialisationNullSlot,    // [14]
    (void *)SerialisationNullSlot,    // [15]
    (void *)SerialisationNullSlot,    // [16]
    (void *)ParserDeletingDtor,       // [17] 0x14737E0
};

//  0x1B70284: CReadXMLLogic vftable (slots 9-14 / 17 are the unused reader /
//  deleting-dtor methods -- left null per the project's vtable convention)
static void *g_CReadXMLLogicVtable[18] =
{
    (void *)ParserFormatKindXml,      // [0]
    (void *)SerialisationSlotZero,    // [1] 0x14734C0
    (void *)SerialisationSlotZero,    // [2] 0x14734D0
    (void *)SerialisationSlotSelf,    // [3] 0x14737B0
    (void *)SerialisationSlotZero,    // [4] 0x14734F0
    (void *)SerialisationSlotZero,    // [5] 0x14737C0
    (void *)XmlReadTag,               // [6] 0x14717A0
    (void *)XmlEndTag,                // [7] 0x14727B0
    (void *)XmlReadUnsigned,          // [8] 0x146FF90
    0, 0, 0, 0, 0, 0,                 // [9..14] 0x146FA70..0x146FE50
    (void *)XmlReadStringSlot,        // [15] 0x146F2F0
    (void *)XmlErrorPosition,         // [16] 0x146F330
    0                                 // [17] 0x14738B0
};

//  0x1B703D4: CReadBinaryLogic vftable (slots 9-14 / 17 unused -- left null)
static void *g_CReadBinaryLogicVtable[18] =
{
    (void *)ParserFormatKindBinary,   // [0] 0x1473850
    (void *)SerialisationSlotZero,    // [1] 0x1473830
    (void *)SerialisationSlotZero,    // [2] 0x14734D0
    (void *)SerialisationSlotZero,    // [3] 0x14734E0
    (void *)SerialisationSlotZero,    // [4] 0x14734F0
    (void *)SerialisationSlotZero,    // [5] 0x1473840
    (void *)BinaryReadTagTrue,        // [6] 0x146F530
    (void *)BinaryEndTagTrue,         // [7] 0x146F540
    (void *)BinaryReadUnsigned,       // [8] 0x1470470
    0, 0, 0, 0, 0, 0,                 // [9..14]
    (void *)BinaryReadStringSlot,     // [15] 0x1470FC0
    (void *)BinaryErrorSlot,          // [16] 0x146F520
    0                                 // [17] 0x1473920
};

// ---- the parser logic lifecycle ----

//  IParserCommonDtor  (sub_1_1471130, 0x1471140 - 0x14711EF) -- the shared
//  IParser teardown (thiscall): reinstall the IParser vftable, unlink + free
//  every runtime-object entry (leftmost first), reinstall the CBase vftable
//  over the map header and free the sentinel nodes.
static void IParserCommonDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0x01B70224;    // &NSupport::Serialisation::IParser::`vftable'
    DWORD *mapbase = o + 2;
    for (;;)
    {
        DWORD *entry = (DWORD *)MapFirstNode(mapbase);
        if (entry == 0)
            break;
        MapNodeUnlinkPair(mapbase, (void *)(o + 1), entry);
        SerialisationNodeNoop(entry + 2);
        ReleaseSharedSlot((F3SharedBuffer **)entry);
        LHFree(entry);
    }
    o[1] = 0x01B6FF04;    // &...Intrusive::CBase<...>::`vftable'
    MapBufferFree(mapbase);
}

//  ParserDeletingDtor  (sub_1_14737D0, 0x14737E0 - 0x14737FF) -- the IParser
//  deleting destructor (thiscall + retn 4): the common teardown, then free
//  the object when the flag's low bit is set.
static void *WINAPI ParserDeletingDtor(void *obj, int flag)
{
    IParserCommonDtor(obj);
    if ((flag & 1) != 0)
        LHFree(obj);
    return obj;
}

//  ParserAddObject  (sub_1_14710E0, 0x14710F0 - 0x147113E) -- register a
//  runtime object (thiscall): the 28-byte {nameSlot, object, mapNode} entry,
//  its null slot + cleared node words, the name assign and the map insert.
static void *ParserAddObject(void *obj, const char *name, void *object)
{
    DWORD *o = (DWORD *)obj;
    void *entry = LHAlloc(28);
    if (entry == 0)
        entry = 0;
    else
    {
        InitSharedSlot((F3SharedBuffer **)entry);
        SerialisationClearNodeWords((char *)entry + 8);
    }
    SetSaveGamePath((F3SharedBuffer **)entry, name);
    ((DWORD *)entry)[1] = (DWORD)object;
    return MapInsertRebalance(o + 2, (void *)(o + 1), entry);
}

//  ParserRemoveObject  (sub_1_14711A0, 0x14711B0 - 0x147120F) -- unregister a
//  runtime object (thiscall + retn 4): the temporary key slot, the map lookup,
//  the unlink and the entry free.
static void *ParserRemoveObject(void *obj, const char *name)
{
    DWORD *o = (DWORD *)obj;
    F3SharedBuffer *keySlot = 0;
    SetSharedSlot(&keySlot, name, -1);
    DWORD *mapbase = o + 2;
    DWORD *comparator = o + 1;
    DWORD *found = (DWORD *)MapLookupNode(mapbase, comparator, &keySlot, &keySlot);
    ReleaseSharedSlot(&keySlot);
    void *r = MapNodeUnlinkPair(mapbase, comparator, found);
    if (found != 0)
    {
        SerialisationNodeNoop(found + 2);
        ReleaseSharedSlot((F3SharedBuffer **)found);
        LHFree(found);
    }
    return r;
}

// ---- the CDocument section chain ----

//  The twelve CDocument section readers -- eleven are [STUB]s (sub_14B05D0 /
//  sub_14B07D0 / sub_14B09C0 / sub_14B0BC0 / sub_14B0DC0 / sub_14B1510 /
//  sub_14B1AD0 / sub_14B1700 / sub_14B0FC0 x2 / sub_14B1F20, each 496-515
//  bytes): their private closures would roughly double the porting volume, so
//  they report the section consumed (1) and let the caller pop it.
static char SectionReaderTriggers(void *logic, void *target)
{ (void)logic; (void)target; return 1; }
static char SectionReaderBanks(void *logic, void *target)
{ (void)logic; (void)target; return 1; }
static char SectionReaderEnvelopes(void *logic, void *target)
{ (void)logic; (void)target; return 1; }
static char SectionReaderFaders(void *logic, void *target)
{ (void)logic; (void)target; return 1; }
static char SectionReaderEnvironmentalZones(void *logic, void *target)
{ (void)logic; (void)target; return 1; }
static char SectionReaderSourceTables(void *logic, void *target)
{ (void)logic; (void)target; return 1; }
static char SectionReaderSourceToEffectLinks(void *logic, void *target)
{ (void)logic; (void)target; return 1; }
static char SectionReaderEffectTables(void *logic, void *target)
{ (void)logic; (void)target; return 1; }
static char SectionReaderSourceExports(void *logic, void *target)
{ (void)logic; (void)target; return 1; }
static char SectionReaderEffectExports(void *logic, void *target)
{ (void)logic; (void)target; return 1; }
static char SectionReaderVariables(void *logic, void *target)
{ (void)logic; (void)target; return 1; }

//  The CategoryMixer reader is the one 17-byte leaf (sub_146F860): it merely
//  tail-dispatches the logic's vt[8] (read-unsigned) against the section
//  target, so it is ported in full.
static char SectionReaderCategoryMixer(void *logic, void *target)
{
    return ((char (WINAPI *)(void *, void *))F3_VT(logic)[8])(logic, target);
}

// ---- the fader collection: the two sort clusters + the name check ----

/*
 *  The CDocument "Faders" block (the tables block's +0x68 member -- the same
 *  target SectionReaderFaders fills and the final fader-name check probes) is
 *  a 12-byte {entry array +0x00, never-read word +0x04, count +0x08} record.
 *  Every entry is an 8-byte {id +0x00, name handle +0x04} pair whose name is
 *  read *through* the handle (the 0x1BD44D7 empty string when the handle is
 *  null).
 *
 *  SectionCheckFaderNames (sub_1_14AE520) sorts the array by name, probes it
 *  for a non-strictly-increasing neighbour pair (which after the name sort
 *  means two entries share a name -- the "Fader names are not unique." case)
 *  and re-sorts it by id to put the document order back.
 *
 *  The two sorts are the MSVC std::sort introsort family compiled twice, once
 *  per comparator -- the same shape as the EntityKey* cluster in
 *  engine/gamemain_gui.cpp, but over 4-byte pointer elements with the
 *  comparator inlined (no handle refcounts), so the whole family is here.
 *  The original's trailing template parameters (the unused level-count seed
 *  and the unused predicate artifact) are dropped, and the heap helpers'
 *  leftover EAX tails are dead at every call site, so they return void.
 */
typedef struct F3FaderEntry
{
    int     m_Id;     //  +0x00 -- the id the second sort orders by
    char **m_pName;   //  +0x04 -- *m_pName is the name; null reads as ""
} F3FaderEntry;

typedef struct F3FaderList
{
    F3FaderEntry **m_ppEntries;  //  +0x00 -- the entry array
    void          *m_pUnused;    //  +0x04 -- never read by this cluster
    int            m_Count;      //  +0x08 -- the entry count
} F3FaderList;

//  FaderListEntryName -- the entry's name string, read through its +0x04
//  handle; the 0x1BD44D7 empty string when the handle is null.  Inlined by
//  the original at every comparison site.
static const char *FaderListEntryName(F3FaderEntry *entry)
{
    char **pName = entry->m_pName;

    return pName != 0 ? *pName : "";
}

//  FaderListNameLess / FaderListIdLess -- the two orderings the two sort
//  compilations use: _stricmp on the names, and the unsigned id.
static int FaderListNameLess(F3FaderEntry *a, F3FaderEntry *b)
{
    return _stricmp(FaderListEntryName(a), FaderListEntryName(b)) < 0;
}

static int FaderListIdLess(F3FaderEntry *a, F3FaderEntry *b)
{
    return (unsigned)a->m_Id < (unsigned)b->m_Id;
}

//  The array-slot overloads: the partition / median helpers compare through
//  their cursor slots, the entry-level ones compare resolved entries.
static int FaderListNameLess(F3FaderEntry **a, F3FaderEntry **b)
{
    return FaderListNameLess(*a, *b);
}

static int FaderListIdLess(F3FaderEntry **a, F3FaderEntry **b)
{
    return FaderListIdLess(*a, *b);
}

//  F3FaderEntrySwap -- the cluster's iter_swap: swap two array slots, the
//  original's iter_swap pointer-equality guard included.
static void F3FaderEntrySwap(F3FaderEntry **a, F3FaderEntry **b)
{
    F3FaderEntry *t;

    if (a != b)
    {
        t = *a;
        *a = *b;
        *b = t;
    }
}

//  FaderNameOrderCheck  (sub_1_14A0210, 0x14A0220 - 0x14A027C, 92 B) --
//  thiscall over the fader block: walk the entries and require every adjacent
//  name pair to be strictly increasing (_stricmp(prev, cur) < 0), reporting 0
//  on the first non-strict pair (which after the name sort means two entries
//  share a name) and 1 for an ordered / one-or-fewer-entry list.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  __stricmp and the two name-handle indirections).
//  IDA renamed sub_1_14A0210 -> FaderNameOrderCheck.
static char FaderNameOrderCheck(F3FaderList *obj)
{
    int i = 1;

    if (obj->m_Count <= 1)
        return 1;
    for (;; )
    {
        if (!FaderListNameLess(obj->m_ppEntries[i - 1], obj->m_ppEntries[i]))
            return 0;
        if (++i >= obj->m_Count)
            return 1;
    }
}

//  FaderListMedian3Name  (sub_1_14A1A80, 0x14A1A90 - 0x14A1B59, 217 B) -- the
//  name-ordered median-of-three: sort the middle slot into place with the
//  three {x<y, y<z, y<x} comparisons, each carrying the original's iter_swap
//  pointer-equality guard.  [NOT byte-identical] placement-dependent.
//  IDA renamed sub_1_14A1A80 -> FaderListMedian3Name.
static void FaderListMedian3Name(F3FaderEntry **x, F3FaderEntry **y,
                                 F3FaderEntry **z)
{
    if (FaderListNameLess(*y, *x) && y != x)
        F3FaderEntrySwap(x, y);
    if (FaderListNameLess(*z, *y) && z != y)
        F3FaderEntrySwap(y, z);
    if (FaderListNameLess(*y, *x) && y != x)
        F3FaderEntrySwap(x, y);
}

//  FaderListPivotSortName  (sub_1_14A4600, 0x14A4610 - 0x14A46B6, 166 B) --
//  the partition's pivot pre-sort: for a range of 40 elements or fewer a
//  single FaderListMedian3Name over the three sampled slots, otherwise the
//  roundup(n + 1, 8) block sampling -- three block medians plus the final
//  middle-of-medians.  [NOT byte-identical] placement-dependent.
//  IDA renamed sub_1_14A4600 -> FaderListPivotSortName.
static void FaderListPivotSortName(F3FaderEntry **a1, F3FaderEntry **a2,
                                   F3FaderEntry **a3)
{
    int n = ((int)a3 - (int)a1) >> 2;
    int k;

    if (n <= 40)
    {
        FaderListMedian3Name(a1, a2, a3);
        return;
    }
    k = (n + 1) / 8;
    FaderListMedian3Name(a1, a1 + k, a1 + 2 * k);
    FaderListMedian3Name(a2 - k, a2, a2 + k);
    FaderListMedian3Name(a3 - 2 * k, a3 - k, a3);
    FaderListMedian3Name(a1 + k, a2, a3 - k);
}

//  FaderListInsertionSortName  (sub_1_14A46B0, 0x14A46C0 - 0x14A47A4, 228 B) --
//  the name-ordered insertion sort (the MSVC __unguarded_insertion_sort): save
//  the current entry and either shift the whole sorted prefix right with the
//  original's _memmove_s block move and drop it at the head, or walk the hole
//  backwards while the saved entry beats the entry before it.  The empty-range
//  / one-element short circuits match the original.  [NOT byte-identical]
//  placement-dependent (memmove for the _memmove_s, and the relative calls).
//  IDA renamed sub_1_14A46B0 -> FaderListInsertionSortName.
static void FaderListInsertionSortName(F3FaderEntry **first, F3FaderEntry **last)
{
    F3FaderEntry **unsorted;

    if (first == last)
        return;
    for (unsorted = first + 1; unsorted != last; unsorted += 1)
    {
        F3FaderEntry *saved = *unsorted;

        if (FaderListNameLess(saved, *first))
        {
            memmove(first + 1, first,
                    (size_t)(unsorted - first) * sizeof(F3FaderEntry *));
            *first = saved;
        }
        else
        {
            F3FaderEntry **hole = unsorted;
            F3FaderEntry **prev = unsorted - 1;

            while (FaderListNameLess(saved, *prev))
            {
                *hole = *prev;
                hole = prev;
                prev -= 1;
            }
            *hole = saved;
        }
    }
}

//  FaderListHeapPlaceName  (sub_1_14A1EC0, 0x14A1ED0 - 0x14A1F51, 129 B) --
//  the name-ordered heap cluster's sift-up-and-place: when the hole did not
//  move (limit >= hole) drop the saved entry straight in, otherwise walk the
//  parent chain while the parent's name is below the saved entry's (moving
//  each parent down) and place the saved entry at the final hole.  The
//  original's EAX tail is dead at every call site.  [NOT byte-identical]
//  placement-dependent.
//  IDA renamed sub_1_14A1EC0 -> FaderListHeapPlaceName.
static void FaderListHeapPlaceName(F3FaderEntry **first, int hole, int limit,
                                   F3FaderEntry *saved)
{
    int parent = (hole - 1) / 2;

    if (limit >= hole)
    {
        first[hole] = saved;
        return;
    }
    do
    {
        if (_stricmp(FaderListEntryName(first[parent]),
                     FaderListEntryName(saved)) >= 0)
            break;
        first[hole] = first[parent];
        hole = parent;
        parent = (parent - 1) / 2;
    }
    while (limit < hole);
    first[hole] = saved;
}

//  FaderListSiftDownName  (sub_1_14A4D90, 0x14A4DA0 - 0x14A4E34, 148 B) --
//  the name-ordered heap sift-down: sink the hole while it has children, each
//  step taking the child whose name is *below* its sibling's (the original's
//  `if (name(right) < name(left)) --child` pick), then take the dangling last
//  element when the right child index lands exactly on the count, and hand the
//  hole to FaderListHeapPlaceName with the original hole index as the limit.
//  [NOT byte-identical] placement-dependent.
//  IDA renamed sub_1_14A4D90 -> FaderListSiftDownName.
static void FaderListSiftDownName(F3FaderEntry **first, int hole, int count,
                                  F3FaderEntry *saved)
{
    int original = hole;
    int child = 2 * hole + 2;

    if (child < count)
    {
        do
        {
            if (FaderListNameLess(first[child], first[child - 1]))
                child -= 1;
            first[hole] = first[child];
            hole = child;
            child = 2 * hole + 2;
        }
        while (child < count);
    }
    if (child == count)
    {
        first[hole] = first[count - 1];
        hole = count - 1;
    }
    FaderListHeapPlaceName(first, hole, original, saved);
}

//  FaderListHeapSortName  (sub_1_14A9300, 0x14A9310 - 0x14A934E, 62 B) -- the
//  name-ordered depth-exhausted fallback's build-heap pass: sift down each of
//  the first count / 2 interior nodes from the last parent up.  [NOT
//  byte-identical] placement-dependent.
//  IDA renamed sub_1_14A9300 -> FaderListHeapSortName.
static void FaderListHeapSortName(F3FaderEntry **first, F3FaderEntry **last,
                                  int unused)
{
    int count = ((int)last - (int)first) >> 2;
    int i = (count - (count >> 31)) >> 1;

    (void)unused;
    while (i > 0)
    {
        F3FaderEntry *saved = first[i - 1];

        i -= 1;
        FaderListSiftDownName(first, i, count, saved);
    }
}

//  FaderListHeapFinishName  (sub_1_14ABCD0, 0x14ABCE0 - 0x14ABD28, 72 B) --
//  the name-ordered heap-sort drain: move the array head to the shrinking
//  tail slot and sift the freed root back down, until one element is left.
//  [NOT byte-identical] placement-dependent.
//  IDA renamed sub_1_14ABCD0 -> FaderListHeapFinishName.
static void FaderListHeapFinishName(F3FaderEntry **first, F3FaderEntry **last,
                                    int unused)
{
    int bytes = (int)last - (int)first;
    int count = bytes >> 2;

    (void)unused;
    if (count <= 1)
        return;
    do
    {
        F3FaderEntry *saved = first[(bytes - 4) >> 2];

        first[(bytes - 4) >> 2] = *first;
        FaderListSiftDownName(first, 0, (bytes - 4) >> 2, saved);
        bytes -= 4;
        count = bytes >> 2;
    }
    while (count > 1);
}

//  FaderListPartitionName  (sub_1_14A85B0, 0x14A85C0 - 0x14A88E4, 804 B) --
//  the name-sorted partition step of the sort cluster: FaderListPivotSortName
//  the three sampled elements, walk the pivot and the range ends onto the two
//  equal-key elements, then the two-cursor Hoare partition (the equal-key
//  elements swapped inward, the end-collision fix-ups) writing the
//  {pivotLeft, pivotRight} pair into the out slot.  The 804 bytes are the
//  inlined name-handle resolution at every comparison.  [NOT byte-identical]
//  placement-dependent.
//  IDA renamed sub_1_14A85B0 -> FaderListPartitionName.
static void FaderListPartitionName(F3FaderEntry ***out, F3FaderEntry **first,
                                   F3FaderEntry **last)
{
    F3FaderEntry **pivot;
    F3FaderEntry **lo;
    F3FaderEntry **hi;

    pivot = first + ((((int)last - (int)first) >> 2) / 2);
    FaderListPivotSortName(first, pivot, last - 1);
    hi = pivot + 1;
    if (first < pivot)
    {
        F3FaderEntry **back = pivot - 1;

        do
        {
            if (FaderListNameLess(back, pivot))
                break;
            if (FaderListNameLess(pivot, back))
                break;
            pivot -= 1;
            back -= 1;
        }
        while (first < pivot);
    }
    for (; hi < last; hi += 1)
    {
        if (FaderListNameLess(hi, pivot))
            break;
        if (FaderListNameLess(pivot, hi))
            break;
    }
    lo = pivot;
    for (;; )
    {
        int hitLeft;

        for (;; )
        {
            for (; hi < last; hi += 1)
            {
                if (!FaderListNameLess(pivot, hi))
                {
                    if (FaderListNameLess(hi, pivot))
                        break;
                    F3FaderEntrySwap(lo, hi);
                    lo += 1;
                }
            }
            hitLeft = (lo == first);
            if (lo > first)
            {
                F3FaderEntry **cursor = lo;

                for (;; )
                {
                    F3FaderEntry **back = cursor - 1;

                    if (!FaderListNameLess(back, pivot))
                    {
                        if (FaderListNameLess(pivot, back))
                            break;
                        pivot -= 1;
                        F3FaderEntrySwap(pivot, back);
                    }
                    cursor -= 1;
                    if (!(first < cursor))
                        break;
                }
                lo = cursor;
                hitLeft = (cursor == first);
            }
            if (hitLeft)
                break;
            lo -= 1;
            if (hi == last)
            {
                pivot -= 1;
                F3FaderEntrySwap(lo, pivot);
                hi -= 1;
                F3FaderEntrySwap(pivot, hi);
            }
            else
            {
                F3FaderEntry **saved = hi;

                hi += 1;
                F3FaderEntrySwap(saved, lo);
            }
        }
        if (hi == last)
            break;
        if (lo != hi && pivot != lo)
            F3FaderEntrySwap(pivot, lo);
        {
            F3FaderEntry **savedHi = hi;
            F3FaderEntry **savedPivot = pivot;

            lo += 1;
            hi += 1;
            pivot += 1;
            F3FaderEntrySwap(savedPivot, savedHi);
        }
    }
    out[1] = hi;
    out[0] = pivot;
}

//  FaderListSortByName  (sub_1_14ACE10, 0x14ACE20 - 0x14ACF10, 240 B) -- the
//  MSVC std::sort driver over the name ordering: ranges of 32 elements or
//  fewer go to FaderListInsertionSortName, otherwise the introsort loop
//  (partition, recurse into the shorter half, levels = levels / 2 +
//  levels / 4) down to the depth-exhausted heap-sort fallback.  [NOT
//  byte-identical] placement-dependent.
//  IDA renamed sub_1_14ACE10 -> FaderListSortByName.
static void FaderListSortByName(F3FaderEntry **first, F3FaderEntry **last,
                                int levels, int unused)
{
    F3FaderEntry **lo = first;
    F3FaderEntry **hi = last;
    int count = ((int)hi - (int)lo) >> 2;

    (void)unused;
    if (count <= 32)
    {
        if (count > 1)
            FaderListInsertionSortName(lo, hi);
        return;
    }
    while (levels > 0)
    {
        F3FaderEntry **out[2];
        F3FaderEntry **leftPivot;
        F3FaderEntry **rightPivot;

        FaderListPartitionName(out, lo, hi);
        leftPivot = out[0];
        rightPivot = out[1];
        levels = levels / 2 + (levels / 2) / 2;
        if ((((int)leftPivot - (int)lo) & ~3) >= (((int)hi - (int)rightPivot) & ~3))
        {
            FaderListSortByName(rightPivot, hi, levels, unused);
            hi = leftPivot;
        }
        else
        {
            FaderListSortByName(lo, leftPivot, levels, unused);
            lo = rightPivot;
        }
        count = ((int)hi - (int)lo) >> 2;
        if (count <= 32)
        {
            if (count > 1)
                FaderListInsertionSortName(lo, hi);
            return;
        }
    }
    if ((((int)hi - (int)lo) & ~3) > 4)
        FaderListHeapSortName(lo, hi, unused);
    FaderListHeapFinishName(lo, hi, unused);
}

//  FaderListMedian3Id  -- the id-ordered median-of-three.  The original has no
//  separate function for it: its body is inlined four times into
//  FaderListPivotSortId (the name compilation shares FaderListMedian3Name),
//  so this is the one helper the port factors out.  [NOT byte-identical].
static void FaderListMedian3Id(F3FaderEntry **x, F3FaderEntry **y,
                               F3FaderEntry **z)
{
    if (FaderListIdLess(*y, *x) && y != x)
        F3FaderEntrySwap(x, y);
    if (FaderListIdLess(*z, *y) && z != y)
        F3FaderEntrySwap(y, z);
    if (FaderListIdLess(*y, *x) && y != x)
        F3FaderEntrySwap(x, y);
}

//  FaderListPivotSortId  (sub_1_14A47A0, 0x14A47B0 - 0x14A4932, 386 B) -- the
//  id-ordered pivot pre-sort, the FaderListPivotSortName twin over the unsigned
//  id key (its 386 bytes are the four inlined median networks).  [NOT
//  byte-identical] placement-dependent.
//  IDA renamed sub_1_14A47A0 -> FaderListPivotSortId.
static void FaderListPivotSortId(F3FaderEntry **a1, F3FaderEntry **a2,
                                 F3FaderEntry **a3)
{
    int n = ((int)a3 - (int)a1) >> 2;
    int k;

    if (n <= 40)
    {
        FaderListMedian3Id(a1, a2, a3);
        return;
    }
    k = (n + 1) / 8;
    FaderListMedian3Id(a1, a1 + k, a1 + 2 * k);
    FaderListMedian3Id(a2 - k, a2, a2 + k);
    FaderListMedian3Id(a3 - 2 * k, a3 - k, a3);
    FaderListMedian3Id(a1 + k, a2, a3 - k);
}

//  FaderListInsertionSortId  (sub_1_14A4970, 0x14A4980 - 0x14A49FF, 127 B) --
//  the id-ordered insertion sort, the FaderListInsertionSortName twin over the
//  unsigned id key.  [NOT byte-identical] placement-dependent (memmove for the
//  _memmove_s, and the relative calls).
//  IDA renamed sub_1_14A4970 -> FaderListInsertionSortId.
static void FaderListInsertionSortId(F3FaderEntry **first, F3FaderEntry **last)
{
    F3FaderEntry **unsorted;

    if (first == last)
        return;
    for (unsorted = first + 1; unsorted != last; unsorted += 1)
    {
        F3FaderEntry *saved = *unsorted;

        if (FaderListIdLess(saved, *first))
        {
            memmove(first + 1, first,
                    (size_t)(unsorted - first) * sizeof(F3FaderEntry *));
            *first = saved;
        }
        else
        {
            F3FaderEntry **hole = unsorted;
            F3FaderEntry **prev = unsorted - 1;

            while (FaderListIdLess(saved, *prev))
            {
                *hole = *prev;
                hole = prev;
                prev -= 1;
            }
            *hole = saved;
        }
    }
}

//  FaderListHeapPlaceId  (sub_1_149EA80, 0x149EA90 - 0x149EADD, 77 B) -- the
//  id-ordered heap sift-up-and-place, the FaderListHeapPlaceName twin over the
//  unsigned id key.  [NOT byte-identical] placement-dependent.
//  IDA renamed sub_1_149EA80 -> FaderListHeapPlaceId.
static void FaderListHeapPlaceId(F3FaderEntry **first, int hole, int limit,
                                 F3FaderEntry *saved)
{
    int parent = (hole - 1) / 2;

    if (limit >= hole)
    {
        first[hole] = saved;
        return;
    }
    do
    {
        F3FaderEntry *up = first[parent];

        if ((unsigned)up->m_Id >= (unsigned)saved->m_Id)
            break;
        first[hole] = up;
        hole = parent;
        parent = (parent - 1) / 2;
    }
    while (limit < hole);
    first[hole] = saved;
}

//  FaderListSiftDownId  (sub_1_14A1BE0, 0x14A1BF0 - 0x14A1C54, 100 B) -- the
//  id-ordered heap sift-down, the FaderListSiftDownName twin over the unsigned
//  id key.  [NOT byte-identical] placement-dependent.
//  IDA renamed sub_1_14A1BE0 -> FaderListSiftDownId.
static void FaderListSiftDownId(F3FaderEntry **first, int hole, int count,
                                F3FaderEntry *saved)
{
    int original = hole;
    int child = 2 * hole + 2;

    if (child < count)
    {
        do
        {
            if (FaderListIdLess(first[child], first[child - 1]))
                child -= 1;
            first[hole] = first[child];
            hole = child;
            child = 2 * hole + 2;
        }
        while (child < count);
    }
    if (child == count)
    {
        first[hole] = first[count - 1];
        hole = count - 1;
    }
    FaderListHeapPlaceId(first, hole, original, saved);
}

//  FaderListHeapSortId  (sub_1_14A4930, 0x14A4940 - 0x14A497E, 62 B) -- the
//  id-ordered build-heap pass, the FaderListHeapSortName twin.  [NOT
//  byte-identical] placement-dependent.
//  IDA renamed sub_1_14A4930 -> FaderListHeapSortId.
static void FaderListHeapSortId(F3FaderEntry **first, F3FaderEntry **last,
                                int unused)
{
    int count = ((int)last - (int)first) >> 2;
    int i = (count - (count >> 31)) >> 1;

    (void)unused;
    while (i > 0)
    {
        F3FaderEntry *saved = first[i - 1];

        i -= 1;
        FaderListSiftDownId(first, i, count, saved);
    }
}

//  FaderListHeapFinishId  (sub_1_14AAE80, 0x14AAE90 - 0x14AAED8, 72 B) -- the
//  id-ordered heap-sort drain, the FaderListHeapFinishName twin.  [NOT
//  byte-identical] placement-dependent.
//  IDA renamed sub_1_14AAE80 -> FaderListHeapFinishId.
static void FaderListHeapFinishId(F3FaderEntry **first, F3FaderEntry **last,
                                  int unused)
{
    int bytes = (int)last - (int)first;
    int count = bytes >> 2;

    (void)unused;
    if (count <= 1)
        return;
    do
    {
        F3FaderEntry *saved = first[(bytes - 4) >> 2];

        first[(bytes - 4) >> 2] = *first;
        FaderListSiftDownId(first, 0, (bytes - 4) >> 2, saved);
        bytes -= 4;
        count = bytes >> 2;
    }
    while (count > 1);
}

//  FaderListPartitionId  (sub_1_14A8900, 0x14A8910 - 0x14A8A8F, 399 B) -- the
//  id-ordered partition step, the FaderListPartitionName twin (the smaller
//  size is simply the `**p` key compare replacing the inlined name resolution).
//  [NOT byte-identical] placement-dependent.
//  IDA renamed sub_1_14A8900 -> FaderListPartitionId.
static void FaderListPartitionId(F3FaderEntry ***out, F3FaderEntry **first,
                                 F3FaderEntry **last)
{
    F3FaderEntry **pivot;
    F3FaderEntry **lo;
    F3FaderEntry **hi;

    pivot = first + ((((int)last - (int)first) >> 2) / 2);
    FaderListPivotSortId(first, pivot, last - 1);
    hi = pivot + 1;
    if (first < pivot)
    {
        F3FaderEntry **back = pivot - 1;

        do
        {
            if (FaderListIdLess(back, pivot))
                break;
            if (FaderListIdLess(pivot, back))
                break;
            pivot -= 1;
            back -= 1;
        }
        while (first < pivot);
    }
    for (; hi < last; hi += 1)
    {
        if (FaderListIdLess(hi, pivot))
            break;
        if (FaderListIdLess(pivot, hi))
            break;
    }
    lo = pivot;
    for (;; )
    {
        int hitLeft;

        for (;; )
        {
            for (; hi < last; hi += 1)
            {
                if (!FaderListIdLess(pivot, hi))
                {
                    if (FaderListIdLess(hi, pivot))
                        break;
                    F3FaderEntrySwap(lo, hi);
                    lo += 1;
                }
            }
            hitLeft = (lo == first);
            if (lo > first)
            {
                F3FaderEntry **cursor = lo;

                for (;; )
                {
                    F3FaderEntry **back = cursor - 1;

                    if (!FaderListIdLess(back, pivot))
                    {
                        if (FaderListIdLess(pivot, back))
                            break;
                        pivot -= 1;
                        F3FaderEntrySwap(pivot, back);
                    }
                    cursor -= 1;
                    if (!(first < cursor))
                        break;
                }
                lo = cursor;
                hitLeft = (cursor == first);
            }
            if (hitLeft)
                break;
            lo -= 1;
            if (hi == last)
            {
                pivot -= 1;
                F3FaderEntrySwap(lo, pivot);
                hi -= 1;
                F3FaderEntrySwap(pivot, hi);
            }
            else
            {
                F3FaderEntry **saved = hi;

                hi += 1;
                F3FaderEntrySwap(saved, lo);
            }
        }
        if (hi == last)
            break;
        if (lo != hi && pivot != lo)
            F3FaderEntrySwap(pivot, lo);
        {
            F3FaderEntry **savedHi = hi;
            F3FaderEntry **savedPivot = pivot;

            lo += 1;
            hi += 1;
            pivot += 1;
            F3FaderEntrySwap(savedPivot, savedHi);
        }
    }
    out[1] = hi;
    out[0] = pivot;
}

//  FaderListSortById  (sub_1_14AC400, 0x14AC410 - 0x14AC500, 240 B) -- the
//  MSVC std::sort driver over the id ordering, the FaderListSortByName twin;
//  this is the re-sort SectionCheckFaderNames tails into to put the document
//  order back.  [NOT byte-identical] placement-dependent.
//  IDA renamed sub_1_14AC400 -> FaderListSortById.
static void FaderListSortById(F3FaderEntry **first, F3FaderEntry **last,
                              int levels, int unused)
{
    F3FaderEntry **lo = first;
    F3FaderEntry **hi = last;
    int count = ((int)hi - (int)lo) >> 2;

    (void)unused;
    if (count <= 32)
    {
        if (count > 1)
            FaderListInsertionSortId(lo, hi);
        return;
    }
    while (levels > 0)
    {
        F3FaderEntry **out[2];
        F3FaderEntry **leftPivot;
        F3FaderEntry **rightPivot;

        FaderListPartitionId(out, lo, hi);
        leftPivot = out[0];
        rightPivot = out[1];
        levels = levels / 2 + (levels / 2) / 2;
        if ((((int)leftPivot - (int)lo) & ~3) >= (((int)hi - (int)rightPivot) & ~3))
        {
            FaderListSortById(rightPivot, hi, levels, unused);
            hi = leftPivot;
        }
        else
        {
            FaderListSortById(lo, leftPivot, levels, unused);
            lo = rightPivot;
        }
        count = ((int)hi - (int)lo) >> 2;
        if (count <= 32)
        {
            if (count > 1)
                FaderListInsertionSortId(lo, hi);
            return;
        }
    }
    if ((((int)hi - (int)lo) & ~3) > 4)
        FaderListHeapSortId(lo, hi, unused);
    FaderListHeapFinishId(lo, hi, unused);
}

//  SectionCheckFaderNames  (sub_1_14AE520, 0x14AE530 - 0x14AE594, 100 B) --
//  the CDocumentReadSections fader check (thiscall over the tables block's
//  +0x68 fader collection): sort the entry array by fader name, probe the
//  sorted array for a duplicate name (FaderNameOrderCheck -- a name that is
//  not strictly above its predecessor), then re-sort the array by id so the
//  document's own ordering survives the probe.  Returns 1 when the names are
//  unique; the caller reports "Fader names are not unique.".
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the two
//  sort drivers and to the order check).  The original guards each sort's
//  `first + count` computation on a non-zero count and still calls through
//  with the stale EAX when the count is zero -- an empty array sorts to a
//  no-op either way, so the guard is kept as a real branch here.
//  IDA renamed sub_1_14AE520 -> SectionCheckFaderNames.
static char SectionCheckFaderNames(void *tables)
{
    F3FaderList *obj = (F3FaderList *)tables;
    F3FaderEntry **entries = obj->m_ppEntries;
    int count = obj->m_Count;
    char ordered;

    if (count != 0)
        FaderListSortByName(entries, entries + count, count, 0);
    ordered = FaderNameOrderCheck(obj);
    if (count != 0)
        FaderListSortById(entries, entries + count, count, 0);
    return ordered;
}

//  The four remaining final checks behind CDocumentReadSections -- [STUB]s
//  reporting "pass" (the duplicate source ids check sub_149B090, the source
//  effect index sub_149B280, the dependency check sub_149A6B0 and the
//  LinkSources relink sub_149B670).
static char SectionCheckSourceIds(void *tables)     { (void)tables; return 1; }
static char SectionCheckSourceEffects(void *tables) { (void)tables; return 1; }
static char SectionCheckDependencies(void *tables)  { (void)tables; return 1; }
static void SectionLinkSources(void *tables, void *targets)
{ (void)tables; (void)targets; }

//  CDocumentReadSections  (sub_1_149B750, 0x149B760 - 0x149B9FB) -- the
//  section reader (userpurge: the tables block in ECX, the logic on the stack):
//  bail when the +0x58 owner word is clear, otherwise for each of the twelve
//  section names run vt[6](name) && reader(logic, tables+offset) && vt[7], and
//  when vt[5] reports no error run the five final checks (each failure
//  reporting its own message through vt[16] + ErrorAppendAnsi).
static char CDocumentReadSections(void *tables, void *logic)
{
    char *t = (char *)tables;
    if (*(DWORD *)(t + 88) == 0)
        return 0;
    if (SerialReadTag(logic, "CategoryMixer") && SectionReaderCategoryMixer(logic, t + 176))
        SerialEndTag(logic);
    if (SerialReadTag(logic, "Triggers") && SectionReaderTriggers(logic, t))
        SerialEndTag(logic);
    if (SerialReadTag(logic, "Banks") && SectionReaderBanks(logic, t + 12))
        SerialEndTag(logic);
    if (SerialReadTag(logic, "Envelopes") && SectionReaderEnvelopes(logic, t + 92))
        SerialEndTag(logic);
    if (SerialReadTag(logic, "Faders") && SectionReaderFaders(logic, t + 104))
        SerialEndTag(logic);
    if (SerialReadTag(logic, "EnvironmentalZones") && SectionReaderEnvironmentalZones(logic, t + 116))
        SerialEndTag(logic);
    if (SerialReadTag(logic, "SourceTables") && SectionReaderSourceTables(logic, t + 28))
        SerialEndTag(logic);
    if (SerialReadTag(logic, "SourceToEffectLinks") && SectionReaderSourceToEffectLinks(logic, t + 152))
        SerialEndTag(logic);
    if (SerialReadTag(logic, "EffectTables") && SectionReaderEffectTables(logic, t + 48))
        SerialEndTag(logic);
    if (SerialReadTag(logic, "SourceExports") && SectionReaderSourceExports(logic, t + 128))
        SerialEndTag(logic);
    if (SerialReadTag(logic, "EffectExports") && SectionReaderEffectExports(logic, t + 140))
        SerialEndTag(logic);
    if (SerialReadTag(logic, "Variables") && SectionReaderVariables(logic, t + 164))
        SerialEndTag(logic);
    if (((int (WINAPI *)(void *))F3_VT(logic)[5])(logic) == 0)
    {
        const char *msg = 0;
        if (SectionCheckFaderNames(t + 104) == 0)
            msg = "Fader names are not unique.";
        else if (SectionCheckSourceIds(t) == 0)
            msg = "Duplicate Source ids - aborting...";
        else if (SectionCheckSourceEffects(t) == 0)
            msg = "Could not build the Source Effect index...";
        else if (SectionCheckDependencies(t) == 0)
            msg = "Dependency check failed...";
        if (msg != 0)
        {
            void *err = SerialErrorObject(logic);
            ErrorAppendAnsi(err, msg);
            return 0;
        }
        if (g_SerialisationLinkFlag != 0)
            SectionLinkSources(t, t + 24);
    }
    return 1;
}

//  CDocumentParseSections  (sub_1_146DE10, 0x146DE20 - 0x146DE53) -- register
//  the document as "CDocument", run CDocumentReadSections over its +4 tables
//  block and unregister it (thiscall).
static char CDocumentParseSections(void *doc, void *logic)
{
    ParserAddObject(logic, "CDocument", doc);
    char r = CDocumentReadSections((void *)((DWORD *)doc)[1], logic);
    ParserRemoveObject(logic, "CDocument");
    return r;
}

//  ReadSerialisationObject  (sub_1_145EE60, 0x145EE70 - 0x145EE9F) -- the
//  element wrapper (cdecl): vt[6](name) && CDocumentParseSections && vt[7].
static char ReadSerialisationObject(void *logic, const char *name, void *doc)
{
    return SerialReadTag(logic, name) != 0
        && CDocumentParseSections(doc, logic) != 0
        && SerialEndTag(logic) != 0;
}

// ---- the version token readers ----

//  ReadVersionToken  (sub_1_1470A10, 0x1470A20 - 0x1470BB5) -- the version /
//  magic token reader (cdecl, caller cleans): dispatches on the logic's vt[0]
//  format kind.  XML (1): state 0 reads the current tag's data slot through
//  vt[15] and VersionPrefixParse's it ("Could not convert '<slot>' into a
//  formatted version number" on failure); state 1 assigns the caller's block
//  to a fresh slot, appends its 12th byte through SlotAppendChar and reads
//  through vt[15].  Binary (0): state 0 reads four words through vt[8] and
//  WordQuadStoreSwap's them into the caller's block; state 1 WordQuadLoadSwap-
//  copies the block then reads and discards four words.  The vt[5] state is
//  always 0 in this build (both logics' slot 5 return 0), so the state-1 and
//  fall-through branches are dead.
static char ReadVersionToken(void *logic, unsigned char *Source)
{
    int kind = ((int (WINAPI *)(void *))F3_VT(logic)[0])(logic);
    if (kind != 0)
    {
        if (kind == 1)
        {
            int state = ((int (WINAPI *)(void *))F3_VT(logic)[5])(logic);
            if (state == 0)
            {
                F3SharedBuffer *slotVar = 0;
                F3SharedBuffer **slot = InitSharedSlot(&slotVar);
                if (((char (WINAPI *)(void *, F3SharedBuffer **))F3_VT(logic)[15])(logic, slot) != 0)
                {
                    if (VersionPrefixParse(Source, slot) != 0)
                    {
                        ReleaseSharedSlot(slot);
                        return 1;
                    }
                    void *err = SerialErrorObject(logic);
                    ErrorAppendAnsi(err, "Could not convert '");
                    ErrorAppendSlot(err, slot);
                    ErrorAppendAnsi(err, "' into a formatted version number");
                }
                ReleaseSharedSlot(slot);
                return 0;
            }
            if (state == 1)
            {
                F3SharedBuffer *slotVar = 0;
                F3SharedBuffer **slot = InitSharedSlot(&slotVar);
                SetSaveGamePath(slot, (const char *)Source);
                SlotAppendChar(slot, Source[12]);
                if (((char (WINAPI *)(void *, F3SharedBuffer **))F3_VT(logic)[15])(logic, slot) != 0)
                {
                    ReleaseSharedSlot(slot);
                    return 1;
                }
                ReleaseSharedSlot(slot);
                return 0;
            }
            return 0;
        }
        return 0;
    }
    int state = ((int (WINAPI *)(void *))F3_VT(logic)[5])(logic);
    DWORD words[4];
    if (state == 1)
    {
        WordQuadLoadSwap((const DWORD *)Source, &words[0], &words[1], &words[2], &words[3]);
        for (int i = 0; i < 4; ++i)
            if (((char (WINAPI *)(void *, DWORD *))F3_VT(logic)[8])(logic, &words[i]) == 0)
                return 0;
        return 1;
    }
    if (state == 0)
    {
        for (int i = 0; i < 4; ++i)
            if (((char (WINAPI *)(void *, DWORD *))F3_VT(logic)[8])(logic, &words[i]) == 0)
                return 0;
        WordQuadStoreSwap((DWORD *)Source, words[0], words[1], words[2], words[3]);
        return 1;
    }
    return 0;
}

//  ReadElementTokenEquals  (sub_1_14731A0, 0x14731B0 - 0x147320F) -- the
//  element-token wrapper: vt[6](tag) && ReadVersionToken(logic, source) && vt[7].
static char ReadElementTokenEquals(void *logic, const char *tag, unsigned char *source)
{
    return SerialReadTag(logic, tag) != 0
        && ReadVersionToken(logic, source) != 0
        && SerialEndTag(logic) != 0;
}

//  ReadWordTokenEquals  (sub_1_1472D80, 0x1472D90 - 0x1472DCF) -- the word-
//  token wrapper: vt[6](tag) && vt[8](out) && vt[7].
static char ReadWordTokenEquals(void *logic, const char *tag, unsigned int *out)
{
    return SerialReadTag(logic, tag) != 0
        && ((char (WINAPI *)(void *, unsigned int *))F3_VT(logic)[8])(logic, out) != 0
        && SerialEndTag(logic) != 0;
}

// ---- the logic constructors / destructors ----

//  CReadXMLLogicCtor  (sub_1_14713C0, 0x14713D0 - 0x147158F) -- the
//  CReadXMLLogic constructor (thiscall + retn 8): the IParser / CBase / CMap
//  vftable installs + CMapBaseCtor, the own vftable over +0, the state byte /
//  error slot / embedded CStringStream / text slot init, the whole-stream read
//  into the global XML buffer (growing it + registering the atexit free), the
//  text slot assign, the CTagCreator alloc and the TagCreatorParse -- on
//  success the creator's current word is cleared; on failure the
//  "Line(n), Char(m), " error is appended and the creator torn down.
static void *CReadXMLLogicCtor(void *obj, void *stream, void *errSlot)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0x01B70224;    // &NSupport::Serialisation::IParser::`vftable'
    o[1] = 0x01B6FF04;    // &...Intrusive::CBase<...>::`vftable'
    CMapBaseCtor(o + 2);
    o[1] = 0x01B70188;    // &...Intrusive::CMap<...>::`vftable'
    o[0] = 0x01B70284;    // &NSupport::Serialisation::CReadXMLLogic::`vftable'
    ((BYTE *)o)[16] = 0;  // +0x10: the state byte
    o[5] = (DWORD)errSlot;
    CStringStreamInit(o + 6);              // +0x18
    InitSharedSlot((F3SharedBuffer **)(o + 8));    // +0x20: the text slot
    int len = ((int (WINAPI *)(void *))F3_VT(stream)[7])(stream);
    if ((g_SerialisationXmlBuffer[2] & 1) == 0)
    {
        g_SerialisationXmlBuffer[2] |= 1;
        g_SerialisationXmlBuffer[0] = 0;
        g_SerialisationXmlBuffer[1] = 0;
        atexit(SerialisationBufferAtexit);
    }
    SerialisationBufferReserve(&g_SerialisationXmlBuffer[0], (unsigned int)len + 1);
    ((void (WINAPI *)(void *, long long, int))F3_VT(stream)[5])(stream, 0, 0);   // seek 0
    char *buf = (char *)g_SerialisationXmlBuffer[0];
    struct { char *data; unsigned int off; } rd;
    rd.data = buf;
    rd.off = 0;
    ((void (WINAPI *)(void *, void *, unsigned int))F3_VT(stream)[3])(stream, &rd, (unsigned int)len);
    buf[len] = 0;
    SetSaveGamePath((F3SharedBuffer **)(o + 8), buf);
    F3SharedBuffer *textErrSlot = 0;
    InitSharedSlot(&textErrSlot);
    unsigned int outBlock[4];
    CTagSlotInit(outBlock, &textErrSlot);
    void *tagCreator = LHAlloc(12);
    if (tagCreator != 0)
    {
        *(DWORD *)tagCreator = 0x01B6FEC4;    // &NSupport::Serialisation::CTagCreator::`vftable'
        ((DWORD *)tagCreator)[1] = 0;
        ((DWORD *)tagCreator)[2] = 0;
    }
    o[9] = (DWORD)tagCreator;
    if (TagCreatorParse((F3SharedBuffer **)(o + 8), tagCreator, outBlock) != 0)
    {
        if (tagCreator != 0)
            ((DWORD *)tagCreator)[2] = 0;
        ReleaseSharedSlot(&textErrSlot);
        return obj;
    }
    if (o[5] != 0)
    {
        ((DWORD *)o[5])[2] = outBlock[1];
        void *err = (void *)o[5];
        ErrorAppendAnsi(err, "Line(");
        ErrorAppendUint(err, outBlock[2]);
        ErrorAppendAnsi(err, "), Char(");
        ErrorAppendUint(err, outBlock[3]);
        ErrorAppendAnsi(err, "), ");
        ErrorAppendSlot(err, (F3SharedBuffer **)outBlock[0]);
    }
    if (tagCreator != 0)
        ((void (WINAPI *)(void *, int))F3_VT(tagCreator)[4])(tagCreator, 1);
    o[9] = 0;
    ReleaseSharedSlot(&textErrSlot);
    return obj;
}

//  CReadXMLLogicDtor  (sub_1_1471580, 0x1471590 - 0x14715EF) -- the
//  CReadXMLLogic destructor (thiscall): reinstall the vftable, tear down the
//  tag creator (vt[4](1)), release the text slot, reset the embedded stream
//  and tail-jump the shared IParser teardown.
static void CReadXMLLogicDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    void *tagCreator = (void *)o[9];      // +0x24
    o[0] = 0x01B70284;
    if (tagCreator != 0)
    {
        ((void (WINAPI *)(void *, int))F3_VT(tagCreator)[4])(tagCreator, 1);
        o[9] = 0;
    }
    ReleaseSharedSlot((F3SharedBuffer **)(o + 8));   // +0x20: the text slot
    CStringStreamReset(o + 6);            // +0x18
    IParserCommonDtor(obj);
}

//  CReadBinaryLogicCtor  (sub_1_1471A90, 0x1471AA0 - 0x1471B2F) -- the
//  CReadBinaryLogic constructor (thiscall + retn 8): the vftable installs +
//  CMapBaseCtor, the own vftable over +0, the stream store + AddRef, the
//  embedded CStringStream init and -- when the flag is set -- the empty-tag /
//  version-token validation (releasing the stream on failure).
static void *CReadBinaryLogicCtor(void *obj, void *stream, int flag)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0x01B70224;    // &NSupport::Serialisation::IParser::`vftable'
    o[1] = 0x01B6FF04;    // &...Intrusive::CBase<...>::`vftable'
    CMapBaseCtor(o + 2);
    o[1] = 0x01B70188;    // &...Intrusive::CMap<...>::`vftable'
    o[0] = 0x01B703D4;    // &NSupport::Serialisation::CReadBinaryLogic::`vftable'
    o[4] = (DWORD)stream;                 // +0x10: the stream
    if (stream != 0)
        ((void (WINAPI *)(void *))F3_VT(stream)[1])(stream);   // AddRef
    CStringStreamInit(o + 5);             // +0x14
    if (flag != 0
        && (SerialReadTag(obj, "") == 0
            || ReadVersionToken(obj, (unsigned char *)g_SerialisationHashToken) == 0
            || SerialEndTag(obj) == 0))
    {
        void *s = (void *)o[4];
        if (s != 0)
        {
            ((void (WINAPI *)(void *))F3_VT(s)[2])(s);   // Release
            o[4] = 0;
        }
    }
    return obj;
}

//  CReadBinaryLogicDtor  (sub_1_1471B30, 0x1471B40 - 0x1471B8F) -- the
//  CReadBinaryLogic destructor (thiscall): reinstall the vftable, reset the
//  embedded stream, release the stream and tail-jump the shared teardown.
static void CReadBinaryLogicDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0x01B703D4;
    CStringStreamReset(o + 5);            // +0x14
    void *stream = (void *)o[4];          // +0x10
    if (stream != 0)
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);   // Release
    IParserCommonDtor(obj);
}

// ---- the probe + the nested copy ----

//  ProbeAudioFileFormat  (sub_1_1471C20, 0x1471C30 - 0x1471E8F) -- the
//  file-type probe (cdecl): 3 when the file is shorter than 16 bytes or the
//  head read fails; 0 for XML (the first 16 bytes' prefix matches "<?xml"
//  case-insensitively); otherwise the binary path -- a fresh CBasicStream +
//  CReadBinaryLogic + ReadElementTokenEquals against the 16-byte
//  "############" token decides 1 (the binary magic at 0x1D6DFD4) vs 2 (the
//  nested token at 0x1D6DFE4 -- the same value, so dead) vs 3.
static int ProbeAudioFileFormat(void *file)
{
    int size = ((int (WINAPI *)(void *))F3_VT(file)[7])(file);
    if (size < 0x10)
        return 3;
    char buf16[17];
    memset(buf16, 0, sizeof(buf16));
    struct { char *data; unsigned int off; } rd;
    rd.data = buf16;
    rd.off = 0;
    if (((int (WINAPI *)(void *, void *, int, int, int, int))F3_VT(file)[3])(file, &rd, 0, 0, 16, 0) < 0)
        return 3;
    F3SharedBuffer *slotA = 0;            // "<?xml"
    F3SharedBuffer *slotB = 0;            // the 16-byte head
    SetSharedSlot(&slotA, "<?xml", -1);
    SetSharedSlot(&slotB, buf16, -1);
    unsigned int headLen = (slotA != 0) ? slotA->length : 0;
    //  the substring out slot reuses the read descriptor local, as the original
    F3SharedBuffer *subOut = 0;
    F3SharedBuffer **sub = SubstringSharedSlot(&slotB, &subOut, 0, (int)headLen);
    CopySharedSlot(&slotB, sub);
    ReleaseSharedSlot(&subOut);
    const char *bData = (slotB != 0) ? (const char *)slotB->data : "";
    const char *aData = (slotA != 0) ? (const char *)slotA->data : "";
    if (_stricmp(aData, bData) == 0)
    {
        ReleaseSharedSlot(&slotB);
        ReleaseSharedSlot(&slotA);
        return 0;
    }
    ReleaseSharedSlot(&slotB);
    ReleaseSharedSlot(&slotA);
    void *stream = 0;
    NewBasicStream(&stream, file, 0, 0, 0x10000u);
    if (stream == 0)
        return 3;
    char logic[0x1C];                     // the 28-byte CReadBinaryLogic
    CReadBinaryLogicCtor(logic, stream, 0);
    DWORD token[4];
    token[0] = 0x23232323; token[1] = 0x23232323;
    token[2] = 0x23232323; token[3] = 0;
    if (ReadElementTokenEquals(logic, "", (unsigned char *)token) == 0)
    {
        CReadBinaryLogicDtor(logic);
        if (stream != 0)
            ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
        return 3;
    }
    //  both constants (0x1D6DFD4 / 0x1D6DFE4) hold the same 16 bytes, so the
    //  second comparison (return 2) is unreachable dead code -- modelled anyway
    if (TokenBlockEquals16(token, g_SerialisationHashToken) != 0)
    {
        CReadBinaryLogicDtor(logic);
        if (stream != 0)
            ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
        return 1;
    }
    if (TokenBlockEquals16(token, g_SerialisationHashToken) == 0)
    {
        CReadBinaryLogicDtor(logic);
        if (stream != 0)
            ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
        return 3;
    }
    CReadBinaryLogicDtor(logic);
    if (stream != 0)
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
    return 2;
}

//  CopyEntryToMemoryFile  (sub_1_14721A0, 0x14721B0 - 0x14724BB) -- the
//  nested-entry copy (cdecl): for the XML / plain-binary formats, read the
//  whole entry through a reserved scratch buffer and write it into the memory
//  file (vt[6]); for the nested format, decompress through the local
//  CZlibCompressor over a CBasicStream + CReadBinaryLogic (the "############"
//  token check, the two length words, the src/dst buffers and the deflate
//  copy), requiring the produced count to equal the destination length.
static char CopyEntryToMemoryFile(void *file, void *memFile)
{
    int fmt = ProbeAudioFileFormat(file);
    if (fmt < 2)
    {
        int size = ((int (WINAPI *)(void *))F3_VT(file)[7])(file);
        struct { char *data; unsigned int cap; } desc;
        desc.data = 0;
        desc.cap = 0;
        SerialisationBufferReserve(&desc, (unsigned int)size);
        char *buf = desc.data;
        struct { char *data; unsigned int off; } rd;
        rd.data = buf;
        rd.off = 0;
        if (((int (WINAPI *)(void *, void *, int, int, int, int))F3_VT(file)[3])(file, &rd, 0, 0, size, 0) >= 0)
        {
            struct { char *data; unsigned int off; } wd;
            wd.data = buf;
            wd.off = 0;
            if (((int (WINAPI *)(void *, void *, int, int, int))F3_VT(memFile)[6])(memFile, &wd, 0, 0, size) >= 0)
            {
                if (buf != 0)
                    LHFree(buf);
                return 1;
            }
        }
        if (buf != 0)
            LHFree(buf);
        return 0;
    }
    if (fmt != 2)
        return 0;
    char comp[0x40];                      // the 52-byte CZlibCompressor block
    ZlibCompressorInit(comp);
    void *stream = 0;
    NewBasicStream(&stream, file, 0, 0, 0x10000u);
    if (stream == 0)
    {
        ZlibCompressorReset(comp);
        return 0;
    }
    char logic[0x1C];                     // the 28-byte CReadBinaryLogic
    CReadBinaryLogicCtor(logic, stream, 0);
    DWORD token[4];
    token[0] = 0x23232323; token[1] = 0x23232323;
    token[2] = 0x23232323; token[3] = 0;
    if (ReadElementTokenEquals(logic, "", (unsigned char *)token) == 0
        || TokenBlockEquals16(token, g_SerialisationHashToken) == 0)
        goto dtor;
    unsigned int lenA = 0, lenB = 0;
    if (ReadWordTokenEquals(logic, "", &lenA) == 0
        || ReadWordTokenEquals(logic, "", &lenB) == 0)
        goto dtor;
    struct { char *data; unsigned int cap; } srcDesc;
    srcDesc.data = 0;
    srcDesc.cap = 0;
    BufferAllocSet(&srcDesc, lenB);
    char *srcData = srcDesc.data;
    struct { char *data; unsigned int off; } rd;
    rd.data = srcData;
    rd.off = 0;
    if (((int (WINAPI *)(void *, void *, unsigned int))F3_VT(stream)[3])(stream, &rd, lenB) < 0)
    {
        BufferRelease(&srcDesc);
        goto dtor;
    }
    struct { char *data; unsigned int cap; } dstDesc;
    dstDesc.data = 0;
    dstDesc.cap = 0;
    BufferAllocSet(&dstDesc, lenA);
    char *dstData = dstDesc.data;
    int outBlock[2];
    ZlibCompressorCopy(comp, outBlock, srcData, (int)lenB, dstData, (int)lenA);
    if (outBlock[1] != (int)lenA)
    {
        BufferRelease(&dstDesc);
        BufferRelease(&srcDesc);
        goto dtor;
    }
    struct { char *data; unsigned int off; } wd;
    wd.data = dstData;
    wd.off = 0;
    if (((int (WINAPI *)(void *, void *, int, int, int))F3_VT(memFile)[6])(memFile, &wd, 0, 0, (int)lenA) < 0)
    {
        BufferRelease(&dstDesc);
        BufferRelease(&srcDesc);
        goto dtor;
    }
    BufferRelease(&dstDesc);
    BufferRelease(&srcDesc);
    CReadBinaryLogicDtor(logic);
    if (stream != 0)
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
    ZlibCompressorReset(comp);
    return 1;
dtor:
    CReadBinaryLogicDtor(logic);
    if (stream != 0)
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
    ZlibCompressorReset(comp);
    return 0;
}

//  LoadAudioObjectFromDocument  (sub_1_145F0F0, 0x145F100 - 0x145F290) -- the
//  AudioObject loader over a document's source file: reset the caller's error
//  slot, ProbeAudioFileFormat the file, wrap it in the 72-byte
//  LHVFS::CBasicStream (NewBasicStream, the 0x10000 width), then run the
//  NSupport::Serialisation parse of the "AudioObject" element into the
//  document: the CReadXMLLogic / CReadBinaryLogic chain for formats 0 / 1, or
//  the nested-entry recursion (NewMemoryFileEx + CopyEntryToMemoryFile +
//  re-entry) for format 2.  The only real caller, AudioDocumentRegister, always
//  passes a null error slot.
static char LoadAudioObjectFromDocument(void *doc, void *file, void *errSlot)
{
    if (errSlot != 0)
    {
        ((DWORD *)errSlot)[2] = 0;
        CCharStringAssignAnsi(errSlot, "");
    }
    int fmt = ProbeAudioFileFormat(file);
    void *stream = 0;
    NewBasicStream(&stream, file, 0, 0, 0x10000u);
    if (stream == 0)
        return 0;
    if (fmt == 0)
    {
        char logic[0x28];                 // the 40-byte CReadXMLLogic
        CReadXMLLogicCtor(logic, stream, errSlot);
        char r = ReadSerialisationObject(logic, "AudioObject", doc);
        CReadXMLLogicDtor(logic);
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);   // Release
        return r;
    }
    if (fmt == 1)
    {
        char logic[0x28];                 // the 28-byte CReadBinaryLogic
        CReadBinaryLogicCtor(logic, stream, 1);
        char r = ReadSerialisationObject(logic, "AudioObject", doc);
        CReadBinaryLogicDtor(logic);
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);   // Release
        return r;
    }
    if (fmt != 2)
    {
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);   // Release
        return 0;
    }
    //  the nested entry: a fresh CMemoryFile sized by the file's vt[10] count,
    //  the entry copied into it, then the loader re-enters over it.  The
    //  AddRef/Release pair on the memory file nets zero (NewMemoryFileEx
    //  already AddRefs internally) -- modelled literally.
    int count = ((int (WINAPI *)(void *))F3_VT(file)[10])(file);
    void *memSlotVar = 0;
    NewMemoryFileEx(&memSlotVar, 0, count);    // size 0, flag = count
    void *memFile = memSlotVar;
    if (memFile != 0)
        ((void (WINAPI *)(void *))F3_VT(memFile)[1])(memFile);   // AddRef
    if (memFile != 0)
        ((void (WINAPI *)(void *))F3_VT(memFile)[2])(memFile);   // Release
    if (memFile == 0)
    {
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);     // Release
        return 0;
    }
    if (CopyEntryToMemoryFile(file, memFile) != 0)
    {
        char r = LoadAudioObjectFromDocument(doc, memFile, errSlot);
        ((void (WINAPI *)(void *))F3_VT(memFile)[2])(memFile);   // Release
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);     // Release
        return r;
    }
    ((void (WINAPI *)(void *))F3_VT(memFile)[2])(memFile);       // Release
    ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);         // Release
    return 0;
}


// =============================================================
//  The slot-tree family -- the engine's std::map<unsigned, F3SharedBuffer *>
//  red-black tree (SlotTreeFindOrAdd 0x496030, SlotTreeInsertOrLocate
//  0x4969F0, SlotTreeDescend 0x496B90, SlotTreeIterEqual 0x496F80,
//  SlotTreeLocateOrInsert 0x4976B0, SlotTreeInsert 0x4978E0,
//  SlotTreeRotateLeft 0x498D60, SlotTreeRotateRight 0x498DC0,
//  SlotTreeIterPrev 0x499640, SlotTreeIterNext 0x4996D0; the matching ctor is
//  sub_1_496980 / 0x496990 and is NOT ported here).
//
//  Same shape as the BankCacheTree family above, but the nodes are 24 bytes
//  and the payload is a single refcounted F3SharedBuffer * slot:
//
//  Slot-tree object (e.g. the audio dictionary at 0x1DDC7F8, 32 bytes):
//    +0x00  head    -- the 4-byte back-reference block (block[0] = the tree
//                     object; the ctor LHAlloc(4)s it and stores it here).  It
//                     is carried into every out-iterator and re-checked by the
//                     __invalid_parameter_noinfo guards.
//    +0x18  H       -- the 24-byte sentinel head block
//    +0x1C  count   -- the node count
//
//  Head block H (24 bytes): +0x00 leftmost, +0x04 root, +0x08 rightmost (all
//  self when empty), +0x14 the colour byte, +0x15 the sentinel flag (1 -- it
//  terminates every walk).
//
//  Tree node (24 bytes, LHAlloc(24)):
//    +0x00 left    +0x04 parent    +0x08 right   (the head block is the nil)
//    +0x0C key     -- unsigned; the tree is ordered so the LEFT subtree holds
//                     the keys >= the node's own key
//    +0x10 value   -- the F3SharedBuffer * slot (RefSharedSlot'd on insert)
//    +0x14 colour byte (0 = red, 1 = black), +0x15 sentinel flag (0)
//
//  Iterators are adjacent {tag, node} dword pairs: the tag must equal the
//  tree's +0x00 head block, and the node word is rewritten in place by the
//  advance helpers.
// =============================================================

//  SlotTreeRotateLeft  (sub_1_498D50, 0x498D60 - 0x498DAE) -- red-black
//  rotate-left.  [NOT byte-identical] placement-dependent (the relative calls
//  + the H root-slot indirection).
//
//  void SlotTreeRotateLeft(void *obj, void *x)   -- thiscall + retn 4
//
//  y = x->right takes x's place (including the H[1] root slot and the
//  parent-child relink) and x becomes y's left child.
// =============================================================
static void *SlotTreeRotateLeft(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = *(char **)(X + 8);              // y = x->right
    char *yl = *(char **)Y;                   // y->left

    *(char **)(X + 8) = yl;                   // x->right = y->left
    if (*(BYTE *)(yl + 0x15) == 0)
        *(char **)(yl + 4) = X;               // y->left->parent = x

    char *xp = *(char **)(X + 4);             // x->parent
    *(char **)(Y + 4) = xp;                   // y->parent = x->parent

    char *H = *(char **)((char *)obj + 0x18);
    if (X == *(char **)(H + 4))               // x was the root
    {
        *(char **)(H + 4) = Y;
        *(char **)Y = X;                      // y->left = x
        *(char **)(X + 4) = Y;                // x->parent = y
    }
    else
    {
        char *P = xp;
        if (X == *(char **)P)                 // x was the left child
            *(char **)P = Y;
        else
            *(char **)(P + 8) = Y;            // x was the right child
        *(char **)Y = X;
        *(char **)(X + 4) = Y;
    }
    return Y;
}

//  SlotTreeRotateRight  (sub_1_498DB0, 0x498DC0 - 0x498E12) -- red-black
//  rotate-right.  [NOT byte-identical] placement-dependent (as above).
//
//  void SlotTreeRotateRight(void *obj, void *x)   -- thiscall + retn 4
//
//  Mirror of SlotTreeRotateLeft (y = x->left).
// =============================================================
static void *SlotTreeRotateRight(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = *(char **)X;                    // y = x->left
    char *yr = *(char **)(Y + 8);             // y->right

    *(char **)X = yr;                         // x->left = y->right
    if (*(BYTE *)(yr + 0x15) == 0)
        *(char **)(yr + 4) = X;               // y->right->parent = x

    *(char **)(Y + 4) = *(char **)(X + 4);    // y->parent = x->parent

    char *H = *(char **)((char *)obj + 0x18);
    if (X == *(char **)(H + 4))               // x was the root
    {
        *(char **)(H + 4) = Y;
        *(char **)(Y + 8) = X;                // y->right = x
        *(char **)(X + 4) = Y;                // x->parent = y
    }
    else
    {
        char *P = *(char **)(X + 4);
        if (X == *(char **)(P + 8))           // x was the right child
            *(char **)(P + 8) = Y;
        else
            *(char **)P = Y;                  // x was the left child
        *(char **)(Y + 8) = X;
        *(char **)(X + 4) = Y;
    }
    return Y;
}

//  SlotTreeInsert  (sub_1_4978D0, 0x4978E0 - 0x497B30) -- the workhorse insert:
//  allocate the 24-byte node, link it under `parent` (or rebuild the H
//  triple when the tree was empty), run the red-black insert fix-up, force the
//  root colour, and write {head, node} to the out-iterator.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to LHAlloc /
//  RefSharedSlot / the rotate helpers / BankCacheTreeTooLong).
//
//  void *SlotTreeInsert(void *obj, void *out, int side, void *parent,
//                       void *entry)
//  Original: thiscall + retn 0x10.  `side` picks the child slot when the
//  parent is a real node (1 = left, 0 = right); `entry` is the {key, value}
//  pair -- the node key is entry[0] and the node's value slot is
//  RefSharedSlot'd over entry[1].  The fix-up loop keeps the disasm's
//  "i = parent" trick before each rotate pair.
// =============================================================
static void *SlotTreeInsert(void *obj, void *out, int side,
                            void *parent, void *entry)
{
    char *m = (char *)obj;
    char *H = *(char **)(m + 0x18);

    if (*(DWORD *)(m + 0x1C) >= 0x1FFFFFFEu)
        BankCacheTreeTooLong();               // std::length_error, same message

    char *node = (char *)LHAlloc(24);
    if (node != 0)
    {
        *(char **)node = H;                   // left = the head block
        *(char **)(node + 4) = (char *)parent;
        *(char **)(node + 8) = H;             // right = the head block
        *(int *)(node + 0xC) = *(int *)entry; // the key
        RefSharedSlot((F3SharedBuffer **)(node + 0x10),
                      (F3SharedBuffer **)((char *)entry + 4));
        *(BYTE *)(node + 0x14) = 0;
        *(BYTE *)(node + 0x15) = 0;
    }

    *(DWORD *)(m + 0x1C) += 1;

    H = *(char **)(m + 0x18);
    if (parent == (void *)H)
    {
        *(char **)(H + 4) = node;             // root
        *(char **)H = node;                   // leftmost
        *(char **)(H + 8) = node;             // rightmost
    }
    else if (side != 0)
    {
        *(char **)parent = node;              // parent->left
        if (parent == *(void **)H)
            *(void **)H = node;               // the leftmost grew
    }
    else
    {
        *(char **)((char *)parent + 8) = node; // parent->right
        if (parent == *(void **)(H + 8))
            *(void **)(H + 8) = node;         // the rightmost grew
    }

    // ---- the insert fix-up (the disasm's rebalance loop) ----
    char *i = node;
    while (*(BYTE *)(*(char **)(i + 4) + 0x14) == 0)   // the parent is red
    {
        char *P = *(char **)(i + 4);           // the parent
        char *G = *(char **)(P + 4);           // the grandparent
        if (P == *(char **)G)                  // P == G->left
        {
            char *uncle = *(char **)(G + 8);
            if (*(BYTE *)(uncle + 0x14) != 0)  // uncle is black: rotate pair
            {
                if (i == *(char **)(P + 8))    // i == P->right
                {
                    i = P;                     // the original's trick: the
                    SlotTreeRotateLeft(obj, P);// recolour targets G below
                }
                *(BYTE *)(*(char **)(i + 4) + 0x14) = 1;
                *(BYTE *)(*(char **)(*(char **)(i + 4) + 4) + 0x14) = 0;
                SlotTreeRotateRight(obj, *(char **)(*(char **)(i + 4) + 4));
            }
            else                               // uncle is red: recolor + climb
            {
                *(BYTE *)(P + 0x14) = 1;
                *(BYTE *)(uncle + 0x14) = 1;
                *(BYTE *)(*(char **)(P + 4) + 0x14) = 0;
                i = *(char **)(P + 4);
            }
        }
        else                                   // P == G->right
        {
            char *uncle = *(char **)G;
            if (*(BYTE *)(uncle + 0x14) != 0)
            {
                if (i == *(char **)P)          // i == P->left
                {
                    i = P;
                    SlotTreeRotateRight(obj, P);
                }
                *(BYTE *)(*(char **)(i + 4) + 0x14) = 1;
                *(BYTE *)(*(char **)(*(char **)(i + 4) + 4) + 0x14) = 0;
                SlotTreeRotateLeft(obj, *(char **)(*(char **)(i + 4) + 4));
            }
            else
            {
                *(BYTE *)(P + 0x14) = 1;
                *(BYTE *)(uncle + 0x14) = 1;
                *(BYTE *)(*(char **)(P + 4) + 0x14) = 0;
                i = *(char **)(P + 4);
            }
        }
    }
    *(BYTE *)(*(char **)(*(char **)(m + 0x18) + 4) + 0x14) = 1;  // the root

    *(void **)((char *)out + 4) = node;        // out[1] = the new node
    *(void **)out = *(void **)m;               // out[0] = the head block
    return out;
}

//  SlotTreeIterNext  (sub_1_4996C0, 0x4996D0 - 0x499733) -- advance a slot-tree
//  in-order iterator to its successor (in place).  [NOT byte-identical]
//  placement-dependent (the __invalid_parameter_noinfo IAT-slot calls).
//
//  void SlotTreeIterNext(void *iter)   -- thiscall, plain retn
//
//  With a real right child the successor is the leftmost node of that right
//  subtree; otherwise it climbs the parent chain while the node is the parent's
//  right child.
// =============================================================
static void SlotTreeIterNext(void *iter)
{
    void **it = (void **)iter;
    if (it[0] == 0)
        F3InvalidParam();
    char *node = (char *)it[1];
    if (*(BYTE *)(node + 0x15) != 0)          // the node is the head block
    {
        F3InvalidParam();
        return;
    }

    char *right = *(char **)(node + 8);
    if (*(BYTE *)(right + 0x15) == 0)         // a real right child
    {
        char *cur = right;
        while (*(BYTE *)(*(char **)cur + 0x15) == 0)
            cur = *(char **)cur;
        it[1] = cur;                          // successor = leftmost(right)
        return;
    }

    char *up = *(char **)(node + 4);          // climb while it is a right child
    while (*(BYTE *)(up + 0x15) == 0)
    {
        if (it[1] != *(void **)(up + 8))
            break;
        it[1] = up;
        up = *(char **)(up + 4);
    }
    it[1] = up;
}

//  SlotTreeIterPrev  (sub_1_499630, 0x499640 - 0x4996C9) -- advance a slot-tree
//  in-order iterator to its predecessor (in place).  [NOT byte-identical]
//  placement-dependent (as above).
//
//  void SlotTreeIterPrev(void *iter)   -- thiscall, plain retn
//
//  Mirror of SlotTreeIterNext; the head-block iterator takes the original's
//  straight H[2] assignment (and the sentinel re-check) verbatim.
// =============================================================
static void SlotTreeIterPrev(void *iter)
{
    void **it = (void **)iter;
    if (it[0] == 0)
        F3InvalidParam();
    char *node = (char *)it[1];

    if (*(BYTE *)(node + 0x15) != 0)          // the node is the head block
    {
        char *h = *(char **)(node + 8);       // H[2] = the rightmost
        it[1] = h;
        if (*(BYTE *)(h + 0x15) == 0)
            return;
        F3InvalidParam();
        return;
    }

    char *left = *(char **)node;
    if (*(BYTE *)(left + 0x15) != 0)          // no left subtree: climb
    {
        char *up = *(char **)(node + 4);
        while (*(BYTE *)(up + 0x15) == 0)
        {
            if (it[1] != *(void **)up)        // cur != up->left
                break;
            it[1] = up;
            up = *(char **)(up + 4);
        }
        if (*(BYTE *)((char *)it[1] + 0x15) != 0)
        {
            F3InvalidParam();
            return;
        }
        it[1] = up;
        return;
    }

    char *cur = left;
    while (*(BYTE *)(*(char **)(cur + 8) + 0x15) == 0)
        cur = *(char **)(cur + 8);
    it[1] = cur;                              // predecessor = rightmost(left)
}

//  SlotTreeIterEqual  (sub_1_496F70, 0x496F80 - 0x496FA9) -- iterator equality.
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  IAT-slot call).
//
//  int SlotTreeIterEqual(void *iterA, void *iterB)   -- thiscall + retn 4
//
//  Both tags must match (and be non-zero); the result is the node comparison.
// =============================================================
static int SlotTreeIterEqual(void *iterA, void *iterB)
{
    void **a = (void **)iterA;
    void **b = (void **)iterB;
    if (a[0] == 0 || a[0] != b[0])
        F3InvalidParam();
    return a[1] == b[1];
}

//  SlotTreeLocateOrInsert  (sub_1_4976A0, 0x4976B0 - 0x49779A) -- the
//  self-contained locate-or-insert used by the "already at the right spot"
//  exits of SlotTreeInsertOrLocate: it re-descends from the root, then either
//  reports the located node or inserts under the last visited one.
//  [NOT byte-identical] placement-dependent (the E8 calls to SlotTreeInsert /
//  SlotTreeIterPrev / __invalid_parameter_noinfo).
//
//  void *SlotTreeLocateOrInsert(void *obj, void *out, void *entry)
//  Original: thiscall + retn 8.  The out triple is {anchor, node, found}: the
//  first two are copied straight out of the {anchor, node} walk and the third
//  byte is 1 when a new node was created, 0 when an equal key was located.
// =============================================================
static void *SlotTreeLocateOrInsert(void *obj, void *out, void *entry)
{
    char *m = (char *)obj;
    char *o = (char *)out;
    char *e = (char *)entry;
    unsigned int key = *(unsigned int *)e;
    int lessFlag = 1;                          // the v12 side flag
    int goLeft = 1;                            // the v6 flag

    char *H = *(char **)(m + 0x18);
    char *last = H;
    char *cur = *(char **)(H + 4);             // the root

    if (*(BYTE *)(cur + 0x15) == 0)            // a real tree: descend
    {
        for (;;)
        {
            last = cur;
            goLeft = (key < *(unsigned int *)(cur + 0xC));
            lessFlag = goLeft;
            cur = goLeft ? *(char **)cur : *(char **)(cur + 8);
            if (*(BYTE *)(cur + 0x15) != 0)
                break;
        }
    }

    char *anchor = *(char **)m;
    char *parent = last;                       // the insert parent (EDI in the
                                               // original -- it keeps the pre
                                               // -IterPrev node)
    if (goLeft)                                // the key sorts left of `last`
    {
        char *leftmost = *(char **)H;          // H[0] = the leftmost node
        if (anchor == 0)
            F3InvalidParam();
        if (last == leftmost)
        {
            void *inserted[2];
            SlotTreeInsert(obj, inserted, 1, last, e);
            *(char **)o = *(char **)inserted;
            *(char **)(o + 4) = *(char **)((char *)inserted + 4);
            *(BYTE *)(o + 8) = 1;              // created
            return o;
        }
        {
            void *iter[2];                     // {anchor, last}
            iter[0] = anchor;
            iter[1] = last;
            SlotTreeIterPrev(iter);            // last steps to the predecessor
            last = (char *)iter[1];            // (the located-node check only)
        }
    }

    if (*(unsigned int *)(last + 0xC) >= key)  // an equal key sits there
    {
        *(char **)o = anchor;                  // out[0] = the anchor
        *(char **)(o + 4) = last;              // out[1] = the node
        *(BYTE *)(o + 8) = 0;                  // located, not created
        return o;
    }

    {
        void *inserted[2];
        SlotTreeInsert(obj, inserted, lessFlag, parent, e);
        *(char **)o = *(char **)inserted;
        *(char **)(o + 4) = *(char **)((char *)inserted + 4);
        *(BYTE *)(o + 8) = 1;
    }
    return o;
}

//  SlotTreeInsertOrLocate  (sub_1_4969E0, 0x4969F0 - 0x496B8A) -- the
//  find-or-insert dispatcher the caller pre-walks for: given the walk result
//  {anchor, node} it links the new node in the right child slot, or hands the
//  "already located / one step off" cases to SlotTreeLocateOrInsert.
//  [NOT byte-identical] placement-dependent (the E8 calls to SlotTreeInsert /
//  the iterator helpers / SlotTreeLocateOrInsert / the high-VA count word).
//
//  void *SlotTreeInsertOrLocate(void *obj, void *out, void *anchor, void *node,
//                               void *entry)
//  Original: thiscall + retn 0x10.  `anchor` is the tree's head block (the
//  iterator tag) and must equal the tree's +0x00 word; `entry` is the
//  {key, value-slot} pair.  The out pair is {anchor, node}.
// =============================================================
static void *SlotTreeInsertOrLocate(void *obj, void *out, void *anchorArg,
                                    void *nodeArg, void *entry)
{
    char *m = (char *)obj;
    char *o = (char *)out;
    char *a = (char *)anchorArg;
    char *n = (char *)nodeArg;
    char *e = (char *)entry;
    unsigned int key = *(unsigned int *)e;

    if (*(DWORD *)(m + 0x1C) == 0)             // the empty tree
    {
        SlotTreeInsert(obj, o, 1, *(char **)(m + 0x18), e);
        return o;
    }

    char *H = *(char **)(m + 0x18);
    if (a == 0 || a != *(char **)m)
        F3InvalidParam();

    if (n == *(char **)H)                      // n is the leftmost node
    {
        if (key < *(unsigned int *)(n + 0xC))
        {
            SlotTreeInsert(obj, o, 1, n, e);
            return o;
        }
        goto locate;
    }

    H = *(char **)(m + 0x18);
    if (a == 0 || a != *(char **)m)
        F3InvalidParam();

    if (n == H)                                // n is the head block itself
    {
        char *rightmost = *(char **)(H + 8);
        if (*(unsigned int *)(rightmost + 0xC) >= key)
            goto locate;
        {
            void *res;
            res = SlotTreeInsert(obj, o, 0, rightmost, e);
            return res;
        }
    }

    {
        int less = (*(unsigned int *)(n + 0xC) < key);
        int atOrAbove = (*(unsigned int *)(n + 0xC) <= key);

        if (atOrAbove)
        {
            // n->key <= key: only a strict less may still insert.
            if (!less)
                goto locate;
            {
                void *iter[2];                 // {anchor, node}
                iter[0] = a;
                iter[1] = n;
                SlotTreeIterNext(iter);
                char *moved = (char *)iter[1];
                if (moved != *(char **)H && key >= *(unsigned int *)(moved + 0xC))
                    goto locate;
                if (*(BYTE *)(*(char **)((char *)moved + 8) + 0x15) == 0)
                {
                    SlotTreeInsert(obj, o, 1, moved, e);
                    return o;
                }
                return SlotTreeInsert(obj, o, 0, n, e);
            }
        }

        // n->key > key: step back to the predecessor first.
        {
            void *iter[2];                     // {anchor, node}
            iter[0] = a;
            iter[1] = n;
            SlotTreeIterPrev(iter);
            char *moved = (char *)iter[1];
            if (*(unsigned int *)(moved + 0xC) >= key)
            {
                // (the original re-tests the untouched node here and, since it
                //  is still > key, always lands on the locate exit)
                goto locate;
            }
            if (*(BYTE *)(*(char **)((char *)moved + 8) + 0x15) != 0)
                return SlotTreeInsert(obj, o, 0, moved, e);
            return SlotTreeInsert(obj, o, 1, n, e);
        }
    }

locate:
    {
        void *res[2];
        SlotTreeLocateOrInsert(obj, res, e);
        *(char **)o = *(char **)res;
        *(char **)(o + 4) = *(char **)((char *)res + 4);
    }
    return o;
}

//  SlotTreeDescend  (sub_1_496B80, 0x496B90 - 0x496BC6) -- the root descent of
//  the slot-tree walk: follow the left child while the node's key is >= the
//  probe key (the tree keeps the >= keys on the left), else take the right
//  child, and stop at the head block (its +0x15 sentinel byte).  Writes
//  {head block, last} to the out pair and returns it.
//  [BYTE-IDENTICAL] -- a leaf with no calls and no high-VA refs, so the
//  original's 54-byte body is reproduced instruction-for-instruction (EDX
//  carries the walk's "last" node, ESI is pushed only to keep the stack arg
//  addressing stable, exactly as the original does).
//
//  void *SlotTreeDescend(void *obj, void *out, void *key)   -- thiscall + retn 8
// =============================================================
static __declspec(naked) void *SlotTreeDescend(void *obj, void *out, void *key)
{
    __asm
    {
        mov edx, [ecx+18h]                 // H = obj[6]
        mov eax, [edx+4]                   // the root
        cmp byte ptr [eax+15h], 0
        jnz short slot_done                // an empty tree: last stays H
        push esi
        mov esi, [esp+0Ch]                 // the key pointer (hoisted out of
        mov esi, [esi]                     // the loop by the original too)
    slot_walk:                             // the loop-back target is the cmp
        cmp [eax+0Ch], esi
        jnb short slot_left                // node key >= key -> the left child
        mov eax, [eax+8]                   // the right child
        jmp short slot_next
    slot_left:
        mov edx, eax                       // last = cur
        mov eax, [eax]                     // the left child
    slot_next:
        cmp byte ptr [eax+15h], 0
        jz short slot_walk
        pop esi
    slot_done:
        mov eax, [esp+4]                   // out
        mov ecx, [ecx]                     // the tree's head block
        mov [eax+4], edx                   // out[1] = last
        mov [eax], ecx                     // out[0] = the head block
        retn 8
    }
}

// 0x1DDC7F8 -- the audio-document dictionary object (the slot-tree at the heart
//  of AudioDocumentRegister: +0x00 the head block, +0x18 the sentinel head,
//  +0x1C the node count).  Built by the map ctor sub_1_496980 / 0x496990 (not
//  ported), so it stays zeroed here; the only reader is the dead
//  LoadAudioObjectFromDocument success path.
static DWORD g_dword_1DDC7F8[8] = { 0 };

//  SlotTreeFindOrAdd  (sub_1_496020, 0x496030 - 0x49612E) -- the dictionary
//  element getter: descend for `key`, insert an empty-valued node when the key
//  is absent or sorts before the located node, and return the node's
//  F3SharedBuffer * value slot (node + 0x10).  Sole ported caller:
//  AudioDocumentRegister (0x145E440) over the 0x1DDC7F8 dictionary and the
//  &g_dword_1D6A6E4 document counter; the original has 36 call sites (one
//  template instantiation per map type).
//  [NOT byte-identical] placement-dependent (the E8 calls to SlotTreeDescend /
//  RefSharedSlot / SlotTreeInsertOrLocate / SharedBufferFree / the Interlocked
//  IAT slots + the high-VA g_Addend).
//
//  F3SharedBuffer ** __thiscall SlotTreeFindOrAdd(void *obj, void *key)
//  Original: thiscall + retn 4 (the tree object in ECX, the key word on the
//  stack).  Non-static: ManagerTickB (sub_D2FB10, engine/gamemain_gui.cpp)
//  resolves the manager +0xA4 slot tree's key slots through it (declared in
//  gamemain_internal.h).  The insert path builds the {key, value-slot} pair
//  on the stack --
//  the value slot starts empty through RefSharedSlot(&slot, &null) and is
//  released again afterwards, which is what drives the g_Addend
//  increment/decrement dance (the two decrements balance the explicit bump plus
//  the one RefSharedSlot performs).
// =============================================================
F3SharedBuffer **SlotTreeFindOrAdd(void *obj, void *key)
{
    char *m = (char *)obj;
    struct { unsigned int key; F3SharedBuffer *slot; } entry;
    char *walk[2];

    SlotTreeDescend(m, walk, key);
    char *anchor = (char *)walk[0];
    char *node = (char *)walk[1];
    char *H = *(char **)(m + 0x18);

    if (anchor == 0 || anchor != *(char **)m)
        F3InvalidParam();

    if (node == H || *(unsigned int *)key < *(unsigned int *)(node + 0xC))
    {
        F3SharedBuffer *emptySlot = 0;
        char *res[2];
        char *inserted;

        entry.slot = 0;
        entry.key = *(unsigned int *)key;
        InterlockedIncrement(&g_Addend);
        RefSharedSlot(&entry.slot, &emptySlot);    // the new node's value slot

        inserted = (char *)SlotTreeInsertOrLocate(m, res, anchor, node, &entry);
        anchor = (char *)res[0];
        node = (char *)res[1];

        if (entry.slot != 0)
        {
            if (InterlockedDecrement(&entry.slot->refcount) <= 0)
                SharedBufferFree(entry.slot);
        }
        InterlockedDecrement(&g_Addend);
        InterlockedDecrement(&g_Addend);
        (void)inserted;
    }

    if (anchor != 0)
        anchor = *(char **)anchor;             // the head block's owner word
    else
        F3InvalidParam();

    if (node == *(char **)(anchor + 0x18))     // the head block again
        F3InvalidParam();

    return (F3SharedBuffer **)(node + 0x10);   // the value slot
}


// =============================================================
//  SlotTreeDestroySubtree  (sub_1_499A40, 0x499A50 - 0x499AD1, 129 B) -- the
//  in-order destroy of a slot-tree subtree: while the node is not the
//  +0x15-sentinel, recurse into its right subtree (+0x08), release its +0x10
//  F3SharedBuffer * value slot (InterlockedDecrement the refcount at +0xC;
//  at <= 0 reload the slot and SharedBufferFree it) and null the slot, drop
//  the node out of the global live-slot count (g_Addend) and free the node
//  through the heap table's +0x10 slot (the LHFreeCore idiom), then advance
//  to the node's in-order predecessor (+0x00 left) and repeat.  The original
//  is stdcall (`retn 4`, one stack arg) and preserves ECX across the
//  recursion.  Also called from the 0x498D20 / 0xD181E0 / 0xE4A310 /
//  0x145E1A0 regions -- those keep their own local copies here.
//  [NOT byte-identical] placement-dependent (the relative recursive E8 +
//  the InterlockedDecrement / SharedBufferFree IAT-slot calls + the high-VA
//  g_Addend / dword_4_2075AE4 refs).
//
//  void SlotTreeDestroySubtree(void *node)
// =============================================================
static void SlotTreeDestroySubtree(void *node)
{
    for (;;)
    {
        char *n = (char *)node;
        if (*(BYTE *)(n + 0x15) != 0)          // the sentinel
            break;

        SlotTreeDestroySubtree(*(void **)(n + 8));    // the right subtree

        F3SharedBuffer *value = *(F3SharedBuffer **)(n + 0x10);
        void *next = *(void **)n;                    // node->left -- the next in order
        if (value != 0)
        {
            if (InterlockedDecrement((volatile LONG *)&value->refcount) <= 0)
            {
                F3SharedBuffer *again = *(F3SharedBuffer **)(n + 0x10);
                if (again != 0)
                    SharedBufferFree(again);
            }
            *(void **)(n + 0x10) = 0;
        }
        InterlockedDecrement(&g_Addend);
        *(void **)(n + 0x10) = 0;                    // the original's redundant re-store
        LHFreeCore(n);                               // the [dword_4_2075AE4 + 0x10] free slot
        node = next;
    }
}

//  SlotTreeEraseNode  (sub_1_498980, 0x498990 - 0x498D1D, 909 B) -- the
//  slot-tree node erase [remaining stub] -- the red-black erase leaf of the
//  family (thiscall + retn 0xC: the tree in ECX, then (out, tag, node) on
//  the stack).  Behaviour per IDA: throw std::out_of_range ("invalid
//  map/set<T> iterator") when `node` is the +0x15-sentinel; capture the
//  in-order successor by advancing the {tag, node} pair through
//  SlotTreeIterNext (the successor is the out[1] word); unlink `node` --
//  one-child splice (v6 = the sole child relinked into the node's slot,
//  with the H leftmost / root / rightmost fixups using the leftmost /
//  rightmost descents sub_1_499AE0 / sub_1_499AD0) or two-child swap with
//  the successor (the successor relinked into the node's slot, the +0x14
//  colour bytes swapped); run the red-black rebalance loop from the splice
//  point (the SlotTreeRotateLeft / SlotTreeRotateRight family, recolour,
//  climb to the root); release the erased node's +0x10 value slot
//  (InterlockedDecrement to <= 0 -> SharedBufferFree), drop g_Addend and
//  free the node through the heap table's +0x10 slot; decrement the +0x1C
//  count when non-zero; write {head, successor} to the out pair and
//  return it.  Reached only from GuiSlotTreeClear's generic path -- never
//  from the ported call sites, which all pass the whole range (the same
//  remaining-stub posture as NameTableTreeNodeErase / SortedMapNodeErase).
//
//  void *SlotTreeEraseNode(void *obj, void *out, int tag, int node)
static void *SlotTreeEraseNode(void *obj, void *out, int tag, int node)
{
    (void)obj; (void)out; (void)tag; (void)node;
    return 0;
}

//  GuiSlotTreeClear  (sub_1_497790, 0x4977A0 - 0x497882, 226 B) -- the
//  slot-tree "clear the range" leaf: erase the in-order node range
//  [node1, node2), or reset the whole tree when the range covers all of it.
//  One of six near-clone compilations of the same routine (sub_1_43CCA0
//  0x43CCB0 / sub_1_BA7930 0xBA7940 / sub_1_BA67E0 0xBA67F0 /
//  sub_1_D7B4C0 0xD7B4D0 / sub_1_424810 0x424820 -- the GUI release cluster
//  calls whichever the original inlined at each site); the ported code
//  funnels them all through this one body.  The structural twin of
//  NameTableTreeRangeErase / SortedMapEraseRange over the same
//  {+0x00 head tag, +0x18 H, +0x1C count} tree shape.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  __invalid_parameter_noinfo / SlotTreeDestroySubtree / SlotTreeIterNext /
//  SlotTreeEraseNode + the retn 0x14 epilogues).
//
//  void *GuiSlotTreeClear(void *obj, void *out, int tag1, int node1,
//                         int tag2, int node2)
//  Original: thiscall + retn 0x10 (obj in ECX, the 8-byte {tag, node} out
//  scratch and the two {tag, node} bound pairs on the stack).  Non-static:
//  the engine/gamemain_gui.cpp release cluster calls it from ten sites
//  (declared in gamemain_internal.h).  The bounds must match the tree's
//  +0x00 head tag (non-zero bounds must equal it; F3InvalidParam otherwise).
//  Whole-range fast path (node1 == the H's +0x00 leftmost && node2 == the H
//  itself): free the H's +0x04 root subtree through SlotTreeDestroySubtree,
//  rebuild the H as the empty self-linked sentinel and zero the +0x1C count.
//  Generic path otherwise: every pass advances the spilled {tag1, node1}
//  iterator through SlotTreeIterNext and erases the *pre-advance* node
//  through SlotTreeEraseNode [remaining stub], until the cursor reaches
//  node2.  Either way the out pair is {the container's +0x00 head word, the
//  node the erase stopped on} (the H itself on the fast path) and the out is
//  returned.
// =============================================================
void *GuiSlotTreeClear(void *obj, void *out, int tag1, int node1,
                       int tag2, int node2)
{
    char *m = (char *)obj;
    char *H = *(char **)(m + 0x18);

    if (tag1 != 0 && tag1 != *(int *)m)
        F3InvalidParam();

    if (node1 == *(int *)H)
    {
        if (tag2 != 0 && tag2 != *(int *)m)
            F3InvalidParam();
        if (node2 == (int)H)
        {
            //  the whole-range fast path: free the tree and reset the H.
            SlotTreeDestroySubtree(*(void **)(H + 4));   // the +0x04 root subtree
            H = *(char **)(m + 0x18);
            *(char **)(H + 4) = H;
            *(int *)(m + 0x1C) = 0;                      // the +0x1C element count
            *(char **)H = H;
            *(char **)(H + 8) = H;
            ((int *)out)[0] = 0;
            ((int *)out)[1] = *(int *)H;                 // == H after the reset
            ((int *)out)[0] = *(int *)m;
            return out;
        }
    }

    //  the generic path: erase one node per step over [node1, node2).
    for (;;)
    {
        if (tag1 != 0 && tag1 != tag2)
            F3InvalidParam();
        if (node1 == node2)
            break;
        {
            int oldNode = node1;
            int it[2];
            int scratch[2];                             // the original's discarded out block
            it[0] = tag1;
            it[1] = node1;
            SlotTreeIterNext(it);                       // advance the cursor in place
            node1 = it[1];
            SlotTreeEraseNode(m, (void *)scratch, tag1, oldNode);
        }
    }
    ((int *)out)[0] = *(int *)m;
    ((int *)out)[1] = node1;                            // == node2 at the break
    return out;
}


//  RegisterAudioDocumentCommand  (sub_1_1460A00, 0x1460A10 - 0x1460AAC) -- the
//  audio-comms RegisterAudioDocument command stage: guarded by the low byte of
//  the g_ppv_1DDC7E8 system pointer (byte_1DDC828), it builds the 0x84-byte
//  event wrapper (EventObjCtor(this = var_88, 1, 0)), stages a 1-slot
//  allocation (VfsAllocCacheAlloc(&g_unk_1DDC830, 1)) and, on success, installs
//  the CRegisterAudioDocument vftable (0x1B6F790) with +4 = the document index
//  (a1), +8 = the document's stolen tables block (a2's +4 slot, nulled in the
//  document) and +0xC = the event object, finalises the cache and waits on the
//  event (WaitForEvent(-1, 0)); the event is then closed (CloseHandle over the
//  +0x80 handle -- EventStringClose).
//  [NOT byte-identical] placement-dependent (the EventObjCtor /
//  VfsAllocCacheAlloc / VfsAllocCacheFinalize / WaitForEvent / CloseHandle
//  relative + IAT calls and the vftable high-VA ref).
static void RegisterAudioDocumentCommand(void *documentIndex, void *doc)
{
    if (*(unsigned char *)&g_ppv_1DDC7E8 != 0)    // byte_1DDC828: the system-pointer low byte
    {
        BYTE eventObj[0x84];                      // var_88 -- the 0x84-byte event wrapper
        EventObjCtor(eventObj, 1, 0);
        DWORD *staged = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDC830, 1);
        if (staged != 0)
        {
            staged[1] = (DWORD)documentIndex;                 // +4  = the document index
            staged[0] = 0x01B6F790;                           // &CRegisterAudioDocument::`vftable'
            staged[2] = *((DWORD *)doc + 1);                  // +8  = the stolen tables block
            *((DWORD *)doc + 1) = 0;
            staged[3] = (DWORD)eventObj;                      // +0xC = the event object
            VfsAllocCacheFinalize(g_unk_1DDC830);
            WaitForEvent(eventObj, 0xFFFFFFFF, 0);
        }
        CloseHandle(*(HANDLE *)(eventObj + 0x80));            // EventStringClose
    }
}


//  AudioDocumentRegister  (sub_1_145E430, 0x145E440 - 0x145E552) -- the
//  audio-document registrar (stdcall, retn 8: (file, wideName)).  The
//  save-game-path slot + the error strings ("LHAudio not initialised" /
//  "Could not find specified document" / the 0x1BCE523 empty clear), then the
//  CDocument build (CDocumentCtor + CDocumentSetTablesVfsRef(g_dword_1DDC7E4))
//  and the AudioObject load (LoadAudioObjectFromDocument).  On success: the
//  wide name -> wide shared slot (SetSlotWide, the SSO-vs-heap data pick) ->
//  ANSI slot (AnsiFromWideSlot) -> the dictionary element slot
//  (SlotTreeFindOrAdd over the 0x1DDC7F8 tree / &g_dword_1D6A6E4) ->
//  CopySharedSlot of
//  the ANSI slot into it -> both slot releases -> the RegisterAudioDocumentCommand
//  stage (which steals the CDocument's tables block) -> the pre-increment
//  counter value returned as the document index -> CDocumentDtor.  The failure
//  paths run CDocumentDtor and return 0.
//  [NOT byte-identical] placement-dependent (the E8 call chain + the high-VA
//  globals + the retn-8 tail).
static int AudioDocumentRegister(void *file, F3WString *wideName)
{
    if (g_byte_1DDC7E0 == 0)
    {
        SetSaveGamePath(&g_dword_1DDC7F0, "LHAudio not initialised");   // 0x1B6F2E0
        return 0;
    }
    SetSaveGamePath(&g_dword_1DDC7F0, "");             // 0x1BCE523: the empty-string clear

    if (file == 0)
    {
        SetSaveGamePath(&g_dword_1DDC7F0, "Could not find specified document");   // 0x1B6F428
        return 0;
    }

    DWORD doc[2];
    CDocumentCtor(doc);
    CDocumentSetTablesVfsRef(doc, g_dword_1DDC7E4);

    if (LoadAudioObjectFromDocument(doc, file, 0))
    {
        // the wide name's data: the SSO buffer when cap < 8, else the heap pointer
        const WCHAR *src = (wideName->cap < 8)
            ? (const WCHAR *)wideName->u.buf
            : (const WCHAR *)wideName->u.ptr;

        F3SharedBuffer *wideSlot = 0;
        SetSlotWide(&wideSlot, src, -1);
        F3SharedBuffer *ansiSlot = 0;
        F3SharedBuffer **ansiSlotPtr = AnsiFromWideSlot(&wideSlot, &ansiSlot);

        F3SharedBuffer **elem = SlotTreeFindOrAdd((void *)g_dword_1DDC7F8,
                                                  &g_dword_1D6A6E4);
        CopySharedSlot(elem, ansiSlotPtr);

        ReleaseSharedSlot(&ansiSlot);
        ReleaseSharedSlotWide(&wideSlot);

        RegisterAudioDocumentCommand((void *)g_dword_1D6A6E4, doc);

        int result = (int)g_dword_1D6A6E4;
        g_dword_1D6A6E4++;
        CDocumentDtor(doc);
        return result;
    }

    CDocumentDtor(doc);
    return 0;
}


//  AudioPackMountRegister  (sub_145E6A0, 0x145E6A0 - 0x145E7A9) -- the
//  audio-pack mount + registration (the thiscall hybrid: the name arg arrives
//  in ECX and on the stack; only the stack copy is read, and the ECX copy is
//  passed as the ignored this of AudioDocumentRegister).  The guard + the
//  save-game-path slot + the empty-string clear, then: the ANSI -> wide name
//  convert (F3WStringFromAnsi), the VFS descriptor's subsystem-object vt[4]
//  lookup (g_dword_1D6A720[0] -> vt slot 4: (this, &entryOut, &wideName, 1),
//  stdcall) returning the found-entry pointer whose +0 word is the source
//  file, OpenMemoryFile over that source (flag 1 -- the whole-image read; the
//  original writes the result back into its own argument slot), the AddRef /
//  Release pair over the memory file (the aliased slot) and the vt[2] release
//  of the found entry, the wide string's heap-buffer free + its reset to the
//  empty SSO layout, and the rebuild of the wide name (the original targets a
//  second stack block; the same variable is reused here -- same contents).
//  Finally AudioDocumentRegister(mem, &wide), the wide string's second
//  heap-buffer free and the memory file's vt[2] release; the registrar's
//  document index is returned.
//  [NOT byte-identical] placement-dependent (the E8 calls to SetSaveGamePath /
//  F3WStringFromAnsi / OpenMemoryFile / LHFree / AudioDocumentRegister + the
//  stdcall vtable dispatches + the high-VA globals).
static int AudioPackMountRegister(const char *name)
{
    if (g_byte_1DDC7E0 == 0)
    {
        SetSaveGamePath(&g_dword_1DDC7F0, "LHAudio not initialised");   // 0x1B6F2E0
        return 0;
    }
    SetSaveGamePath(&g_dword_1DDC7F0, "");             // 0x1BCE523: the empty-string clear

    F3WString wide;
    F3WStringFromAnsi(&wide, name);

    void *vfsObj = (void *)g_dword_1D6A720[0];
    void **vt = (void **)(*(void **)vfsObj);
    void *entry = 0;
    void *found = ((void *(WINAPI *)(void *, void **, F3WString *, int))vt[4])(
        vfsObj, &entry, &wide, 1);

    // the original OpenMemoryFile writes its result back into the caller's
    // own argument slot (the aliased `SrcBuf` local) -- one local here
    void *mem = 0;
    OpenMemoryFile(&mem, *(void **)found, 1);
    if (mem != 0)
        F3CallVtable(mem, 1);          // the AddRef (vtable slot 1)
    if (mem != 0)
        F3CallVtable(mem, 2);          // the Release over the same aliased slot (vtable slot 2)
    if (entry != 0)
        F3CallVtable(entry, 2);        // the found-entry release (vtable slot 2)

    if (wide.cap >= 8)
        LHFree((void *)wide.u.ptr);
    wide.u.buf[0] = 0;                 // the reset to the empty SSO layout
    wide.len = 0;
    wide.cap = 7;

    F3WStringFromAnsi(&wide, name);    // the rebuild for the registration path

    int result = AudioDocumentRegister(mem, &wide);

    if (wide.cap >= 8)
        LHFree((void *)wide.u.ptr);
    if (mem != 0)
        F3CallVtable(mem, 2);          // the memory file's final release
    return result;
}


extern F3SharedBuffer *g_dword_1DDC7F0 = 0;   // 0x1DDC7F0: "cannot be null" msg slot

extern CRITICAL_SECTION *MgrCs(void);   // 0x20FC8AC (defined below -- lazy-initialised)


//  SpeechBankRecordMountReload  (sub_18FAED0, 0x18FAED0 - 0x18FAF7E) -- the reload
//  path's per-record dispatch: the record-name fallback (Str1, the empty string)
//  + the audio-pack building chain (AudioPackMountRegister / sub_145E6A0 --
//  implemented above) plus the shared-slot free path (sub_145D520 -- CopySharedSlot with the
//  dword_1DDC7F0 slot) + the block refcount decrement + SharedBufferFree.  The
//  original is a cdecl-style function (one stack DWORD argument -- the record's
//  +4 slot-cell pointer; the decompiler's `char ***` type is a guess) guarded by
//  the stru_20FC8AC critical section (lazy-initialised via MgrCs()).  [NOT
//  byte-identical] placement-dependent (the E8 calls + the
//  Enter/LeaveCriticalSection IAT slots + the Interlocked IAT slots + the high-VA
//  globals).  IDA: sub_18FAED0 -> SpeechBankRecordMountReload (already named).
static int SpeechBankRecordMountReload(char **recordNameSlot)
{
    EnterCriticalSection(MgrCs());              // EnterCriticalSection(&stru_20FC8AC)

    const char *name = "";                      // the Str1 (0x01BD44D7) empty-string fallback
    if (*recordNameSlot != 0)
        name = *(const char **)*recordNameSlot;

    int v2 = AudioPackMountRegister(name);     // sub_145E6A0

    if (v2 == 0)
    {
        F3SharedBuffer *v4 = 0;
        InterlockedIncrement(&g_Addend);       // Addend (0x02075C48)
        CopySharedSlot((F3SharedBuffer **)&v4, &g_dword_1DDC7F0);   // sub_145D520
        if (v4 != 0)
        {
            if (InterlockedDecrement(&v4->refcount) <= 0 && v4 != 0)
                SharedBufferFree(v4);
            v4 = 0;                            // the original nulls the local
        }
        InterlockedDecrement(&g_Addend);
    }

    LeaveCriticalSection(MgrCs());
    return v2;
}


//  SpeechBankThrowVectorTooLong  (sub_430EE0, 0x430EE0 - 0x430F6A) -- the
//  "myvector<T> too long" throw (noreturn): the vector's capacity-overflow
//  path.  Builds the exception record {length_error vftable, "myvector<T>
//  too long"}, invokes the dword_1DDCFC8 hook (if armed), dispatches the
//  vftable slot-+8 destructor and calls std::_Throw.  [NOT byte-identical]
//  placement-dependent (the dword_1DDCFC8 hook + the vftable slot dispatch +
//  std::_Throw).
static __declspec(noreturn) void SpeechBankThrowVectorTooLong(void)
{
    throw std::length_error("myvector<T> too long");
}


//  SpeechBankCopyRange  (sub_432E10, 0x432E10 - 0x432E44) -- the memmove_s
//  cursor helper: given Source, a2 (the end DWORD pointer -- the fill pointer)
//  and Destination, compute v3 = (a2 - Source) >> 2 (the number of DWORDs to
//  copy), memmove_s [Source, Source + 4*v3) into Destination and return the
//  advanced cursor (Destination + 4*v3).  The memmove_s is skipped when v3 <= 0.
//  cdecl, 3 stack args, returns the new cursor.  [NOT byte-identical]
//  placement-dependent (the E8 call to _memmove_s).
static char *SpeechBankCopyRange(void *Source, int a2, char *Destination)
{
    int v3 = (a2 - (int)Source) >> 2;
    char *v4 = &Destination[4 * v3];
    if (v3 > 0)
        memmove_s(Destination, 4 * v3, Source, 4 * v3);
    return v4;
}


//  SpeechBankShiftRange  (sub_432E70, 0x432E70 - 0x432EA3) -- the memmove_s
//  shift-back helper: given Source, a2 (the new fill-to-shift) and a3 (the
//  trailing cursor), compute v3 = (a2 - Source) >> 2, memmove_s [Source,
//  Source + 4*v3) into [a3 - 4*v3, ...) (when v3 > 0) and return a3 - 4*v3.
//  cdecl, 3 stack args, returns the shifted cursor.  [NOT byte-identical]
//  placement-dependent (the E8 call to _memmove_s).
static int SpeechBankShiftRange(void *Source, int a2, int a3)
{
    int v3 = (a2 - (int)Source) >> 2;
    int v4 = a3 - 4 * v3;
    if (v3 > 0)
        memmove_s((void *)(a3 - 4 * v3), 4 * v3, Source, 4 * v3);
    return v4;
}


//  SpeechBankFillRange  (sub_432E50, 0x432E50 - 0x432E6E) -- the fill helper:
//  write *a3 into every DWORD slot [a1, a2) (a1 == a2 is a no-op) and return
//  the final cursor (a2).  cdecl, 3 stack args, returns the cursor.
static DWORD *SpeechBankFillRange(DWORD *a1, DWORD *a2, DWORD *a3)
{
    DWORD *result = a1;
    for (; result != a2; ++result)
        *result = *a3;
    return result;
}


//  SpeechBankFillN  (sub_42E850, 0x42E850 - 0x42E87C) -- the count-fill helper:
//  write *a3 into the a2 slots at [a1, a1 + 4*a2) -- the loop only runs when
//  a2 > 0, and the return value is a1 + 4*a2 regardless of the sign of a2.
//  stdcall, 3 stack args, returns the advanced cursor.
static DWORD *SpeechBankFillN(DWORD *a1, int a2, DWORD *a3)
{
    int v3 = a2;
    if (v3 > 0)
    {
        for (DWORD *i = a1; v3 != 0; ++i)
        {
            *i = *a3;
            --v3;
        }
    }
    return (DWORD *)((char *)a1 + 4 * a2);
}


//  SpeechBankVectorGrow  (sub_42FD30, 0x42FD30 - 0x42FEF5) -- the vector grow
//  core of the record-array insert path: the per-record record-array step over
//  the [start, end) array (start at record[5], end at record[7], fill at
//  record[6] -- all in DWORDs).  The original is __thiscall (this in ECX, retn
//  10h -- callee cleans 4 stack args); here a plain free function per project
//  convention (this = obj).  The original's dead 4-arg stack layout (a1 = 0,
//  Source = the fill pointer, a3 = 1 (the inserted element count), a4 = the
//  out-cell the caller passes) is carried here as (obj, Source, a4, outCell).
//  [NOT byte-identical] placement-dependent (the E8 calls to sub_430EE0 /
//  sub_432E10 / sub_432E70 / sub_432E50 / sub_42E850 / sub_4330B0 + the high-VA
//  heap-table free slot 0x02075B24+0x10 + the __security_cookie prologue).
//  IDA: sub_42FD30 -> SpeechBankVectorGrow.
static DWORD *SpeechBankVectorGrow(DWORD *obj, DWORD *Source, int a4, DWORD *outCell)
{
    int v7 = (int)obj[2];                       // the array start (record[5])
    DWORD v18 = *outCell;                       // the reload result int (the out-cell slot)
    int v8 = 0;                                 // the capacity in DWORDs
    if (v7 != 0)
        v8 = ((int)obj[4] - v7) >> 2;

    int v9 = (int)obj[3];                       // the fill pointer (record[6])
    if (a4 != 0)
    {
        int v10 = (v9 - v7) >> 2;               // the used elements in DWORDs
        if (0x3FFFFFFF - v10 < a4)
            SpeechBankThrowVectorTooLong();     // the original's sub_430EE0 (noreturn)
        if (v8 >= v10 + a4)
        {
            // === the fits path: in-place insert over the existing array
            int v17 = 4 * a4;                  // the bytes for the inserted element(s)
            if ((v9 - (int)Source) >> 2 >= a4)
            {
                // === the shrink path (unreachable here: Source == the fill
                // pointer, so (v9 - Source) is always 0) -- the copy-backwards
                // memmove over the [v9-4, v9) region.
                obj[3] = (DWORD)SpeechBankCopyRange((void *)(v9 - v17), v9, (char *)v9);
                (void)SpeechBankShiftRange(Source, v9 - v17, v9);
                return SpeechBankFillRange((DWORD *)Source, (DWORD *)((int)Source + v17), (DWORD *)&v18);
            }
            // === the grow-in-place path (the only reachable fits branch)
            (void)SpeechBankCopyRange(Source, v9, (char *)((int)Source + v17));
            (void)SpeechBankFillN((DWORD *)v9, a4 - ((v9 - (int)Source) >> 2), &v18);
            obj[3] = (DWORD)(v9 + v17);
            return SpeechBankFillRange((DWORD *)Source, (DWORD *)Source, (DWORD *)&v18);
        }
        else
        {
            // === the deep-grow path (the capacity is too small): the new
            // buffer, the used-range copy to it, the in-place write of the
            // reload result, the old-buffer free, then the re-bind.
            int v11 = 0;
            int v8half = v8 >> 1;
            if (0x3FFFFFFF - v8half >= v8)
                v11 = v8half + v8;
            if (v11 < v10 + a4)
                v11 = v10 + a4;
            // the new buffer (the original's sub_4330B0 -- the LHAlloc wrapper
            // with the bad_alloc throw; 0x4330B0 is AudioBankVecAlloc, a static
            // in luavm.cpp, not shared -- inlined here)
            if (v11 != 0 && (unsigned int)(0xFFFFFFFFu / v11) < 4u)
                throw std::bad_alloc();
            DWORD *v12 = (DWORD *)LHAlloc(4 * v11);
            DWORD *v13 = (DWORD *)SpeechBankCopyRange((void *)v7, v9, (char *)v12);
            (void)SpeechBankFillN(v13, a4, &v18);   // the reload result slot (the cursor is discarded)
            // (the original's trailing sub_432E10(fill, fill, v13+4) is a 0-byte no-op -- skipped)
            if (v7 != 0)
                LHFree((void *)v7);                // the heap-table free slot [dword_2075B24+0x10]
            int v16 = ((v9 - v7) >> 2) + a4;        // the new used elements in DWORDs
            obj[2] = (DWORD)v12;                    // the new array start
            obj[4] = (DWORD)(v12 + v11);             // the new end
            obj[3] = (DWORD)(v12 + v16);             // the new fill
            return (DWORD *)(v12 + v16);
        }
    }
    return (DWORD *)0;                 // the dead path: the original's return value (the out-cell slot) is discarded by the caller
}


//  SpeechBankVectorInsert  (sub_42E790, 0x42E790 - 0x42E803) -- the reload
//  path's vector-insert dispatch helper: the per-record record-array step over
//  the [record+0x14, record+0x1C) array (start at record[5], end at record[7],
//  fill at record[6]).  The original is __thiscall (this in ECX, retn 10h --
//  callee cleans 4 stack args); here a plain free function per project
//  convention (this = obj).  The body computes v7 = (fill - start) >> 2 (the
//  used elements, or 0 when the fill is at the start), runs the vector grow
//  (SpeechBankVectorGrow), then writes the out cell: *out = 0 and out[1] = the
//  new fill cursor, and returns out.  [NOT byte-identical] placement-dependent
//  (the E8 call to the SpeechBankVectorGrow helper).
//  IDA: sub_42E790 -> SpeechBankVectorInsert.
static void SpeechBankVectorInsert(DWORD *obj, DWORD *out, int a3, DWORD *Source, DWORD *a5)
{
    (void)a3;                    // the original's dead 2nd stack arg (0)
    int v6 = (int)obj[2];        // the array start (record[5])
    int v7 = 0;
    if ((((int)obj[3] - v6) & 0xFFFFFFFCu) != 0)
        v7 = ((int)Source - v6) >> 2;

    (void)SpeechBankVectorGrow(obj, Source, 1, (DWORD *)a5);   // the vector grow (sub_42FD30)

    DWORD v8 = (DWORD)obj[2];    // the array start (re-read after the grow)
    *out = 0;
    *((DWORD *)((char *)out + 4)) = (DWORD)((int)v8 + 4 * v7);
}


// SpeechBankRecordMountReloadDispatch  (sub_42D3D0, 0x42D3D0 - 0x42D366) -- the reload
// path's vector-insert dispatch: the per-record record-array step over the
// [record+0x14, record+0x1C) array (start at record[5], end at record[7], fill at
// record[6]).  The plain-append path is fully implemented: when the fill pointer
// (record[6]) fits inside the capacity (end - start) >> 2, the reload result
// (*a2 -- the int stored in the out cell the caller passes) is copied into the
// record's fill slot, the fill pointer is advanced by one element and record[6] is
// written back, and the reload result (as DWORD) is returned.  The vector-insert
// path -- when the fill pointer is already at the capacity -- now runs the full
// vector grow chain (SpeechBankVectorInsert -> SpeechBankVectorGrow ->
// SpeechBankAllocElements (inlined -- see the VectorGrow comment) / SpeechBankCopyRange / SpeechBankFillN /
// LHFree / SpeechBankThrowVectorTooLong) instead of returning the documented
// no-op.  [NOT byte-identical] placement-dependent (the E8 calls to the vector
// grow / insert helpers + the placement-dependent runtime dispatch).
// IDA: sub_42D3D0 -> SpeechBankRecordMountReloadDispatch (already named).
// extern (declared in gamemain_internal.h) so the engine/gamemain_gui.cpp
// FieldRecordSlotSeedCommit entry loop can call it too.
DWORD SpeechBankRecordMountReloadDispatch(DWORD *obj, DWORD *a2)
{
    int v2 = (int)obj[2];                    // the record's [5] slot (the array start)
    int v3 = 0;
    if (v2 != 0)
        v3 = ((int)obj[4] - v2) >> 2;        // the capacity in DWORDs
    DWORD *v4 = (DWORD *)obj[3];             // the record's [6] slot (the fill pointer)
    if ((unsigned int)(((int)v4 - v2) >> 2) >= (unsigned int)v3)
    {
        // the vector-insert path (sub_42E790): the vector grow over the
        // [record+0x14, record+0x1C) array (SpeechBankVectorInsert -- the full
        // deep-chain growth chain now implemented).
        DWORD v6[2] = { 0, 0 };               // the 8-byte out-cell the original writes (0, fill)
        SpeechBankVectorInsert(obj, v6, 0, v4, (DWORD *)a2);
        return (DWORD)0;                     // the original's &v6 return is dead (the only caller discards it)
    }
    DWORD result = *a2;                       // the reload result (the int in the out cell)
    *v4 = *a2;                                // the record's [6] slot = the reload result
    obj[3] = (DWORD)(v4 + 1);                // record[6] = the advanced fill pointer
    return result;
}


// SpeechBankRecordMount  (0x61B990 - 0x61BCB4) -- the per-record "speech.adb" mount +
// entry dispatch (the record-name walk over the [1DBD0F8, 1DBD0FC) table of 36-byte
// records, the name compare, the "speech.adb" shared-slot build + the per-position
// toupper prefix test, the collection mount (FileSubsysMountCollection with the
// sub_61B920 callback), the per-element heap-manager / entry dispatches (dead: the
// begin/end entry iterators are always 0), and the reload path (sub_18FAED0 +
// sub_42D3D0).  Deep dependency chain (sub_145E440 / sub_145E6A0 / sub_625720 /
// sub_42FD30 / sub_145D520) -- the per-element dispatch is dead (the begin/end
// entry iterators are always 0), the reload path is implemented (the reload
// result is carried in the out cell) and the audio-pack builder chain
// (sub_145E6A0 / sub_145E440) is implemented above.
//  [NOT byte-identical] placement-dependent (the E8 calls + the entry vtable
//  slot-2 dispatch + the __security_cookie prologue).
static void SpeechBankRecordMount(const char **nameSlotAddr)
{
    // === the record-find loop (the name compare)
    DWORD *v1 = (DWORD *)g_dword_1DBD0F8;   // the record-array start

    if (g_dword_1DBD0F8 != g_dword_1DBD0FC)   // the table is empty -> return immediately
    {
        for (;;)
        {
            const char *v2 = "";
            if (*nameSlotAddr != 0)
                v2 = *(const char **)*nameSlotAddr;
            const char *v4 = "";
            const char **slot = (const char **)((char *)v1 + 4);   // the record's +4 word (the name-slot pointer)
            if (*slot != 0)
                v4 = *(const char **)*slot;
            if (stricmp(v4, v2) == 0)
                break;
            v1 += 9;                                               // += 0x24 (36 bytes)
            if (v1 == (DWORD *)g_dword_1DBD0FC)
                return;                                             // not found
        }

        // === the "speech.adb" shared-slot build
        F3SharedBuffer *slotSpeech = 0;
        SetSharedSlot(&slotSpeech, "speech.adb", -1);   // the original's size arg 0xFFFFFFFF

        // === the prefix test (the mount decision)
        const char *v5 = "";
        if (*nameSlotAddr != 0)
            v5 = *(const char **)*nameSlotAddr;
        const char *v6 = GetSlotString(&slotSpeech);   // the "speech.adb" string (or "" fallback)
        size_t v7 = strlen(v6);
        char v8;
        if (v7 != 0)
        {
            if (*v5 != 0)
            {
                v8 = 1;
                const char *pos = v5;
                for (;;)
                {
                    if (toupper((unsigned char)*pos) == toupper((unsigned char)*v6)
                        && strnicmp(pos, v6, v7) == 0)
                        break;
                    if (*++pos == 0)
                    {
                        v8 = 0;
                        break;
                    }
                }
            }
            else
            {
                v8 = 0;
            }
        }
        else
        {
            v8 = 1;
        }
        ReleaseSharedSlot(&slotSpeech);

        if (v8 != 0)
        {
            // === the mounted path
            F3WString mountWide;                 // v34 -- the mount wide string
            F3WStringFromAnsi(&mountWide, "");   // the empty wide string

            DWORD *selfRef = (DWORD *)LHAlloc(4);   // v37 -- the wrapper slot (the block pointer)
            if (selfRef != 0)
                *selfRef = (DWORD)&selfRef;          // the block contains the wrapper slot's address
            // (the not-allocated case leaves selfRef == 0 -- the original's var_1C = 0)

            F3WString recordWide;                  // v27 -- the record-name wide string
            const char **recordSlot = (const char **)((char *)v1 + 4);   // the record's +4 word
            const char *recordNameStr = (*recordSlot != 0) ? *(const char **)*recordSlot : "";
            F3WStringFromAnsi(&recordWide, recordNameStr);
            SpeechBankWideAssign(&mountWide, &recordWide, 0, 0xFFFFFFFFu);
            // the record-name wide string's e1/e2 fields are carried into the mount
            // wide string (the original's v35 = v29 / v36 = v30 -- the e1/e2 copy)
            mountWide.e1 = recordWide.e1;
            mountWide.e2 = recordWide.e2;

            // the record-name wide string's heap-buffer free (the original's
            // "if (v28 >= 8) LHFree()" -- the cap check + the heap-buffer free)
            if (recordWide.cap >= 8)
                LHFree((void *)recordWide.u.ptr);

            // === the collection mount (FileSubsysMountCollection with sub_61B920)
            void *fs = GetFileSubsystem((void *)&mountWide);
            void *outEntry = 0;
            FileSubsysMountCollection(fs, &outEntry,
                                      (unsigned char (__cdecl *)(int, int))SpeechBankRecordMountCallback,
                                      (int)&mountWide);
            if (outEntry != 0)
                ((void (__stdcall *)(void *))F3_VT(outEntry)[2])(outEntry);   // vtable slot 2

            // === the dead per-element loop head -- the wrapper null check fires
            // (the not-allocated case); the loop itself is dead (begin == end == 0).
            if (selfRef == 0)
                F3InvalidParam();                    // the original fires this when the wrapper is null

            // === the wide-string finalize (sub_624A10)
            SpeechBankRecordMountFinalize(&mountWide, selfRef);
        }
        else
        {
            // === the reload path (v8 == 0 -- the record name does not prefix-match)
            void *hm = GetHeapManager();            // the 144-byte manager (getter)
            (void)hm;
            // sub_18FAED0(a1: v1 + 1) -- the per-record reload (the reload logic
            // implemented; the audio-pack builder chain sub_145E6A0 / sub_145E440
            // is implemented above)
            int v2 = SpeechBankRecordMountReload((char **)((char *)v1 + 4));
            // sub_42D3D0(a1: &v26 -- ecx = &record+0x0C, stack arg = &v2) -- the
            // reload dispatch (the plain-append path implemented; the vector-insert
            // path is the sub_42E790 deep-chain documented stub)
            (void)SpeechBankRecordMountReloadDispatch((DWORD *)((char *)v1 + 0x0C), (DWORD *)&v2);
        }
    }
}



// ---- forward declarations for the reload chain (defined below in this file)
extern void *VfsAllocCacheAlloc(void *cache, int wait);

extern int VfsAllocCacheFinalize(void *cache);

extern void *EventObjCtor(void *obj, int manualReset, int initialState);

extern CRITICAL_SECTION *MgrCs(void);

extern int WaitForEvent(void *obj, int dwMilliseconds, int bAlertable);


// CLoadAudioBankDtor  (sub_14634F0, 0x14634F0 - 0x1463514) -- the CLoadAudioBank
// destructor (thiscall + retn 4): the shared-slot release at this+0x0C
// (ReleaseSharedSlot), the ICommand vftable install, and the LHFree when the
// free flag is set.
static void *CLoadAudioBankDtor(void *obj, char a2)
{
    F3SharedBuffer **slot = (F3SharedBuffer **)((char *)obj + 0x0C);
    ReleaseSharedSlot(slot);
    *(DWORD *)obj = 0x01B6F458;   // &NLHAudio::NThreading::ICommand::`vftable' (original VA)
    if (a2 & 1)
        LHFree(obj);
    return obj;
}


// CLoadAudioBankSize  (sub_14621A0, 0x14621A0 - 0x14621A7) -- the size getter
// (no-arg, returns 20 = the 20-byte staged object).
static int CLoadAudioBankSize(void) { return 20; }


// ============================================================
//  The file-subsystem record mount (sub_1465720) and the intrusive
//  vector / red-black-map helpers its chain drives.
//
//  The 0x145Dxxx - 0x146Dxxx family is a hand-rolled MSVC-STL subset:
//   - the 24-byte intrusive vector {+0x00 = the 4-byte self-cell
//     (LHAlloc(4), whose word holds the vector's own address),
//     +0x0C = begin, +0x10 = end, +0x14 = capacity};
//   - the 52-byte record = {vector A (+0x00), vector B (+0x18), shared
//     slot (+0x30), int (+0x34)};
//   - two {+0x00 = comparator, +0x18 = header sentinel} red-black trees
//     (0x1DDC88C / 0x1DDC8AC) whose nodes carry the key at +0x0C and the
//     black/header flag at +0x49 (the record map) or +0x19 (the header map).
//
//  NOTE: this database's function NAMES carry an extra -0x10 shift over their
//  start addresses (sub_1_1465710 == the function at 0x1465720) and the DATA
//  names carry -0x40 (dword_4_1DDC8E4 == 0x1DDC924); every comment below
//  quotes both.  The vector cursors / node pointers are carried as plain ints
//  (the image stores them as DWORD words), so the helpers take int cursors and
//  cast at the loop boundaries.
// ============================================================

// 0x1DDC924 (dword_4_1DDC8E4) -- the once flag of the record-mount critical
// section below (bit 0 = initialised).
static DWORD g_dword_1DDC924 = 0;

// 0x1DDC90C (stru_4_1DDC8CC) -- the 24-byte critical section the record mount
// serialises on; deleted by the atexit handler sub_1AD1DE0 (0x1AD1DF0).
static CRITICAL_SECTION stru_1DDC90C;

// 0x1DDC88C (dword_4_1DDC84C) / 0x1DDC8A4 (dword_4_1DDC864) -- the record map's
// comparator slot and header slot (+0x18 of the 0x1DDC88C tree).
static DWORD g_dword_1DDC88C = 0;
static DWORD g_dword_1DDC8A4 = 0;

// 0x1DDC8AC (dword_4_1DDC86C) / 0x1DDC8C4 (dword_4_1DDC884) -- the header map's
// comparator slot and header slot.
static DWORD g_dword_1DDC8AC = 0;
static DWORD g_dword_1DDC8C4 = 0;


// FileSubsysVectorDestroyRange  (sub_1_14695F0, 0x1469600 - 0x1469628) -- the
// element destroy loop of the intrusive vector family: for every slot in
// [first, last) whose element is non-null, run the element's vtable slot 2
// (Release, stdcall).  The cursors are int words in the image.  The original is
// thiscall + retn 8 (a dead ECX plus the two cursors on the stack); here a
// plain free function per project convention.
// [NOT byte-identical] placement-dependent (the relative E8 to the vtable
// dispatch).
static void FileSubsysVectorDestroyRange(int first, int last)
{
    for (int **p = (int **)first; p != (int **)last; ++p)
        if (*p != 0)
            F3CallVtable(*p, 2);
}


// FileSubsysVectorAssignRange  (sub_1_1468510, 0x1468520 - 0x146855C -- and the
// byte-identical second instantiation sub_1_1468560, 0x1468570 - 0x14685AC) --
// copy-assign each source pointer onto the destination slot and AddRef it (the
// source's vtable slot 1); the destination write is skipped when the cursor is
// null.  Returns the advanced destination cursor.  The two addresses are the
// same template over two element strides; one implementation covers both.
// cdecl, 3 stack args, no callee cleanup.
// [NOT byte-identical] placement-dependent.
static int FileSubsysVectorAssignRange(int src, int srcEnd, int dest)
{
    int **s = (int **)src;
    int **d = (int **)dest;
    while (s != (int **)srcEnd)
    {
        if (d != 0)
        {
            int *elem = *s;
            *d = *s;
            if (elem != 0)
                F3CallVtable(elem, 1);          // the AddRef
        }
        ++s;
        ++d;
    }
    return (int)d;
}


// FileSubsysVectorCopyAssignRange  (sub_1_1466C90, 0x1466CA0 - 0x1466CE3) --
// the erase-shift loop: for each slot in [src, srcEnd), AddRef the source
// element (vtable slot 1), Release the destination's old element (vtable
// slot 2) and overwrite the destination.  Returns the advanced destination
// cursor (the un-advanced cursor for an empty range).  cdecl, 3 args.
// [NOT byte-identical] placement-dependent.
static int FileSubsysVectorCopyAssignRange(int src, int srcEnd, int dest)
{
    int **s = (int **)src;
    int **d = (int **)dest;
    if (s == (int **)srcEnd)
        return dest;
    for (; s != (int **)srcEnd; ++s, ++d)
    {
        if (*s != 0)
            F3CallVtable(*s, 1);
        if (*d != 0)
            F3CallVtable(*d, 2);
        *d = *s;
    }
    return (int)d;
}


// FileSubsysVectorCopyRange  (sub_1_14683E0, 0x14683F0 - 0x1468435) --
// FileSubsysVectorCopyAssignRange over [first, last) into the destination
// cursor, returning the advanced destination (dest + the element count).
// cdecl, 3 args.  [NOT byte-identical] placement-dependent.
static int FileSubsysVectorCopyRange(int first, int last, int dest)
{
    FileSubsysVectorCopyAssignRange(first, last, dest);
    return dest + 4 * ((last - first) >> 2);
}


// FileSubsysVectorAllocCopy  (sub_1_1469280, 0x1469290 - 0x14692BC) -- the
// thiscall + retn 0Ch wrapper the assign path uses: FileSubsysVectorAssignRange
// over (a1, a2) into a3, forwarding the returned cursor.  cdecl over three
// stack args here.  [NOT byte-identical] placement-dependent.
static int FileSubsysVectorAllocCopy(int a1, int a2, int a3)
{
    return FileSubsysVectorAssignRange(a1, a2, a3);
}


// FileSubsysVectorEraseAt  (sub_1_14696A0, 0x14696B0 - 0x146976A) -- the vector
// erase helper: validate the position against [begin, end], write the
// {self-cell, position} pair to the out iterator, then -- when the position is
// not `next` -- shift [next, end) down over the erased slot
// (FileSubsysVectorCopyAssignRange), destroy the now-duplicated tail
// (FileSubsysVectorDestroyRange) and lower the vector's end.  The original is
// thiscall + retn 14h over five stack args; the two self-cell arguments (the
// 3rd and 5th) are dead.  [NOT byte-identical] placement-dependent.
static int *FileSubsysVectorEraseAt(int *vec, int *out, int pos, int next)
{
    out[0] = 0;
    if (vec == 0 || vec[3] > pos || pos > vec[4])
        F3InvalidParam();
    out[0] = vec[0];
    out[1] = pos;
    if (vec[3] > next || next > vec[4])
        F3InvalidParam();
    if (out[0] == 0 || out[0] != vec[0])
        F3InvalidParam();
    if (out[1] != next)
    {
        int end = vec[4];
        FileSubsysVectorCopyAssignRange(next, end, out[1]);
        int newEnd = out[1] + 4 * ((end - next) >> 2);
        FileSubsysVectorDestroyRange(newEnd, end);
        vec[4] = newEnd;
    }
    return out;
}


// FileSubsysVectorClear  (sub_1_14698A0, 0x14698B0 - 0x14698EF) -- the vector's
// clear-to-empty: the duplicated begin <= end range check (the original runs it
// twice, once per operand load) then FileSubsysVectorEraseAt(begin, end).
// thiscall.  [NOT byte-identical] placement-dependent.
static void FileSubsysVectorClear(int *vec)
{
    int cap = vec[4];
    int begin = vec[3];
    if (begin > cap)
        F3InvalidParam();
    if (begin > cap)
        F3InvalidParam();
    int out[2];
    FileSubsysVectorEraseAt(vec, out, begin, cap);
}


// FileSubsysThrowVectorTooLong  (sub_1_1469AE0, 0x1469AF0 - 0x1469B7A) -- the
// "vector<T> too long" length_error throw (noreturn): the CRT source-string
// machinery over the literal, the dword_1DDCFC8 hook, the vtable slot-+8
// destructor and std::_Throw.  [NOT byte-identical] placement-dependent.
static __declspec(noreturn) void FileSubsysThrowVectorTooLong(void)
{
    throw std::length_error("vector<T> too long");
}


// FileSubsysVectorAllocCells  (sub_1_14667D0, 0x14667E0 - 0x146684E) -- the
// vector's cell allocator: the 0xFFFFFFFF / count < 4 overflow check into the
// bad_alloc throw, then LHAlloc(4 * count) (a zero count still allocates 0).
// [NOT byte-identical] placement-dependent.
static void *FileSubsysVectorAllocCells(unsigned int count)
{
    if (count != 0)
    {
        if (0xFFFFFFFFu / count < 4u)
            throw std::bad_alloc();
    }
    return LHAlloc(4 * count);
}


// FileSubsysVectorReserve  (sub_1_146AE80, 0x146AE90 - 0x146AEDD) -- the
// vector's reserve / re-alloc: zero begin/end/capacity, return 0 for a zero
// count, throw length_error above 0x3FFFFFFF, else allocate `count` cells
// (FileSubsysVectorAllocCells) and set begin = end = the cells with
// capacity = cells + 4 * count; returns 1.  The old buffer is NOT freed here.
// The original is thiscall + retn 4.  [NOT byte-identical] placement-dependent.
static char FileSubsysVectorReserve(int *vec, unsigned int count)
{
    vec[3] = 0;
    vec[4] = 0;
    vec[5] = 0;
    if (count == 0)
        return 0;
    if (count > 0x3FFFFFFFu)
        FileSubsysThrowVectorTooLong();
    int cells = (int)FileSubsysVectorAllocCells(count);
    vec[3] = cells;
    vec[4] = cells;
    vec[5] = cells + 4 * (int)count;
    return 1;
}


// FileSubsysVectorCellInit  -- the shared LHAlloc(4) self-cell idiom of the
// vector constructors (sub_1_146C2D0 / sub_1_146B230): allocate the 4-byte
// cell and store the owner pointer inside it; returns the cell (0 on OOM).
static int FileSubsysVectorCellInit(int *owner)
{
    int *cell = (int *)LHAlloc(4);
    if (cell != 0)
        *cell = (int)owner;
    return (int)cell;
}


// FileSubsysVectorInitSized  (sub_1_146B230, 0x146B240 - 0x146B2BC) -- the
// vector constructor from a template vector: allocate + install the self-cell,
// reserve the template's element count, then copy the template's range in
// (this[4] = the advanced cursor).  The original is thiscall + retn 4.
// [NOT byte-identical] placement-dependent.
static int *FileSubsysVectorInitSized(int *vec, int *tpl)
{
    vec[0] = FileSubsysVectorCellInit(vec);
    if (FileSubsysVectorReserve(vec, (unsigned int)((tpl[4] - tpl[3]) >> 2)) != 0)
    {
        int begin = tpl[3];
        int end = tpl[4];
        if (begin > end)
            F3InvalidParam();
        if (begin > end)
            F3InvalidParam();
        vec[4] = FileSubsysVectorAssignRange(begin, end, vec[3]);
    }
    return vec;
}


// FileSubsysVectorFillNewSlots  (sub_1_1468D30, 0x1468D40 - 0x1468D72) -- the
// insert path's fresh-slot fill: store *valPtr into `count` destination slots,
// AddRef'ing every element written (the slots are uninitialised, so no old
// element is released).  A null destination cursor makes the whole fill a
// no-op.  cdecl, 3 stack args; the original also takes three dead arguments (a
// self-cell pointer, a second valPtr and a zero flag) pushed by its wrapper.
// [NOT byte-identical] placement-dependent.
static void FileSubsysVectorFillNewSlots(int dest, int count, int valPtr)
{
    int **d = (int **)dest;
    for (int i = count; i != 0; ++d)
    {
        if (d != 0)
        {
            int *elem = *(int **)valPtr;
            *d = elem;
            if (elem != 0)
                F3CallVtable(elem, 1);          // the AddRef
        }
    }
}


// FileSubsysVectorFillSlotsEnd  (sub_1_14696A0, 0x1469670 - 0x14696A4) -- the
// insert path's fresh-slot fill wrapper: FileSubsysVectorFillNewSlots over
// `count` slots at `dest`, returning the advanced cursor (dest + 4 * count).
// Both call sites discard the result.  cdecl, 3 stack args.
// [NOT byte-identical] placement-dependent.
static int FileSubsysVectorFillSlotsEnd(int dest, int count, int valPtr)
{
    FileSubsysVectorFillNewSlots(dest, count, valPtr);
    return dest + 4 * count;
}


// FileSubsysVectorFillAssignRange  (sub_1_1467C30, 0x1467C40 - 0x1467C7D) --
// the overwrite fill of the insert path: for every slot in [first, last)
// AddRef *valPtr (vtable slot 1), Release the slot's old element (vtable slot
// 2) and overwrite it.  The 5-byte thunk at 0x1468440 (sub_1_1468430) is the
// same body.  cdecl, 3 stack args.
// [NOT byte-identical] placement-dependent.
static void FileSubsysVectorFillAssignRange(int first, int last, int valPtr)
{
    for (int **p = (int **)first; p != (int **)last; ++p)
    {
        int *elem = *(int **)valPtr;
        if (elem != 0)
            F3CallVtable(elem, 1);
        if (*p != 0)
            F3CallVtable(*p, 2);
        *p = elem;
    }
}


// FileSubsysVectorReverseCopyAssign  (sub_1_1466D40, 0x1466D50 - 0x1466D93) --
// the backwards copy-assign the insert path uses to shift a range right over
// itself: walk [first, last) and the destination *downwards* from `dest` (the
// destination's end cursor), AddRef the source element, Release the
// destination's old element and overwrite.  Returns the destination start (or
// `dest` for an empty range).  The three wrappers 0x1468BD0 /
// 0x1468480 / 0x1467CA0 (sub_1_1468BC0 / sub_1_1468470 / sub_1_1467C90) are
// the same body plus the identical `dest - (last - first)` return
// computation.  cdecl, 3 stack args.
// [NOT byte-identical] placement-dependent.
static int FileSubsysVectorReverseCopyAssign(int first, int last, int dest)
{
    int **s = (int **)last;
    int **d = (int **)dest;
    if (first == last)
        return dest;
    for (;;)                                        // the do/while shape
    {
        --s;
        --d;
        int *elem = *s;
        if (elem != 0)
            F3CallVtable(elem, 1);
        if (*d != 0)
            F3CallVtable(*d, 2);
        *d = elem;
        if (s == (int **)first)
            break;
    }
    return (int)d;
}



// FileSubsysVectorInsertN  (sub_1_146B2B0, 0x146B2C0 - 0x146B4E7) -- the
// intrusive vector's insert-n-copies workhorse (the MSVC vector::insert(_Where,
// _Count, _Val) body), the grow path behind FileSubsysVectorAppendAnsi:
// insert `count` copies of *valPtr at the cursor `pos`, throwing
// length_error past 0x3FFFFFFF elements.  With enough free cells it shifts in
// place -- either the tail-short path (shift [pos, end) right past the gap,
// fill the gap, raise the end, then fill the leading slots) or the
// tail-long path (shift the tail right, shift the head right backwards over
// itself, fill the n freed slots); otherwise it regrows to max(2 * free cells,
// new size) -- the doubling clamped to 0 on overflow -- fills the n new cells,
// copy-assigns both sides of the hole, destroys and frees the old buffer, then
// repoints begin / end / capacity.  The value slot is AddRef'd once per
// inserted element by the fill / assign helpers; the regrow path never
// AddRefs the caller's value itself.  The original is thiscall + retn 10h over
// four stack args; its first (the container self-cell) is dead here.
// [NOT byte-identical] placement-dependent.
static void FileSubsysVectorInsertN(int *vec, int pos, int count, int *valPtr)
{
    int begin = vec[3];
    int freeCells = (begin != 0) ? ((vec[5] - begin) >> 2) : 0;
    if (count == 0)
        return;

    int end = vec[4];
    int size = (end - begin) >> 2;
    if ((unsigned)(0x3FFFFFFF - size) < (unsigned)count)
        FileSubsysThrowVectorTooLong();
    int newSize = size + count;

    if (freeCells >= newSize)                       // in place, no re-allocation
    {
        if (((end - pos) >> 2) >= count)            // the tail is long enough
        {
            int *val = *(int **)valPtr;
            *(int **)valPtr = val;                  // the slot now holds the value
            if (val != 0)
                F3CallVtable(val, 1);
            int tailStart = end - 4 * count;
            vec[4] = FileSubsysVectorAssignRange(tailStart, end, end);
            FileSubsysVectorReverseCopyAssign(pos, tailStart, end);
            FileSubsysVectorFillAssignRange(pos, pos + 4 * count, (int)&val);
            if (val != 0)
                F3CallVtable(val, 2);
        }
        else                                        // the tail is shorter than n
        {
            int *val = *(int **)valPtr;
            *(int **)valPtr = val;
            if (val != 0)
                F3CallVtable(val, 1);
            FileSubsysVectorAssignRange(pos, end, pos + 4 * count);
            FileSubsysVectorFillNewSlots(end, count - ((end - pos) >> 2),
                                         (int)&val);
            vec[4] = end + 4 * count;
            FileSubsysVectorFillAssignRange(pos, end, (int)&val);
            if (val != 0)
                F3CallVtable(val, 2);
        }
        return;
    }

    int half = (int)((unsigned)freeCells >> 1);     // regrow: 2x the free cells
    int newCap = ((unsigned)(0x3FFFFFFF - half) < (unsigned)freeCells)
                     ? 0 : half + freeCells;
    if (newCap < newSize)
        newCap = newSize;

    int cells = (int)FileSubsysVectorAllocCells((unsigned)newCap);
    int index = (pos - begin) >> 2;
    FileSubsysVectorFillSlotsEnd(cells + 4 * index, count, (int)valPtr);
    FileSubsysVectorAssignRange(begin, pos, cells);
    FileSubsysVectorAssignRange(pos, end, cells + 4 * (index + count));
    if (begin != 0)
    {
        FileSubsysVectorDestroyRange(begin, end);
        LHFree((void *)begin);
    }
    vec[3] = cells;
    vec[5] = cells + 4 * newCap;
    vec[4] = cells + 4 * newSize;
}


// FileSubsysVectorInsertElement  (sub_1_146BB20, 0x146BB30 - 0x146BBDE) -- the
// validated single-element insert the append path drives: check the cursor pair
// for 4-byte alignment (running the begin <= end and the self-cell == vec[0]
// checks only on the misaligned shape, the MSVC debug shape), compute the
// element index, run FileSubsysVectorInsertN for one copy, then range-check the
// result against the container's range head and write the {container, pos}
// iterator pair to `out`.  Returns `out`.  The original is thiscall + retn 10h
// over four stack args.
// [NOT byte-identical] placement-dependent (the relative E8 chain and the
// __invalid_parameter_noinfo calls).
static int *FileSubsysVectorInsertElement(int *out, int *vec, int self,
                                          int pos, int *valPtr)
{
    int begin = vec[3];
    int end = vec[4];
    int index = 0;
    if (((end - begin) & 0xFFFFFFFC) != 0)          // the cursors are not aligned
    {
        if (begin > end)
            F3InvalidParam();
        if (self == 0 || self != vec[0])
            F3InvalidParam();
        index = (pos - begin) >> 2;
    }

    FileSubsysVectorInsertN(vec, pos, 1, valPtr);

    begin = vec[3];
    if (begin > vec[4])
        F3InvalidParam();
    int container = vec[0];
    if (container == 0)
        F3InvalidParam();                           // the original reads on through 0
    int *hdr = (container != 0) ? *(int **)container : 0;
    int at = begin + 4 * index;
    if (hdr != 0 && (at > hdr[4] || hdr[3] > at))
        F3InvalidParam();
    out[1] = at;
    out[0] = container;
    return out;
}


// FileSubsysVectorAssign  (sub_1_146B800, 0x146B810 - 0x146B912) -- the
// intrusive vector's assign-from-another-vector (thiscall + retn 4).  A
// self-assign is a no-op.  An empty source clears the vector; a source that
// fits the used range overwrites in place (FileSubsysVectorCopyRange) and
// destroys the leftover tail; a source that fits the capacity copy-constructs
// the head and assigns the rest (FileSubsysVectorAllocCopy); otherwise the
// buffer is destroyed + freed and re-reserved.  The end word is always left as
// begin + 4 * the source's element count.
// [NOT byte-identical] placement-dependent.
static int *FileSubsysVectorAssign(int *vec, const int *src)
{
    if (vec == src)
        return vec;

    int srcEnd = src[4];
    int srcBegin = src[3];
    int count = (srcEnd - srcBegin) >> 2;
    if (count == 0)
    {
        FileSubsysVectorClear(vec);
        return vec;
    }

    int myCount = (vec[4] - vec[3]) >> 2;
    if (count <= myCount)
    {
        int p = FileSubsysVectorCopyRange(srcBegin, srcEnd, vec[3]);
        FileSubsysVectorDestroyRange(p, vec[4]);
        vec[4] = vec[3] + 4 * ((srcEnd - srcBegin) >> 2);
        return vec;
    }

    int capCount = (vec[3] != 0) ? ((vec[5] - vec[3]) >> 2) : 0;
    if (count <= capCount)
    {
        int mid = srcBegin + 4 * myCount;
        FileSubsysVectorCopyRange(srcBegin, mid, vec[3]);
        vec[4] = FileSubsysVectorAllocCopy(mid, srcEnd, vec[4]);
        return vec;
    }

    if (vec[3] != 0)
    {
        FileSubsysVectorDestroyRange(vec[3], vec[4]);
        LHFree((void *)vec[3]);
    }
    if (FileSubsysVectorReserve(vec, (unsigned int)((srcEnd - srcBegin) >> 2)) != 0)
        vec[4] = FileSubsysVectorAllocCopy(srcBegin, srcEnd, vec[3]);
    return vec;
}


// FileSubsysRecordInit  (sub_1_146C2C0, 0x146C2D0 - 0x146C326) -- the 52-byte
// record constructor: vector A's self-cell (+0x00) and its empty range,
// vector B's self-cell (+0x18) and its empty range, then the shared slot
// (+0x30) through InitSharedSlot.  Returns the record.  thiscall.
// [NOT byte-identical] placement-dependent.
static int *FileSubsysRecordInit(int *rec)
{
    rec[0] = FileSubsysVectorCellInit(rec);
    rec[3] = 0;
    rec[4] = 0;
    rec[5] = 0;
    rec[6] = FileSubsysVectorCellInit(rec + 6);
    rec[9] = 0;
    rec[10] = 0;
    rec[11] = 0;
    InitSharedSlot((F3SharedBuffer **)(rec + 12));
    return rec;
}


// FileSubsysRecordDestroy  (sub_1_146ADF0, 0x146AE00 - 0x146AE7C) -- the record
// destructor: ReleaseSharedSlot over +0x30, then for vector B (+0x18) destroy
// the elements, LHFree the buffer, zero begin/end/capacity and LHFree the
// self-cell; then the identical sequence for vector A (+0x00).  thiscall.
// [NOT byte-identical] placement-dependent.
static void *FileSubsysRecordDestroy(int *rec)
{
    ReleaseSharedSlot((F3SharedBuffer **)(rec + 12));

    int *vecB = rec + 6;
    int begin = vecB[3];
    if (begin != 0)
    {
        FileSubsysVectorDestroyRange(begin, vecB[4]);
        LHFree((void *)begin);
    }
    int cell = vecB[0];
    vecB[3] = 0;
    vecB[4] = 0;
    vecB[5] = 0;
    LHFree((void *)cell);

    begin = rec[3];
    if (begin != 0)
    {
        FileSubsysVectorDestroyRange(begin, rec[4]);
        LHFree((void *)begin);
    }
    cell = rec[0];
    rec[3] = 0;
    rec[4] = 0;
    rec[5] = 0;
    LHFree((void *)cell);
    return rec;
}


// ============================================================
//  The record-map red-black tree cluster (sub_1_1465A60 / sub_1_1466190 /
//  sub_1_14663B0 / sub_1_1465C10 / sub_1_146C750 / sub_1_146CB90 /
//  sub_1_146CE80) -- the third compilation of the MSVC _Rb_tree insert /
//  iterate primitives, the twins of the engine/namemap.cpp name-map cluster
//  (NameMapIterEqual / NameMapInsertNode / NameMapInsertKeyValue) and the
//  engine/gamemain_gui.cpp cursor-tree cluster (CursorTreeIterPrev /
//  CursorTreeInsertNode / CursorTreeInsertKeyValue), re-instantiated over
//  the 76-byte record node.  Layout:
//
//  Record-map tree object:
//    +0x00  head    -- the iterator tag block; every {tag, node} pair is
//                     validated against it (the __invalid_parameter_noinfo
//                     guards) and it is carried into the out-iterator
//    +0x18  H       -- the sentinel / head node
//    +0x1C  count   -- the node count
//
//  Sentinel H:
//    +0x00  leftmost / +0x04 root / +0x08 rightmost
//    +0x48  color byte
//    +0x49  the sentinel flag (1 -- terminates the tree walks)
//
//  Tree node (76 bytes, LHAlloc(76) + FileSubsysRecordNodeInit):
//    +0x00  left / +0x04 parent / +0x08 right   (the sentinel at a leaf)
//    +0x0C  key
//    +0x10  the 52-byte FileSubsysRecordInit record payload
//    +0x48  color byte (0 = red, 1 = black)
//    +0x49  the sentinel flag (0 -- a real node)
//
//  The insert value block handed to the tree is {+0x00 the key, +0x04 the
//  52-byte record}; FileSubsysRecordFindOrInsert builds exactly that stack
//  block.  Iterators are {tag, node} dword pairs.
// ============================================================


// FileSubsysRecordTreeIterEqual  (sub_1_1465A60, 0x1465A70 - 0x1465A99) --
// the record-map iterator comparison (thiscall + retn 4: iterator `a` in
// ECX, iterator `b` on the stack).
// [NOT byte-identical] placement-dependent (the E8 call to
// __invalid_parameter_noinfo).
//
//  The NameMapIterEqual (0x5AAD40) / CursorTreeIterEqual (0x7223C0) twin:
//  both tags must be non-null and equal (F3InvalidParam otherwise); the
//  result is whether the two node words match.
static int FileSubsysRecordTreeIterEqual(int *a, int *b)
{
    if (a[0] == 0 || a[0] != b[0])
        F3InvalidParam();
    return a[1] == b[1];
}


// FileSubsysRecordTreeIterNext  (sub_1_1466190, 0x14661A0 - 0x1466203) --
// advance a {tag, node} iterator in place to its in-order successor
// (thiscall).
// [NOT byte-identical] placement-dependent (the E8 call to
// __invalid_parameter_noinfo).
//
//  The CursorTreeIterNext / NameMapIterNext twin over the record node (the
//  sentinel flag at +0x49): a null tag is F3InvalidParam, and so is the
//  sentinel itself (there is no ++end()).  Otherwise the successor is the
//  leftmost node of the node's right subtree when that subtree exists, else
//  the top ancestor for which the node sits in a right subtree (climbing
//  while the current node is its parent's right child).
static void FileSubsysRecordTreeIterNext(int *it)
{
    if (it[0] == 0)
        F3InvalidParam();

    char *node = (char *)it[1];
    if (*(unsigned char *)((char *)(node) + 0x49) != 0)         // the sentinel: ++end()
        F3InvalidParam();

    char *right = *(char **)(node + 8);
    if (*(unsigned char *)((char *)(right) + 0x49) != 0)        // no right child: climb
    {
        char *anc = *(char **)(node + 4);
        while (*(unsigned char *)((char *)(anc) + 0x49) == 0)
        {
            if (it[1] != *(int *)(anc + 8))           // not a right child
                break;
            it[1] = (int)anc;
            anc = *(char **)(anc + 4);
        }
        it[1] = (int)anc;
        return;
    }

    char *cur  = right;                               // the right subtree's
    char *next = *(char **)cur;                       // leftmost node
    while (*(unsigned char *)((char *)(next) + 0x49) == 0)
    {
        cur  = next;
        next = *(char **)cur;
    }
    it[1] = (int)cur;
}


// FileSubsysRecordTreeIterPrev  (sub_1_14663B0, 0x14663C0 - 0x1466449) --
// step a {tag, node} iterator in place to its in-order predecessor
// (thiscall).
// [NOT byte-identical] placement-dependent (the E8 call to
// __invalid_parameter_noinfo).
//
//  The CursorTreeIterPrev (0x724290) / NameMapIterPrev (0x5AC7C0) twin over
//  the record node: the rightmost node of the node's left subtree when that
//  subtree exists, otherwise the ancestor chain top for which the node sits
//  in a left subtree; decrementing the sentinel (the end iterator) yields
//  the tree's rightmost node.  F3InvalidParam fires on a null tag and on a
//  sentinel result of the two sentinel-shaped paths.
static void FileSubsysRecordTreeIterPrev(int *it)
{
    if (it[0] == 0)
        F3InvalidParam();

    char *node = (char *)it[1];
    if (*(unsigned char *)((char *)(node) + 0x49) != 0)         // the sentinel: --end()
    {
        node = *(char **)(node + 8);                  // the rightmost
        it[1] = (int)node;
        if (*(unsigned char *)((char *)(node) + 0x49) != 0)
            F3InvalidParam();
        return;
    }

    char *left = *(char **)node;
    if (*(unsigned char *)((char *)(left) + 0x49) != 0)         // no left subtree: climb
    {
        char *anc = *(char **)(node + 4);
        if (*(unsigned char *)((char *)(anc) + 0x49) == 0)
        {
            for (;;)
            {
                if (it[1] != *(int *)anc)             // not a left child
                    break;
                it[1] = (int)anc;
                anc = *(char **)(anc + 4);
                if (*(unsigned char *)((char *)(anc) + 0x49) != 0)
                    break;
            }
        }
        if (*(unsigned char *)(*(char **)((char *)it + 4) + 0x49) != 0)
            F3InvalidParam();
        it[1] = (int)anc;
        return;
    }

    char *cur = left;                                 // the left subtree's
    char *nxt = *(char **)(cur + 8);                  // rightmost node
    while (*(unsigned char *)((char *)(nxt) + 0x49) == 0)
    {
        cur = nxt;
        nxt = *(char **)(cur + 8);
    }
    it[1] = (int)cur;
}


// FileSubsysRecordTreeRotateRight  (sub_1_1465C10, 0x1465C20 - 0x1465C72) --
// the record-map red-black rotate-right (thiscall + retn 4; the tree in ECX,
// the node on the stack).  Returns the node that took `x`'s place.
// [NOT byte-identical] placement-dependent (the H root-slot indirection).
//
//  The BankCacheTreeRotateRight (0x61DFC0) twin: y = x->left; y takes x's
//  place (including the H[1] root slot / the parent-child relink) and x
//  becomes y's right child.
static int *FileSubsysRecordTreeRotateRight(int *tree, int *x)
{
    int *y  = (int *)x[0];                            // y = x->left
    int *yr = (int *)y[2];                            // y->right

    x[0] = (int)yr;                                   // x->left = y->right
    if (*(unsigned char *)((char *)yr + 0x49) == 0)
        *(int **)((char *)yr + 4) = x;                // y->right->parent = x

    int *xp = (int *)x[1];                            // x->parent
    *(int **)((char *)y + 4) = xp;                    // y->parent = x->parent

    int *H = (int *)tree[6];
    if (x == (int *)H[1])                             // x was the root
    {
        H[1] = (int)y;                                // root = y
        y[2] = (int)x;
        x[1] = (int)y;
    }
    else
    {
        if (x == (int *)xp[2])                        // x was the right child
            xp[2] = (int)y;
        else
            xp[0] = (int)y;
        y[2] = (int)x;
        x[1] = (int)y;
    }
    return y;
}


// FileSubsysRecordTreeRotateLeft  -- the record-map rotate-left.
// [code-only helper] the original inlines both rotate-left sites
// (0x146CD16 and 0x146CDE2 inside sub_1_146CB90) instead of sharing a
// helper the way it does for the rotate-right (sub_1_1465C10), so this one
// has no IDA address of its own.
//
//  The BankCacheTreeRotateLeft (0x620380) twin: y = x->right; y takes x's
//  place and x becomes y's left child.
static void FileSubsysRecordTreeRotateLeft(int *tree, int *x)
{
    int *y  = (int *)x[2];                            // y = x->right
    int *yl = (int *)y[0];                            // y->left

    x[2] = (int)yl;                                   // x->right = y->left
    if (*(unsigned char *)((char *)yl + 0x49) == 0)
        *(int **)((char *)yl + 4) = x;                // y->left->parent = x

    int *xp = (int *)x[1];                            // x->parent
    *(int **)((char *)y + 4) = xp;                    // y->parent = x->parent

    int *H = (int *)tree[6];
    if (x == (int *)H[1])                             // x was the root
        H[1] = (int)y;                                // root = y
    else if (x == (int *)xp[0])                       // x was the left child
        xp[0] = (int)y;
    else
        xp[2] = (int)y;                               // x was the right child

    y[0] = (int)x;
    x[1] = (int)y;
}


// FileSubsysRecordTreeTooLong  (the 0x146CBB8 overflow throw) -- noreturn.
//
//  The original builds a std::length_error("map/set<T> too long") record over
//  the CRT source-string machinery (F3AStringAssign + AStringAssignRange +
//  the dword_1DDCF88 report hook + the vftable slot-+8 dtor + std::_Throw).
//  The count guard (>= 0x4444443) is never reached in this build, so a plain
//  std::length_error throw is functionally equivalent (the same stand-in the
//  BankCacheTreeTooLong / CursorTreeInsertNode paths use).
static __declspec(noreturn) void FileSubsysRecordTreeTooLong(void)
{
    throw std::length_error("map/set<T> too long");
}


// FileSubsysRecordNodeInit  (sub_1_146C750, 0x146C760 - 0x146C7C3) -- the
// record-map node constructor (thiscall + retn 14h: the node in ECX, the
// child/parent slots, the {key, record} value block and the color on the
// stack).  Returns the node.
// [NOT byte-identical] placement-dependent.
//
//  Fills {left, parent, right} (the sentinel at a leaf), the key from
//  value[0], clones the record's two vectors (FileSubsysVectorInitSized) and
//  refs its shared slot (RefSharedSlot) over value+1, copies the trailing
//  int, then colours the node (the +0x48 byte) and clears the +0x49
//  sentinel flag.
static int *FileSubsysRecordNodeInit(int *node, int *left, int *parent,
                                     int *right, int *value, int color)
{
    *(int **)node     = left;
    *(int **)((char *)node + 4)  = parent;
    *(int **)((char *)node + 8)  = right;
    node[3] = value[0];                               // the key
    FileSubsysVectorInitSized(node + 4, value + 1);   // the record's vector A
    FileSubsysVectorInitSized(node + 10, value + 7);  // the record's vector B
    RefSharedSlot((F3SharedBuffer **)(node + 16), (F3SharedBuffer **)(value + 13));
    node[17] = value[14];                             // the record's +0x34 int
    *(unsigned char *)((char *)node + 0x48) = (unsigned char)color;
    *(unsigned char *)((char *)node + 0x49) = 0;
    return node;
}


// FileSubsysRecordTreeInsertNode  (sub_1_146CB90, 0x146CBA0 - 0x146CE51) --
// the workhorse insert: allocate the 76-byte node, link it under `parent`
// (or rebuild the H triple when the tree was empty), run the red-black insert
// fix-up, force the root colour, and write {head, node} to the out-iterator
// (thiscall + retn 0x10).
// [NOT byte-identical] placement-dependent (the relative E8 calls to LHAlloc /
// FileSubsysRecordNodeInit / the rotate helpers / FileSubsysRecordTreeTooLong
// + the __security_cookie-free prologue of the throw path).
//
//  void *FileSubsysRecordTreeInsertNode(int *tree, int *out, int side,
//                                       int *parent, int *value)
//  `side` picks the child slot when the parent is a real node (nonzero =
//  left, 0 = right); `value` is the {key, record} block.  The fix-up loop is
//  the standard MSVC red-black insert fix-up (the uncle-red recolor + climb,
//  else the rotate pair), keeping the disasm's "i = parent" trick before each
//  rotate pair -- the same transcription BankCacheTreeInsert (0x626510) uses.
static void *FileSubsysRecordTreeInsertNode(int *tree, int *out, int side,
                                            int *parent, int *value)
{
    int *H = (int *)tree[6];

    if ((unsigned int)tree[7] >= 0x4444443u)
        FileSubsysRecordTreeTooLong();                // throws; does not return

    char *node = (char *)LHAlloc(76);
    if (node != 0)
        FileSubsysRecordNodeInit((int *)node, H, parent, H, value, 0);

    tree[7] = tree[7] + 1;                            // ++count

    if (parent == H)
    {
        H[1] = (int)node;                             // the new root
        H[0] = (int)node;                             // the new leftmost
        H[2] = (int)node;                             // the new rightmost
    }
    else if (side != 0)
    {
        parent[0] = (int)node;                        // parent->left
        if (parent == (int *)H[0])
            H[0] = (int)node;                         // the leftmost grew
    }
    else
    {
        parent[2] = (int)node;                        // parent->right
        if (parent == (int *)H[2])
            H[2] = (int)node;                         // the rightmost grew
    }

    // ---- the insert fix-up (the disasm's rebalance loop) ----
    char *i = node;
    while (*(unsigned char *)(*(char **)(i + 4) + 0x48) == 0)   // the parent is red
    {
        char *P = *(char **)(i + 4);                  // the parent
        char *G = *(char **)(P + 4);                  // the grandparent
        if (P == *(char **)G)                         // P == G->left
        {
            char *uncle = *(char **)(G + 8);
            if (*(unsigned char *)((char *)(uncle) + 0x48) == 0)   // uncle is red
            {
                *(unsigned char *)((char *)(P) + 0x48)     = 1;
                *(unsigned char *)((char *)(uncle) + 0x48) = 1;
                *(unsigned char *)((char *)(G) + 0x48)     = 0;
                i = G;
                continue;
            }
            if (i == *(char **)(P + 8))               // i == P->right
            {
                i = P;                                // the original's trick:
                FileSubsysRecordTreeRotateLeft(tree, (int *)P);   // the recolor
            }                                         // targets G's slot below
            *(unsigned char *)(*(char **)(i + 4) + 0x48) = 1;
            *(unsigned char *)(*(*(char **)(i + 4) + 4) + 0x48) = 0;
            FileSubsysRecordTreeRotateRight(tree, (int *)(*(*(char **)(i + 4) + 4)));
        }
        else                                          // P == G->right
        {
            char *uncle = *(char **)G;
            if (*(unsigned char *)((char *)(uncle) + 0x48) == 0)   // uncle is red
            {
                *(unsigned char *)((char *)(P) + 0x48)     = 1;
                *(unsigned char *)((char *)(uncle) + 0x48) = 1;
                *(unsigned char *)((char *)(G) + 0x48)     = 0;
                i = G;
                continue;
            }
            if (i == *(char **)P)                     // i == P->left
            {
                i = P;
                FileSubsysRecordTreeRotateRight(tree, (int *)P);
            }
            *(unsigned char *)(*(char **)(i + 4) + 0x48) = 1;
            *(unsigned char *)(*(*(char **)(i + 4) + 4) + 0x48) = 0;
            FileSubsysRecordTreeRotateLeft(tree, (int *)(*(*(char **)(i + 4) + 4)));
        }
    }
    *(unsigned char *)(*(char **)(H + 4) + 0x48) = 1; // the root is forced black

    out[1] = (int)node;                               // out[1] = the new node
    out[0] = tree[0];                                 // out[0] = the head
    return out;
}


// FileSubsysRecordLinkAtNode  -- the hinted link-at-a-node step of
// FileSubsysRecordTreeInsert (the 0x146D14B / 0x146D1CD tails).
// [code-only helper] the original inlines both copies.
//
//  Tests `node`'s right child: when it is a real node the new node links as
// `node`'s right child (side 0), otherwise it links as `fallback`'s left child
// (side 1) -- the NameMapLinkAtNode (0x5AAA36 / 0x5AAAB4) twin over the record
// node.  `fallback` is the hint node the caller was stepping away from (the
// stepped-back predecessor's hint in one tail, the iterator's successor in the
// other), so the two branches parent under *different* nodes.
static int *FileSubsysRecordLinkAtNode(int *tree, int *out, int *node, int *fallback,
                                       int *value)
{
    if (*(unsigned char *)(*(char **)((char *)node + 8) + 0x49) != 0)
        return (int *)FileSubsysRecordTreeInsertNode(tree, out, 0, node, value);
    return (int *)FileSubsysRecordTreeInsertNode(tree, out, 1, fallback, value);
}


// FileSubsysRecordTreeInsertKeyValue  (sub_1_146CE80, 0x146CE90 - 0x146CF7E) --
// the record map's full find-or-insert (the MSVC debug lower-bound descent;
// thiscall + retn 8: the tree in ECX, the {tag, node} scratch and the out
// pair on the stack).  Returns the out pair.
// [NOT byte-identical] placement-dependent (the E8 calls to
// FileSubsysRecordTreeInsertNode / FileSubsysRecordTreeIterPrev +
// __invalid_parameter_noinfo).
//
//  void *FileSubsysRecordTreeInsertKeyValue(int *tree, int *out, int *value)
//  `out` is the 12-byte {iterator, inserted} block.  Descends from the root
//  while the current node is real, tracking the last real node (the insert
//  parent) and the side the key belongs on (left while key < node->key); an
//  empty tree leaves the sentinel as the parent.  A key sorting left of the
//  parent whose parent is the tree's leftmost links as the parent's left
//  child; otherwise the iterator steps back (FileSubsysRecordTreeIterPrev)
//  and, when that predecessor's key is already >= the key, the insert is
//  refused (inserted = 0, the iterator on the predecessor).  A key sorting
//  right of the parent is refused when the parent's key is already >= the key,
//  else linked as the parent's right child.  Every accepted insert goes
//  through FileSubsysRecordTreeInsertNode (inserted = 1).
static void *FileSubsysRecordTreeInsertKeyValue(int *tree, int *out, int *value)
{
    int *H       = (int *)tree[6];
    int *head    = (int *)tree[0];
    unsigned int key = (unsigned int)value[0];
    DWORD *op    = (DWORD *)out;

    int *hint     = (int *)H[1];                      // the root
    int  leftHint = 1;
    if (*(unsigned char *)((char *)hint + 0x49) == 0) // a non-empty tree
    {
        for (;;)
        {
            leftHint = ((unsigned int)hint[3] > key) ? 0 : 1;
            hint = (int *)(leftHint ? hint[0] : hint[2]);
            if (*(unsigned char *)((char *)hint + 0x49) != 0)   // the sentinel
                break;
        }
    }

    int it[2];
    it[0] = (int)head;
    it[1] = (int)hint;

    if (leftHint)                                     // key < hint->key
    {
        if (head == 0)
            F3InvalidParam();
        if (hint == (int *)H[0])                      // the parent is the leftmost
        {
            FileSubsysRecordTreeInsertNode(tree, it, 1, hint, value);
            op[0] = (DWORD)it[0];
            op[1] = (DWORD)it[1];
            op[2] = 1;
            return out;
        }
        FileSubsysRecordTreeIterPrev(it);             // step back to the predecessor
        if ((unsigned int)((int *)it[1])[3] >= key)   // the predecessor covers the key
        {
            op[0] = (DWORD)it[0];
            op[1] = (DWORD)it[1];
            op[2] = 0;
            return out;
        }
        FileSubsysRecordTreeInsertNode(tree, it, leftHint, hint, value);
        op[0] = (DWORD)it[0];
        op[1] = (DWORD)it[1];
        op[2] = 1;
        return out;
    }

    if ((unsigned int)hint[3] >= key)                 // the parent already covers the key
    {
        op[0] = (DWORD)head;
        op[1] = (DWORD)hint;
        op[2] = 0;
        return out;
    }

    FileSubsysRecordTreeInsertNode(tree, it, leftHint, hint, value);
    op[0] = (DWORD)it[0];
    op[1] = (DWORD)it[1];
    op[2] = 1;
    return out;
}


// FileSubsysRecordMapLowerBound  (sub_1_1469400, 0x1469410 - 0x146949A) -- the
// record map's red-black-tree lower_bound (thiscall + retn 8): the tree is
// {+0x00 = comparator, +0x18 = header sentinel} and each node is {+0x00 =
// left, +0x08 = right, +0x0C = key, +0x49 = the black/header flag}.  Walks
// from the header's leftmost child, descending left while node.key >= *key
// (remembering the node as the lower-bound candidate) and right otherwise.
// Writes the {comparator, node} pair to the out slot and returns it.  Same
// shape as the GUI map's MapLowerBound (0xBB3610) but with the +0x49 flag
// offset.  [NOT byte-identical] placement-dependent.
static int *FileSubsysRecordMapLowerBound(int *tree, int *out, int *key)
{
    int *header = (int *)tree[6];
    int *node   = (int *)header[1];
    int *parent = header;
    while (*(unsigned char *)((char *)node + 0x49) == 0)
    {
        if (node[3] >= *key)            // node.key >= *key -> go left
        {
            parent = node;
            node   = (int *)node[0];
        }
        else                            // node.key <  *key -> go right
            node = (int *)node[2];
    }
    int comparator = tree[0];
    if (comparator == 0)
        F3InvalidParam();
    if (parent == header || *key < parent[3])
    {
        out[0] = comparator;
        out[1] = (int)header;
    }
    else
    {
        out[0] = comparator;
        out[1] = (int)parent;
    }
    return out;
}


// FileSubsysRecordTreeInsert  (sub_1_146D050, 0x146D060 - 0x146D22A) -- the
// record map's insert-at-hint (thiscall + retn 0x10: the tree in ECX, the out
// pair, the iterator tag, the hint node and the {key, record} block on the
// stack).
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// FileSubsysRecordTreeInsertNode / FileSubsysRecordTreeIterPrev /
// FileSubsysRecordTreeIterNext / FileSubsysRecordTreeIterEqual /
// FileSubsysRecordTreeInsertKeyValue + __invalid_parameter_noinfo).
//
//  void *FileSubsysRecordTreeInsert(int *tree, int *out, int tag, int hint,
//                                   int *value)
//  The NameMapInsertHinted (0x5AA950) / CursorTreeInsertHinted (0x72AD70)
//  twin.  Writes the resulting {tag, node} iterator into `out` and returns it.
//
//  Fast paths that link the new node directly (all through
//  FileSubsysRecordTreeInsertNode): an empty tree (the count at +0x1C is 0)
//  links it as the root; a leftmost hint whose key is smaller links it as the
//  new leftmost; a sentinel (end) hint whose key is larger than the tree's
//  rightmost links it as the new rightmost.  An interior hint whose key is
//  larger steps its iterator back (FileSubsysRecordTreeIterPrev) and, when the
//  stepped-back node still sorts before the key, links at the hint node itself
//  (FileSubsysRecordLinkAtNode); an interior hint whose key is smaller steps
//  forward (FileSubsysRecordTreeIterNext) and links at the hint node only when
//  that forward step reaches the end (the node is the tree's maximum).  Every
//  other case falls through to the full find-or-insert
//  FileSubsysRecordTreeInsertKeyValue, whose {iterator, inserted} result is
//  copied into `out` with the inserted flag dropped.  Every branch validates
//  the iterator tag against the tree's +0x00 head word first
//  (F3InvalidParam on a null / foreign tag).
static int *FileSubsysRecordTreeInsert(int *tree, int *out, int tag, int hint,
                                       int *value)
{
    int *H  = (int *)tree[6];
    int  head = tree[0];
    unsigned int key = (unsigned int)value[0];

    if ((unsigned int)tree[7] == 0)                   // an empty tree
        return (int *)FileSubsysRecordTreeInsertNode(tree, out, 1, H, value);

    if (tag == 0 || tag != head)
        F3InvalidParam();

    if ((int *)hint == *(int **)H)                    // the hint is the leftmost
    {
        if (key < (unsigned int)((int *)hint)[3])
            return (int *)FileSubsysRecordTreeInsertNode(tree, out, 1, (int *)hint, value);
    }
    else
    {
        if (tag == 0 || tag != head)
            F3InvalidParam();

        if (hint == (int)H)                           // the hint is the sentinel
        {
            int *rightmost = (int *)H[2];
            if ((unsigned int)rightmost[3] < key)
                return (int *)FileSubsysRecordTreeInsertNode(tree, out, 0, rightmost, value);
        }
        else
        {
            unsigned int nodeKey = (unsigned int)((int *)hint)[3];
            if (nodeKey > key)
            {
                int it[2];
                int *pred;
                it[0] = tag;
                it[1] = hint;
                FileSubsysRecordTreeIterPrev(it);     // step back to the predecessor
                pred = (int *)it[1];
                if ((unsigned int)pred[3] < key)      // the predecessor still sorts before
                    return FileSubsysRecordLinkAtNode(tree, out, pred, (int *)hint, value);
            }                                        // else: the find-or-insert below covers it
            else if (nodeKey < key)
            {
                int it[2];
                int endIt[2];
                it[0]    = tag;
                it[1]    = hint;
                endIt[0] = head;
                endIt[1] = (int)H;
                FileSubsysRecordTreeIterNext(it);
                // link at the hint when the forward step ran off the end of the
                // tree, or when the successor still sorts after the key
                if (FileSubsysRecordTreeIterEqual(it, endIt) ||
                    key < (unsigned int)((int *)it[1])[3])
                    return FileSubsysRecordLinkAtNode(tree, out, (int *)hint, (int *)it[1], value);
            }
        }
    }

    //  The full find-or-insert path (the lower-bound descent + link).
    {
        int it[2];
        int pair[3];
        it[0] = tag;
        it[1] = hint;
        int *r = (int *)FileSubsysRecordTreeInsertKeyValue(tree, it, value);
        out[0] = r[0];
        out[1] = r[1];
        return out;
    }
}


// ============================================================
//  The .bnk header-map tree: the 28-byte header-node compilation of the same
//  MSVC _Rb_tree insert family the record map above uses.  Every member is the
//  record-map twin with the colour / sentinel-flag offsets moved from
//  +0x48 / +0x49 to +0x18 / +0x19 and the node build changed for the 12-byte
//  {key, shared slot, header} value block.
//
//  Header-map tree object (the record map's layout):
//    +0x00  head    -- the iterator tag block; every {tag, node} pair is
//                     validated against it and carried into the out-iterator
//    +0x18  H       -- the sentinel / head node
//    +0x1C  count   -- the node count
//
//  Sentinel H:
//    +0x00  leftmost / +0x04 root / +0x08 rightmost
//    +0x18  colour byte
//    +0x19  the sentinel flag (1 -- terminates the tree walks)
//
//  Header node (28 bytes, LHAlloc(28)):
//    +0x00  left / +0x04 parent / +0x08 right   (the sentinel at a leaf)
//    +0x0C  key
//    +0x10  the ref'd shared slot / +0x14 the header sentinel word
//           (FileSubsysHeaderFindOrInsert builds exactly that 12-byte block)
//    +0x18  colour byte (0 = red, 1 = black)
//    +0x19  the sentinel flag (0 -- a real node)
// ============================================================


// FileSubsysHeaderTreeIterEqual  (sub_1_1465DD0, 0x1465DE0 - 0x1465DD9) -- the
// header-map iterator comparison (thiscall + retn 4: iterator `a` in ECX,
// iterator `b` on the stack).
// [NOT byte-identical] placement-dependent (the E8 call to
// __invalid_parameter_noinfo).
//
//  The FileSubsysRecordTreeIterEqual (0x1465A70) twin: both tags must be
//  non-null and equal (F3InvalidParam otherwise); the result is whether the two
//  node words match.
static int FileSubsysHeaderTreeIterEqual(int *a, int *b)
{
    if (a[0] == 0 || a[0] != b[0])
        F3InvalidParam();
    return a[1] == b[1];
}


// FileSubsysHeaderTreeIterNext  (sub_1_14671E0, 0x14671F0 - 0x1467253) --
// advance a {tag, node} iterator in place to its in-order successor
// (thiscall).
// [NOT byte-identical] placement-dependent (the E8 call to
// __invalid_parameter_noinfo).
//
//  The FileSubsysRecordTreeIterNext (0x14661A0) twin over the 28-byte header
//  node (the sentinel flag at +0x19).
static void FileSubsysHeaderTreeIterNext(int *it)
{
    if (it[0] == 0)
        F3InvalidParam();

    char *node = (char *)it[1];
    if (*(unsigned char *)((char *)(node) + 0x19) != 0)         // the sentinel: ++end()
        F3InvalidParam();

    char *right = *(char **)(node + 8);
    if (*(unsigned char *)((char *)(right) + 0x19) != 0)        // no right child: climb
    {
        char *anc = *(char **)(node + 4);
        while (*(unsigned char *)((char *)(anc) + 0x19) == 0)
        {
            if (it[1] != *(int *)(anc + 8))           // not a right child
                break;
            it[1] = (int)anc;
            anc = *(char **)(anc + 4);
        }
        it[1] = (int)anc;
        return;
    }

    char *cur  = right;                               // the right subtree's
    char *next = *(char **)cur;                       // leftmost node
    while (*(unsigned char *)((char *)(next) + 0x19) == 0)
    {
        cur  = next;
        next = *(char **)cur;
    }
    it[1] = (int)cur;
}


// FileSubsysHeaderTreeIterPrev  (sub_1_1466440, 0x1466450 - 0x14664D9) --
// step a {tag, node} iterator in place to its in-order predecessor
// (thiscall).
// [NOT byte-identical] placement-dependent (the E8 call to
// __invalid_parameter_noinfo).
//
//  The FileSubsysRecordTreeIterPrev (0x14663C0) twin over the 28-byte header
//  node.
static void FileSubsysHeaderTreeIterPrev(int *it)
{
    if (it[0] == 0)
        F3InvalidParam();

    char *node = (char *)it[1];
    if (*(unsigned char *)((char *)(node) + 0x19) != 0)         // the sentinel: --end()
    {
        node = *(char **)(node + 8);                  // the rightmost
        it[1] = (int)node;
        if (*(unsigned char *)((char *)(node) + 0x19) != 0)
            F3InvalidParam();
        return;
    }

    char *left = *(char **)node;
    if (*(unsigned char *)((char *)(left) + 0x19) != 0)         // no left subtree: climb
    {
        char *anc = *(char **)(node + 4);
        if (*(unsigned char *)((char *)(anc) + 0x19) == 0)
        {
            for (;;)
            {
                if (it[1] != *(int *)anc)             // not a left child
                    break;
                it[1] = (int)anc;
                anc = *(char **)(anc + 4);
                if (*(unsigned char *)((char *)(anc) + 0x19) != 0)
                    break;
            }
        }
        if (*(unsigned char *)(*(char **)((char *)it + 4) + 0x19) != 0)
            F3InvalidParam();
        it[1] = (int)anc;
        return;
    }

    char *cur = left;                                 // the left subtree's
    char *nxt = *(char **)(cur + 8);                  // rightmost node
    while (*(unsigned char *)((char *)(nxt) + 0x19) == 0)
    {
        cur = nxt;
        nxt = *(char **)(cur + 8);
    }
    it[1] = (int)cur;
}


// FileSubsysZoneTreeIterNext  (sub_1_1467060, 0x1467070 - 0x14670D3) --
// advance a {tag, node} iterator in place to its in-order successor
// (thiscall).  Non-static: engine/gamemain_audio.cpp's AudioZoneEmitterFind
// (sub_1464490 / sub_1_1464480) drives the 0x1DDC8CC zone map with it.
// [NOT byte-identical] placement-dependent (the E8 call to
// __invalid_parameter_noinfo).
//
//  The third compilation of the map/set iterator family -- the "invalid
//  map/set<T> iterator" map whose nodes carry the sentinel flag at +0x3D
//  (the zone/document map at 0x1DDC8CC the file-subsystem document loader
//  fills; the same node shape the sub_1_146A1E0 find / sub_1_1468C80 count
//  loop validate against, and the sub_1464530 sibling walk).  The
//  FileSubsysRecordTreeIterNext (0x14661A0, +0x49) /
//  FileSubsysHeaderTreeIterNext (0x14671F0, +0x19) twins -- except the
//  sentinel path here tail-jumps __invalid_parameter_noinfo (it RETURNS
//  without touching it[1], unlike those two which fall through).
//
//  Otherwise the successor is the leftmost node of the node's right subtree
//  when that subtree exists, else the top ancestor for which the node sits
//  in a right subtree (climbing while the current node is its parent's
//  right child).
extern void FileSubsysZoneTreeIterNext(int *it)
{
    if (it[0] == 0)
        F3InvalidParam();

    char *node = (char *)it[1];
    if (*(unsigned char *)((char *)(node) + 0x3D) != 0)         // the sentinel: ++end()
    {
        F3InvalidParam();
        return;
    }

    char *right = *(char **)(node + 8);
    if (*(unsigned char *)((char *)(right) + 0x3D) != 0)        // no right child: climb
    {
        char *anc = *(char **)(node + 4);
        while (*(unsigned char *)((char *)(anc) + 0x3D) == 0)
        {
            if (it[1] != *(int *)(anc + 8))           // not a right child
                break;
            it[1] = (int)anc;
            anc = *(char **)(anc + 4);
        }
        it[1] = (int)anc;
        return;
    }

    char *cur  = right;                               // the right subtree's
    char *next = *(char **)cur;                       // leftmost node
    while (*(unsigned char *)((char *)(next) + 0x3D) == 0)
    {
        cur  = next;
        next = *(char **)cur;
    }
    it[1] = (int)cur;
}


// FileSubsysHeaderTreeRotateRight  (sub_1_14675E0, 0x14675F0 - 0x1467642) --
// the header-map red-black rotate-right (thiscall + retn 4; the tree in ECX,
// the node on the stack).  Returns the node that took `x`'s place.
// [NOT byte-identical] placement-dependent (the H root-slot indirection).
//
//  The FileSubsysRecordTreeRotateRight (0x1465C20) twin over the header node:
//  y = x->left; y takes x's place (including the H[1] root slot / the
//  parent-child relink) and x becomes y's right child.
static int *FileSubsysHeaderTreeRotateRight(int *tree, int *x)
{
    int *y  = (int *)x[0];                            // y = x->left
    int *yr = (int *)y[2];                            // y->right

    x[0] = (int)yr;                                   // x->left = y->right
    if (*(unsigned char *)((char *)yr + 0x19) == 0)
        *(int **)((char *)yr + 4) = x;                // y->right->parent = x

    int *xp = (int *)x[1];                            // x->parent
    *(int **)((char *)y + 4) = xp;                    // y->parent = x->parent

    int *H = (int *)tree[6];
    if (x == (int *)H[1])                             // x was the root
    {
        H[1] = (int)y;                                // root = y
        y[2] = (int)x;
        x[1] = (int)y;
    }
    else
    {
        if (x == (int *)xp[2])                        // x was the right child
            xp[2] = (int)y;
        else
            xp[0] = (int)y;
        y[2] = (int)x;
        x[1] = (int)y;
    }
    return y;
}


// FileSubsysHeaderTreeRotateLeft  -- the header-map rotate-left.
// [code-only helper] the original inlines the rotate-left sites inside
// sub_1_1469BC0 / sub_1_1469EF0 instead of sharing a helper the way it does
// for the rotate-right (sub_1_14675E0), so this one has no IDA address of its
// own.
//
//  The FileSubsysRecordTreeRotateLeft twin: y = x->right; y takes x's place and
//  x becomes y's left child.
static void FileSubsysHeaderTreeRotateLeft(int *tree, int *x)
{
    int *y  = (int *)x[2];                            // y = x->right
    int *yl = (int *)y[0];                            // y->left

    x[2] = (int)yl;                                   // x->right = y->left
    if (*(unsigned char *)((char *)yl + 0x19) == 0)
        *(int **)((char *)yl + 4) = x;                // y->left->parent = x

    int *xp = (int *)x[1];                            // x->parent
    *(int **)((char *)y + 4) = xp;                    // y->parent = x->parent

    int *H = (int *)tree[6];
    if (x == (int *)H[1])                             // x was the root
        H[1] = (int)y;                                // root = y
    else if (x == (int *)xp[0])                       // x was the left child
        xp[0] = (int)y;
    else
        xp[2] = (int)y;                               // x was the right child

    y[0] = (int)x;
    x[1] = (int)y;
}


// FileSubsysHeaderTreeInsertNode  (sub_1_1469EF0, 0x1469F00 - 0x146A1E2) --
// the header-map workhorse insert: allocate the 28-byte node, link it under
// `parent` (or rebuild the H triple when the tree was empty), run the
// red-black insert fix-up, force the root colour, and write {head, node} to the
// out-iterator (thiscall + retn 0x10).
// [NOT byte-identical] placement-dependent (the relative E8 calls to LHAlloc /
// RefSharedSlot / FileSubsysHeaderTreeRotateRight / FileSubsysRecordTreeTooLong
// + the __security_cookie prologue of the throw path).
//
//  void *FileSubsysHeaderTreeInsertNode(int *tree, int *out, int side,
//                                       int *parent, int *value)
//  The FileSubsysRecordTreeInsertNode (0x146CBA0) twin.  Unlike the record node
//  there is no node-constructor callee -- the 12-byte {key, slot, header} build
//  is inlined (left / right = the sentinel, the parent, the key from value[0],
//  RefSharedSlot over value+1, the header word from value[2], the colour and
//  the +0x19 flag cleared) -- and the size guard is the header node's own
//  0x15555554 threshold (the record map's 76-byte nodes throw at 0x4444443).
//  `side` picks the child slot when the parent is a real node (nonzero = left,
//  0 = right).
static void *FileSubsysHeaderTreeInsertNode(int *tree, int *out, int side,
                                            int *parent, int *value)
{
    int *H = (int *)tree[6];

    if ((unsigned int)tree[7] >= 0x15555554u)
        FileSubsysRecordTreeTooLong();                // throws; does not return

    char *node = (char *)LHAlloc(28);
    if (node != 0)
    {
        *(int **)node            = H;                 // node->left  = the sentinel
        *(int **)(node + 8)      = H;                 // node->right = the sentinel
        *(int **)(node + 4)      = parent;            // node->parent
        *(int *)(node + 12)      = value[0];          // the key
        RefSharedSlot((F3SharedBuffer **)(node + 16),
                      (F3SharedBuffer **)(value + 1));// the ref'd shared slot
        *(int *)(node + 20)      = value[2];          // the header sentinel word
        *(unsigned char *)(node + 24) = 0;            // the colour (red)
        *(unsigned char *)(node + 25) = 0;            // clear the +0x19 flag
    }

    tree[7] = tree[7] + 1;                            // ++count

    if (parent == H)
    {
        H[1] = (int)node;                             // the new root
        H[0] = (int)node;                             // the new leftmost
        H[2] = (int)node;                             // the new rightmost
    }
    else if (side != 0)
    {
        parent[0] = (int)node;                        // parent->left
        if (parent == (int *)H[0])
            H[0] = (int)node;                         // the leftmost grew
    }
    else
    {
        parent[2] = (int)node;                        // parent->right
        if (parent == (int *)H[2])
            H[2] = (int)node;                         // the rightmost grew
    }

    // ---- the insert fix-up (the disasm's rebalance loop) ----
    char *i = node;
    while (*(unsigned char *)(*(char **)(i + 4) + 0x18) == 0)   // the parent is red
    {
        char *P = *(char **)(i + 4);                  // the parent
        char *G = *(char **)(P + 4);                  // the grandparent
        if (P == *(char **)G)                         // P == G->left
        {
            char *uncle = *(char **)(G + 8);
            if (*(unsigned char *)((char *)(uncle) + 0x18) == 0)   // uncle is red
            {
                *(unsigned char *)((char *)(P) + 0x18)     = 1;
                *(unsigned char *)((char *)(uncle) + 0x18) = 1;
                *(unsigned char *)((char *)(G) + 0x18)     = 0;
                i = G;
                continue;
            }
            if (i == *(char **)(P + 8))               // i == P->right
            {
                i = P;                                // the original's trick:
                FileSubsysHeaderTreeRotateLeft(tree, (int *)P);   // the recolor
            }                                         // targets G's slot below
            *(unsigned char *)(*(char **)(i + 4) + 0x18) = 1;
            *(unsigned char *)(*(*(char **)(i + 4) + 4) + 0x18) = 0;
            FileSubsysHeaderTreeRotateRight(tree, (int *)(*(*(char **)(i + 4) + 4)));
        }
        else                                          // P == G->right
        {
            char *uncle = *(char **)G;
            if (*(unsigned char *)((char *)(uncle) + 0x18) == 0)   // uncle is red
            {
                *(unsigned char *)((char *)(P) + 0x18)     = 1;
                *(unsigned char *)((char *)(uncle) + 0x18) = 1;
                *(unsigned char *)((char *)(G) + 0x18)     = 0;
                i = G;
                continue;
            }
            if (i == *(char **)P)                     // i == P->left
            {
                i = P;
                FileSubsysHeaderTreeRotateRight(tree, (int *)P);
            }
            *(unsigned char *)(*(char **)(i + 4) + 0x18) = 1;
            *(unsigned char *)(*(*(char **)(i + 4) + 4) + 0x18) = 0;
            FileSubsysHeaderTreeRotateLeft(tree, (int *)(*(*(char **)(i + 4) + 4)));
        }
    }
    *(unsigned char *)(*(char **)(H + 4) + 0x18) = 1; // the root is forced black

    out[1] = (int)node;                               // out[1] = the new node
    out[0] = tree[0];                                 // out[0] = the head
    return out;
}


// FileSubsysHeaderLinkAtNode  -- the hinted link-at-a-node step of
// FileSubsysHeaderTextTreeInsert (the 0x146BCD9 / 0x146BD5D tails).
// [code-only helper] the original inlines both copies.
//
//  The FileSubsysRecordLinkAtNode twin: tests `node`'s right child -- a real
//  node links the new node as `node`'s right child (side 0), otherwise it links
//  as `fallback`'s left child (side 1).
static int *FileSubsysHeaderLinkAtNode(int *tree, int *out, int *node, int *fallback,
                                       int *value)
{
    if (*(unsigned char *)(*(char **)((char *)node + 8) + 0x19) != 0)
        return (int *)FileSubsysHeaderTreeInsertNode(tree, out, 0, node, value);
    return (int *)FileSubsysHeaderTreeInsertNode(tree, out, 1, fallback, value);
}


// FileSubsysHeaderTreeInsertKeyValue  (sub_1_146B4E0, 0x146B4F0 - 0x146B5DE) --
// the header map's full find-or-insert (the MSVC debug lower-bound descent;
// thiscall + retn 8: the tree in ECX, the {tag, node} scratch and the out pair
// on the stack).  Returns the out pair.
// [NOT byte-identical] placement-dependent (the E8 calls to
// FileSubsysHeaderTreeInsertNode / FileSubsysHeaderTreeIterPrev +
// __invalid_parameter_noinfo).
//
//  void *FileSubsysHeaderTreeInsertKeyValue(int *tree, int *out, int *value)
//  The FileSubsysRecordTreeInsertKeyValue (0x146CE90) twin over the header
//  node.  `out` is the 12-byte {iterator, inserted} block.
static void *FileSubsysHeaderTreeInsertKeyValue(int *tree, int *out, int *value)
{
    int *H       = (int *)tree[6];
    int *head    = (int *)tree[0];
    unsigned int key = (unsigned int)value[0];
    DWORD *op    = (DWORD *)out;

    int *hint     = (int *)H[1];                      // the root
    int  leftHint = 1;
    if (*(unsigned char *)((char *)hint + 0x19) == 0) // a non-empty tree
    {
        for (;;)
        {
            leftHint = ((unsigned int)hint[3] > key) ? 0 : 1;
            hint = (int *)(leftHint ? hint[0] : hint[2]);
            if (*(unsigned char *)((char *)hint + 0x19) != 0)   // the sentinel
                break;
        }
    }

    int it[2];
    it[0] = (int)head;
    it[1] = (int)hint;

    if (leftHint)                                     // key < hint->key
    {
        if (head == 0)
            F3InvalidParam();
        if (hint == (int *)H[0])                      // the parent is the leftmost
        {
            FileSubsysHeaderTreeInsertNode(tree, it, 1, hint, value);
            op[0] = (DWORD)it[0];
            op[1] = (DWORD)it[1];
            op[2] = 1;
            return out;
        }
        FileSubsysHeaderTreeIterPrev(it);             // step back to the predecessor
        if ((unsigned int)((int *)it[1])[3] >= key)   // the predecessor covers the key
        {
            op[0] = (DWORD)it[0];
            op[1] = (DWORD)it[1];
            op[2] = 0;
            return out;
        }
        FileSubsysHeaderTreeInsertNode(tree, it, leftHint, hint, value);
        op[0] = (DWORD)it[0];
        op[1] = (DWORD)it[1];
        op[2] = 1;
        return out;
    }

    if ((unsigned int)hint[3] >= key)                 // the parent already covers the key
    {
        op[0] = (DWORD)head;
        op[1] = (DWORD)hint;
        op[2] = 0;
        return out;
    }

    FileSubsysHeaderTreeInsertNode(tree, it, leftHint, hint, value);
    op[0] = (DWORD)it[0];
    op[1] = (DWORD)it[1];
    op[2] = 1;
    return out;
}


// FileSubsysHeaderTextTreeInsert  (sub_1_146BBD0, 0x146BBE0 - 0x146BDAE) -- the
// header map's insert-at-hint (thiscall + retn 0x10: the tree in ECX, the out
// pair, the iterator tag, the hint node and the {key, slot, header} block on
// the stack).  Byte-for-byte the 462-byte twin of FileSubsysRecordTreeInsert
// (0x146D060).
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// FileSubsysHeaderTreeInsertNode / FileSubsysHeaderTreeIterPrev /
// FileSubsysHeaderTreeIterNext / FileSubsysHeaderTreeIterEqual /
// FileSubsysHeaderTreeInsertKeyValue + __invalid_parameter_noinfo).
//
//  void *FileSubsysHeaderTextTreeInsert(int *tree, int *out, int tag, int hint,
//                                       int *value)
//  Writes the resulting {tag, node} iterator into `out` and returns it.  The
//  same fast paths as FileSubsysRecordTreeInsert -- an empty tree links the new
//  node as the root; a leftmost hint whose key is smaller links it as the new
//  leftmost; a sentinel (end) hint whose key is larger than the tree's rightmost
//  links it as the new rightmost; an interior hint whose key is larger steps its
//  iterator back and links at the stepped-back predecessor (or at the hint) when
//  that predecessor still sorts before the key; an interior hint whose key is
//  smaller steps forward and links at the hint when the forward step reaches the
//  end or the successor still sorts after the key.  Everything else falls
//  through to the full find-or-insert FileSubsysHeaderTreeInsertKeyValue, whose
//  {iterator, inserted} result is copied into `out` with the inserted flag
//  dropped.  Every branch validates the iterator tag against the tree's +0x00
//  head word first (F3InvalidParam on a null / foreign tag).
static int *FileSubsysHeaderTextTreeInsert(int *tree, int *out, int tag, int hint,
                                          int *value)
{
    int *H    = (int *)tree[6];
    int  head = tree[0];
    unsigned int key = (unsigned int)value[0];

    if ((unsigned int)tree[7] == 0)                   // an empty tree
        return (int *)FileSubsysHeaderTreeInsertNode(tree, out, 1, H, value);

    if (tag == 0 || tag != head)
        F3InvalidParam();

    if ((int *)hint == (int *)H[0])                   // the hint is the leftmost
    {
        if (key < (unsigned int)((int *)hint)[3])
            return (int *)FileSubsysHeaderTreeInsertNode(tree, out, 1, (int *)hint, value);
    }
    else
    {
        if (tag == 0 || tag != head)                  // the original re-validates here
            F3InvalidParam();

        if ((int *)hint == H)                         // the hint is the sentinel
        {
            int *rightmost = (int *)H[2];
            if ((unsigned int)rightmost[3] < key)
                return (int *)FileSubsysHeaderTreeInsertNode(tree, out, 0, rightmost, value);
        }
        else
        {
            unsigned int nodeKey = (unsigned int)((int *)hint)[3];
            if (nodeKey > key)
            {
                int it[2];
                int *pred;
                it[0] = tag;
                it[1] = hint;
                FileSubsysHeaderTreeIterPrev(it);     // step back to the predecessor
                pred = (int *)it[1];
                if ((unsigned int)pred[3] < key)      // the predecessor still sorts before
                    return FileSubsysHeaderLinkAtNode(tree, out, pred, (int *)hint, value);
            }                                        // else: the find-or-insert below covers it
            else if (nodeKey < key)
            {
                int it[2];
                int endIt[2];
                it[0]    = tag;
                it[1]    = hint;
                endIt[0] = head;
                endIt[1] = (int)H;
                FileSubsysHeaderTreeIterNext(it);
                // link at the hint when the forward step ran off the end of the
                // tree, or when the successor still sorts after the key
                if (FileSubsysHeaderTreeIterEqual(it, endIt) ||
                    key < (unsigned int)((int *)it[1])[3])
                    return FileSubsysHeaderLinkAtNode(tree, out, (int *)hint, (int *)it[1], value);
            }
        }
    }

    //  The full find-or-insert path (the lower-bound descent + link).
    {
        int pair[3];
        int *r = (int *)FileSubsysHeaderTreeInsertKeyValue(tree, pair, value);
        out[0] = r[0];
        out[1] = r[1];
        return out;
    }
}


// FileSubsysRecordFindOrInsert  (sub_1_146D260, 0x146D270 - 0x146D360) -- the
// record map's find-or-insert (thiscall + retn 4, a2 = the int key).  The
// inlined lower_bound walks the tree; when the key sorts before the candidate
// node's key (the absent case) it builds a fresh 52-byte record template
// (FileSubsysRecordInit) whose two vectors and shared slot are cloned into a
// stack record (FileSubsysVectorInitSized x2 + RefSharedSlot + the +0x34 int
// word), runs FileSubsysRecordTreeInsert over {comparator, hint}, destroys both
// temporaries, and validates the {comparator, node} pair.  Returns the found /
// inserted node's value slot (node + 0x10).
// [NOT byte-identical] placement-dependent.
static int *FileSubsysRecordFindOrInsert(int *tree, int *key)
{
    int *header = (int *)tree[6];
    int *node   = (int *)header[1];
    int *parent = header;
    while (*(unsigned char *)((char *)node + 0x49) == 0)
    {
        if (node[3] >= *key)
        {
            parent = node;
            node   = (int *)node[0];
        }
        else
            node = (int *)node[2];
    }

    int comparator = tree[0];
    if (comparator == 0)
        F3InvalidParam();

    if (parent == (int *)tree[6] || *key < parent[3])
    {
        int tpl[14];                    // var_74 -- the record template
        int block[15];                  // var_3C -- the {key, record} value block
        int *rec = block + 1;           // var_38 -- the cloned stack record
        FileSubsysRecordInit(tpl);
        block[0] = *key;                // var_3C -- the block's leading key word
        FileSubsysVectorInitSized(rec, tpl);
        FileSubsysVectorInitSized(rec + 6, tpl + 6);
        RefSharedSlot((F3SharedBuffer **)(rec + 12), (F3SharedBuffer **)(tpl + 12));
        rec[13] = tpl[13];

        int pair[3];
        FileSubsysRecordTreeInsert(tree, pair, comparator, (int)parent, block);
        int outComparator = pair[0];
        int outNode = pair[1];

        FileSubsysRecordDestroy(rec);
        FileSubsysRecordDestroy(tpl);

        node = (int *)outNode;
        comparator = outComparator;
    }

    int *comparatorObj = (comparator != 0) ? *(int **)comparator : 0;
    if (comparatorObj == 0)
        F3InvalidParam();
    if (node == (int *)comparatorObj[6])
        F3InvalidParam();
    return (int *)((char *)node + 0x10);
}


// FileSubsysHeaderFindOrInsert  (sub_1_146C400, 0x146C410 - 0x146C4DD) -- the
// header map's find-or-insert (thiscall + retn 4, a2 = the int key): the same
// shape as FileSubsysRecordFindOrInsert but over the +0x19-flag tree, and the
// inserted value block is {+0x00 = the key, +0x04 = the ref'd shared slot,
// +0x08 = the header sentinel} (InitSharedSlot + RefSharedSlot, both released
// after FileSubsysHeaderTextTreeInsert).  Returns node + 0x10.
// [NOT byte-identical] placement-dependent.
static int *FileSubsysHeaderFindOrInsert(int *tree, int *key)
{
    int *header = (int *)tree[6];
    int *node   = (int *)header[1];
    int *parent = header;
    while (*(unsigned char *)((char *)node + 0x19) == 0)
    {
        if (node[3] >= *key)
        {
            parent = node;
            node   = (int *)node[0];
        }
        else
            node = (int *)node[2];
    }

    int comparator = tree[0];
    int headerSentinel = tree[6];
    if (comparator == 0)
        F3InvalidParam();

    if (parent == (int *)headerSentinel || *key < parent[3])
    {
        F3SharedBuffer *tmpSlot = 0;
        int block[3];                       // {key, the ref'd slot, the header}
        block[0] = *key;
        InitSharedSlot(&tmpSlot);
        RefSharedSlot((F3SharedBuffer **)&block[1], &tmpSlot);
        block[2] = headerSentinel;

        int pair[3];
        FileSubsysHeaderTextTreeInsert(tree, pair, comparator, (int)parent, block);
        int outComparator = pair[0];
        int outNode = pair[1];

        ReleaseSharedSlot((F3SharedBuffer **)&block[1]);
        ReleaseSharedSlot(&tmpSlot);

        node = (int *)outNode;
        comparator = outComparator;
    }

    int *comparatorObj = (comparator != 0) ? *(int **)comparator : 0;
    if (comparatorObj == 0)
        F3InvalidParam();
    if (node == (int *)comparatorObj[6])
        F3InvalidParam();
    return (int *)((char *)node + 0x10);
}


// ---- the .bnk header-mount callback chain (0x145DD20 / 0x1464D40 /
// 0x436CC0 / 0x146C370 / 0x1464110) ----------------------------------------

// FileSubsysSoundSlotGet  (sub_1_145DD10, 0x145DD20 - 0x145DD3C) -- read the
// installed fallback-VFS / sound object (g_dword_1DDC7F4) into the out slot and
// AddRef it (vtable slot 1) when non-null; returns the out slot.
static int *FileSubsysSoundSlotGet(int *out)
{
    int obj = (int)g_dword_1DDC7F4;
    *out = obj;
    if (obj != 0)
        F3CallVtable((void *)obj, 1);
    return out;
}


// FileSubsysDocumentOpen  (sub_1_1464D30, 0x1464D40 - 0x1464E94) -- resolve the
// document for (collection, slot, int) into the out slot.  Two archive lookups
// run first, both over the engine's VFS archive collection (GetVfsArchiveCollection)
// and both through VfsEntryLoad (sub_180D3F0) with the path converted by
// F3WStringFromAnsi (sub_4358A0):
//   1. the slot's own ANSI path (the Str1 0x01BD44D7 empty string when the slot
//      is empty) -> the NAME block;
//   2. the same path with the ".dat" suffix appended through
//      MakeSettingsFilePath (sub_1A02230 over the caller's slot) -> the KEY
//      block; the settings slot is Released (ReleaseSharedSlot) right after.
// Each build frees the wide path buffer through the cap >= 8 LHFree idiom (the
// path string is reset to the empty SSO layout after the second build, as in
// the original), then the keyed bank lookup LookupBnkKeyed (sub_1806110) runs
// with (name, key, a4 == 0) and writes the document handle into the out slot.
// Both resolved blocks are then torn down (the cap >= 8 LHFree idiom + the SSO
// reset for the key block) and the OUT SLOT is returned.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// GetVfsArchiveCollection / F3WStringFromAnsi / VfsEntryLoad /
// MakeSettingsFilePath / ReleaseSharedSlot / LookupBnkKeyed / LHFree, the
// __security_cookie prologue and the high-VA Str1 literal).
static void *FileSubsysDocumentOpen(void *out, int collection,
                                    F3SharedBuffer **slot, int a4)
{
    void              *archive = GetVfsArchiveCollection();   // sub_180D9B0
    F3WString          path;                 // the reusable wide path (var_70)
    F3WString          nameBlock;            // VfsEntryLoad out #1 (var_28)
    F3WString          keyBlock;             // VfsEntryLoad out #2 (var_4C)
    F3SharedBuffer    *settings = 0;         // MakeSettingsFilePath out (var_78)
    const char        *source;

    //  1. the slot's own path (Str1, the empty string, when the slot is empty).
    source = (*slot != 0) ? (*slot)->data : "";
    F3WStringFromAnsi(&path, source);                          // sub_4358A0
    VfsEntryLoad(archive, (void **)&nameBlock, collection, &path);
    if (path.cap >= 8)
        LHFree((void *)path.u.ptr);

    //  2. the same path with the ".dat" suffix, over the settings base.
    MakeSettingsFilePath(&settings, slot, ".dat");             // sub_1A02230
    source = (settings != 0) ? settings->data : "";
    F3WStringFromAnsi(&path, source);
    VfsEntryLoad(archive, (void **)&keyBlock, collection, &path);
    if (path.cap >= 8)
        LHFree((void *)path.u.ptr);
    path.cap = 7;                                              // the SSO reset
    path.len = 0;
    path.u.buf[0] = 0;
    ReleaseSharedSlot(&settings);

    //  the keyed bank lookup: name block + key block, flag = (a4 == 0).
    LookupBnkKeyed(out, (void *)collection, (void *)&nameBlock, &keyBlock,
                   (a4 == 0) ? 1 : 0);                         // sub_1806110

    if (keyBlock.cap >= 8)
        LHFree((void *)keyBlock.u.ptr);
    keyBlock.cap = 7;
    keyBlock.len = 0;
    keyBlock.u.buf[0] = 0;
    if (nameBlock.cap >= 8)
        LHFree((void *)nameBlock.u.ptr);

    return out;
}


// FileSubsysWideLabelAssign  (sub_1_436CB0, 0x436CC0 - 0x436D4E) -- the 28-byte
// wide-label assign: cap = 7, len = 0, the SSO head word cleared, then
// mbstowcs_s the ANSI source into a 0x801-wchar stack buffer and run
// F3WStringAssign + F3WStringNormalize over it.  The original is a thiscall +
// retn 4; a plain two-arg free function here per the project convention.
// [NOT byte-identical] placement-dependent (the relative E8 calls to the CRT
// _mbstowcs_s / _wcslen slots and to F3WStringAssign / F3WStringNormalize).
// Made non-static for RegisterAssetLanguages (sub_718250) in engine/
// gamemain.cpp; declared in gamemain_internal.h.
extern void FileSubsysWideLabelAssign(F3WString28 *obj, const char *src)
{
    wchar_t buf[0x801];

    obj->cap = 7;
    obj->pad0 = 0;
    *(WORD *)obj->sso = 0;
    mbstowcs_s(0, buf, 0x801, src, 0xFFFFFFFF);
    F3WStringAssign((F3WString *)obj, buf, (unsigned int)wcslen(buf));
    F3WStringNormalize((F3WString *)obj);
}


// FileSubsysVectorAppendAnsi  (sub_1_146C360, 0x146C370 - 0x146C3E2) -- append
// one element pointer to a vector: when the used range already fills the
// capacity it takes the FileSubsysVectorInsertElement 0x146BB30 grow path (the
// validated insert over the vector's own container cell, at the end cursor),
// else it copy-assigns the element in place (AddRef on the source) and bumps
// the end.  thiscall + retn 4.
// [NOT byte-identical] placement-dependent (the relative E8 to the vtable slot-1
// dispatch and to FileSubsysVectorInsertElement).
static void FileSubsysVectorAppendAnsi(int *vec, int *elem)
{
    int begin = vec[3];
    int capacity = (begin != 0) ? ((vec[5] - begin) >> 2) : 0;
    int end = vec[4];
    if (((end - begin) >> 2) >= capacity)
    {
        if (begin > end)
            F3InvalidParam();
        int iter[2];                                // the {container, pos} pair
        FileSubsysVectorInsertElement(iter, vec, vec[0], end, elem);
        return;
    }
    if (end != 0)
    {
        int value = *elem;
        *(int *)end = *elem;
        if (value != 0)
            F3CallVtable((void *)value, 1);
    }
    vec[4] = end + 4;
}


//  EraseSharedSlotChars  (sub_1_1A015B0, 0x1A015C0 - 0x1A01603)  -- erase
//  `count` characters starting at `start` from a shared-slot block, in place:
//  DetachSharedSlot the slot (a private copy), memcpy the tail over the erased
//  range (length - start - count bytes) and truncate the block to
//  length - count.  A no-op when the slot holds no block.  Returns the slot.
//  __thiscall in the original (the slot in ECX, two stack args, retn 8).
//  [NOT byte-identical] placement-dependent (the relative DetachSharedSlot /
//  memcpy / TruncateSharedBlockTo calls; memmove is used for the overlapping
//  tail copy the original issues through memcpy).
static F3SharedBuffer **EraseSharedSlotChars(F3SharedBuffer **slot,
                                             int start, int count)
{
    if (*slot != 0)
    {
        DetachSharedSlot(slot);
        F3SharedBuffer *blk = *slot;
        unsigned int eraseAt = (unsigned int)start;
        unsigned int eraseCount = (unsigned int)count;
        memmove(blk->data + eraseAt, blk->data + eraseAt + eraseCount,
                blk->length - (eraseAt + eraseCount));
        TruncateSharedBlockTo(blk->length - eraseCount, blk);
    }
    return slot;
}


// FileSubsysHeaderBaseSlot  (sub_1_1464100, 0x1464110 - 0x14641A3) -- the
// extension stripper: copy the base slot into a local (RefSharedSlot), scan
// its string backwards for the last '.', and -- when there is one -- erase the
// extension from the dot onwards in place (EraseSharedSlotChars) and ref the
// result into the out slot; with no dot the out slot is set to the empty
// literal (SetSharedSlot over byte_1BCE523).  The local slot is released
// (ReleaseSharedSlot) on either path and the out slot is returned.
// __thiscall in the original (the caller's ECX is saved / restored, both
// parameters are stack args and the epilogue is a plain `retn`).
// [NOT byte-identical] placement-dependent (the relative RefSharedSlot /
// GetSlotString / EraseSharedSlotChars / SetSharedSlot / ReleaseSharedSlot
// calls; the original re-reads GetSlotString on every scan step, which is
// hoisted-equivalent here since the local block never changes).
static F3SharedBuffer **FileSubsysHeaderBaseSlot(F3SharedBuffer **out,
                                                 F3SharedBuffer **base)
{
    F3SharedBuffer *local = 0;
    RefSharedSlot(&local, base);                             // sub_146411A

    int length = (local != 0) ? (int)local->length : 0;
    int dot = -1;
    for (int i = length - 1; i > -1; i--)                    // the backward scan
    {
        if (GetSlotString(&local)[i] == '.')                 // sub_1464136
        {
            dot = i;
            break;
        }
    }

    if (dot >= 0)
    {
        EraseSharedSlotChars(&local, dot, length - dot);     // sub_1464180
        RefSharedSlot(out, &local);                          // sub_1464190
    }
    else
    {
        SetSharedSlot(out, "", -1);                          // sub_146415A
    }

    ReleaseSharedSlot(&local);                               // sub_1464163 / 0x1464199
    return out;
}


// FileSubsysHeaderMount  (sub_1_1465150, 0x1465160 - 0x14652F0) -- the
// collection-mount callback FileSubsysRecordMount installs: read the installed
// sound / VFS object (FileSubsysSoundSlotGet, AddRef'd), open the record's
// (+0x30 slot, +0x34 int) document through that object's vtable slot 10 with an
// empty wide label, then build the "_headers.bnk" path (FileSubsysHeaderBaseSlot
// + MakeSettingsFilePath) and repeat, appending the first document to the
// record's vector B (+0x18) and the second to vector A (+0x00) through
// FileSubsysVectorAppendAnsi.  Each label buffer is heap-freed once its cap
// reaches 8, and the three owned objects are released (vtable slot 2) on the
// way out.  Returns 1.  cdecl, 2 stack args.
// [NOT byte-identical] placement-dependent (the relative E8 chain + the
// __security_cookie / __alloca_probe prologue).
static char FileSubsysHeaderMount(int collection, int record)
{
    int *rec = (int *)record;
    int soundObj = 0;                                   // var_24
    int docA = 0;                                       // var_28
    int docB = 0;                                       // var_2C
    F3SharedBuffer *pathSlot = 0;                       // var_20
    F3WString28 label;                                  // var_1C (28 bytes)
    F3SharedBuffer *baseSlot = 0;                       // the reused a1 slot
    int okFlag = 0;                                     // the reused a2 slot

    FileSubsysSoundSlotGet(&soundObj);                  // sub_145DD10

    FileSubsysDocumentOpen(&docA, collection, (F3SharedBuffer **)(rec + 12),
                           rec[13]);                    // sub_1464D40
    if (docA != 0)
    {
        FileSubsysWideLabelAssign(&label, "");          // sub_436CB0 / byte_1BCE523
        int res = ((int (WINAPI *)(void *, int, F3WString28 *, int, int))
                   F3_VT((void *)soundObj)[10])((void *)soundObj, docA, &label, 0, 1);
        okFlag = 1;
        if (res < 0)
            okFlag = 0;
    }
    if ((okFlag & 1) != 0)
    {
        okFlag &= ~1;
        if (label.cap >= 8)
            LHFree(*(void **)((char *)&label + 4));
    }
    if (okFlag != 0)
        FileSubsysVectorAppendAnsi(rec + 6, &docA);     // sub_146C360 (this = rec+0x18)

    FileSubsysHeaderBaseSlot(&baseSlot, (F3SharedBuffer **)(rec + 12));   // sub_1464100
    MakeSettingsFilePath(&pathSlot, &baseSlot, "_headers.bnk");
    ReleaseSharedSlot(&baseSlot);

    FileSubsysDocumentOpen(&docB, collection, &pathSlot, 0);    // sub_1464D40
    if (docB != 0)
    {
        FileSubsysWideLabelAssign(&label, "");                   // sub_436CB0
        int res = ((int (WINAPI *)(void *, int, F3WString28 *, int, int))
                   F3_VT((void *)soundObj)[10])((void *)soundObj, docB, &label, 0, 1);
        okFlag = 1;
        if (res < 0)
            okFlag = 0;
    }
    if ((okFlag & 2) != 0)
    {
        if (label.cap >= 8)
            LHFree(*(void **)((char *)&label + 4));
    }
    if (okFlag != 0)
        FileSubsysVectorAppendAnsi(rec, &docB);         // sub_146C360 (this = rec)

    if (docB != 0)
        F3CallVtable((void *)docB, 2);
    ReleaseSharedSlot(&pathSlot);
    if (docA != 0)
        F3CallVtable((void *)docA, 2);
    if (soundObj != 0)
        F3CallVtable((void *)soundObj, 2);
    return 1;
}


// FileSubsysMountCsAtExit  (sub_1_1AD1DE0, 0x1AD1DF0 - 0x1AD1DFA) -- the
// atexit handler the once-init registers: DeleteCriticalSection over
// stru_1DDC90C.
static void FileSubsysMountCsAtExit(void)
{
    DeleteCriticalSection(&stru_1DDC90C);
}


// FileSubsysMountOnceInit  -- the CRT static-object guard the mount expands at
// both critical-section use sites: on the first pass set the once flag, run the
// object's "constructor" (DeleteCriticalSection over stru_1DDC90C, the CRT
// thunk sub_1A00A70) and register the atexit deletion.  Idempotent afterwards.
static void FileSubsysMountOnceInit(void)
{
    if ((g_dword_1DDC924 & 1) == 0)
    {
        g_dword_1DDC924 |= 1;
        DeleteCriticalSection(&stru_1DDC90C);           // sub_1A00A70 (thiscall thunk)
        atexit(FileSubsysMountCsAtExit);
    }
}


// FileSubsysRecordMount  (sub_1_1465710, 0x1465720 - 0x14658CF) -- the
// file-subsystem record mount: (int key, shared-slot source, int tag, char
// alsoHeaderMap).
//   1. the once-init of the mount critical section (twice, as the original
//      expands the CRT static guard at both use sites), then the section is
//      taken with CsGuardAcquire;
//   2. FileSubsysRecordMapLowerBound over the 0x1DDC88C record map with the key
//      -- the comparator pair is validated against the map head and the mount
//      only proceeds when the lower_bound landed on the header sentinel (the
//      key is absent); a hit releases the guard and returns 0;
//   3. the 52-byte record is built (FileSubsysRecordInit) with the caller's
//      shared slot copied into +0x30 (CopySharedSlot) and the tag stored at
//      +0x34; the file subsystem (GetFileSubsystem) mounts the collection
//      (FileSubsysMountCollection) with the FileSubsysHeaderMount callback over
//      the record, the produced entry is released through its vtable slot 2,
//      and the callback runs a second time over the VFS descriptor's first word
//      (GetVfsDesc whenever the record's vector B is empty);
//   4. the section is re-taken, FileSubsysRecordFindOrInsert / (when
//      alsoHeaderMap) FileSubsysHeaderFindOrInsert locate the map entries, the
//      record's two vectors, shared slot and tag word are moved into them, the
//      guard is released, FileSubsysRecordDestroy tears the stack record down
//      and the function returns 1.
// [NOT byte-identical] placement-dependent (the E8 chain to CsGuardAcquire /
// CsGuardRelease / GetFileSubsystem / FileSubsysMountCollection / GetVfsDesc /
// the record-map family + the __security_cookie prologue).
static char FileSubsysRecordMount(int key, F3SharedBuffer **srcSlot, int tag, char alsoHeaderMap)
{
    FileSubsysMountOnceInit();

    F3CsGuard guard;
    CsGuardAcquire(&guard, &stru_1DDC90C, 0);

    int mapHead = (int)g_dword_1DDC8A4;                 // the 0x1DDC88C tree's header
    int mapComparator = (int)g_dword_1DDC88C;           // the 0x1DDC88C tree's head word

    int pair[2];
    FileSubsysRecordMapLowerBound((int *)&g_dword_1DDC88C, pair, &key);
    if (pair[0] != 0 && pair[0] != mapComparator)
        F3InvalidParam();
    if (pair[1] != mapHead)
    {
        CsGuardRelease(&guard);                         // the key is already mounted
        return 0;
    }

    CsGuardRelease(&guard);
    {
        void *fs = GetFileSubsystem(0);                 // sub_1801C20 (the arg is dead)
        int rec[14];                                    // the 52-byte stack record (+ the tag)
        FileSubsysRecordInit(rec);
        CopySharedSlot((F3SharedBuffer **)(rec + 12), srcSlot);

        int outEntry = 0;
        FileSubsysMountCollection(fs, (void **)&outEntry,
                                  (unsigned char (__cdecl *)(int, int))FileSubsysHeaderMount,
                                  (int)rec);            // sub_1801620
        if (outEntry != 0)
            F3CallVtable((void *)outEntry, 2);          // the entry's vtable slot 2

        // the record's vector-B empty test: (end - begin) & ~3 == 0 -> GetVfsDesc
        int diff = rec[10] - rec[9];
        int *descBase = ((diff & 0xFFFFFFFC) != 0) ? (int *)diff : (int *)GetVfsDesc();
        FileSubsysHeaderMount(*descBase, (int)rec);

        FileSubsysMountOnceInit();
        F3CsGuard guard2;
        CsGuardAcquire(&guard2, &stru_1DDC90C, 0);

        int *entry = (int *)FileSubsysRecordFindOrInsert((int *)&g_dword_1DDC88C, &key);
        FileSubsysVectorAssign(entry, rec);                    // entry+0x00 <- rec+0x00
        FileSubsysVectorAssign((int *)((char *)entry + 0x18),  // entry+0x18 <- rec+0x18
                               rec + 6);
        CopySharedSlot((F3SharedBuffer **)((char *)entry + 0x30), (F3SharedBuffer **)(rec + 12));
        *(int *)((char *)entry + 0x34) = tag;

        if (alsoHeaderMap != 0)
        {
            int *headerEntry = FileSubsysHeaderFindOrInsert((int *)&g_dword_1DDC8AC, &key);
            CopySharedSlot((F3SharedBuffer **)headerEntry, srcSlot);
            *(int *)((char *)headerEntry + 4) = tag;
        }

        CsGuardRelease(&guard2);
        FileSubsysRecordDestroy(rec);
    }
    return 1;
}


// CLoadAudioBankAtExitInit  (sub_14602D0, 0x14602D0 - 0x14602F5) -- the at-exit
// init (thiscall + retn 4): the at-exit dispatch -- FileSubsysRecordMount
// (sub_1465720) with (a1: the +0x04 key word, a2: this+3 (the shared-slot
// address), a3: this[2], a4: 1), then the SetFrontendEvent tail call when the
// frontend event object at this+0x10 is non-null (ecx = this[4]; the original
// tail-jumps via jmp SetFrontendEvent).  [NOT byte-identical] the original's E8
// calls (FileSubsysRecordMount + the SetFrontendEvent tail jump) and the
// __security_cookie prologue are not reproduced.
static int CLoadAudioBankAtExitInit(void *obj)
{
    int result = FileSubsysRecordMount((int)*(DWORD *)((char *)obj + 0x04),
                                       (F3SharedBuffer **)((char *)obj + 0x0C),
                                       (int)*(DWORD *)((char *)obj + 0x08),
                                       1);
    void *v3 = *(void **)((char *)obj + 0x10);
    if (v3 != 0)
        return SetFrontendEvent(v3);
    return result;
}


// the CLoadAudioBank vftable (0x1B6F7C0): the destructor / size getter / at-exit
// init / rdata marker (same shape as the XAudio2System vftables).
static const void *kCLoadAudioBankVftable[] = {
    (const void *)CLoadAudioBankDtor,      // 0x14634F0
    (const void *)CLoadAudioBankSize,      // 0x14621A0
    (const void *)CLoadAudioBankAtExitInit, // 0x14602D0
    (const void *)0x1C410D4                // rdata entry (original VA; garbage marker)
};


// SpeechBankRecordReloadAudioBank  (sub_18FADD0, 0x18FADD0 - 0x18FAE16) -- the
// reload-path audio-comms dispatch: the critical-section enter (stru_20FC8AC,
// lazy-initialised via MgrCs()), the record's name read (the slot-0 deref with
// the empty-string fallback), the sub_1460BC0 chain (EventObjCtor(this=var_88,
// 1, 0) -> the 0x84-byte event wrapper; VfsAllocCacheAlloc(&unk_1DDC830, 1) ->
// stage a 1-slot allocation; on success: the CLoadAudioBank vftable install +
// InitSharedSlot(this=+0x0C) + +4 = the counter (pre-increment) + +8 = the flag
// int + SetSaveGamePath(this=+0x0C, Source) + +0x10 = nullptr (a4 != 0) +
// VfsAllocCacheFinalize), the event close (EventStringClose / CloseHandle on the event
// handle at +0x80), and the counter++ (the sub_145D550 tail).  Returns the
// pre-increment counter value (the same value the original stores into the
// record's +0x08 word).
//  [NOT byte-identical] placement-dependent (relative calls to the shared-slot
//  family / VfsAllocCacheAlloc / VfsAllocCacheFinalize / EventObjCtor /
//  CloseHandle / the EnterCriticalSection IAT thunk + the __security_cookie
//  prologue).
static int SpeechBankRecordReloadAudioBank(const char **recordStart, int a2, char a3)
{
    EnterCriticalSection(MgrCs());              // EnterCriticalSection(&stru_20FC8AC)

    DWORD *staged = 0;
    const char *source = "";
    if (*recordStart != 0)
        source = *(const char **)*recordStart;  // v3 = **record (or Str1)

    DWORD counter = g_dword_1D6A6E8;              // the a1 int param (captured pre-chain)

    BYTE eventObj[0x84];                          // var_88 -- the 0x84-byte event wrapper
    EventObjCtor(eventObj, 1, 0);                 // sub_1460BC0's step 1
    staged = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDC830, 1);
    if (staged != 0)
    {
        staged[0] = (DWORD)kCLoadAudioBankVftable;               // the vftable install
        InitSharedSlot((F3SharedBuffer **)((char *)staged + 0x0C));  // the null shared slot
        *((DWORD *)staged + 2) = (DWORD)a2;                       // +8  = the flag-byte int (a3 of sub_1460BC0)
        *((DWORD *)staged + 1) = counter;                          // +4  = the counter (pre-increment)
        SetSaveGamePath((F3SharedBuffer **)((char *)staged + 0x0C), source);   // thiscall
        *((DWORD *)staged + 4) = (a3 != 0) ? 0 : (DWORD)eventObj;  // +0x10 = nullptr when a4 (the char) != 0
        VfsAllocCacheFinalize(g_unk_1DDC830);
        if (a3 == 0)
            WaitForEvent(eventObj, 0xFFFFFFFFu, 0);               // the original's a4 == 0 wait
    }
    CloseHandle(*(HANDLE *)((char *)eventObj + 0x80));            // EventStringClose (CloseHandle(*(var_88 + 0x80)))

    int ret = (int)g_dword_1D6A6E8;
    g_dword_1D6A6E8++;                                            // the sub_145D550 counter++

    LeaveCriticalSection(MgrCs());
    return ret;
}


// SpeechBankRecordReload  (0x61A9B0 - 0x61AA1E)  -- the per-record "reload the
// current record" dispatch: the record-name walk over the [1DBD0F8, 1DBD0FC)
// 36-byte record table (0x24-byte steps, the name slot at record+0), the +0x21
// flag byte check (the byte == 0 -> the int 1), the GetHeapManager call (the
// original passes the 144-byte manager as ecx to sub_18FADD0 -- a dead load,
// fnv-discarded here), and the SpeechBankRecordReloadAudioBank re-write of the
// record's +0x08 word.  [NOT byte-identical] placement-dependent (the E8 calls
// to __stricmp / GetHeapManager / SpeechBankRecordReloadAudioBank + the
// __security_cookie prologue).
static void SpeechBankRecordReload(const char **nameSlotAddr)
{
    DWORD *v1 = (DWORD *)g_dword_1DBD0F8;   // the record-array start

    if (g_dword_1DBD0F8 != g_dword_1DBD0FC)   // the table is empty -> return immediately
    {
        for (;;)
        {
            const char *v2 = "";
            if (*nameSlotAddr != 0)
                v2 = *(const char **)*nameSlotAddr;
            const char *v3 = "";
            if (*v1 != 0)
                v3 = *(const char **)*v1;
            if (stricmp(v3, v2) == 0)
                break;
            v1 += 9;                                    // += 0x24 (36 bytes)
            if (v1 == (DWORD *)g_dword_1DBD0FC)
                return;                                  // not found
        }

        // === the +0x21 flag byte check + the reload dispatch
        int v4 = (*(BYTE *)((char *)v1 + 0x21) == 0) ? 1 : 0;
        void *hm = GetHeapManager();                     // the 144-byte manager (getter)
        (void)hm;
        *(DWORD *)((char *)v1 + 8) = SpeechBankRecordReloadAudioBank((const char **)v1, v4, 1);
    }
}


//  SpeechBankTablePass  (0x61C080 - 0x61C119)  -- the speech-bank table pass:
//  the SpeechBankFlagRead flag read, the file-subsystem FileSubsysMountCollection
//  (0x1801620) mount with the SpeechBankMount (sub_61ACA0) callback over the
//  engine's +0xBC slot, and the [g_dword_1DBD0F8, g_dword_1DBD0FC) 36-byte
//  record loop (the prefix tests SpeechBankPrefixTest with the per-record
//  SpeechBankRecordMount / SpeechBankRecordReload dispatches).  The record
//  globals are 0 in this build, so the loop is dead.  [NOT byte-identical]
//  placement-dependent (the E8 calls to GetFileSubsystem /
//  FileSubsysMountCollection / SpeechBankPrefixTest + the entry
//  vtable slot-2 dispatch + the __security_cookie prologue).
static int SpeechBankTablePass(void *obj)
{
    (void)SpeechBankFlagRead();                       // the flag read (result discarded)
    void *fs = GetFileSubsystem(obj);                 // sub_1801C20
    int entry = 0;
    FileSubsysMountCollection(fs, (void **)&entry,
                              (unsigned char (__cdecl *)(int, int))SpeechBankMount,
                              *(DWORD *)((char *)obj + 0xBC));   // sub_1801620
    int result = entry;
    if (entry != 0)
        result = (int)((int (WINAPI *)(void *))F3_VT((void *)entry)[2])((void *)entry);

    DWORD v5 = g_dword_1DBD0F8;
    if (v5 != g_dword_1DBD0FC)
    {
        DWORD v6 = v5 + 4;
        do
        {
            result = (int)SpeechBankPrefixTest((const char **)(DWORD *)v6, "");
            if ((BYTE)result != 0)
                SpeechBankRecordMount((const char **)(DWORD *)v6);
            if (*(BYTE *)((char *)v6 + 0x1C) == 0)
            {
                result = (int)SpeechBankPrefixTest((const char **)(DWORD *)v5, "");
                if ((BYTE)result != 0)
                    SpeechBankRecordReload((const char **)(DWORD *)v5);
            }
            v5 += 36;
            v6 += 36;
        }
        while (v5 != g_dword_1DBD0FC);
    }
    return result;
}


// 0x1DBE2CC: the settings-directory base shared slot (the sibling of
// g_dword_1DBE2F0); .bss (starts null, populated by the settings init that
// is not built yet).
static F3SharedBuffer *g_unk_1DBE2CC = 0;


// ============================================================
//  MountPermanentBanks  (0x61C320 - 0x61C521)  -- the "Permanent Bank
//  Mounter" thread entry (the _beginthread callback RunFrontEnd starts with
//  the CGameEngine as its argument, on a 0x40000-stack thread).
//
//  void MountPermanentBanks(void *obj)   (obj = the CGameEngine, 356 bytes)
//
//  The original is cdecl (the engine pointer on the stack, hoisted into
//  ESI) with a __security_cookie prologue.  The thread, in order:
//    1. announces its name (SetThreadName "Permanent Bank Mounter") and
//       mounts the fable2_anims.bnk bank (MountAnimsBank);
//    2. under the engine's +0x60 critical section (the CsGuardAcquire /
//       CsGuardRelease guard), builds the
//       "data\\art\\videos\\lionhead_logo.bik" shared slot and mounts it as
//       a video file (MountVideoFile);
//    3. builds the settings-directory "particle_bank.bnk" path
//       (MakeSettingsFilePath over the unk_1DBE2CC settings base) and opens
//       it as a data stream (OpenDataStreamFile);
//    4. creates the GDB loader (CreateGdbLoader) and, when created, loads
//       the five permanent global GDB files (LoadGlobalGdbFiles);
//    5. allocates + constructs the 192-byte bank container
//       (InitBankContainer), wraps it in the 12-byte { refcount, dtor =
//       ReleaseBankObject, obj } block, publishes both words into the
//       engine's +0xA0 slot pair (SlotPairSet), registers the container
//       with the file subsystem (RegisterBankContainer), and drops the
//       local reference (the InterlockedDecrement-to-zero -> dtor -> LHFree
//       release idiom);
//    6. rebuilds the engine's +0xB8 NUI::CGUI object (RebuildGuiObject);
//    7. mounts the two lipsync banks (MountLipsyncBank over
//       "language/lipsync/lipsync.bnk" and
//       "language/lipsync/expressions.bnk", each freed after the mount),
//       registers the speech callback (RegisterSpeechCallback), loads
//       "language/speech/cutscenes.vfsconfig" into the file subsystem
//       (FileSubsysLoadVfsConfig), and runs the speech-bank table pass
//       (SpeechBankTablePass);
//    8. sets the engine's +0x84 "banks mounted" flag under the +0x48
//       critical section.
//  [NOT byte-identical] placement-dependent: the relative E8 calls to every
//  step above, the InterlockedDecrement IAT slot at its original high VA,
//  and the __security_cookie prologue.
// ============================================================
extern void MountPermanentBanks(void *p)
{
    CGameEngine *obj = (CGameEngine *)p;
    char *base = (char *)obj;

    SetThreadName("Permanent Bank Mounter");
    MountAnimsBank(obj);

    F3CsGuard guard2;
    CsGuardAcquire(&guard2, &obj->cs2, 0);
    {
        F3SharedBuffer *slot = 0;
        F3SharedBuffer **fileId = SetSharedSlot(&slot, "data\\art\\videos\\lionhead_logo.bik", -1);
        MountVideoFile(obj, fileId);
        ReleaseSharedSlot(&slot);
    }
    CsGuardRelease(&guard2);

    {
        F3SharedBuffer *slot = 0;
        F3SharedBuffer **dst = MakeSettingsFilePath(&slot, &g_unk_1DBE2CC, "particle_bank.bnk");
        OpenDataStreamFile(dst);
        ReleaseSharedSlot(&slot);
    }

    void *loader = CreateGdbLoader();
    if (loader != 0)
        LoadGlobalGdbFiles(loader);

    void *container = 0;
    void *buf = LHAlloc(0xF0);
    if (buf != 0)
        container = InitBankContainer(buf, 0x32, 0x4000);
    void *pair[2] = { container, 0 };
    if (container != 0)
    {
        void *w = LHAlloc(12);
        if (w != 0)
        {
            *(DWORD *)w = 1;
            *(void **)((char *)w + 4) = (void *)ReleaseBankObject;
            *(void **)((char *)w + 8) = container;
            pair[1] = w;
        }
    }
    SlotPairSet(base + 0xA0, pair);
    RegisterBankContainer((int)container);
    if (pair[1] != 0)
    {
        if (InterlockedDecrement((volatile LONG *)pair[1]) == 0)
        {
            (*(void (*)(void *))(*(void **)((char *)pair[1] + 4)))(
                *(void **)((char *)pair[1] + 8));
            LHFree(pair[1]);
        }
    }

    RebuildGuiObject(obj);

    F3WString ws;
    F3WStringFromAnsi(&ws, "language/lipsync/lipsync.bnk");
    MountLipsyncBank(obj, &ws, 0);
    F3WStringFree(&ws);
    F3WStringFromAnsi(&ws, "language/lipsync/expressions.bnk");
    MountLipsyncBank(obj, &ws, 0);
    F3WStringFree(&ws);

    RegisterSpeechCallback();

    F3WStringFromAnsi(&ws, "language/speech/cutscenes.vfsconfig");
    FileSubsysLoadVfsConfig(GetFileSubsystem(0), &ws);
    F3WStringFree(&ws);

    SpeechBankTablePass(obj);

    F3CsGuard guard1;
    CsGuardAcquire(&guard1, &obj->cs1, 0);
    obj->member0x84 = 1;
    CsGuardRelease(&guard1);
}

// sub_6A66C0 is the canonical GetNetManager (netinit.cpp / netinit.h);
// sub_6A6960 is the canonical CNetManagerGetUserManager (netinit.cpp);
// sub_6A69A0 is the canonical CNetManagerGetVoiceManager (netinit.cpp).
// sub_772190 is now CNetUserManagerRefreshSignin (netinit.cpp).
extern void *g_dword_2075ED8 = 0;   // 0x2075ED8: the 144-byte manager object

static CRITICAL_SECTION g_cs_20FC8AC;   // 0x20FC8AC: the manager critical section (zeroed)

//  Lazy-init the manager critical section.  The original relies on stru_20FC8AC
//  being initialised at startup; here we InitialiseCriticalSection on first use.
extern CRITICAL_SECTION *MgrCs(void)
{
    static int inited = 0;
    if (!inited) { InitializeCriticalSection(&g_cs_20FC8AC); inited = 1; }
    return &g_cs_20FC8AC;
}

extern F3SharedBuffer **GetArchiveSlot(F3SharedBuffer **out);   // sub_180AC90 (defined below)


// The manager / VFS / player objects in this build never carry a real
// vtable (their +0x00 slot is 0), so these dispatchers only execute against
// a live object. They model the original's `mov ecx,[obj]; mov edx,[ecx+4*slot];
// push obj; call edx` -- a call to vtable[slot] with the object as the single
// STACK argument, i.e. a __stdcall free function, which is how every vtable
// slot in this build is declared (Win32FileSystemOpen / Win32FileSystemAddRef /
// Win32FileSystemRelease and the rest are all plain stdcall).
//
// The cast used to be __thiscall, which passes the object in ECX and leaves
// nothing on the stack: the stdcall callee then read its argument from the
// caller's stack slot above the return address and -- worse -- cleaned 4 bytes
// the caller never pushed, so every dispatch left ESP 4 bytes high and the
// enclosing function's ESP-relative locals (and its return address) shifted by
// one slot. That was harmless wherever the callee only touched its argument
// and the caller reloaded its frame, but it corrupted the heap through
// FileSubsysReleaseRange (sub_18030E0) and mis-returned from
// FileSubsysLoadVfsConfig (sub_1801580) once the file subsystem's dir-handle
// vector actually held an element.
extern inline void F3CallVtable(void *obj, int slot)
{
    void **vt = (void **)(*(void **)obj);
    ((void(__stdcall *)(void *))(void *)vt[slot])(obj);
}

extern inline int F3CallVtableRet(void *obj, int slot)
{
    void **vt = (void **)(*(void **)obj);
    return ((int(__stdcall *)(void *))(void *)vt[slot])(obj);
}
