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
// sub_18938C0) whose sub_1893DA0 member is still a remaining stub.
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
// here -- its deep dispatch chain (BuildWideLoadBlock -- implemented, with its
// deep stream-object chain sub_1893DA0 [remaining stub] / StreamBufferRead /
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


//  sub_626AA0  (0x626AA0 - 0x626C35)  [remaining stub] -- the bank-cache node
//  build: the tree insert over the +0xC8 sub-object (sub_626510 / sub_626910 /
//  sub_61E430 / sub_61E160 / sub_61E610 -- all unimplemented).  Keeps the out-block
//  at the tree-walk result so the caller's final validity checks stay in-bounds.  [remaining stub]
static DWORD *sub_626AA0(void *obj, DWORD *out_block, DWORD *a2, DWORD *a3, DWORD *a4)
{
    (void)a2; (void)a4;
    out_block[0] = (DWORD)obj;
    out_block[1] = (DWORD)a3;
    return out_block;
}


//  UpdateBankCacheEntry  (0x626D20 - 0x626EB2)  -- the bank-cache update (the
//  +0xC8 sub-object tree insert: the 4-byte owner wrapper, the BankCacheNodeInit node
//  init, the sub_626AA0 node build, the BankCacheRangeRelease + LHFree release
//  idioms).  The write-side sibling of FindBankCacheEntry (0x622E70): walks the
//  wide-string hash over the hash-keyed red-black tree (the dword at +0x0C of each
//  node; the sentinel -- flagged by byte at +0x29 -- terminates the walk
//  immediately when the tree is empty) and, when the walk lands on the block or
//  the hash does not fit the current use, rebuilds the cache node: the 4-byte
//  owner wrapper (LHAlloc(4), *wrapper = &v16, v16[0] = wrapper, self-referenced,
//  freed at the end), the BankCacheNodeInit node init, the sub_626AA0 node build, the
//  re-zero + LHFree idioms, and the final validity checks.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls to LHAlloc / LHFree /
//  BankCacheRangeRelease / BankCacheNodeInit / sub_626AA0 + the __security_cookie
//  prologue).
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

        // === the this block (the block BankCacheNodeInit fills; this = &thisBlock) ===
        DWORD thisBlock[6] = { 0, 0, 0, 0, 0, 0 };

        // === the out-param slot (passed to sub_626AA0 as a4) ===
        DWORD outParam = 0;                      // the out-param (the disasm's [esp+0x2C] slot)

        BankCacheNodeInit(thisBlock, v16);              // the node init

        DWORD outBlock[2] = { 0, 0 };            // the out-block (a1) -- overwritten by sub_626AA0
        sub_626AA0(sub, outBlock, v7, node, &outParam);  // the node build [remaining stub]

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
        throw 1;   // the original throws std::length_error("vector<T> too long")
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


//  RecordTableOp  (sub_5B6670, 0x5B6670 - 0x5B66E4)  -- the record-table helper:
//  reads the 60-byte record block's +0x08 slot (the edi argument) and the
//  2-DWORD stack out-slot (+0x00 = the third argument, +0x04 = the bank
//  handle), then mutates the block (+0x14/+0x18/+0x1C region slots) and writes
//  the out-slot with the block's +0x08 wrapper block and the +0x14 slot (via
//  the sub_5B7150 chain).  Deep dependency chain (sub_5B7150 / sub_5B8150 /
//  sub_5B99E0) -- out of scope.  Stub.  [remaining stub]
static void *RecordTableOp(DWORD *block2, DWORD *outSlot)
{
    (void)block2; (void)outSlot;
    return 0;
}


//  RecordCollectionOp  (0x18A5410 - 0x18A5484)  -- the record-collection op:
//  the region-bound sanity check on the record block (this[12] - this[11] must
//  be a multiple of 28, else return 0 -- the magic-multiply division 0x92492493
//  is the signed /28 idiom), the a2 == 0 trap (int 3 / debugbreak, return 0), the
//  vtable-slot-1 (AddRef) dispatch on the bank handle a2 (stdcall: (bank)), the
//  2-DWORD stack out-slot (+0x00 = the bank handle a2, stored before the
//  slot-1 dispatch; +0x04 = the third argument a3, stored after), the
//  record-table helper (RecordTableOp, sub_5B6670 -- edi = the block's +0x08
//  slot, a deep dependency chain through sub_5B7150 / sub_5B8150 / sub_5B99E0, so
//  it stays a remaining stub that leaves the out-slot untouched -- in this build
//  the out-slot always holds the original bank handle), the vtable-slot-2
//  (Release) dispatch on the surviving record handle, and returns 1.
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
    RecordTableOp(obj + 2, v5);   // sub_5B6670 [remaining stub]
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
//  implemented in engine/gamemain_filesys.cpp; only the 1,655 B CBankFileSystem
//  clone ctor (sub_1804D40) stays a [STUB].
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
//  BankFileSystemOpen is implemented -- only its CBankFileSystem clone ctor
//  sub_1804D40 stays a stub; the record-array growth chain is implemented).
//  [NOT byte-identical] placement-dependent (the E8 calls to F3WStringFromAnsi /
//  GetVfsArchiveCollection / VfsEntryLoad / LookupBnk / RecordAllocBlock /
//  RecordCollectionOp / GetArchiveSlot / RecordArrayWalk + the vtable dispatches
//  + the __security_cookie prologue of the callee).
static char SpeechCallback(void *this_, int a2, int a3)
{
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
static int RegisterSpeechCallback(void)
{
    void *fs = GetFileSubsystem(0);           // sub_1801C20
    FileSubsysInvokeCallback(fs, (int)GetDword1DC27D4(),
                            (char (__thiscall *)(void *, int, int))SpeechCallback,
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
// (byte_1BCE523, len 0).
static char SpeechBankPrefixTest(const char **nameSlotAddr, const char *a2)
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


//  sub_616660  (0x616660 - 0x616699)  -- the speech-bank mount error report:
//  builds the "Lua DLC startup script has an error in it" slot, dispatches the
//  Lua-module error report (Sub6281C0 -- the deep Lua VM chain:
//  KoreFormatValue / KoreValueEq / KoreHashTableInsert / sub_18AFB90 /
//  sub_604CF0) and releases the slot.  The report itself (Sub6281C0) is a
//  documented [remaining stub] -- the deep VM-internal chain it dispatches is
//  out of scope for this build (it returns 0 and no report is emitted).
//  Returns ReleaseSharedSlot's result.  [NOT byte-identical]
//  placement-dependent (the E8 calls to SetSharedSlot / Sub6281C0 /
//  ReleaseSharedSlot + the __security_cookie prologue).
static long SpeechBankMountReportError(size_t Size, int a2, int a3, F3SharedBuffer **a4)
{
    F3SharedBuffer *msg = 0;   // var_4
    SetSharedSlot(&msg, "Lua DLC startup script has an error in it", -1);
    Sub6281C0(Size, a2, a3, a4, &msg);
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

        // the mount dispatch: the entry's vtable slot 4 (thiscall)
        typedef void (__thiscall *EntryMountFn)(int self, int **outSlot, F3WString *wide, int flag);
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


// SpeechBankWideResize  (sub_436730, 0x436730 - 0x4367F6) -- the wide-string grow:
// allocate a fresh buffer for `newLen` wide chars (the original's 1.5x grow),
// copy the existing content over, release the outgoing heap buffer, and write the
// terminator.  The original is __thiscall.
static void SpeechBankWideResize(F3WString *s, unsigned int newLen)
{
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
extern F3WString *SpeechBankWideAssign(F3WString *dst, const F3WString *src,
                                       unsigned int offset, unsigned int count)
{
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


//  CDocumentTablesDtor  (sub_1_149ABA0, 0x149ABB0 - 0x149AF03) -- the 180-byte
//  audio-tables block destructor: the ~24 Flexible-container teardown pairs
//  (the sub_14A0950 .. sub_14A6320 family: each container's destroy walk plus
//  its _CAutoDeleteDestroyer / _CManipulateDestroyer release), the nine
//  embedded-buffer frees (the +0x00 / +0x10..+0x29 pointer triplets), the
//  sub_149AA70 (this + 0x2C) effect-tables teardown and the sub_149AA00
//  (this + 0x18) source-tables teardown.  [STUB] -- out of scope here: the
//  block this build creates is only ever zero-initialised
//  (CSourceComponentTablesInit) plus the +0x58 owner word, so every container
//  and embedded buffer is empty and the whole teardown is a no-op.
static void CDocumentTablesDtor(void *obj)
{
    (void)obj;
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


//  LoadAudioObjectFromDocument  (sub_1_145F0F0, 0x145F100 - 0x145F290) -- the
//  AudioObject loader over a document's source file: the sub_1471C20 file-type
//  probe (the "<?xml" header sniff vs the binary "############" magic vs the
//  nested-entry recursion), the 72-byte LHVFS::CBasicStream over the source
//  (NewBasicStream, the 0x10000 width), then the NSupport::Serialisation
//  CReadXMLLogic / CReadBinaryLogic parse of the "AudioObject" element into
//  the document.  [STUB] -- out of scope here: the whole serialisation-logic
//  family (sub_1471C20 / sub_14713C0 / sub_1471580 / sub_1471A90 /
//  sub_1471B30 / sub_18A9360 / sub_14721A0 / sub_1463CC0) is unimplemented, so
//  no AudioObject is ever parsed in this build and the loader reports failure.
static char LoadAudioObjectFromDocument(void *doc, void *file, void *a3)
{
    (void)doc; (void)file; (void)a3;
    return 0;   // the serialisation-logic chain below never parses anything
}


//  AudioNameDictSlot  (sub_1_496020, 0x496030 - 0x49612E) -- the name-dictionary
//  slot getter (thiscall: the dict object at 0x1DDC7F8 in ECX, the counter word
//  address on the stack, retn 4): the std::map-style find-or-insert over the
//  CCharString keys (the sub_1_496B80 iterator init + the sub_1_4969E0 node
//  insert, with the RefSharedSlot key refcount dance under the Addend
//  critical section) returning the found element's slot (the node + 16).
//  [STUB] -- out of scope here: only reachable on the LoadAudioObjectFromDocument
//  success path, which the stubbed loader never takes in this build.
static F3SharedBuffer **AudioNameDictSlot(DWORD *counterWord)
{
    (void)counterWord;
    return 0;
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
//  ANSI slot (AnsiFromWideSlot) -> the name-dictionary element slot
//  (AudioNameDictSlot over 0x1DDC7F8 / &g_dword_1D6A6E4) -> CopySharedSlot of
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

        F3SharedBuffer **elem = AudioNameDictSlot(&g_dword_1D6A6E4);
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
static DWORD SpeechBankRecordMountReloadDispatch(DWORD *obj, DWORD *a2)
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


// sub_1465720  (0x1465720 - 0x14658CF) -- the deep file-subsystem mount chain
// (char a1, int *a2, int a3, char a4) -- [STUB]: out of scope here (the 431-byte
// chain: sub_1469410 / GetFileSubsystem / sub_146C2D0 / FileSubsysMountCollection /
// sub_146D270 / sub_146B810 / sub_146C410 / sub_146AE00 / ...).  The at-exit
// init below forwards its four arguments and returns the chain's char result.
static char FileSubsystemMountAtExitInit(char a1, int *a2, int a3, char a4)
{
    (void)a1; (void)a2; (void)a3; (void)a4;
    return 0;
}


// CLoadAudioBankAtExitInit  (sub_14602D0, 0x14602D0 - 0x14602F5) -- the at-exit
// init (thiscall + retn 4): the at-exit dispatch -- sub_1465720(a1: (char)this[1],
// a2: this+3 (the shared-slot address), a3: this[2], a4: 1) (the deep file-
// subsystem mount chain -- [STUB], out of scope), then the SetFrontendEvent tail
// call when the frontend event object at this+0x10 is non-null (ecx = this[4]; the
// original tail-jumps via jmp SetFrontendEvent).  [NOT byte-identical] the
// original's E8 calls (sub_1465720 + the SetFrontendEvent tail jump) and the
// __security_cookie prologue are not reproduced.
static int CLoadAudioBankAtExitInit(void *obj)
{
    int result = FileSubsystemMountAtExitInit((char)*(DWORD *)((char *)obj + 0x04),
                                              (int *)((char *)obj + 0x0C),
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
