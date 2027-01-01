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


// 0x1E2D7AC: the global LHVFS::CWin32FileSystem wrapper object (created
// lazily on first use, released at exit).
static DWORD g_FileSystemObject = 0;

// 0x1E2D7BC: the shape-spawn directory prefix slot (one word; the image
// initial -1 is overwritten to null by the startup init sub_1AA6490, which
// runs InitSharedSlot on it, and the atexit sub_1AD38C0 releases it).
static F3SharedBuffer *g_ShapeSpawnPrefixSlot = 0;

// 0x1BD44D7: the default prefix string the open-setup compares against
// (the image holds the wide "UseShapeSpawnDir"; read as an ANSI string it
// is empty, so an empty slot makes the prefix check a no-op).
extern const char g_ShapeSpawnDefaultStr[1] = { 0 };

// 0x1E2D7A8: the legacy-file (CLegacyFile, CLegacyFileOpen) wrapper's init flag
// (bit 0 = first use).  Distinct from 0x1E2D7B0 (the CLegacyMemoryFileOpen
// path's flag); a different handler (ReleaseLegacyFileSystem).
static BYTE  g_LegacyFileSystemFlags = 0;

// 0x1E2D7A4: the legacy-file (CLegacyFile, CLegacyFileOpen) wrapper object (created
// lazily on first use, released at exit).  Distinct from 0x1E2D7AC.
static DWORD g_LegacyFileSystemObject = 0;

// 0x1E2D7C4: the global data-path prefix slot (a pointer to the 8-byte
// {str, len} record the open-setup strncmp-compares against; null = no
// prefix).  The startup writer (sub_17FD600, ResolveDataPathSlot) is not
// yet implemented, so this stays null and the prefix check is a no-op.
static DWORD g_LegacyDataPathRecord = 0;


// sub_1A01BE0 (0x1A01BE0 - 0x1A01C38) -- copy `src`'s block into `out`
// (RefSharedSlot: out is nulled, g_Addend bumped, the block shared with a
// refcount bump), DetachSharedSlot it (a private copy), lowercase the
// payload in place, and return `out`.  `src` is left holding its original
// block untouched.  [NOT byte-identical] placement-dependent (the
// RefSharedSlot / DetachSharedSlot / tolower calls).
extern F3SharedBuffer **DetachToLowerSharedSlot(F3SharedBuffer **src,
                                                F3SharedBuffer **out)
{
    RefSharedSlot(out, src);
    DetachSharedSlot(out);
    F3SharedBuffer *b = *out;
    if (b != 0)
    {
        unsigned int i = 0;
        for (i = 0; i < b->length; i++)
            b->data[i] = (char)tolower((int)(unsigned char)b->data[i]);
    }
    return out;
}


// sub_1A01C40 (0x1A01C40 - 0x1A01CBE) -- substring: build a fresh counted
// buffer over [start, end) of the string in the block held at *blockLoc
// (defaulting to the empty default string for an empty location) and swap
// it into the out slot (releasing the slot's old block first).  [NOT
// byte-identical] placement-dependent (the SharedBufferCreate /
// SharedBufferFree calls) plus the Interlocked IAT slots.
extern F3SharedBuffer **SubstringSharedSlot(F3SharedBuffer **blockLoc,
                                            F3SharedBuffer **out,
                                            int start, int end)
{
    *out = 0;
    InterlockedIncrement(&g_Addend);
    const char *str = (*blockLoc != 0) ? (*blockLoc)->data : g_ShapeSpawnDefaultStr;
    const char *seg = str + start;
    F3SharedBuffer *created = 0;
    if (seg != 0 && *seg != 0)
        created = SharedBufferCreate(seg, end - start);
    if (*out != 0)
    {
        if (InterlockedDecrement(&(*out)->refcount) <= 0 && *out != 0)
            SharedBufferFree(*out);
        *out = 0;
    }
    if (created != 0)
        *out = created;
    return out;
}


// sub_19FF9E0 (0x19FF9E0 - 0x19FFA14) -- the WIDE shared-slot copy-assign
// (CopySharedSlotWide's sibling minus the up-front null + counter bump):
// when src is a different non-empty slot, drop dst's block (the wide
// release sub_19FF9B0 -- refcount down, free via SharedBufferFree on zero)
// and share src's (copy the block, refcount up).  [NOT byte-identical]
// placement-dependent plus the Interlocked IAT slots.
extern F3SharedBuffer **AssignSharedSlotWide(F3SharedBuffer **dst,
                                             F3SharedBuffer **src)
{
    if (src != dst && *src != *dst)
    {
        if (*dst != 0)
        {
            if (InterlockedDecrement(&(*dst)->refcount) <= 0 && *dst != 0)
                SharedBufferFree(*dst);
            *dst = 0;
        }
        if (*src != 0)
        {
            *dst = *src;
            InterlockedIncrement(&(*dst)->refcount);
        }
    }
    return dst;
}


// sub_42D0D0 / sub_6C9520 (0x42D0D0 - 0x42D0FF, 0x6C9520 - 0x6C954F) --
// the byte-identical refcounted pointer swap: ref the source object
// (vtable slot 1), release the old destination object (vtable slot 2),
// store the source, return dst.  One static stands in for both.  [NOT
// byte-identical] placement-dependent.
static void *SharedRefAssign(void **dst, void **src)
{
    void *s = *src;
    if (s != 0)
        ((void (WINAPI *)(void *))F3_VT(s)[1])(s);
    void *d = *dst;
    if (d != 0)
        ((void (WINAPI *)(void *))F3_VT(d)[2])(d);
    *dst = s;
    return dst;
}


// ============================================================
//  The LHVFS request machinery that the CMemoryFile builder
//  (sub_18A9440) and the CWin32File vt[4] read (sub_18A39D0) below need.
//  It lives ahead of the CMemoryFile section because both dispatch
//  through it.
// ============================================================

// The VFS verbose-logging pair (the "OPEN: ..." / "CLOSE: ..." / "ALLOC: ..."
// printer): the flag byte (dword_20B5FA8 & 1) gates the printf-style function
// at dword_20B5FB0 (MSVC printf -- "%S" prints a wide string).
static unsigned char g_VerboseLogFlag = 0;   // 0x20B5FA8

static void (WINAPI *g_VerboseLogFn)(const char *, ...) = 0;  // 0x20B5FB0

// sub_18A4670 (0x18A4670 - 0x18A4732) -- the request-manager singleton
// accessor (implemented in engine/gamemain_vfs.cpp): stores the +0x14
// IRequestOperationManager COM base of the 304-byte LHVFS::CBasicRequestManager
// at dword_20B5FB4 into the caller's out slot, already AddRef'd.  Re-declared
// here for the CMemoryFile builder; the full description sits at the
// CreateFileSystemWrapper section further down this file.
extern void **GetRequestManagerSlot(void **out);


// The original image VAs of the vtables the request ctors store.  The rebuilt
// image does not place .rdata there, so these are only ever stored (never
// dispatched through) -- the dispatched vtables are the local arrays below.
static const DWORD kIRequestOperationVftable       = 0x01BC8550;  // ??_7IRequestOperation@LHVFS@@6B@
static const DWORD kAddRelQueryRequestVftable      = 0x01BC84DC;  // CAddRelQueryImp<IRequest,IRequestOperation,CNULLCompose,CNULLCompose>
static const DWORD kAddRelQueryRequestVftable0     = 0x01BC84AC;  // the IRequestOperation base view of the same
static const DWORD kCCompositeRequestVftable       = 0x01BF7FA4;  // ??_7CCompositeRequest@LHVFS@@6B@
static const DWORD kCCompositeRequestVftable0      = 0x01BF7FE0;  // ??_7CCompositeRequest@LHVFS@@6B@_0
static const DWORD kCWin32CompletedRequestVftable  = 0x01BF7EB0;  // ??_7CWin32CompletedRequest@LHVFS@@6B@
static const DWORD kCWin32CompletedRequestVftable0 = 0x01BF7EEC;  // ??_7CWin32CompletedRequest@LHVFS@@6B@_0
static const DWORD kCWin32ScatterRequestVftable    = 0x01BF8DF4;  // ??_7CWin32ScatterRequest@LHVFS@@6B@
static const DWORD kCWin32ScatterRequestVftable0   = 0x01BF8E34;  // ??_7CWin32ScatterRequest@LHVFS@@6B@_0
static const DWORD kCBasicScatterRequestVftable    = 0x01BF8084;  // ??_7CBasicScatterRequest@LHVFS@@6B@
static const DWORD kCBasicScatterRequestVftable0   = 0x01BF80C0;  // ??_7CBasicScatterRequest@LHVFS@@6B@_0


// The shared LHVFS request AddRef / Release (sub_5BE5F0 / sub_5BE630): the
// refcount is at +0x08 of every request object (NOT +0x04 like the IFile
// family), and Release runs the object's deleting dtor through vt[13]
// (obj->vt[13](obj, 1)) when the count drops to zero.  stdcall, one stack
// arg.  [NOT byte-identical] placement-dependent.
static LONG WINAPI RequestAddRef(void *obj)
{
    return InterlockedIncrement((volatile LONG *)((char *)obj + 8));
}


static LONG WINAPI RequestRelease(void *obj)
{
    LONG left = InterlockedDecrement((volatile LONG *)((char *)obj + 8));
    if (left == 0 && obj != 0)
        ((void (__thiscall *)(void *, int))F3_VT(obj)[13])(obj, 1);
    return left;
}


// sub_5C1670 / sub_5C16A0 (0x5C1670 - 0x5C1695 and 0x5C16A0 - 0x5C16C5 -- the
// same body twice) -- publish a request's IRequestOperation view into the
// caller's out slot: `*out = (req != 0) ? req + 4 : 0` (the object's second
// vtable word, the IRequestOperation base of the very same object), plus an
// AddRef on the request.  The original reads the request through EAX and the
// out slot through EDX; one static stands in for both.  It dereferences the
// request unconditionally (so a null request faults in the original too);
// guarded here.  [NOT byte-identical] placement-dependent.
static void RequestPublishOperation(void **reqSlot, void **out)
{
    void *req = *reqSlot;
    *out = (req != 0) ? (void *)((char *)req + 4) : 0;
    if (req != 0)
        ((void (WINAPI *)(void *))F3_VT(req)[1])(req);   // AddRef
}


// ---- the 8-byte-element request vector.  Its three words live at +0x18 /
//  +0x1C / +0x20 of the owning object (begin / end / capacity end) and the
//  +0x0C word is a 4-byte LHAlloc'd cell pointing back at +0x0C (the allocator
//  side of the growth path).  The original is a std::vector family --
//  sub_5C26F0 = LHAlloc(8 * n), sub_5C2C50 = copy-construct a range with an
//  AddRef on both words, sub_5C2850 = destroy a range with a Release, sub_5C1C00
//  = reserve, sub_5C1D30 / sub_5C1EF0 / sub_5C2270 = push_back and its growth,
//  sub_5C1BB0 = the teardown -- which is out of scope here, so it is modelled
//  inline over the {begin, end, capEnd} triple.  [NOT byte-identical]
//  placement-dependent, and the growth branch models sub_5C2270's
//  "new capacity = cap + cap / 2, never less than count + 1" rule rather than
//  transcribing the sub_5C1D30 -> sub_5C1EF0 -> sub_5C2270 chain.

// copy-construct [src, srcEnd) into dst: shallow-copy both words of every
// element and AddRef each (sub_5C2C50).
static void VectorCopyElements(void **dst, void *const *src, void *const *srcEnd)
{
    while (src != srcEnd)
    {
        void *a = src[0];
        void *b = src[1];
        dst[0] = a;
        if (a != 0)
            ((void (WINAPI *)(void *))F3_VT(a)[1])(a);
        dst[1] = b;
        if (b != 0)
            ((void (WINAPI *)(void *))F3_VT(b)[1])(b);
        src += 2;
        dst += 2;
    }
}


// destroy [begin, end): Release the second word of every element, then the
// first (sub_5C2850 -- the original releases +4 before +0).
static void VectorDestroyElements(void *begin, void *end)
{
    void **p = (void **)begin;
    while (p != (void **)end)
    {
        void *b = p[1];
        void *a = p[0];
        if (b != 0)
            ((void (WINAPI *)(void *))F3_VT(b)[2])(b);
        if (a != 0)
            ((void (WINAPI *)(void *))F3_VT(a)[2])(a);
        p += 2;
    }
}


// sub_5C1C00 (0x5C1C00 - 0x5C1CA7) -- reserve at least 5 element slots in the
// vector at `vec` (thiscall: the vector base in ESI).  When the buffer already
// holds 5 slots it is left alone; otherwise LHAlloc(40) (sub_5C26F0(5)),
// copy-construct the live elements into it, destroy them in the old buffer,
// free the old buffer through the heap table (dword_2075B24 + 16) and re-point
// begin / end / capacity end.  CCompositeRequestCtor always calls it on a
// freshly zeroed vector, so the count is 0 in practice.
static void VectorReserveFiveSlots(void **vec)
{
    void *begin  = vec[0];
    void *end    = vec[1];
    void *capEnd = vec[2];
    if (begin != 0 && (((char *)capEnd - (char *)begin) / 8) >= 5)
        return;
    unsigned int count = (unsigned int)(((char *)end - (char *)begin) / 8);
    void *base = LHAlloc(8 * 5);
    VectorCopyElements((void **)base, (void *const *)begin, (void *const *)end);
    if (begin != 0)
    {
        VectorDestroyElements(begin, end);
        LHFree(begin);
    }
    vec[0] = base;
    vec[1] = (char *)base + 8 * count;
    vec[2] = (char *)base + 40;
}


// sub_5C1D30 (0x5C1D30 - 0x5C1DA9) -- push_back one 8-byte element (thiscall:
// the vector base in EDI, the value's address on the stack, `retn 4`).  With
// room left it construct-copies the pair in place at `end` and advances it
// (sub_5C2880 with a count of 1); when the buffer is full it goes through the
// growth path (sub_5C1EF0 -> sub_5C2270).
static void VectorPushBackElement(void **vec, void *const *value)
{
    void *begin  = vec[0];
    void *end    = vec[1];
    void *capEnd = vec[2];
    unsigned int count = (unsigned int)(((char *)end - (char *)begin) / 8);
    unsigned int cap   = (unsigned int)(((char *)capEnd - (char *)begin) / 8);
    if (count < cap)
    {
        VectorCopyElements((void **)end, value, value + 2);
        vec[1] = (char *)end + 8;
        return;
    }
    unsigned int newCap = cap + (cap >> 1);
    if (newCap < count + 1)
        newCap = count + 1;
    void *base = LHAlloc(8 * newCap);                 // sub_5C26F0(newCap)
    VectorCopyElements((void **)base, (void *const *)begin, (void *const *)end);
    VectorCopyElements((void **)((char *)base + 8 * count), value, value + 2);
    if (begin != 0)
    {
        VectorDestroyElements(begin, end);
        LHFree(begin);
    }
    vec[0] = base;
    vec[1] = (char *)base + 8 * (count + 1);
    vec[2] = (char *)base + 8 * newCap;
}


// sub_5C1450 (0x5C1450 - 0x5C1456) and sub_18A1F20 (0x18A1F20 - 0x18A1F26) --
// the CWin32CompletedRequest vt[8] and the CCompositeRequest vt[8]: the same 6-byte
// `mov eax, 80004005h / retn` body, the E_FAIL "not supported" answer.  The
// CMemoryFile dtor (sub_18A8D70) dispatches this slot over its +0x24 stream
// member and discards the result, so the value is inert here -- it is wired in
// so that dispatch reaches a real body instead of a NULL slot.  The two
// originals are separate addresses with identical bodies; IDA names them
// RequestUnsupported (0x5C1450) and RequestUnsupportedDup (0x18A1F20).
// [BYTE-IDENTICAL] both originals are exactly these 6 bytes.
static __declspec(naked) DWORD RequestUnsupported(void *obj)
{
    __asm
    {
        mov eax, 80004005h
        retn
    }
}


// The LHVFS::CCompositeRequest vtable (the original ??_7CCompositeRequest@
// LHVFS@@6B@, 0x1BF7FA4).  Slot 1 / 2 are the shared request AddRef / Release,
// slot 6 is sub_18A1F10 (`return *(this + 0x28)` -- the running byte total),
// slot 8 is sub_18A1F20 (the E_FAIL body, `RequestUnsupported` above) and
// slot 13 is the deleting dtor (sub_5C1B00).  Slot 0 (the shared request
// QueryInterface, sub_5BE690) and the remaining slots 3..12 (sub_18A2500 /
// sub_18A2450 / sub_18A1F40 / sub_18A1F00 / sub_18A23A0 / sub_18A2350 and the
// two 0xFFFFFFFF stubs) are remaining stubs -- nothing in this build dispatches
// them (the composite request only exists on MemoryFileReadFromSource's
// flag == 0 chunked path, which no caller in this build takes).
// sub_18A1F10 (0x18A1F10 - 0x18A1F14) -- the CCompositeRequest vt[6]: return
// the +0x28 word (the running byte total the appended requests accumulate).
// thiscall (obj in ECX, no stack args), `retn`.  [BYTE-IDENTICAL] no E8 /
// E9 / 0F 8x / absolute refs -- the original's exact 4-byte sequence.
static __declspec(naked) DWORD CompositeRequestGetByteTotal(void *obj)
{
    __asm
    {
        mov eax, [ecx+0x28]
        retn
    }
}


static void WINAPI CompositeRequestDeletingDtor(void *obj, int freeFlag);

static void *g_CompositeRequestVtable[14] =
{
    0,                                        // [0]  sub_5BE690 (stub)
    (void *)RequestAddRef,                    // [1]  sub_5BE5F0
    (void *)RequestRelease,                   // [2]  sub_5BE630
    0, 0, 0,                                  // [3..5] sub_18A2500 / sub_18A2450 / sub_18A1F40 (stubs)
    (void *)CompositeRequestGetByteTotal,     // [6]  sub_18A1F10
    0,                                        // [7]  sub_18A1F00 (E_NOTIMPL, stub)
    (void *)RequestUnsupported,               // [8]  sub_18A1F20
    0, 0, 0,                                  // [9..11] (stubs)
    0,                                        // [12] sub_5BE030 (stub)
    (void *)CompositeRequestDeletingDtor      // [13] sub_5C1B00
};


// sub_5C13F0 (0x5C13F0 - 0x5C13F6) -- the CWin32CompletedRequest vt[4]: the
// "ready" query, and a completed request is always ready -> 1 (thiscall: the
// object in ECX, no stack args, plain `retn`).  The CMemoryFile dtor
// (sub_18A8D70) dispatches this slot over its +0x24 stream member and discards
// the result.  [BYTE-IDENTICAL] the original's exact 6 bytes.
static __declspec(naked) DWORD Win32CompletedRequestIsReady(void *obj)
{
    __asm
    {
        mov eax, 1
        retn
    }
}


// The LHVFS::CWin32CompletedRequest vtable (the original ??_7CWin32CompletedRequest
// @LHVFS@@6B@, 0x1BF7EB0).  Slot 1 / 2 are the shared request AddRef / Release,
// slot 4 is sub_5C13F0 (the ready query above), slot 6 is sub_5C1420
// (`return *(this + 0x14)` -- the read size the ctor recorded), slot 8 is
// sub_5C1450 (the E_FAIL body, `RequestUnsupported`) and slot 13 is the
// deleting dtor (sub_5C1520).  Slot 0 and the remaining slots 3..12
// (sub_5C13E0 / sub_5C1400 / sub_5C1430 / sub_5C1440 / sub_5C1460 and the two
// 0xFFFFFFFF stubs) are remaining stubs.
// sub_5C1420 (0x5C1420 - 0x5C1424) -- the CWin32CompletedRequest vt[6]: return
// the +0x14 word (the byte count the ctor recorded).  thiscall (obj in ECX,
// no stack args), `retn`.  [BYTE-IDENTICAL] the original's exact 4 bytes.
static __declspec(naked) DWORD Win32CompletedRequestGetSize(void *obj)
{
    __asm
    {
        mov eax, [ecx+0x14]
        retn
    }
}


static void WINAPI Win32CompletedRequestDeletingDtor(void *obj, int freeFlag);

static void *g_Win32CompletedRequestVtable[14] =
{
    0,                                        // [0]  sub_5BE690 (stub)
    (void *)RequestAddRef,                    // [1]  sub_5BE5F0
    (void *)RequestRelease,                   // [2]  sub_5BE630
    0,                                        // [3]  sub_5C13E0 (stub)
    (void *)Win32CompletedRequestIsReady,     // [4]  sub_5C13F0
    0,                                        // [5]  sub_5C1400 (stub)
    (void *)Win32CompletedRequestGetSize,     // [6]  sub_5C1420
    0,                                        // [7]  sub_5C1430 (stub)
    (void *)RequestUnsupported,               // [8]  sub_5C1450
    0, 0, 0,                                  // [9..11] (stubs)
    0,                                        // [12] sub_5BE030 (stub)
    (void *)Win32CompletedRequestDeletingDtor // [13] sub_5C1520
};


// sub_5C4CB0 (0x5C4CB0 - 0x5C4CB3) -- the LHVFS::CWin32Request deleting dtor
// (the vtable-A slot 13 the shared RequestRelease dispatches when the request
// refcount hits zero): a bare `xor eax, eax / retn`.  The request blocks are
// never handed back to the heap -- the ctor's LHAlloc'd 408-byte block simply
// outlives the object.  thiscall, plain `retn` (no free flag is read).
// [BYTE-IDENTICAL] no calls / no absolute refs -- the original's exact 3 bytes.
static __declspec(naked) DWORD Win32RequestDeletingDtor(void *obj)
{
    __asm
    {
        xor eax, eax
        retn
    }
}

// sub_189BD00 (0x189BD00 - 0x189C046) -- the CWin32Request IRequestOperation
// vt[9] range splitter.  Forward-declared for the operation vtable below;
// implemented next to the CWin32Request ctor further down this file.
static int WINAPI Win32RequestSetRange(void *view, unsigned int *range);


// sub_189BA70 (0x189BA70 - 0x189BA76) -- the CWin32Request vt[3] status
// getter: return the +0x18 status word (0 = pending, 1 = completed, the
// 0xA000000x family = the error codes).  thiscall (obj in ECX, no stack
// args), plain `retn`.  [BYTE-IDENTICAL] the original's exact 4 bytes.
static __declspec(naked) DWORD Win32RequestGetStatus(void)
{
    __asm
    {
        mov eax, [ecx+18h]
        retn
    }
}


// sub_189BBD0 (0x189BBD0 - 0x189BC4F) -- the CWin32Request vt[4]
// WaitForCompletion (thiscall, plain `retn`): the original logs under the
// unk_20B5FAC trace hook, then polls the request's vt[3] status, blocking
// on the +0x174 completion event (WaitForSingleObjectEx, INFINITE,
// alertable) until the manager thread's pump completes the read, and
// returns the status -- Win32FileRead's async path requires 1.
// [NOT byte-identical] -- the pump (sub_18A47A0), the StartRead segment
// issuer (sub_189CF90) and the CompletionRoutine are remaining stubs in
// this build, so nothing ever signals the event and a faithful INFINITE
// wait would hang the GameThread on the first async read.  The wait
// degrades to a synchronous completion instead: ReadFile the request's
// [+0xE8, +0xF0) range from the owning file's +0x08 handle into the
// destination word the SetRange stored at view+0x94 (the CBasicStream
// payload-ring block the refill passed as the range descriptor -- the
// segment bounce machinery converges on a single contiguous copy for the
// block-aligned reads the only live caller makes) and stamp the +0x18
// status with 1 (the original's completed value) before returning it.
static long Win32RequestWaitForCompletionImpl(void *request)
{
    DWORD *o = (DWORD *)request;
    long status = (long)((long (__thiscall *)(void *))F3_VT(request)[3])(request);
    if (status == 0)
    {
        void *file = (void *)o[3];                  // +0x0C the owning file
        HANDLE h = (file != 0) ? (HANDLE)((DWORD *)file)[2] : 0;   // the +0x08 read handle
        char *view = (char *)request + 4;
        void *dest = *(void **)(view + 0x94);       // the SetRange-stored rangeLow
        DWORD offLow  = o[58];                      // +0xE8
        DWORD offHigh = o[59];                      // +0xEC
        DWORD size    = o[60];                      // +0xF0
        DWORD bytesRead = 0;
        if (h != 0 && dest != 0 && size != 0)
        {
            DWORD pos = SetFilePointer(h, (LONG)offLow, (LONG *)&offHigh, FILE_BEGIN);
            if (pos != 0xFFFFFFFF || GetLastError() == 0)
                ReadFile(h, dest, size, &bytesRead, 0);
        }
        o[6] = 1;                                   // +0x18 the completed status
        status = 1;
    }
    return status;
}

// the vt[4] slot body: a naked thiscall shim (MSVC 2008 has no
// free-function __thiscall) over the cdecl implementation.
static __declspec(naked) long Win32RequestWaitForCompletion(void)
{
    __asm
    {
        push    esi
        mov     esi, ecx
        push    esi                     // the request -- the impl's argument
        call    Win32RequestWaitForCompletionImpl
        add     esp, 4                  // drop the pushed argument (the cdecl
                                        // body cleans 0 -- without this the
                                        // `pop esi` below pops the argument
                                        // slot and `retn` pops the saved ESI
                                        // (the owning file pointer) as the
                                        // return address -- the crash-#47
                                        // follow-on fault)
        pop     esi
        retn
    }
}


// sub_189BB20 (0x189BB20 - 0x189BB5E) -- the IRequestOperation view vt[8]
// "manager-binding setter" (thiscall + retn 4: the view in ECX, the new
// manager on the stack): AddRef the new manager when non-null, Release the
// previous one (the view + 0xDC word -- the request's + 0xE0 manager slot,
// zeroed by the ctors), store the new one and return 0.  The request-manager
// publish path (sub_18A4570, the CBasicRequestManager COM base vt[3] --
// engine/gamemain_vfs.cpp) dispatches it with a null manager to clear the
// binding, so this slot has to be real.  MSVC 2008 has no free-function
// __thiscall, so the slot body is a naked thiscall shim over the cdecl
// implementation.
static long RequestOperationSetManagerImpl(void *view, void *manager);

static __declspec(naked) long RequestOperationSetManager(void)
{
    __asm
    {
        push    esi
        mov     esi, ecx                // the operation view
        push    dword ptr [esp+8]       // arg_0 -- the new manager
        push    esi
        call    RequestOperationSetManagerImpl
        add     esp, 8                   ; drop the two pushed args (the cdecl
                                         ; body cleans 0 -- the `retn 4` below
                                         ; only cleans the thiscall argument)
        pop     esi
        retn    4
    }
}

static long RequestOperationSetManagerImpl(void *view, void *manager)
{
    void **slot = (void **)((char *)view + 0xDC);   // view + 0xDC (request + 0xE0)
    if (manager != 0)
        ((void (WINAPI *)(void *))F3_VT(manager)[1])(manager);   // AddRef
    if (*slot != 0)
        ((void (WINAPI *)(void *))F3_VT(*slot)[2])(*slot);       // Release
    *slot = manager;
    return 0;
}

// sub_5C1310 / sub_5C1300 (0x5C1310 / 0x5C1300) -- the IRequestOperation
// view's AddRef / Release COM thunks: each subtracts 4 from its own stdcall
// argument (the view -- the request object's +4 base) and tail-jumps into
// the shared RequestAddRef / RequestRelease.  The vt[3] publish path above
// dispatches both, so they have to be real.
static long WINAPI RequestOperationAddRefThunk(void *view)
{
    return RequestAddRef((char *)view - 4);
}

static long WINAPI RequestOperationReleaseThunk(void *view)
{
    return RequestRelease((char *)view - 4);
}

// sub_18A13C0 (0x18A13C0 - 0x18A13C3) -- the CBasicScatterRequest operation
// view vt[8]: the constant-0 stub (stdcall, one stack arg).  The same vt[3]
// publish path dispatches it, so it has to be real too.
static long WINAPI CBasicScatterOperationStub8(void *obj)
{
    (void)obj;
    return 0;
}


// The LHVFS::CWin32Request vtable pair (the ctor stores 0x1BF8D88 at +0 and
// 0x1BF8DC4 at +4; the two are 15 and 12 slots in the original).  Both fall
// outside the rebuilt image, so -- exactly as for g_Win32FileVtable -- the
// reconstructed object carries these local arrays instead.  The IRequest view
// keeps only the three COM slots its callers dispatch (RequestRelease runs the
// slot-13 deleting dtor above); the IRequestOperation view keeps slot 9, the
// range splitter.  Everything else (sub_189BA60 / sub_189BBC0 / sub_189BA40 /
// sub_189C030 / sub_189BBA0 / sub_189C040 / sub_189BB70 / sub_189BA10 /
// sub_5C4C60 / sub_189C010 on the request side, sub_5C12E0 / sub_5C1300 /
// sub_5C12F0 / sub_189C080 / sub_189BB50 / sub_189BA00 / sub_189CF80 /
// sub_189B9F0 / sub_189BB10 / sub_189B9E0 on the operation side) stays a
// documented no-op stub -- nothing in this build dispatches them.
static void *g_Win32RequestVtable[14] =
{
    0,                                        // [0]  sub_5BE690 (stub)
    (void *)RequestAddRef,                    // [1]  sub_5BE5F0
    (void *)RequestRelease,                   // [2]  sub_5BE630
    (void *)Win32RequestGetStatus,            // [3]  sub_189BA70 (the +0x18 status getter)
    (void *)Win32RequestWaitForCompletion,    // [4]  sub_189BBD0 (the degraded completion wait)
    0, 0, 0, 0, 0, 0, 0, 0,                   // [5..12] (stubs)
    (void *)Win32RequestDeletingDtor          // [13] sub_5C4CB0
};

static void *g_Win32RequestOperationVtable[11] =
{
    0,                                        // [0]  sub_5C12F0 (the QI(this-4) thunk, stub)
    (void *)RequestOperationAddRefThunk,      // [1]  sub_5C1310 (the AddRef(this-4) thunk)
    (void *)RequestOperationReleaseThunk,     // [2]  sub_5C1300 (the Release(this-4) thunk)
    0, 0, 0, 0, 0,                           // [3..7] (stubs)
    (void *)RequestOperationSetManager,       // [8]  sub_189BB20 (the manager-binding setter)
    (void *)Win32RequestSetRange,             // [9]  sub_189BD00
    0                                         // [10] sub_189B9E0 (stub)
};


// The LHVFS::CWin32ScatterRequest vtable pair (Win32ScatterRequestCtor stores
// 0x1BF8DF4 at +0 and 0x1BF8E34 at +4; the first is the 14-slot IRequest
// view -- its slots 0/1/2 are the shared RequestQueryInterface / RequestAddRef /
// RequestRelease and slot 13 the same Win32RequestDeletingDtor as the plain
// CWin32Request, the second the 11-slot IRequestOperation view whose slot 9 is
// again Win32RequestSetRange).  Both fall outside the rebuilt image, so --
// exactly as for g_Win32RequestVtable -- the reconstructed object carries
// these local arrays instead; the remaining slots stay documented no-op
// stubs (nothing in this build dispatches them).
static void *g_Win32ScatterRequestVtable[14] =
{
    0,                                        // [0]  sub_5BE690 (stub)
    (void *)RequestAddRef,                    // [1]  sub_5BE5F0
    (void *)RequestRelease,                   // [2]  sub_5BE630
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,             // [3..12] (stubs)
    (void *)Win32RequestDeletingDtor          // [13] sub_5C4CB0
};

static void *g_Win32ScatterRequestOperationVtable[11] =
{
    0,                                        // [0]  sub_5C12F0 (the QI(this-4) thunk, stub)
    (void *)RequestOperationAddRefThunk,      // [1]  sub_5C1310 (the AddRef(this-4) thunk)
    (void *)RequestOperationReleaseThunk,     // [2]  sub_5C1300 (the Release(this-4) thunk)
    0, 0, 0, 0, 0,                           // [3..7] (stubs)
    (void *)RequestOperationSetManager,       // [8]  sub_189BB20 (the manager-binding setter)
    (void *)Win32RequestSetRange,             // [9]  sub_189BD00
    0                                         // [10] sub_189B9E0 (stub)
};


// sub_5C2D00 (0x5C2D00 - 0x5C2D23) -- the LHVFS::CBasicScatterRequest deleting
// dtor (the vt[13] slot the shared RequestRelease runs when the request
// refcount hits zero).  Forward-declared for the vtable below; implemented
// next to BasicScatterRequestCtor further down this file.
static void WINAPI BasicScatterRequestDeletingDtor(void *obj, int freeFlag);


// The LHVFS::CBasicScatterRequest vtable pair (BasicScatterRequestCtor stores
// 0x1BF8084 at +0 and 0x1BF80C0 at +4; the first is the 14-slot IRequest view
// -- its slots 0/1/2 are the shared RequestQueryInterface / RequestAddRef /
// RequestRelease and slot 13 the CBasicScatterRequest deleting dtor above --
// the second the 11-slot IRequestOperation view).  Both fall outside the
// rebuilt image, so -- exactly as for g_Win32RequestVtable -- the
// reconstructed object carries these local arrays instead: Win32FileCreateScatterRequest
// AddRefs / Releases the request through them, so they have to be real
// vtables here.  Everything else (sub_18A1480 / sub_18A17A0 / sub_18A1460 /
// sub_18A1420 / sub_18A16B0 / sub_18A1410 / sub_18A15D0 / sub_18A1450 /
// sub_5BE020 / sub_5BE030 on the request side, sub_5C12E0 / sub_5C1300 /
// sub_5C12F0 / sub_18A13F0 / sub_18A1420 / sub_18A13E0 / sub_18A13D0 /
// sub_18A13C0 / sub_18A13B0 / sub_18A13A0 on the operation side) stays a
// documented no-op stub -- nothing in this build dispatches them.
static void *g_CBasicScatterRequestVtable[14] =
{
    0,                                        // [0]  sub_5BE690 (stub)
    (void *)RequestAddRef,                    // [1]  sub_5BE5F0
    (void *)RequestRelease,                   // [2]  sub_5BE630
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,             // [3..12] (stubs)
    (void *)BasicScatterRequestDeletingDtor   // [13] sub_5C2D00
};

static void *g_CBasicScatterRequestOperationVtable[11] =
{
    0,                                        // [0]  sub_5C12F0 (the QI(this-4) thunk, stub)
    (void *)RequestOperationAddRefThunk,      // [1]  sub_5C1310 (the AddRef(this-4) thunk)
    (void *)RequestOperationReleaseThunk,     // [2]  sub_5C1300 (the Release(this-4) thunk)
    0, 0, 0, 0, 0,                           // [3..7] (stubs)
    (void *)CBasicScatterOperationStub8,      // [8]  sub_18A13C0 (the constant-0 stub)
    0,                                        // [9]  sub_18A13B0 (stub)
    0                                         // [10] sub_18A13A0 (stub)
};


// sub_5C1520 (0x5C1520 - 0x5C154B) -- the CWin32CompletedRequest deleting dtor:
// swap the vtables back to the CAddRelQueryImp request pair and LHFree the
// object when the caller's free flag is set.  thiscall + retn 4 (the free flag
// on the stack).  [NOT byte-identical] placement-dependent (the high-VA vtable
// refs and the heap-table free).
static void WINAPI Win32CompletedRequestDeletingDtor(void *obj, int freeFlag)
{
    DWORD *o = (DWORD *)obj;
    o[0] = kAddRelQueryRequestVftable;
    o[1] = kAddRelQueryRequestVftable0;
    if ((freeFlag & 1) != 0)
        LHFree(obj);
}


// sub_5C1B00 (0x5C1B00 - 0x5C1B51) -- the CCompositeRequest deleting dtor:
// swap the vtables back to the CCompositeRequest pair, release the +0x24
// member through its vt[2], tear down the element vector (sub_5C1BB0 --
// destroy the live elements, free the buffer and the +0x0C allocator cell and
// clear begin / end / capacity end), swap the vtables back to the
// CAddRelQueryImp request pair, and LHFree the object when the caller's free
// flag is set.  thiscall + retn 4.  [NOT byte-identical] placement-dependent.
static void WINAPI CompositeRequestDeletingDtor(void *obj, int freeFlag)
{
    DWORD *o = (DWORD *)obj;
    o[0] = kCCompositeRequestVftable;
    o[1] = kCCompositeRequestVftable0;
    if (o[9] != 0)
    {
        ((void (WINAPI *)(void *))F3_VT((void *)o[9])[2])((void *)o[9]);
        o[9] = 0;
    }
    // sub_5C1BB0 over the vector base at obj + 0x0C
    {
        void **vec = (void **)((char *)obj + 0x18);
        void *cell = (void *)o[3];
        if (vec[0] != 0)
        {
            VectorDestroyElements(vec[0], vec[1]);
            LHFree(vec[0]);
        }
        vec[0] = 0; vec[1] = 0; vec[2] = 0;
        if (cell != 0)
            LHFree(cell);
        o[3] = 0;
    }
    o[0] = kAddRelQueryRequestVftable;
    o[1] = kAddRelQueryRequestVftable0;
    if ((freeFlag & 1) != 0)
        LHFree(obj);
}


// sub_18A2610 (0x18A2610 - 0x18A2679) -- the LHVFS::CCompositeRequest ctor
// (userpurge: the object in EDI, the mode on the stack, `retn 4`).  It stacks
// five vtable words over each other (the IRequestOperation base, then the
// CAddRelQueryImp<IRequest, IRequestOperation, ...> pair, then the
// CCompositeRequest pair), zeroes the refcount at +8, self-links a 4-byte
// LHAlloc'd cell into +0x0C (the allocator side of the element vector, 0 when
// the allocation fails), zeroes the vector's begin / end / capacity-end words
// at +0x18..+0x20 and +0x24..+0x2C, stores the mode at +0x30, clears the +0x34
// flag byte, and reserves 5 element slots.  Returns the object.
//  [NOT byte-identical] placement-dependent (the high-VA vtable refs, the
//  LHAlloc and the sub_5C1C00 relative call).
static void *CompositeRequestCtor(void *obj, int mode)
{
    DWORD *o = (DWORD *)obj;
    o[1] = kIRequestOperationVftable;
    o[0] = kAddRelQueryRequestVftable;
    o[1] = kAddRelQueryRequestVftable0;
    o[2] = 0;                                  // the refcount
    o[0] = kCCompositeRequestVftable;
    o[1] = kCCompositeRequestVftable0;
    // the +0x0C allocator cell: a 4-byte block whose first word points back at
    // +0x0C itself (0 when the allocation fails)
    void **selfRef = (void **)((char *)obj + 0x0C);
    void *cell = LHAlloc(4);
    if (cell != 0)
        *((DWORD *)cell) = (DWORD)selfRef;
    *selfRef = (void *)cell;
    // the element vector (begin / end / capacity end) and the +0x24..+0x2C tail
    o[6] = 0; o[7] = 0; o[8] = 0;
    o[9] = 0; o[10] = 0; o[11] = 0;
    o[12] = (DWORD)mode;                       // +0x30
    ((BYTE *)obj)[0x34] = 0;
    VectorReserveFiveSlots((void **)((char *)obj + 0x18));
    return obj;
}


// sub_18A26C0 (0x18A26C0 - 0x18A2788) -- append one read request to the
// CCompositeRequest's element vector (stdcall, 3 args, `retn 0Ch`).  When the
// vector already holds elements it first "closes" the previous one: the last
// element's vt[5] (with a scratch out word) and then its vt[6].  Then
// obj->+0x28 += request->vt[6] () (the running byte total), the
// {request, extra} pair is AddRef'd on both words and pushed to the back of
// the vector (sub_5C1D30), and both caller references are dropped.  Returns 0
// for a null request, 1 otherwise.
//  [NOT byte-identical] placement-dependent (the indirect vt[1] / vt[2] /
//  vt[5] / vt[6] dispatches, the high-VA vtable refs and the sub_5C1D30 call).
static int WINAPI CompositeRequestAppendRequest(void *obj, void *request, void *extra)
{
    DWORD *o = (DWORD *)obj;
    void **vec = (void **)((char *)obj + 0x18);      // begin / end / capacity end
    if (request == 0)
        return 0;
    if (vec[1] != vec[0])                            // the vector is not empty
    {
        unsigned int index = (unsigned int)(((char *)vec[1] - (char *)vec[0]) / 8) - 1;
        void **last = (void **)((char *)vec[0] + 8 * index);
        void *scratch = 0;
        ((void (__thiscall *)(void *, void *))F3_VT(last)[5])(last, &scratch);
        ((void (__thiscall *)(void *))F3_VT(last)[6])(last);
    }
    o[10] += (DWORD)((int (__thiscall *)(void *))F3_VT(request)[6])(request);
    {
        void *pair[2];
        pair[0] = request;
        ((void (WINAPI *)(void *))F3_VT(request)[1])(request);   // AddRef
        pair[1] = extra;
        if (extra != 0)
            ((void (WINAPI *)(void *))F3_VT(extra)[1])(extra);   // AddRef
        VectorPushBackElement(vec, pair);
        if (extra != 0)
            ((void (WINAPI *)(void *))F3_VT(extra)[2])(extra);   // Release
    }
    ((void (WINAPI *)(void *))F3_VT(request)[2])(request);       // Release
    return 1;
}


// sub_5C1380 (0x5C1380 - 0x5C13C4) -- the LHVFS::CWin32CompletedRequest ctor
// (userpurge: the object in EAX, the 2-word destination descriptor in ECX,
// the size and the extra on the stack, `retn 8`).  Same five-vtable stack as
// the composite request (IRequestOperation, the CAddRelQueryImp pair, then the
// CWin32CompletedRequest pair), then +0x0C / +0x10 take the descriptor's two
// words (the buffer pointer and its companion word) and +0x14 / +0x18 take the
// size and the extra.  Returns the object.
//  [NOT byte-identical] placement-dependent (the high-VA vtable refs).
static void *Win32CompletedRequestCtor(void *obj, void *const *dst, int size, int extra)
{
    DWORD *o = (DWORD *)obj;
    o[1] = kIRequestOperationVftable;
    o[0] = kAddRelQueryRequestVftable;
    o[1] = kAddRelQueryRequestVftable0;
    o[2] = 0;                                  // the refcount
    o[0] = kCWin32CompletedRequestVftable;
    o[1] = kCWin32CompletedRequestVftable0;
    o[3] = (DWORD)dst[0];                      // +0x0C (the buffer pointer)
    o[4] = (DWORD)dst[1];                      // +0x10
    o[5] = (DWORD)size;                        // +0x14 (the byte count)
    o[6] = (DWORD)extra;                       // +0x18
    return obj;
}


// 0x1B38AA8: ??_7?$CAddRelQueryImp@VIFile@LHVFS@@VCNULLCompose@LHCOMUtils@@V34@
// V34@@LHCOMUtils@@6B@ -- the CMemoryFile's IFile base vtable (the ctor stores
// it and immediately overwrites +0 with the CMemoryFile vtable; the dtor puts
// it back on the way out).
static const DWORD kAddRelQueryIFileVftable = 0x01B38AA8;


// ---- LHVFS::CMemoryFile (76 bytes) -- the in-memory IFile the open-setup
//  builds over an opened file:
//    +0x00 vtable  +0x04 refcount  +0x08 / +0x09 flag bytes
//    +0x0C / +0x14 buffer start/end  +0x1C / +0x20 position words
//    +0x24 IFile / stream member     +0x28 critical section (24 bytes)
//    +0x40 / +0x44 / +0x48 tail words

// the three CMemoryFile COM slots (defined below; the vtable the dtor
// re-stores at step 1 has to be built before them), plus the vt[3] read that
// the LHVFS::CBasicUncachedStream vt[3] forwards into (StreamReadByteFlag).
static void WINAPI MemoryFileDtor(void *obj);
static void WINAPI MemoryFileAddRef(void *obj);
static void WINAPI MemoryFileRelease(void *obj);
static int WINAPI MemoryFileRead(void *obj, void **desc, int posLo, int posHi,
                                 unsigned int count, int end);

// the CMemoryFile vtable (original 0x1BF7844 `??_7CMemoryFile@LHVFS@@6B@`,
// 12 slots): this reconstruction keeps the three COM slots --
// dtor / AddRef (vt+4) / Release (vt+8) -- and slot 3, the IFile read
// (MemoryFileRead, sub_18A8CA0), which the bank stream chain dispatches.
// The original's slots 0..2 are the shared CAddRelQueryImp QueryInterface /
// AddRef / Release trio (0x5B57A0 / 0x5B5700 / 0x5B5740) and its slots
// 4..11 are the rest of the IFile method set (sub_18A9080 / sub_18A93B0 /
// sub_18A8ED0 / sub_18A8A50 / sub_18A8E10 / sub_18A8A70 / sub_18A8A30) plus
// the deleting dtor at slot 11 (sub_5B5660) -- all remaining stubs here,
// since nothing else in this build dispatches them.
static void *g_MemoryFileVtable[8] =
{
    (void *)MemoryFileDtor,      // [0]
    (void *)MemoryFileAddRef,    // [1]
    (void *)MemoryFileRelease,   // [2]
    (void *)MemoryFileRead,      // [3] sub_18A8CA0 -- the vt[3] read
    0, 0, 0, 0                   // [remaining stub]
};


//  sub_18A8D70 (0x18A8D70 - 0x18A8E08) -- the LHVFS::CMemoryFile
//  complete-object dtor body (thiscall, the object in ECX, no stack args,
//  plain `retn`).  Its one caller is the class's deleting dtor (sub_5B5660,
//  the vtable's vt[11] slot at offset 0x2C, reached from Win32FileRelease):
//  `call <this body>; if (freeFlag & 1) heap-free(obj)`.  This build folds the
//  pair into MemoryFileRelease (vt[2] -> MemoryFileDtor + LHFree), so one
//  function carries both halves here.  The body, faithful to the original:
//    1. re-store the CMemoryFile vtable at +0 (the original's 0x1BF7844);
//    2. EnterCriticalSection over the embedded +0x28 section;
//    3. when the +0x24 stream member is set, dispatch its vt[8] (offset 0x20)
//       and then its vt[4] (offset 0x10) -- both thiscall, no args, both
//       results discarded.  The member is a request object in this build, and
//       those two slots are now the E_FAIL body (`RequestUnsupported`) and the
//       ready query (`Win32CompletedRequestIsReady`) -- they were 0 slots here
//       before, so the dispatch would have called through NULL;
//    4. LeaveCriticalSection;
//    5. when the +0x14 image buffer is set: print "FREE: #%08x" through
//       dword_20B5FB0 when dword_20B5FA8 & 1, then free the buffer through
//       the heap table (dword_2075B24 + 16) -- LHFree here.  The original
//       re-reads +0x14 after the log call and does NOT null the word;
//    6. release the +0x40 tail member through its vt[2];
//    7. DeleteCriticalSection over +0x28;
//    8. release the +0x24 stream member through its vt[2] -- the original
//       releases that member twice (once under the section through vt[8] /
//       vt[4], once here as the owning release);
//    9. re-store the CAddRelQueryImp<IFile,...> base vtable (0x1B38AA8), the
//       object's last write, after which the caller frees the block.
//  [NOT byte-identical] placement-dependent (the EnterCriticalSection /
//  LeaveCriticalSection / DeleteCriticalSection IAT + E8 calls, the high-VA
//  vtable / string / heap-table refs and the indirect vtable dispatches).
static void WINAPI MemoryFileDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    CRITICAL_SECTION *cs = (CRITICAL_SECTION *)((char *)obj + 0x28);

    o[0] = (DWORD)g_MemoryFileVtable;                              // re-store the vtable
    EnterCriticalSection(cs);
    if (o[9] != 0)
    {
        ((void (__thiscall *)(void *))F3_VT((void *)o[9])[8])((void *)o[9]);
        ((void (__thiscall *)(void *))F3_VT((void *)o[9])[4])((void *)o[9]);
    }
    LeaveCriticalSection(cs);

    if (o[5] != 0)                                                 // the +0x14 image buffer
    {
        if ((g_VerboseLogFlag & 1) != 0 && g_VerboseLogFn != 0)
            g_VerboseLogFn("FREE: #%08x", (DWORD)o[5]);
        LHFree((void *)o[5]);
    }

    if (o[16] != 0)                                                // the +0x40 tail member
        ((void (WINAPI *)(void *))F3_VT((void *)o[16])[2])((void *)o[16]);

    DeleteCriticalSection(cs);

    if (o[9] != 0)                                                 // the owning member release
        ((void (WINAPI *)(void *))F3_VT((void *)o[9])[2])((void *)o[9]);

    o[0] = kAddRelQueryIFileVftable;                               // back to the IFile base
}


static void WINAPI MemoryFileAddRef(void *obj)
{
    InterlockedIncrement((volatile LONG *)((char *)obj + 4));
}


static void WINAPI MemoryFileRelease(void *obj)
{
    DWORD *o = (DWORD *)obj;
    if (InterlockedDecrement((volatile LONG *)(o + 1)) == 0)
    {
        MemoryFileDtor(obj);
        LHFree(obj);
    }
}


//  InertReturnPtr  (sub_1_448AC0, 0x448AD0 - 0x448AD3) -- the identity stub
//  (`mov eax, ecx; retn`): the original calls it on the CMemoryFile's +0x24
//  member slot between the member's vt[4] query and the result check in
//  MemoryFileRead, and nothing in the binary references it, so it is a
//  pure no-op here.  [NOT byte-identical] a naked-asm-free reimplementation.
static void *InertReturnPtr(void *p)
{
    return p;
}


//  MemoryFileRead  (sub_1_18A8CA0, 0x18A8CA0 - 0x18A8D6A, 202 B) -- the
//  LHVFS::CMemoryFile vt[3] read (thiscall + `retn 14h`: the descriptor, the
//  64-bit position, the count and the window end).  Reject a null +0x0C
//  buffer start, a null descriptor buffer or a (the position) + count that
//  runs past the +0x20 length with E_INVALIDARG (0x80004005) -- a non-zero
//  position high word fails on its own.  Then take the +0x28 critical
//  section into the local guard (the original's inline EnterCriticalSection
//  plus the var_8 held flag) and, when the +0x24 stream member is live,
//  query its vt[4]: a result other than 1 clears the +0x0C / +0x10 buffer
//  pair and returns E_INVALIDARG, with the guard released on the way out
//  (the original leaves the section held on the success path and only calls
//  LeaveCriticalSection on the fall-through, and its sub_448AD0 identity
//  call sits between the query and the check).  The copy runs through the
//  g_F3StreamCopyFns slot `3 * the +0x10 cursor + the descriptor's copy
//  kind` out of ((the +0x0C buffer) + the position).  Returns 0 on success.
//  [NOT byte-identical] placement-dependent (the `and esp, -8` frame
//  alignment, the relative E8 calls to Enter / LeaveCriticalSection /
//  CsGuardRelease / InertReturnPtr / the copy thunk and the indirect vt[4]
//  dispatch).
static int WINAPI MemoryFileRead(void *obj, void **desc, int posLo, int posHi,
                                 unsigned int count, int end)
{
    DWORD *o = (DWORD *)obj;
    (void)posHi;
    (void)end;
    if (o[3] == 0 || desc[0] == 0
        || (unsigned int)posHi != 0
        || (unsigned long long)(unsigned int)posLo + count
           > (unsigned long long)o[8])
        return 0x80004005;                        // E_INVALIDARG

    F3CsGuard guard;
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)(o + 10), 0);
    void *member = (void *)o[9];                  // +0x24 the stream member
    if (member != 0)
    {
        long state = ((long (WINAPI *)(void *))F3_VT(member)[4])(member);
        InertReturnPtr(&o[9]);                    // sub_448AD0: mov eax,ecx; retn
        if (state != 1)
        {
            o[4] = 0;                             // the +0x10 cursor
            o[3] = 0;                             // the +0x0C buffer start
            CsGuardRelease(&guard);
            return 0x80004005;                    // E_INVALIDARG
        }
    }
    CsGuardRelease(&guard);
    g_F3StreamCopyFns[3 * o[4] + (unsigned int)(DWORD)desc[1]](
        desc[0], (char *)o[3] + posLo, count);
    return 0;
}


// sub_18A92A0 (0x18A92A0 - 0x18A932A) -- the CMemoryFile ctor (the size
// variant): store the CMemoryFile vtable, zero the object, set the flag
// bytes (+0x08 = 1, +0x09 = 0), the position words to the size, initialize
// the critical section at +0x28, store the caller flag at +0x44, and
// LHAlloc(size) the buffer at +0x0C / +0x14.  (The ALLOC-log tail is
// skipped -- the verbose flag dword_20B5FA8 is off.)  [NOT byte-identical]
// placement-dependent (the LHAlloc / InitializeCriticalSection IAT calls).
static void *MemoryFileCtor(void *obj, DWORD size, int flag)
{
    DWORD *o = (DWORD *)obj;
    BYTE  *b = (BYTE *)obj;
    o[0]  = (DWORD)g_MemoryFileVtable;
    o[1]  = 0;
    b[8]  = 1;
    b[9]  = 0;
    o[3]  = 0; o[4] = 0; o[5] = 0; o[6] = 0;
    o[7]  = size; o[8] = size;
    o[9]  = 0;
    InitializeCriticalSection((CRITICAL_SECTION *)(o + 10));
    o[16] = 0; o[17] = (DWORD)flag; o[18] = 0;
    void *buf = LHAlloc(size);
    o[3] = (DWORD)buf;
    o[5] = (DWORD)buf;
    return obj;
}


// sub_18A9330 (0x18A9330 - 0x18A9366) -- create an EMPTY CMemoryFile:
// LHAlloc(76), MemoryFileCtor (size 0, flag 0), store the object in the
// out slot and take a reference on it.  [NOT byte-identical]
// placement-dependent (the LHAlloc / sub_18A92A0 relative calls).
static void *CreateEmptyMemoryFile(void **out)
{
    void *mem = LHAlloc(76);
    void *r = (mem != 0) ? MemoryFileCtor(mem, 0, 0) : 0;
    *out = r;
    if (r != 0)
        MemoryFileAddRef(r);
    return out;
}

// sub_1_18A9360 (0x18A9370 - 0x18A93AA) -- the parameterized CMemoryFile
// create (cdecl): LHAlloc(76), MemoryFileCtor (the caller's size / flag --
// the original keeps the object in ESI and the flag in the first stack
// argument, exactly as MemoryFileCtor above models them), store the object in
// the out slot, AddRef (vt[1]) and return the out slot.  The
// LoadAudioObjectFromDocument nested-entry path (sub_145F0F0) uses it with
// (0, the file's vt[10] count).  [NOT byte-identical] placement-dependent.
void *NewMemoryFileEx(void **out, int size, int flag)
{
    void *mem = LHAlloc(76);
    void *r = (mem != 0) ? MemoryFileCtor(mem, size, flag) : 0;
    *out = r;
    if (r != 0)
        ((void (WINAPI *)(void *))F3_VT(r)[1])(r);
    return out;
}


// The source IFile's vt[4] read (CCompositeFile::Read sub_18A1010, or
// CWin32File's request read sub_18A39D0): thiscall with the object in ECX and
// out handle / destination descriptor / 64-bit offset / size / mode /
// request-out / extra.
typedef void *(__thiscall *SrcFileReadFn)(void *, void **, void **, int, int,
                                          DWORD, int, void **, int);


// sub_18A9440 (0x18A9440 - 0x18A96E7) -- build the LHVFS::CMemoryFile over an
// already-opened source IFile: install the CMemoryFile vtable, allocate the
// source's whole image, read it in and hand the object back.  The original is
// a register hybrid (the object in ESI, an optional `void **outStream` slot in
// EAX, two stack args, `retn 8`), so it returns the CMemoryFile in EAX; the C
// form takes the out slot first and returns the object, exactly as its two
// callers use it (OpenMemoryFile passes null, sub_18A96F0 forwards the caller's
// slot -- sub_18A96F0 itself has no code or data xrefs and is deliberately left
// an unimplemented stub with only this comment).
//
//   - the ctor block: the CAddRelQueryImp<IFile,CNULLCompose,CNULLCompose,
//     CNULLCompose> vtable at +0 with the refcount word zeroed, then the
//     CMemoryFile vtable over it, the flag bytes +8 / +9 = 1 / 1, the four
//     buffer words +0x0C..+0x18 zeroed, the +0x24 member zeroed,
//     InitializeCriticalSection over +0x28 and +0x40 / +0x44 / +0x48 zeroed;
//   - src->vt[7] () (GetLength / GetFileSize) gives the image size, stored in
//     BOTH +0x1C and +0x20 (the original also parks the 64-bit high word in a
//     stack slot it never reads again);
//   - LHAlloc(size) becomes the image buffer: +0x14 (the cursor) and +0x0C
//     (the start) both take it, +0x18 / +0x10 stay 0;
//   - src->vt[10] () (the file id) lands at +0x44 (the ALLOC log prints it).
//
// Then two read paths, both through the source's vt[4] read (thiscall, eight
// stack args: out handle / destination descriptor / 64-bit offset / size /
// mode / request-out / extra):
//
//   flag != 0 -- one whole-image read with the caller's mode.  The return
//   value's first word is AddRef'd, swapped into +0x24 past the old member's
//   vt[2], and the local handle is released -- so +0x24 ends up owning one
//   reference on the read handle.
//
//   flag == 0 -- the chunked request path: LHAlloc(56) + CompositeRequestCtor
//   (mode 0) + AddRef, then the image read in 1 MB (0x100000) chunks, each
//   chunk's handle appended to the composite request through
//   CompositeRequestAppendRequest.  The request manager slot
//   (GetRequestManagerSlot) is then handed the request's IRequestOperation
//   view (request + 4) through its vt[3] to start it, and the composite
//   request's own reference is dropped; the request becomes +0x24.
//
// Finally: when +0x24 is set, hand it (AddRef'd) to the caller's out slot and
// print the ALLOC line; when it is null the buffer is released through the
// heap table (dword_2075B24 + 16) and the four buffer words cleared instead.
// Both exits return the object.
//  [NOT byte-identical] placement-dependent (the LHAlloc /
//  InitializeCriticalSection IAT + E8 calls, the high-VA globals and the
//  indirect vtable dispatches), so C++ reimplementation.
static void *MemoryFileReadFromSource(void **outStream, void *mem, void *src, int flag)
{
    DWORD *o = (DWORD *)mem;
    BYTE  *b = (BYTE *)mem;

    // the ctor block (the base vtable store is dead -- overwritten below)
    o[0] = kAddRelQueryIFileVftable;
    o[1] = 0;
    o[0] = (DWORD)g_MemoryFileVtable;
    b[8] = 1;
    b[9] = 1;
    o[3] = 0; o[4] = 0; o[5] = 0; o[6] = 0;
    o[9] = 0;
    InitializeCriticalSection((CRITICAL_SECTION *)(o + 10));
    o[16] = 0; o[17] = 0; o[18] = 0;

    // the image size (the source vt[7]), in both position words
    DWORD size = (DWORD)((int (WINAPI *)(void *))F3_VT(src)[7])(src);
    o[7] = size;
    o[8] = size;

    // the image buffer (the source's vt[10] file id goes to +0x44)
    void *buf = LHAlloc(size);
    o[5] = (DWORD)buf;
    o[6] = 0;
    o[3] = (DWORD)buf;
    o[4] = 0;
    o[17] = (DWORD)((int (WINAPI *)(void *))F3_VT(src)[10])(src);

    // the source IFile's vt[4] read (see SrcFileReadFn above)
    SrcFileReadFn readFrom = (SrcFileReadFn)F3_VT(src)[4];

    if (flag != 0)
    {
        // one whole-image read; the destination descriptor is &mem->+0x14
        void *handle = 0;
        void **ret = (void **)readFrom(src, &handle, (void **)&o[5],
                                       0, 0, size, flag, 0, 0);
        if (ret[0] != 0)
            ((void (WINAPI *)(void *))F3_VT(ret[0])[1])(ret[0]);   // AddRef
        if (o[9] != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)o[9])[2])((void *)o[9]);
        o[9] = (DWORD)ret[0];
        if (handle != 0)
            ((void (WINAPI *)(void *))F3_VT(handle)[2])(handle);   // Release
    }
    else
    {
        // the chunked request path
        void *req = 0;
        void *raw = LHAlloc(56);
        if (raw != 0)
        {
            req = CompositeRequestCtor(raw, 0);
            if (req != 0)
                ((void (WINAPI *)(void *))F3_VT(req)[1])(req);     // AddRef
        }

        // the destination descriptor the source read advances ({cursor, +0x18})
        void *dst[2];
        dst[0] = (void *)o[5];
        dst[1] = (void *)o[6];
        DWORD remaining = o[7];
        DWORD offset    = 0;
        while (remaining != 0)
        {
            DWORD chunk = (remaining < 0x100000u) ? remaining : 0x100000u;
            void *chunkHandle = 0;
            void *chunkExtra  = 0;
            readFrom(src, &chunkHandle, dst, (int)offset, 0, (DWORD)chunk,
                     0, &chunkExtra, 0);
            CompositeRequestAppendRequest(req, chunkHandle, chunkExtra);
            offset    += chunk;
            dst[0] = (char *)dst[0] + chunk;
            remaining -= chunk;
            if (chunkHandle != 0)
                ((void (WINAPI *)(void *))F3_VT(chunkHandle)[2])(chunkHandle);
            if (chunkExtra != 0)
                ((void (WINAPI *)(void *))F3_VT(chunkExtra)[2])(chunkExtra);
        }

        // start the request through the request manager (its vt[3])
        void *manager = 0;
        GetRequestManagerSlot(&manager);
        if (manager != 0)
        {
            void *operation = (req != 0) ? (void *)((char *)req + 4) : 0;
            ((void (__thiscall *)(void *, void *))F3_VT(manager)[3])(manager, operation);
        }
        if (req != 0)
            ((void (WINAPI *)(void *))F3_VT(req)[1])(req);         // AddRef
        if (o[9] != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)o[9])[2])((void *)o[9]);
        o[9] = (DWORD)req;
        if (manager != 0)
            ((void (WINAPI *)(void *))F3_VT(manager)[2])(manager); // Release
        if (req != 0)
            ((void (WINAPI *)(void *))F3_VT(req)[2])(req);         // Release
    }

    // the tail: hand the +0x24 member to the caller's out slot, or drop the
    // buffer when the read produced none.
    void *member = (void *)o[9];
    if (member != 0)
    {
        if (outStream != 0)
        {
            *outStream = member;
            ((void (WINAPI *)(void *))F3_VT(member)[1])(member);   // AddRef
        }
        if ((g_VerboseLogFlag & 1) != 0 && g_VerboseLogFn != 0)
            g_VerboseLogFn("ALLOC: #%08x #%08x %d MEM",
                           (DWORD)o[17], (DWORD)o[5], (DWORD)o[7]);
    }
    else
    {
        LHFree((void *)o[5]);
        o[5] = 0; o[6] = 0; o[3] = 0; o[4] = 0;
    }
    return mem;
}


// sub_18A9770 (0x18A9770 - 0x18A97BB) -- open a CMemoryFile over a source
// file: when src is null, null the out slot; otherwise LHAlloc(76), build the
// CMemoryFile from the source (MemoryFileReadFromSource, with a null out slot),
// store the object in the out slot and take a reference.  [NOT byte-identical]
// placement-dependent (the LHAlloc / MemoryFileReadFromSource relative calls).
void *OpenMemoryFile(void **out, void *src, int flag)   // non-static: used cross-file by AudioPackMountRegister (gamemain_banks.cpp)
{
    if (src == 0)
    {
        *out = 0;
        return out;
    }
    void *mem = LHAlloc(76);
    void *r = 0;
    if (mem != 0)
        r = MemoryFileReadFromSource(0, mem, src, flag);
    *out = r;
    if (r != 0)
        MemoryFileAddRef(r);
    return out;
}


// ---- LHVFS::CWin32FileSystem wrapper (48 bytes) -- the global
//  "file-system facade" object the open-setup resolves paths through
//  (created by CreateFileSystemWrapper, stored at g_FileSystemObject).

// Win32FileSystemDtor  (0x18AAC30 - 0x18AAC9A)  -- the LHVFS::
// CWin32FileSystem complete-object dtor body.  It runs from the deleting
// dtor (sub_5AF660, the wrapper vtable's vt[10]) when the refcount drops
// to zero: it releases the three ref-counted members -- the +0x24
// path-description, the +0x28 file-system sub-object, and the +0x2C 32-byte
// CFileManifest -- through each member's own vt[2] (Release), highest
// offset first (the original unwind order); then drops the embedded SSO
// wide-path string's heap buffer (cap at +0x20, data pointer at +0x0C) and
// resets the string fields.  [NOT byte-identical] the member Release
// dispatches and the SSO-buffer free are relative calls, and the free goes
// through the high-VA heap table (dword_2075B24 + 16), so this is a C++
// reimplementation.  The original also swaps the vtable to the base
// CAddRelQueryImp<IFileSystem,...> vtable on exit; the stub frees the object
// right after, so it is never re-dispatched through the old vtable.
static void WINAPI Win32FileSystemDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    int i;
    // release the +0x24 / +0x28 / +0x2C members via each member's vt[2]
    for (i = 11; i >= 9; i--)
    {
        if (o[i] != 0)
        {
            ((void (WINAPI *)(void *))F3_VT((void *)o[i])[2])((void *)o[i]);
            o[i] = 0;
        }
    }
    // drop the embedded SSO wide-path string's heap buffer, then reset it
    if (o[8] >= 8)
        LHFree((void *)o[3]);
    o[8] = 7;                        // +0x20
    o[7] = 0;                        // +0x1C
    *(WORD *)((char *)obj + 0x0C) = 0;  // +0x0C (low word of the data ptr)
}


static void WINAPI Win32FileSystemAddRef(void *obj)
{
    InterlockedIncrement((volatile LONG *)((char *)obj + 4));
}


static void WINAPI Win32FileSystemRelease(void *obj)
{
    DWORD *o = (DWORD *)obj;
    if (InterlockedDecrement((volatile LONG *)(o + 1)) == 0)
    {
        Win32FileSystemDtor(obj);
        LHFree(obj);
    }
}


// forward decls for the 36-byte wide-string helpers (defined further
// below in this file)
extern wchar_t *F3WStringData(F3WString *s);

extern void F3WStringReset(F3WString *s);

extern void F3WStringFree(F3WString *s);

extern void F3WStringClear(F3WString *s);

extern void F3WStringAssign(F3WString *s, const wchar_t *src, unsigned int len);

extern void F3WStringNormalizeSeparators(F3WString *s);

// XApiErrorReport (sub_18C42C0, engine/gamemain_package.cpp) -- the XAPI /
// front-end error-report logger: cdecl (code, hash), returns the final
// InterlockedDecrement result.  See its definition for the walk-through.
extern int XApiErrorReport(int code, int hash);

// the sub_5AF2E0 join + normalize helper: defined further below in this file,
// in the wide-string helper chain (needed by the vt[5] create-directory and,
// non-static, by RegisterAssetLanguages (sub_718250) in engine/gamemain.cpp;
// declared in gamemain_internal.h).
extern F3WString *WideStringJoinNormalize(F3WString *desc, F3WString *out,
                                          F3WString *src);


// sub_56DFD0 (0x56DFD0 - 0x56E023) -- the cached FNV wide-string hash
// (GetWideStringHash): now implemented below with the F3WString family,
// declared in gamemain.h (shared with engine/luavm.cpp).

// (g_VerboseLogFlag / g_VerboseLogFn -- the dword_20B5FA8 / dword_20B5FB0
//  verbose-log pair -- are defined ahead of the CMemoryFile section above.)


// Win32FileSystemGetPath  (0x5AF5E0 - 0x5AF62F)  -- copy the wrapper's
// embedded wide root path (data at +0x0C / SSO, cap at +0x20) into the
// 36-byte out string: reset (cap 7 / len 0 / SSO NUL) then assign.
// [NOT byte-identical] placement-dependent (the F3WStringAssign relative
// call in the original).
static F3WString *WINAPI Win32FileSystemGetPath(void *obj, F3WString *out)
{
    DWORD *o = (DWORD *)obj;
    const wchar_t *src = (o[8] < 8) ? (const wchar_t *)(o + 3)
                                    : (const wchar_t *)o[3];
    F3WStringReset(out);
    F3WStringAssign(out, src, (unsigned int)wcslen(src));
    return out;
}


// Win32FileSystemGetVolumeInfo  (0x18AAB60 - 0x18AAC2E)  -- the
// CWin32FileSystem wrapper's vt[9] method: resolve the root path for
// GetVolumeInformationA.  The wrapper's embedded SSO wide path (cap at
// +0x20, data at +0x0C) is scanned with _wcscspn against ":" (asc_1BF7630);
// when no colon is present the path is a bare relative root and the
// destination is "game:\\", otherwise the path is absolute (an update
// drive) and the destination is "update:\\".  strcpy_s into the 0x104-byte
// ANSI Destination buffer, then GetVolumeInformationA (0x104-byte name /
// FS-name buffers, serial number / max-component-length / flags out-params)
// and its BOOL result is returned.  [NOT byte-identical] placement-
// dependent (the _wcscspn / _strcpy_s / GetVolumeInformationA IAT slots and
// the __security_cookie prologue).
static BOOL WINAPI Win32FileSystemGetVolumeInfo(void *obj)
{
    DWORD *o = (DWORD *)obj;
    const wchar_t *src = (o[8] < 8) ? (const wchar_t *)(o + 3)
                                    : (const wchar_t *)o[3];
    size_t colon = wcscspn(src, L":");
    size_t len = wcslen(src);
    char dest[0x104];
    if (colon == len)
        strcpy_s(dest, 0x104, "game:\\");
    else
        strcpy_s(dest, 0x104, "update:\\");
    char volName[0x104];
    char fsName[0x104];
    DWORD volSerial = 0, maxComponent = 0, fsFlags = 0;
    return GetVolumeInformationA(dest, volName, 0x104, &volSerial,
                                 &maxComponent, &fsFlags, fsName, 0x104);
}


// ---- LHVFS::CWin32File (72 bytes) -- the disk IFile the open (vt[4])
//  builds over the CreateFileW handles: +0x08 read handle, +0x0C write
//  handle, +0x10/+0x14 block words (0x1000 / -0x1000), +0x1C path
//  description (ref), +0x20 file-system sub-object (ref), +0x30/+0x34
//  file position, +0x38 path hash, +0x3C open-mode selector.
//  Win32FileInit  (0x18A3960 - 0x18A39CE)  -- build the 72-byte CWin32File
//  over the caller's LHAlloc'd block: store the CWin32File vtable (the
//  original first stores the base CAddRelQueryImp<IFile,...> vtable, which
//  is immediately overwritten), zero the refcount, store the handles and
//  AddRef the two ref-counted members.  The original takes the write handle
//  (retn 0Ch: the one call site pushes h2 -> +0x0C), the normalized-path
//  hash (GetWideStringHash -> +0x38) and the open mode (-> +0x3C) in its
//  three stack args.  The read-only modes (1/3/4) leave +0x0C at -1 and the
//  read-write modes (0/2/5) set it to the same handle as +0x08, so the dtor's
//  "close only a distinct handle" check skips the second close.  [NOT
//  byte-identical] placement-dependent (the member AddRef dispatches).


//  Win32FileDtor  (0x18A38F0)  -- the CWin32File dtor body (run
//  by the deleting dtor when the refcount drops to zero): CloseHandle the
//  +0x08 read handle, close the +0x0C write handle when it is a distinct
//  handle (not -1), the verbose "CLOSE: ..." line, then Release the +0x20
//  and +0x1C members.  [NOT byte-identical] the member Release dispatches
//  are relative calls.
static void WINAPI Win32FileDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    CloseHandle((HANDLE)o[2]);
    if (o[3] != 0xFFFFFFFF && o[3] != o[2])
        CloseHandle((HANDLE)o[3]);
    if ((g_VerboseLogFlag & 1) != 0 && g_VerboseLogFn != 0)
        g_VerboseLogFn("CLOSE: #%08x #%08x", o[14], (DWORD)obj);
    if (o[8] != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)o[8])[2])((void *)o[8]);
    if (o[7] != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)o[7])[2])((void *)o[7]);
    // the original swaps to the base CAddRelQueryImp<IFile,...> vtable
    // here; the stub release frees the object right after, so it is never
    // re-dispatched through the old vtable.
}


//  Win32FileDeletingDtor  (0x5C1550 - 0x5C1573, 35 B)  -- the CWin32File
//  releasing-deleting dtor (g_Win32FileVtable's vt[11]; its only reference is
//  the vtable slot at 0x1BF7EA8, dispatched by Win32FileRelease (0x5B5740) at
//  refcount 0 with the free flag 1): run the Win32FileDtor body (close the
//  +0x08 / +0x0C handles, the verbose CLOSE log, Release the +0x20 sub-object
//  and the +0x1C path description through their vt[2]), then LHFree the object
//  only when the free flag's bit 0 is set, and return the object pointer.
//  The original is a thiscall + retn 4 hybrid (obj in ECX, one stack arg, the
//  callee pops it); here a two-arg WINAPI (stdcall) free function per the
//  project convention, so the callee pops both stack args and balances the
//  Win32FileRelease vt[11] dispatch (the sibling BasicFolderDeletingDtor
//  0x5C1890 does the same).  A bare-cdecl body here would leave the two
//  pushed args on the stack and corrupt Win32FileRelease's epilogue.
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  Win32FileDtor and the short jz, plus the high-VA heap-table free slot
//  [dword_2075B24+0x10] reached through LHFree).
static void *WINAPI Win32FileDeletingDtor(void *obj, int flag)
{
    Win32FileDtor(obj);
    if ((flag & 1) != 0)
        LHFree(obj);
    return obj;
}


//  sub_5B5700 (0x5B5700) -- CWin32File AddRef (vt[1]).
static LONG WINAPI Win32FileAddRef(void *obj)
{
    return InterlockedIncrement((volatile LONG *)((DWORD *)obj + 1));
}


//  sub_5B5740 (0x5B5740) -- CWin32File Release (vt[2]): decrement the
//  refcount and run the deleting dtor (vt[11]) at zero.
static LONG WINAPI Win32FileRelease(void *obj)
{
    LONG n = InterlockedDecrement((volatile LONG *)((DWORD *)obj + 1));
    if (n == 0 && obj != 0)
        ((void (WINAPI *)(void *, int))F3_VT(obj)[11])(obj, 1);
    return n;
}


//  Win32FileGetFileSize  (0x18A3730 - 0x18A376D)  -- the CWin32File vt[7]
//  method: return the cached file size (the +0x28 low / +0x2C high pair)
//  when it is non-zero; otherwise read it with GetFileSizeEx on the +0x08
//  read handle, cache both words, and return the low word.  thiscall
//  (obj in ECX, no stack args, result DWORD in EAX).  [NOT
//  byte-identical] the E8 GetFileSizeEx import call is placement-dependent.
static DWORD WINAPI Win32FileGetFileSize(void *obj)
{
    DWORD *o = (DWORD *)obj;
    DWORD low = o[10];                       // +0x28 (low)
    if ((low | o[11]) != 0)                  // +0x28/+0x2C -- cached?
        return low;
    LARGE_INTEGER li;
    GetFileSizeEx((HANDLE)o[2], &li);        // +0x08 (read handle)
    o[10] = li.LowPart;
    o[11] = li.HighPart;
    return li.LowPart;
}


//  Win32FileSeekAndTruncate  (0x18A36C0 - 0x18A3727)  -- the CWin32File vt[8]
//  method: seek (FILE_BEGIN) to lDistanceToMove on the +0x0C write handle,
//  truncate it via SetEndOfFile, then record the position (+0x28 low /
//  +0x2C high) and return 0.  E_INVALIDARG (0x80004005) on a -1 handle or
//  a SetFilePointer failure with a non-zero GetLastError.  thiscall + retn 8
//  (obj in ECX, two stack args, callee cleans).  [NOT byte-identical] the
//  E8 SetFilePointer / GetLastError / SetEndOfFile import calls are
//  placement-dependent.
static int WINAPI Win32FileSeekAndTruncate(void *obj, LONG lDistanceToMove,
                                          LONG positionHigh)
{
    DWORD *o = (DWORD *)obj;
    HANDLE h = (HANDLE)o[3];                 // +0x0C (write handle)
    if (h == (HANDLE)0xFFFFFFFF)
        return (int)0x80004005;              // E_INVALIDARG
    LONG high = positionHigh;
    DWORD pos = SetFilePointer(h, lDistanceToMove, &high, FILE_BEGIN);
    if (pos == 0xFFFFFFFF && GetLastError() != 0)
        return (int)0x80004005;              // E_INVALIDARG
    SetEndOfFile(h);
    o[11] = (DWORD)positionHigh;             // +0x2C (high)
    o[10] = (DWORD)lDistanceToMove;          // +0x28 (low)
    return 0;
}


//  Win32FileGetSubobject  (0x18A37A0 - 0x18A37BC)  -- the CWin32File vt[9]
//  method: store the +0x20 sub-object (the file-system sub-object, o[8]) in
//  the caller's out-pointer, AddRef it through its vtable slot 1 (stdcall)
//  when non-null, and return the out-pointer.  thiscall + retn 4 (obj in
//  ECX, one stack arg, callee cleans).  [BYTE-IDENTICAL] no E8 / E9 / 0F 8x /
//  high-VA refs -- the body is the original's exact instruction sequence.
static __declspec(naked) DWORD Win32FileGetSubobject(void *obj)
{
    __asm
    {
        mov eax, [ecx+0x20]      ; the +0x20 sub-object (fsSub)
        push esi
        mov esi, [esp+0x08]      ; arg0 -- the out-pointer
        mov [esi], eax
        test eax, eax
        jz  short f3_win32_sub_skip
        mov ecx, [eax]            ; the sub-object's vtable
        mov edx, [ecx+4]          ; vt[1] (AddRef)
        push eax                  ; the sub-object (stdcall arg)
        call edx
    f3_win32_sub_skip:
        mov eax, esi
        pop esi
        retn 4
    }
}


//  Win32FileGetWidePathPointer  (0x18A36B0 - 0x18A36B4)  -- the CWin32File
//  vt[10] method: return the +0x38 path-hash word (o[14]).  thiscall
//  (obj in ECX, no stack args).  [BYTE-IDENTICAL] no E8 / E9 / 0F 8x /
//  high-VA refs -- the body is the original's exact instruction sequence.
static __declspec(naked) DWORD Win32FileGetWidePathPointer(void *obj)
{
    __asm
    {
        mov eax, [ecx+0x38]
        retn
    }
}


//  Win32FileRead  (0x18A37C0 - 0x18A386E)  -- the CWin32File vt[3] method
//  (Read -- sync path; async request path is a documented dead branch):
//  synchronous path -- ReadFile on the +0x08 read handle at the
//  requested position into the caller's out-slot buffer, and advance the
//  position (+0x30 low / +0x34 high) to lDistanceToMove + nBytes (rebuilt
//  from the argument's position + nBytes, with the carry into the high word).
//  Returns 0 on success, E_INVALIDARG (0x80004005) on a null out-slot, a
//  SetFilePointer failure with a non-zero GetLastError, a ReadFile failure,
//  or a byte-count mismatch.  thiscall + retn 0x14 (obj in ECX, five stack
//  args).  [NOT byte-identical] the ReadFile / SetFilePointer / GetLastError
//  IAT calls are placement-dependent.
//
//  The async path (mode < 2, 0x18A3871) dispatches the file's vt[4]
//  (Win32FileReadRequest) with a fresh request slot, this outBuffer slot as
//  the destination, and the constants 4 / 0 / a6, then requires the request
//  object's vt[4] result to be 1 (releasing the request either way) and
//  advances the position on success.
static int WINAPI Win32FileRead(void *obj, void **outBuffer, LONG positionLow,
                               LONG positionHigh, DWORD nBytes, int a6)
{
    DWORD *o = (DWORD *)obj;
    if (*outBuffer == 0)
        return (int)0x80004005;              // E_INVALIDARG
    if ((DWORD)(o[15]) < 2u)
    {
        void *request = 0;
        ((void (WINAPI *)(void *, void **, void **, LONG, LONG, DWORD,
                          int, int, int))F3_VT(obj)[4])
            (obj, &request, outBuffer, positionLow, positionHigh,
             nBytes, 4, 0, a6);
        if (request == 0)
            return (int)0x80004005;          // E_INVALIDARG
        // the vt[4] completion wait is a thiscall + plain `retn` slot
        // (the original's shape; Win32RequestWaitForCompletion above), so
        // the dispatch is a thiscall cast -- the object in ECX, no stack
        // argument, nothing for the callee to clean.
        int done = ((int (__thiscall *)(void *))F3_VT(request)[4])(request);
        ((void (WINAPI *)(void *))F3_VT(request)[2])(request);   // Release
        if (done != 1)
            return (int)0x80004005;          // E_INVALIDARG
        unsigned int pos = (unsigned int)positionLow + nBytes;
        DWORD carry = pos < (unsigned int)positionLow ? 1u : 0u;
        o[12] = pos;
        o[13] = (DWORD)positionHigh + carry;
        return 0;
    }
    if (positionLow != (LONG)o[12] || positionHigh != (LONG)o[13])
    {
        LONG high = positionHigh;
        DWORD pos = SetFilePointer((HANDLE)o[2], positionLow, &high, FILE_BEGIN);
        if (pos == 0xFFFFFFFF && GetLastError() != 0)
            return (int)0x80004005;          // E_INVALIDARG
    }
    DWORD bytesRead = 0;
    if (!ReadFile((HANDLE)o[2], *outBuffer, nBytes, &bytesRead, 0) ||
        bytesRead != nBytes)
    {
        GetLastError();                       // the original reads it, discards it
        return (int)0x80004005;              // E_INVALIDARG
    }
    unsigned int pos = (unsigned int)positionLow + nBytes;
    DWORD carry = pos < (unsigned int)positionLow ? 1u : 0u;
    o[12] = pos;
    o[13] = (DWORD)positionHigh + carry;
    return 0;
}


//  Win32FileWrite  (0x18A3D30 - 0x18A3FA2)  -- the CWin32File vt[6] method
//  (Write): synchronous path -- SetFilePointer on the +0x0C write handle
//  (when the requested position differs from the current one), then
//  WriteFile of nBytes at the requested position; on success record the
//  position (rebuilt from lDistanceToMove + nBytes, with the carry into the
//  high word) and zero the +0x28/+0x2C words.  E_INVALIDARG (0x80004005) on a
//  -1 write handle or a SetFilePointer failure with a non-zero GetLastError
//  or a WriteFile failure.  thiscall + retn 0x10 (obj in ECX, four stack
//  args).  [NOT byte-identical] the SetFilePointer / GetLastError /
//  WriteFile IAT calls are placement-dependent.
//
//  The async path (mode < 2, 0x18A3E03) is the chunked overlapped-write
//  loop: a CreateEventA event (the "Win32WriteEvent" strcpy is dead -- the
//  original passes lpName 0), min(remaining, 0x400000) per WriteFile with
//  lpNumberOfBytesWritten NULL, ERROR_IO_PENDING retried through
//  GetOverlappedResult (ERROR_MORE_DATA loops again), the position (+0x30 /
//  +0x34) and the buffer pointer advanced per chunk, the +0x28/+0x2C words
//  zeroed on success, and XApiErrorReport(vt[10](obj), err) + the event
//  close on failure.
static int WINAPI Win32FileWrite(void *obj, void **outBuffer, LONG positionLow,
                                 LONG positionHigh, DWORD nBytes)
{
    DWORD *o = (DWORD *)obj;
    HANDLE h = (HANDLE)o[3];                  // +0x0C (write handle)
    if (h == (HANDLE)0xFFFFFFFF)
        return (int)0x80004005;              // E_INVALIDARG
    if ((DWORD)o[15] < 2u)                    // mode
    {
        HANDLE ev = CreateEventA(0, 0, 0, 0);
        if (ev == (HANDLE)0xFFFFFFFF)
        {
            CloseHandle(ev);
            return (int)0x80004005;          // E_INVALIDARG
        }
        void **buf = outBuffer;
        DWORD remaining = nBytes;
        DWORD posLow = (DWORD)positionLow, posHigh = (DWORD)positionHigh;
        int failed = 0;
        DWORD failErr = 0;
        while (remaining != 0 && !failed)
        {
            OVERLAPPED ov;
            ov.hEvent = ev;
            ov.Offset = posLow;
            ov.OffsetHigh = posHigh;
            ov.Internal = 0;
            ov.InternalHigh = 0;
            DWORD chunk = (remaining < 0x400000u) ? remaining : 0x400000u;
            DWORD written = chunk;
            if (!WriteFile(h, *buf, chunk, 0, &ov))
            {
                DWORD err = GetLastError();
                if (err != 0x3E5)            // not ERROR_IO_PENDING
                {
                    failed = 1; failErr = err;
                }
                else
                {
                    for (;;)                 // ERROR_MORE_DATA loops again
                    {
                        if (GetOverlappedResult(h, &ov, &written, 1))
                            break;
                        err = GetLastError();
                        if (err != 0x3E4)
                        {
                            failed = 1; failErr = err;
                            break;
                        }
                    }
                }
            }
            if (failed)
                break;
            remaining -= written;
            DWORD pos = posLow + written;
            DWORD carry = (pos < posLow) ? 1u : 0u;
            posLow = pos;
            posHigh = posHigh + carry;
            *buf = (void *)((char *)(*buf) + written);
            o[12] = posLow;                  // +0x30 (the new position low)
            o[13] = posHigh;                 // +0x34 (the new position high)
        }
        if (failed)
        {
            int hash = ((int (WINAPI *)(void *))F3_VT(obj)[10])(obj);
            XApiErrorReport(hash, (int)failErr);
            CloseHandle(ev);
            return (int)0x80004005;          // E_INVALIDARG
        }
        CloseHandle(ev);
        o[10] = 0;                           // +0x28 (low)
        o[11] = 0;                           // +0x2C (high)
        return 0;
    }
    if (positionLow != (LONG)o[12] || positionHigh != (LONG)o[13])
    {
        LONG high = positionHigh;
        DWORD pos = SetFilePointer(h, positionLow, &high, FILE_BEGIN);
        if (pos == 0xFFFFFFFF && GetLastError() != 0)
            return (int)0x80004005;          // E_INVALIDARG
    }
    DWORD bytesWritten = 0;
    if (!WriteFile(h, *outBuffer, nBytes, &bytesWritten, 0))
    {
        GetLastError();                      // the original reads it, discards it
        return (int)0x80004005;              // E_INVALIDARG
    }
    unsigned int pos = (unsigned int)positionLow + nBytes;
    DWORD carry = pos < (unsigned int)positionLow ? 1u : 0u;
    o[12] = pos;
    o[13] = (DWORD)positionHigh + carry;
    o[10] = 0;                               // +0x28 (low)
    o[11] = 0;                               // +0x2C (high)
    return 0;
}


//  Win32FileReadRequest  (0x18A39D0 - 0x18A3B9F)  -- the CWin32File vt[4]
//  method: the same read as Win32FileRead, but wrapped in an LHVFS request
//  object.  thiscall + retn 0x20 (the object in ECX, eight stack dwords:
//  out handle / destination descriptor / 64-bit offset / size / mode /
//  request-out / extra).  When offset + size runs past GetFileSize, or the
//  vt[3] read fails, or the 28-byte request allocation fails, the out handle
//  is nulled and the position is left alone; otherwise it builds a
//  CWin32CompletedRequest over the destination descriptor + size + extra,
//  publishes its IRequestOperation view (request + 4) into the request-out
//  slot when one was given, stores the request into the caller's out slot
//  (AddRef'd / released around it), records the new position (offset + size)
//  in +0x30 / +0x34 and returns the out slot.
//
//  The mode branch (+0x3C) selects the async LHVFS request path when it is 0
//  or 1 (0x18A3AEC): LHAlloc(408) + Win32AsyncReadRequestCtor (sub_189C0B0,
//  the CWin32Request ctor -- see below), then the same AddRef / publish /
//  keep-alive dance as the synchronous tail except that the publish fallback
//  (no request-out slot) dispatches the +0x1C member's vt[3] with request + 4
//  instead of being skipped.
//  [NOT byte-identical] placement-dependent (the LHAlloc / Win32FileRead /
//  sub_5C1380 / sub_5C1670 / SharedRefAssign calls and the indirect dispatches).

// 0x212300B: byte_212300B -- the CWin32Request range-splitter gate.  Win32-
// RequestSetRange only takes its whole-block fast path while this byte is
// clear; the original ships it 0xFF, so the fast path stays dormant here too.
static unsigned char g_RequestPageAlignFlag = 0xFF;   // 0x212300B

// 0x2122E28: dword_2122E28 -- the process-wide CWin32Request id counter the
// ctor stamps into the new request's +0x184 slot.
static LONG g_RequestSerial = 0;                      // 0x2122E28


//  Win32RequestSetRange  (0x189BD00 - 0x189C046, 838 B)  -- the CWin32Request
//  IRequestOperation vt[9] range splitter, called by the CWin32Request ctor
//  with the request's +0x04 view in ECX and the caller's {begin, end}
//  descriptor in one stack arg (`retn 4`).  It cuts [offset, offset + size)
//  -- the request's own +0xE8 / +0xEC offset and +0xF0 byte count -- into up
//  to four block-aligned segments, LHAlloc-ing a bounce buffer for each
//  unaligned head / tail and counting the segments at +0xD4 (all offsets here
//  are relative to the +0x04 view, i.e. +4 past the object).  Returns 0, or
//  E_INVALIDARG (0x80004005) when the view's +0x21 "already running" byte is
//  set; a zero-length descriptor clears the four segment descriptors instead.
//  The +0x1D..+0x1F flag bytes clear on entry, the +0x1C / +0x22 bytes are the
//  per-segment "bounced" latches, and the tail AddRefs the object once when
//  any of the four segment self-links (+0x34 / +0x48 / +0x5C / +0x70) survived.
//  [NOT byte-identical] placement-dependent (the LHAlloc calls, the high-VA
//  g_RequestPageAlignFlag global and the `and esp, -8` stack re-alignment).
static int WINAPI Win32RequestSetRange(void *view, unsigned int *range)
{
    char *v = (char *)view;
#define SR_D(off)  (*(DWORD *)(v + (off)))
#define SR_B(off)  (*(BYTE *)(v + (off)))
    DWORD  blockSize;
    DWORD  mask;            // ~(blockSize - 1)
    DWORD  offsetLow;       // the request's +0xE8
    DWORD  offsetHigh;      // the request's +0xEC
    DWORD  size;            // the request's +0xF0
    DWORD  rangeLow  = range[0];
    DWORD  rangeHigh = range[1];

    if (rangeLow == 0)
    {
        // the empty descriptor: clear the four segment descriptors
        SR_D(0x74) = 0; SR_D(0x78) = 0; SR_D(0x7C) = 0; SR_D(0x80) = 0;
        SR_D(0x84) = 0; SR_D(0x88) = 0; SR_D(0x8C) = 0; SR_D(0x90) = 0;
        SR_D(0x94) = 0; SR_D(0x98) = 0;
        SR_D(0xB0) = 0; SR_D(0xB4) = 0;
        return 0;
    }
    if (SR_D(0x94) != 0)
        __debugbreak();                         // the original's assert
    if (SR_B(0x21) != 0)
        return (int)0x80004005;                 // E_INVALIDARG -- already running

    offsetLow  = SR_D(0xE4);
    SR_D(0xD0) = 0;                             // the segment count
    SR_B(0x1D) = 0; SR_B(0x1E) = 0; SR_B(0x1F) = 0;
    blockSize  = SR_D(0xD8);
    size       = SR_D(0xEC);
    offsetHigh = SR_D(0xE8);
    SR_D(0x94) = rangeLow;
    mask = ~(blockSize - 1);
    SR_D(0x98) = rangeHigh;

    if (size != 0 && offsetHigh < 0x8000 && blockSize == 0x800
        && g_RequestPageAlignFlag == 0)
    {
        // the whole-block fast path: one segment covering the aligned range
        DWORD aligned = offsetLow & mask;
        DWORD head    = offsetLow - aligned;    // the sub-block head
        DWORD span    = offsetHigh + head;
        SR_D(0xB0) = rangeHigh;
        SR_D(0x70) = (DWORD)(v - 4);            // the object (segment 4)
        SR_D(0x68) = aligned;
        SR_D(0xD0) = 1;
        SR_D(0xCC) = blockSize * (span / blockSize + 1);
        SR_D(0xAC) = rangeLow;
        SR_D(0xBC) = head;
        SR_D(0x6C) = 0;                         // the original's `offsetHigh & 0`
        size = 0;
    }
    else
    {
        SR_D(0x70) = 0;
        if (size != 0)
        {
            DWORD head = offsetLow & (blockSize - 1);
            if (head != 0)
            {
                // segment 2: the unaligned head, bounced through a fresh block
                DWORD aligned = offsetLow & mask;
                DWORD take    = blockSize - head;
                DWORD carry;
                if (size < take)
                    take = size;
                SR_D(0x74) = (DWORD)LHAlloc(blockSize);
                SR_D(0x78) = 0;
                SR_D(0xC0) = take;
                SR_D(0xB8) = SR_D(0x78);
                SR_D(0xB4) = head + SR_D(0x74);
                carry = ((offsetLow + take) < offsetLow) ? 1u : 0u;
                offsetLow  += take;
                offsetHigh += carry;
                rangeLow   += take;
                SR_D(0x34) = (DWORD)(v - 4);
                SR_D(0x2C) = aligned;
                size      -= take;
                SR_D(0xD0) += 1;
                SR_D(0x30) = 0;                 // the original's `offsetHigh & 0`
                goto secondSegment;
            }
        }
        SR_D(0x34) = 0;
    }

secondSegment:
    if (size != 0)
    {
        DWORD aligned = mask & size;
        if (aligned != 0)
        {
            // segment 3: the block-aligned middle of the range
            DWORD probe = rangeLow & 0xFFFFFFFCu;
            DWORD carry;
            SR_D(0x7C) = probe;
            SR_D(0x80) = 0;
            SR_D(0x9C) = rangeLow;
            SR_D(0xA0) = rangeHigh;
            SR_D(0xC4) = aligned;
            if (SR_D(0x7C) < range[0])
            {
                SR_D(0x7C) = (DWORD)LHAlloc(aligned);
                SR_D(0x80) = 0;
                SR_B(0x22) = 1;
            }
            SR_D(0x48) = (DWORD)(v - 4);
            SR_D(0x40) = offsetLow;
            SR_D(0x44) = offsetHigh;
            carry = ((offsetLow + aligned) < offsetLow) ? 1u : 0u;
            offsetLow  += aligned;
            rangeLow   += aligned;
            size       -= aligned;
            SR_D(0xD0) += 1;
            offsetHigh += carry;
            SR_B(0x1C) = 0;
        }
        else
        {
            SR_D(0x48) = 0;
            SR_B(0x1C) = 1;
        }
    }
    else
    {
        SR_D(0x48) = 0;
        SR_B(0x1C) = 1;
    }

    if (size != 0)
    {
        // segment 4: whatever is left, bounced through a fresh block
        SR_D(0x88) = 0;
        SR_D(0x84) = (DWORD)LHAlloc(blockSize);
        SR_D(0xA4) = rangeLow;
        SR_D(0xD0) += 1;
        SR_D(0xA8) = rangeHigh;
        SR_D(0xC8) = size;
        SR_D(0x5C) = (DWORD)(v - 4);
        SR_D(0x54) = offsetLow;
        SR_D(0x58) = offsetHigh;
    }
    else
    {
        SR_D(0x5C) = 0;
    }

    if (SR_D(0x34) != 0 || SR_D(0x48) != 0 || SR_D(0x5C) != 0 || SR_D(0x70) != 0)
        ((void (WINAPI *)(void *))F3_VT(v - 4)[1])(v - 4);   // AddRef the object
#undef SR_D
#undef SR_B
    return 0;
}


//  Win32AsyncReadRequestCtor  (0x189C0B0 - 0x189C2E2, 562 B)  -- the
//  LHVFS::CWin32Request ctor: build the 408-byte async read-request object.
//  userpurge -- the owning CWin32File in EDI, the raw LHAlloc'd block in ESI
//  and six stack args (`retn 18h`): the 64-bit offset (two dwords), the byte
//  count, the caller's 2-word destination descriptor, the mode and the extra
//  word.  Returns the object.
//
//  The +0x00 / +0x04 vtable pair is stacked five words deep in the original (the
//  IRequestOperation base, then the CAddRelQueryImp<IRequest,
//  IRequestOperation,CNULLCompose,CNULLCompose> pair, then the CWin32Request
//  pair) and the first three stores are dead -- only the last pair survives;
//  +0x08 is the request refcount (RequestAddRef / RequestRelease).  +0x0C takes
//  the file (AddRef'd), +0x14 the mode, +0x18 = 0 and +0x1C = 997
//  (ERROR_IO_PENDING -- the request's initial "issued, not complete" status),
//  the +0x20 / +0x24..+0x26 flag bytes clear, the +0x78..+0xD4 segment words
//  and +0xE0 / +0xE4 clear, +0xE8 / +0xEC / +0xF0 take the offset pair and the
//  byte count, +0xF4 takes strcpy_s "CWin32DeviceRequest Event" (a 0x80-byte
//  buffer), +0x174 the CreateEventA(NULL, FALSE, FALSE, NULL) completion event,
//  +0x178..+0x180 clear, +0x184 the process-wide request-id counter
//  (InterlockedIncrement over dword_2122E28) and +0x188 the extra word.
//  +0xD8 / +0xDC then mirror the file's +0x08 / +0x10 members (the read handle
//  and the block size), the file's +0x20 sub-object is AddRef'd twice, the
//  previous +0xE4 content Released, the new one stored and Released again (one
//  reference retained), +0x10 takes the file's +0x18 word plus (offset >> 1),
//  and Win32RequestSetRange (sub_189BD00) cuts the byte range into the segment
//  list.  +0x18C takes GetTickCount() and +0x190 / +0x194 are both -1 (the
//  "no completion stamp yet" pair).
//  [NOT byte-identical] placement-dependent (the _strcpy_s / CreateEventA /
//  GetTickCount / InterlockedIncrement IAT slots, the high-VA vtable refs, the
//  high-VA g_RequestSerial global and the indirect vt[1] / vt[2] dispatches).
static void *Win32AsyncReadRequestCtor(void *file, void *rawObj,
                                       int offsetLow, int offsetHigh,
                                       int nBytes, void *dst, int mode,
                                       int extra)
{
    DWORD *o  = (DWORD *)rawObj;
    BYTE  *b  = (BYTE *)rawObj;
    int    i;

    // the five stacked vtable words -- the first three are dead stores
    o[1] = kIRequestOperationVftable;
    o[0] = kAddRelQueryRequestVftable;
    o[1] = kAddRelQueryRequestVftable0;
    o[2] = 0;                                    // +0x08 the request refcount
    o[0] = (DWORD)g_Win32RequestVtable;          // +0x00 (original 0x1BF8D88)
    o[1] = (DWORD)g_Win32RequestOperationVtable; // +0x04 (original 0x1BF8DC4)

    o[3] = (DWORD)file;                          // +0x0C the owning file
    if (file != 0)
        ((void (WINAPI *)(void *))F3_VT(file)[1])(file);        // AddRef

    o[5] = (DWORD)mode;                          // +0x14
    o[6] = 0;                                    // +0x18
    o[7] = 997;                                  // +0x1C (ERROR_IO_PENDING)
    b[0x20] = 0; b[0x24] = 0; b[0x25] = 0; b[0x26] = 0;
    for (i = 30; i <= 53; ++i)                   // +0x78..+0xD4 the segments
        o[i] = 0;
    o[56] = 0; o[57] = 0;                        // +0xE0 / +0xE4
    o[58] = (DWORD)offsetLow;                    // +0xE8
    o[59] = (DWORD)offsetHigh;                   // +0xEC
    o[60] = (DWORD)nBytes;                       // +0xF0
    strcpy_s((char *)rawObj + 0xF4, 0x80, "CWin32DeviceRequest Event");
    *(HANDLE *)((char *)rawObj + 0x174) =
        CreateEventA(NULL, FALSE, FALSE, NULL);  // +0x174 the completion event
    o[94] = 0; o[95] = 0; o[96] = 0;             // +0x178..+0x180
    o[97] = (DWORD)InterlockedIncrement(&g_RequestSerial);   // +0x184 the id
    o[98] = (DWORD)extra;                        // +0x188

    o[54] = ((DWORD *)file)[2];                  // +0xD8 (the file's read handle)
    o[55] = ((DWORD *)file)[4];                  // +0xDC (the file's block size)
    {
        // the file's +0x20 sub-object: AddRef'd twice, swapped into +0xE4 past
        // the previous content, then Released once (one reference retained)
        void *sub = (void *)((DWORD *)file)[8];
        if (sub != 0)
        {
            ((void (WINAPI *)(void *))F3_VT(sub)[1])(sub);     // AddRef
            ((void (WINAPI *)(void *))F3_VT(sub)[1])(sub);     // AddRef
        }
        if (o[57] != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)o[57])[2])((void *)o[57]);
        o[57] = (DWORD)sub;                      // +0xE4
        if (sub != 0)
            ((void (WINAPI *)(void *))F3_VT(sub)[2])(sub);     // Release
    }
    o[4] = ((DWORD *)file)[6] + ((unsigned int)offsetLow >> 1);   // +0x10

    Win32RequestSetRange((void *)((char *)rawObj + 4), (unsigned int *)dst);

    o[99]  = (DWORD)GetTickCount();              // +0x18C
    o[100] = (DWORD)-1;                          // +0x190
    o[101] = (DWORD)-1;                          // +0x194
    return rawObj;
}


//  WINAPI (the callee cleans the 9 stack words): the Win32FileRead vt[4]
//  dispatch casts this slot `void (WINAPI *)(...)` with nine arguments --
//  the original's thiscall + `retn 0x20` cleans its eight stack arguments,
//  so under the project's self-first convention the body must clean all 36
//  bytes too.  The plain-cdecl body leaked the 36 bytes per call and the
//  caller's `request` local read 36 bytes low (the crash-#47 fault).
static void *WINAPI Win32FileReadRequest(void *obj, void **outHandle, void **dst,
                                  int offsetLow, int offsetHigh, DWORD nBytes,
                                  int mode, void **requestOut, int extra)
{
    DWORD *o = (DWORD *)obj;
    // the original's 64-bit offset + size with the carry into the high word
    DWORD  endPos  = (DWORD)offsetLow + nBytes;
    DWORD  carry   = (endPos < (DWORD)offsetLow) ? 1u : 0u;
    DWORD  endHigh = (DWORD)offsetHigh + carry;
    if (endHigh > 0 || endPos > Win32FileGetFileSize(obj))
    {
        *outHandle = 0;                          // the range runs off the end
        return outHandle;
    }
    if (requestOut != 0)
        *requestOut = 0;
    void *request = 0;

    if ((DWORD)o[15] == 0 || (DWORD)o[15] == 1)
    {
        // the async LHVFS request path: the CWin32Request ctor over a
        // 408-byte block, then the AddRef / publish / keep-alive dance.
        void *raw = LHAlloc(408);
        void *areq = (raw != 0)
            ? Win32AsyncReadRequestCtor(obj, raw, offsetLow, offsetHigh,
                                        (int)nBytes, dst, mode, extra)
            : 0;
        if (areq == 0)
        {
            *outHandle = 0;
            return outHandle;
        }
        ((void (WINAPI *)(void *))F3_VT(areq)[1])(areq);            // AddRef
        if (requestOut != 0)
            RequestPublishOperation(&areq, requestOut);
        else if (o[7] != 0)
            ((void (__thiscall *)(void *, void *))F3_VT((void *)o[7])[3])(
                (void *)o[7], (void *)((char *)areq + 4));
        ((void (WINAPI *)(void *))F3_VT(areq)[1])(areq);            // AddRef
        void *keep = areq;
        ((void (WINAPI *)(void *))F3_VT(areq)[2])(areq);            // Release
        o[12] = endPos;                            // +0x30 (the new position low)
        o[13] = endHigh;                           // +0x34 (the new position high)
        *outHandle = keep;
        if (keep != 0)
        {
            ((void (WINAPI *)(void *))F3_VT(keep)[1])(keep);   // AddRef
            ((void (WINAPI *)(void *))F3_VT(keep)[2])(keep);   // Release
        }
        return outHandle;
    }

    if (Win32FileRead(obj, dst, (LONG)offsetLow, (LONG)offsetHigh,
                      nBytes, extra) < 0)
    {
        *outHandle = 0;
        return outHandle;
    }
    void *raw = LHAlloc(28);
    if (raw != 0)
        request = Win32CompletedRequestCtor(raw, dst, (int)nBytes, extra);
    if (request == 0)
    {
        *outHandle = 0;
        return outHandle;
    }
    ((void (WINAPI *)(void *))F3_VT(request)[1])(request);          // AddRef
    if (requestOut != 0)
        RequestPublishOperation(&request, requestOut);
    void *keep = 0;
    SharedRefAssign(&keep, &request);          // sub_5B56A0: keep one reference
    ((void (WINAPI *)(void *))F3_VT(request)[2])(request);          // Release

    o[12] = endPos;                            // +0x30 (the new position low)
    o[13] = endHigh;                           // +0x34 (the new position high)
    *outHandle = keep;
    request = keep;
    if (request != 0)
    {
        ((void (WINAPI *)(void *))F3_VT(request)[1])(request);   // AddRef
        ((void (WINAPI *)(void *))F3_VT(request)[2])(request);   // Release
    }
    return outHandle;
}


//  The scatter request's 8-byte page list lives at request + 0x198: a 4-byte
//  LHAlloc'd allocator cell at +0x198 (its first word points back at +0x198
//  itself) followed by the {begin, end, capEnd} triple at +0x1A4 / +0x1A8 /
//  +0x1AC.  The elements are plain {lo, hi} pairs (no refcounts) -- one per
//  4K destination page plus a terminating {0, 0} pair.
//
//  sub_5C4E90 (0x5C4E90 - 0x5C4F3B) -- reserve at least `count` element slots
//  (thiscall: the list base in ESI, the count on the stack): when the buffer
//  already holds `count` slots it is left alone; otherwise LHAlloc(8 * count)
//  (sub_5C5720, bad_alloc above 0xFFFFFFFF / 8), plain-copy the live elements
//  (sub_5C56B0), free the old buffer through the heap table
//  ([dword_2075AE4 + 0x10] -- the LHFreeCore idiom) and re-point the triple
//  (the new capacity end is 8 * count past the new buffer).  The original
//  throws std::length_error (sub_1_5C51D0) above 0x1FFFFFFF slots -- the only
//  caller passes span / 4096 + 1, so that check is dropped here.
//
//  sub_5C4F70 (0x5C4F70 - 0x5C4FD8) -- push_back one {lo, hi} pair (thiscall:
//  the list base in EDI, the pair pointer on the stack, `retn 4`): while the
//  live count stays below the capacity it stores the pair at the end word and
//  advances it; on a full buffer it grows through sub_1_5C5090 -> sub_1_5C5350
//  with the "new capacity = cap + cap / 2, never below used + 1" rule (the
//  same policy as VectorPushBackElement above), copies the live elements and
//  frees the old buffer before storing the pair.
//
//  Both are modelled inline here over the {begin, end, capEnd} triple rather
//  than transcribed through the sub_1_5C5350 insert chain.  [NOT
//  byte-identical] placement-dependent (the LHAlloc / LHFreeCore calls).
static void ScatterPageListReserve(void *list, unsigned int count)
{
    DWORD *L = (DWORD *)list;                 // L[3] begin / L[4] end / L[5] capEnd
    unsigned int cap  = (L[3] != 0) ? ((L[5] - L[3]) >> 3) : 0u;
    unsigned int used = (L[3] != 0) ? ((L[4] - L[3]) >> 3) : 0u;
    void *buf;
    DWORD *dst;
    const DWORD *src;
    unsigned int k;

    if (cap >= count)
        return;
    buf = LHAlloc(8u * count);                // sub_1_5C5720
    dst = (DWORD *)buf;
    src = (const DWORD *)L[3];
    for (k = 0; k < used; ++k)                // sub_1_5C56B0: plain copy
    {
        if (dst == 0)
            break;        // the alloc failed: the original still re-points at null
        dst[0] = src[0];
        dst[1] = src[1];
        dst += 2;
        src += 2;
    }
    LHFreeCore((void *)L[3]);                 // the [dword_2075AE4+0x10] free slot
    L[3] = (DWORD)buf;
    L[4] = (DWORD)buf + 8u * used;
    L[5] = (DWORD)buf + 8u * count;
}


static void ScatterPageListPushBack(void *list, unsigned int lo, unsigned int hi)
{
    DWORD *L = (DWORD *)list;
    unsigned int cap  = (L[3] != 0) ? ((L[5] - L[3]) >> 3) : 0u;
    unsigned int used = (L[3] != 0) ? ((L[4] - L[3]) >> 3) : 0u;
    DWORD *end;

    if (used >= cap)
    {
        // grow (sub_1_5C5090 -> sub_1_5C5350): new capacity = cap + cap / 2,
        // never below used + 1
        unsigned int newCap = cap + (cap >> 1);
        void *buf;
        DWORD *dst;
        const DWORD *src;
        unsigned int k;
        if (newCap < used + 1u)
            newCap = used + 1u;
        buf = LHAlloc(8u * newCap);
        dst = (DWORD *)buf;
        src = (const DWORD *)L[3];
        for (k = 0; k < used; ++k)
        {
            if (dst == 0)
                break;
            dst[0] = src[0];
            dst[1] = src[1];
            dst += 2;
            src += 2;
        }
        LHFreeCore((void *)L[3]);
        L[3] = (DWORD)buf;
        L[4] = (DWORD)buf + 8u * used;
        L[5] = (DWORD)buf + 8u * newCap;
    }
    end = (DWORD *)L[4];
    if (end != 0)
    {
        end[0] = lo;
        end[1] = hi;
    }
    L[4] = (DWORD)end + 8u;
}


//  Win32ScatterRequestCtor  (0x189C2F0 - 0x189C638)  -- the 456-byte
//  LHVFS::CWin32ScatterRequest ctor (userpurge: the scatter-entry vector in
//  EAX, the extra word in ECX, the raw block / file / mode on the stack,
//  `retn 0Ch`).  It first drives the CWin32Request ctor Win32AsyncReadRequestCtor
//  (sub_189C0B0) over the raw block with a zeroed {0, 0} destination
//  descriptor (offset 0 / size 0) -- the base half of the object is built in
//  place and the result discarded -- then installs the CWin32ScatterRequest
//  vtable pair (kCWin32ScatterRequestVftable / kCWin32ScatterRequestVftable0)
//  and initialises the +0x198 page list (the self-linked 4-byte allocator cell
//  plus the zeroed {begin, end, capEnd} triple at +0x1A4..+0x1AC).
//
//  It then coalesces the scatter-entry vector -- entries of 16 bytes
//  ({dst pair, offset, size}, walked from the vector's +0x0C current pointer
//  to its +0x10 end pointer) -- from the first entry: while each next entry's
//  offset equals the running end the span grows, and a gap (or an empty
//  vector) leaves the request unspanned and returns the object as-is.  On a
//  fully contiguous run it records span = end - firstOffset at +0xF0 (the
//  CWin32Request byte-count word), adds firstOffset >> 1 to the +0x10
//  alignment word, stores the first offset at +0x1B8 (with +0x1BC = 0),
//  CreateEventA(NULL, FALSE, FALSE, NULL) into +0x1C0 (a null event also
//  returns early), reserves (span >> 12) + 1 page-list slots and pushes one
//  sign-extended {dst + k * 0x1000, sign} pair per 4K page of every entry
//  whose size is non-zero, finishing with the terminating {0, 0} pair.  The
//  original passes the scatter-entry vector in EAX, the extra word in ECX,
//  the raw block in the first stack slot, the file in the second and the mode
//  in the third.  [NOT byte-identical] placement-dependent (the LHAlloc /
//  CreateEventA IAT / helper calls and the high-VA vtable refs).
static void *Win32ScatterRequestCtor(void *rawObj, void *entries, int extra,
                                     void *file, int mode)
{
    DWORD *o = (DWORD *)rawObj;
    DWORD *ev;
    DWORD *cur;
    DWORD *end;
    DWORD *it;
    DWORD firstOffset;
    DWORD runningEnd;
    HANDLE completion;

    // the base half: the CWin32Request ctor over the raw block with a zeroed
    // {0, 0} destination descriptor -- the result is discarded
    {
        DWORD dstDesc[2];
        dstDesc[0] = 0;
        dstDesc[1] = 0;
        Win32AsyncReadRequestCtor(file, rawObj, 0, 0, 0, (void *)dstDesc,
                                  mode, extra);
    }

    // the scatter vtable pair (the base pair installed by the ctor above is
    // overwritten)
    o[0] = kCWin32ScatterRequestVftable;      // +0x00 (original 0x1BF8DF4)
    o[1] = kCWin32ScatterRequestVftable0;     // +0x04 (original 0x1BF8E34)

    // the +0x198 page list: the self-linked 4-byte allocator cell plus the
    // zeroed {begin, end, capEnd} triple
    {
        void **list = (void **)((char *)rawObj + 0x198);
        void *cell = LHAlloc(4);
        if (cell != 0)
            *((DWORD *)cell) = (DWORD)list;   // the back-pointer
        *list = cell;
        ((DWORD *)list)[3] = 0;               // +0x1A4 (begin)
        ((DWORD *)list)[4] = 0;               // +0x1A8 (end)
        ((DWORD *)list)[5] = 0;               // +0x1AC (capEnd)
    }

    // coalesce the contiguous entries; an empty vector or a gap between two
    // entries leaves the request unspanned
    ev  = (DWORD *)entries;                   // ev[3] current / ev[4] end
    cur = (DWORD *)ev[3];
    end = (DWORD *)ev[4];
    if (cur == end)
        return rawObj;
    firstOffset = cur[2];
    runningEnd  = cur[2] + cur[3];
    for (it = cur + 4; it != end; it += 4)
    {
        if (it[2] != runningEnd)
            return rawObj;                    // a gap: stop coalescing
        runningEnd = it[2] + it[3];
    }

    // record the coalesced span
    o[4]   += firstOffset >> 1;               // +0x10 (the alignment word)
    o[60]   = runningEnd - firstOffset;       // +0xF0 (the span)
    o[110]  = firstOffset;                    // +0x1B8
    o[111]  = 0;                              // +0x1BC

    completion = CreateEventA(NULL, FALSE, FALSE, NULL);
    o[112] = (DWORD)completion;               // +0x1C0
    if (completion == 0)
        return rawObj;

    // prime the page list: reserve (span >> 12) + 1 slots, then one
    // sign-extended {dst + k * 0x1000, sign} pair per 4K page of every entry
    // with a non-zero size, and the terminating {0, 0} pair
    {
        void **list = (void **)((char *)rawObj + 0x198);
        ScatterPageListReserve((void *)list,
                               (((runningEnd - firstOffset) >> 12)) + 1u);
        for (it = cur; it != end; it += 4)
        {
            DWORD offset = it[2];
            DWORD size   = it[3];
            DWORD pages;
            DWORD k;
            if (offset < offset + size)       // a non-zero, non-wrapping size
            {
                pages = ((size - 1u) >> 12) + 1u;
                for (k = 0; k < pages; ++k)
                {
                    int v = (int)((DWORD)it[0] + k * 4096u);
                    ScatterPageListPushBack((void *)list,
                                            (unsigned int)v,
                                            (unsigned int)(v >> 31));
                }
            }
        }
        ScatterPageListPushBack((void *)list, 0u, 0u);
    }
    return rawObj;
}


// ---- the 4-byte-element request list.  The CBasicScatterRequest sub-request
// list is the same std::vector family as the two above, but its elements are
// single IRequest pointers and the vector base sits at +0x10 of the object with
// the self-linked 4-byte allocator cell in its first word: [+0x00] the cell,
// [+0x0C] begin, [+0x10] end and [+0x14] capacity end (the +0x04 / +0x08 words
// are never touched).  The original is sub_5C2DD0 (reserve), sub_5C2ED0
// (push_back) and sub_5C3200 (the teardown); the push_back growth rule is the
// family's usual "cap + cap / 2, never below used + 1" (sub_5C3500).  All three
// are modelled inline over the {begin, end, capEnd} triple, exactly as for the
// VectorPushBackElement / ScatterPageList families above.


// sub_5C2DD0 (0x5C2DD0 - 0x5C2E87) -- reserve at least `count` request-list
// slots (the vector base in ESI, the count in one stack arg, `retn 4`).  When
// the buffer already holds `count` slots it is left alone; otherwise it
// LHAllocs 4 * count bytes (sub_5C38F0), copy-constructs the live elements into
// it (sub_5C3CE0 -- a plain store plus an AddRef per element), destroys them in
// the old buffer (sub_5C31E0 -- a Release per element), frees the old buffer
// through the heap table ([dword_2075AE4 + 0x10] -- the LHFreeCore idiom) and
// re-points begin / end / capacity end.  The length_error throw above
// 0x3FFFFFFF slots is dropped (unreachable).  [NOT byte-identical]
// placement-dependent (the LHAlloc / LHFreeCore calls).
static void SubRequestListReserve(void **vec, unsigned int count)
{
    void *begin  = vec[3];
    void *end    = vec[4];
    void *capEnd = vec[5];
    unsigned int cap  = (begin != 0)
        ? ((unsigned int)((char *)capEnd - (char *)begin) >> 2) : 0u;
    unsigned int used = (begin != 0)
        ? ((unsigned int)((char *)end - (char *)begin) >> 2) : 0u;
    void *base;
    void **dst;
    void *const *src;

    if (cap >= count)
        return;

    base = LHAlloc(4u * count);               // sub_5C38F0
    dst  = (void **)base;
    src  = (void *const *)begin;
    while (src != (void *const *)end)         // sub_5C3CE0: store + AddRef
    {
        void *item = (void *)*src;
        if (dst != 0)
        {
            *dst = item;
            if (item != 0)
                ((void (WINAPI *)(void *))F3_VT(item)[1])(item);
        }
        ++src;
        ++dst;
    }
    if (begin != 0)
    {
        void **p = (void **)begin;            // sub_5C31E0: Release each
        void *const *e = (void *const *)end;
        while (p != e)
        {
            if (p[0] != 0)
                ((void (WINAPI *)(void *))F3_VT(p[0])[2])(p[0]);
            ++p;
        }
        LHFreeCore(begin);                    // the heap-table free slot
    }
    vec[5] = (char *)base + 4u * count;       // capacity end
    vec[4] = (char *)base + 4u * used;        // end
    vec[3] = base;                            // begin
}


// sub_5C2ED0 (0x5C2ED0 - 0x5C2F3E) -- push_back one request pointer (the value
// taken by address, `retn 4`).  With room left it stores the pointer at the end
// word, AddRefs it through its vt[1] and advances the end word; when the buffer
// is full it goes through the growth path (sub_5C30E0 -> sub_5C3500), modelled
// here with the family's "new capacity = cap + cap / 2, never below
// used + 1" rule.  [NOT byte-identical] placement-dependent (the LHAlloc /
// LHFreeCore calls).
static void SubRequestListPushBack(void **vec, void *const *value)
{
    void *begin  = vec[3];
    void *end    = vec[4];
    void *capEnd = vec[5];
    unsigned int cap  = (begin != 0)
        ? ((unsigned int)((char *)capEnd - (char *)begin) >> 2) : 0u;
    unsigned int used = (begin != 0)
        ? ((unsigned int)((char *)end - (char *)begin) >> 2) : 0u;
    void *item = (void *)*value;

    if (used < cap)
    {
        void **slot = (void **)end;
        if (slot != 0)
        {
            *slot = item;
            if (item != 0)
                ((void (WINAPI *)(void *))F3_VT(item)[1])(item);   // AddRef
        }
        vec[4] = (char *)end + 4;
        return;
    }

    unsigned int newCap = cap + (cap >> 1);
    if (newCap < used + 1u)
        newCap = used + 1u;
    {
        void *base = LHAlloc(4u * newCap);
        void **dst;
        void *const *src;
        unsigned int k;
        dst = (void **)base;
        src = (void *const *)begin;
        for (k = 0; k < used; ++k)            // sub_5C3CE0: store + AddRef
        {
            void *old = (void *)*src;
            if (dst != 0)
            {
                *dst = old;
                if (old != 0)
                    ((void (WINAPI *)(void *))F3_VT(old)[1])(old);
            }
            ++src;
            ++dst;
        }
        if (dst != 0)
        {
            *dst = item;
            if (item != 0)
                ((void (WINAPI *)(void *))F3_VT(item)[1])(item);
        }
        if (begin != 0)
        {
            void **p = (void **)begin;
            void *const *e = (void *const *)end;
            while (p != e)
            {
                if (p[0] != 0)
                    ((void (WINAPI *)(void *))F3_VT(p[0])[2])(p[0]);
                ++p;
            }
            LHFreeCore(begin);
        }
        vec[3] = base;
        vec[4] = (char *)base + 4u * (used + 1u);
        vec[5] = (char *)base + 4u * newCap;
    }
}


// sub_5C3200 (0x5C3200 - 0x5C3257) -- tear the request list down: Release every
// live element (its vt[2]), free the buffer through the heap table and clear
// the {begin, end, capacity end} triple.  [NOT byte-identical] placement-
// dependent (the LHFreeCore call).
static void SubRequestListClear(void **vec)
{
    void *begin = vec[3];
    if (begin != 0)
    {
        void **p = (void **)begin;
        void *const *end = (void *const *)vec[4];
        while (p != end)
        {
            if (p[0] != 0)
                ((void (WINAPI *)(void *))F3_VT(p[0])[2])(p[0]);
            ++p;
        }
        LHFreeCore(begin);
    }
    vec[3] = 0;
    vec[4] = 0;
    vec[5] = 0;
}


// the CWin32File vt[4] request-wrapped read (Win32FileReadRequest) -- the same
// thiscall + retn 0x20 shape as SrcFileReadFn above.
typedef void *(__thiscall *FileReadRequestFn)(void *, void **, void **, int, int,
                                              DWORD, int, void **, int);


//  BasicScatterRequestCtor  (0x18A18F0 - 0x18A1A6D)  -- the 48-byte
//  LHVFS::CBasicScatterRequest ctor, the no-scatter-support half of
//  Win32FileCreateScatterRequest (userpurge: the CWin32File in EAX, the
//  scatter-entry vector in ECX, the raw block / the mode / the extra word on
//  the stack, `retn 0Ch`).
//
//  It stacks the vtable pair five words deep exactly as the CWin32Request ctor
//  above does -- the IRequestOperation base (0x1BC8550), the
//  CAddRelQueryImp<IRequest,IRequestOperation,CNULLCompose,CNULLCompose> pair
//  (0x1BC84DC / 0x1BC84AC) with the +0x08 request refcount zeroed, then the
//  CBasicScatterRequest pair (g_CBasicScatterRequestVtable /
//  g_CBasicScatterRequestOperationVtable, the originals 0x1BF8084 / 0x1BF80C0)
//  -- only the last pair survives.  +0x0C takes the AddRef'd file, +0x10 the
//  self-linked 4-byte allocator cell of the sub-request list (the zeroed
//  {begin, end, capEnd} triple at +0x1C..+0x24), +0x28 the mode and +0x2C = 0.
//  It then reserves one sub-request slot per scatter entry (SubRequestListReserve,
//  sub_5C2DD0) and drives the file's vt[4] (Win32FileReadRequest) once per
//  16-byte entry ({dst pair, offset, size}) with
//  (out handle, &dst pair, offset, 0, size, mode, 0, extra), pushing every
//  created request into that list -- the push AddRefs it -- and dropping the
//  caller's own reference straight after.  Returns the object.
//  [NOT byte-identical] placement-dependent (the LHAlloc / SubRequestList*
//  helper calls, the high-VA vtable refs and the indirect vt[1] / vt[4]
//  dispatches; the original's __invalid_parameter_noinfo iterator checks are
//  dropped).
static void *BasicScatterRequestCtor(void *file, void *entries, void *rawObj,
                                     int mode, int extra)
{
    DWORD *o    = (DWORD *)rawObj;
    DWORD *ev   = (DWORD *)entries;           // ev[3] current / ev[4] end
    DWORD *it;
    void **list = (void **)((char *)rawObj + 0x10);

    // the five stacked vtable words -- the first three are dead stores
    o[1] = kIRequestOperationVftable;                 // +0x04 (0x1BC8550)
    o[0] = kAddRelQueryRequestVftable;                // +0x00 (0x1BC84DC)
    o[1] = kAddRelQueryRequestVftable0;               // +0x04 (0x1BC84AC)
    o[2] = 0;                                         // +0x08 the refcount
    o[0] = (DWORD)g_CBasicScatterRequestVtable;       // +0x00 (original 0x1BF8084)
    o[1] = (DWORD)g_CBasicScatterRequestOperationVtable;  // +0x04 (original 0x1BF80C0)

    o[3] = (DWORD)file;                               // +0x0C the owning file
    if (file != 0)
        ((void (WINAPI *)(void *))F3_VT(file)[1])(file);        // AddRef

    // the +0x10 sub-request list: the self-linked 4-byte allocator cell plus
    // the zeroed {begin, end, capEnd} triple
    {
        void *cell = LHAlloc(4);
        if (cell != 0)
            *((DWORD *)cell) = (DWORD)list;           // the back-pointer
        list[0] = cell;
        list[3] = 0;                                  // +0x1C (begin)
        list[4] = 0;                                  // +0x20 (end)
        list[5] = 0;                                  // +0x24 (capEnd)
    }
    o[10] = (DWORD)mode;                              // +0x28
    o[11] = 0;                                        // +0x2C

    // one sub-request slot per scatter entry, then the per-entry request-wrapped
    // read
    FileReadRequestFn readRequest =
        (FileReadRequestFn)F3_VT(file)[4];
    SubRequestListReserve(list, ((unsigned int)((char *)ev[4] - (char *)ev[3])) >> 4);
    for (it = (DWORD *)ev[3]; it != (DWORD *)ev[4]; it += 4)
    {
        void *dstDesc[2];
        void *request = 0;
        dstDesc[0] = (void *)it[0];                   // the destination pair
        dstDesc[1] = (void *)it[1];
        readRequest(file, &request, dstDesc, (int)it[2], 0, (DWORD)it[3],
                    mode, 0, extra);
        SubRequestListPushBack(list, &request);       // the push AddRefs it
        if (request != 0)
            ((void (WINAPI *)(void *))F3_VT(request)[2])(request);   // Release
    }
    return rawObj;
}


// sub_5C2D00 (0x5C2D00 - 0x5C2D23) -- the LHVFS::CBasicScatterRequest deleting
// dtor (the vt[13] slot the shared RequestRelease runs when the request
// refcount hits zero).  It first runs the sub_18A18A0 teardown: swap the vtable
// pair to the CBasicScatterRequest pair, tear the +0x10 sub-request list down
// (SubRequestListClear, sub_5C3200), free the +0x10 allocator cell through the
// heap table, Release the +0x0C file through its vt[2], then swap the pair back
// to the CAddRelQueryImp base; the object block itself is freed through the
// same heap-table slot when the caller's free flag is set.  thiscall + retn 4
// (the free flag on the stack, the callee pops it -- the project's 2-argument
// stdcall convention).
// [NOT byte-identical] placement-dependent (the relative call, the high-VA
// vtable refs and the heap-table frees).
static void WINAPI BasicScatterRequestDeletingDtor(void *obj, int freeFlag)
{
    DWORD *o = (DWORD *)obj;

    // sub_18A18A0
    o[0] = kCBasicScatterRequestVftable;              // +0x00 (0x1BF8084)
    o[1] = kCBasicScatterRequestVftable0;             // +0x04 (0x1BF80C0)
    SubRequestListClear((void **)((char *)obj + 0x10));
    if (o[4] != 0)
        LHFreeCore((void *)o[4]);                     // the +0x10 cell
    if (o[3] != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)o[3])[2])((void *)o[3]);
    o[0] = kAddRelQueryRequestVftable;                // +0x00 (0x1BC84DC)
    o[1] = kAddRelQueryRequestVftable0;               // +0x04 (0x1BC84AC)

    if ((freeFlag & 1) != 0)
        LHFreeCore(obj);
}


//  Win32FileCreateScatterRequest  (0x18A3BA0 - 0x18A3D22)  -- the CWin32File
//  vt[5] scatter-request creator.  thiscall + retn 0x14 (the object in ECX,
//  five stack dwords: out handle / scatter-entry vector / mode /
//  operation-out / extra).  Unless the mode selector (+0x3C) is exactly 4
//  it nulls the out handle and returns.  On the mode-4 path it
//  clears the operation-out slot, AddRefs the +0x20 fs sub-object, dispatches
//  its vt[7] scatter-support query and Releases it; when the query is set it
//  builds the 456-byte CWin32ScatterRequest (Win32ScatterRequestCtor), else
//  the 48-byte CBasicScatterRequest (BasicScatterRequestCtor) over the entry
//  vector.  It then runs the keep-alive dance (AddRef the request twice, add
//  an AddRef on the IRequestOperation view at request + 4, drop one request
//  reference), publishes the operation view into the caller's operation-out
//  slot when one was given (AddRef'd) else into the +0x1C member's vt[3]
//  (the original faults on a null +0x1C member here; guarded), resets the
//  file position (+0x30 / +0x34 := 0), stores the request into the out slot
//  (AddRef'd, with the operation view and the extra request reference
//  Released around it) and returns the out slot.  [NOT byte-identical]
//  placement-dependent (the LHAlloc / ctor calls and the indirect vtable
//  dispatches).
static void *Win32FileCreateScatterRequest(void *obj, void **outHandle,
                                           void *entries, int mode,
                                           void **operationOut, int extra)
{
    DWORD *o = (DWORD *)obj;
    if ((DWORD)o[15] != 4)
    {
        *outHandle = 0;                          // not the mode-4 selector
        return outHandle;
    }
    if (operationOut != 0)
        *operationOut = 0;

    // the +0x20 fs sub-object (Win32FileGetSubobject's member): AddRef,
    // query its vt[7] scatter-support flag, Release.  The original
    // dispatches vt[7] / vt[2] even with a null sub-object (fault);
    // guarded here (the query stays 0).
    void *sub = (void *)o[8];
    int scatter = 0;
    if (sub != 0)
    {
        ((void (WINAPI *)(void *))F3_VT(sub)[1])(sub);   // AddRef
        scatter = ((int (__thiscall *)(void *))F3_VT(sub)[7])(sub);
        ((void (WINAPI *)(void *))F3_VT(sub)[2])(sub);   // Release
    }

    // build the scatter request: the Win32 scatter flavour over a 456-byte
    // block when the sub-object supports it, else the basic 48-byte flavour.
    void *request = 0;
    void *raw = LHAlloc((scatter != 0) ? 456u : 48u);
    if (raw != 0)
    {
        request = (scatter != 0)
            ? Win32ScatterRequestCtor(raw, entries, extra, obj, mode)
            : BasicScatterRequestCtor(obj, entries, raw, mode, extra);
    }

    void *operation = 0;
    if (request != 0)
    {
        // the original's keep-alive dance: AddRef the request twice, add an
        // AddRef on the IRequestOperation view (request + 4), then drop one
        // request reference.
        ((void (WINAPI *)(void *))F3_VT(request)[1])(request);      // AddRef
        ((void (WINAPI *)(void *))F3_VT(request)[1])(request);      // AddRef
        operation = (void *)((char *)request + 4);
        ((void (WINAPI *)(void *))F3_VT(operation)[1])(operation);  // AddRef
        ((void (WINAPI *)(void *))F3_VT(request)[2])(request);      // Release
    }

    // publish the operation view: into the caller's slot when one was given
    // (AddRef'd), else into the +0x1C member's vt[3].
    if (operation != 0)
    {
        if (operationOut != 0)
        {
            *operationOut = operation;
            ((void (WINAPI *)(void *))F3_VT(operation)[1])(operation);   // AddRef
        }
        else if (o[7] != 0)
        {
            ((void (__thiscall *)(void *, void *))F3_VT((void *)o[7])[3])(
                (void *)o[7], operation);
        }
    }

    o[12] = 0;      // +0x30 (reset the file position)
    o[13] = 0;      // +0x34
    *outHandle = request;
    if (request != 0)
        ((void (WINAPI *)(void *))F3_VT(request)[1])(request);      // AddRef
    if (operation != 0)
        ((void (WINAPI *)(void *))F3_VT(operation)[2])(operation);  // Release
    if (request != 0)
        ((void (WINAPI *)(void *))F3_VT(request)[2])(request);      // Release
    return outHandle;
}


// The two accepted IIDs for the CWin32File (and the other LHVFS IFile-derived
// classes, which dispatch through the same vt[0] body): IUnknown and the IFile
// interface.  Kept at their original addresses.
static const IID g_riid_1BF7604 = { 0, 0, 0, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };   // 0x1BF7604: IUnknown IID

static const IID g_riid_1BF7874 = { 0xB69307A8, 0x7143, 0x410E,
    { 0xBD, 0x4A, 0xC8, 0x16, 0x81, 0x9D, 0xFF, 0x6C } };    // 0x1BF7874: IFile IID


//  Win32FileQueryInterface  (0x5B57A0 - 0x5B580C)  -- the shared vt[0]
//  QueryInterface body for the LHVFS IFile-derived classes (CWin32File /
//  CMemoryFile / CBasicFileWindow / CCompositeFile / CBankFile /
//  CCompressedBankFile / CXContentFile / CAddRelQueryImp -- all 8 classes
//  dispatch through the same code).  stdcall, 3 stack args (self / riid / ppv),
//  retn 0x0C.  If riid matches either accepted IID, *ppv is set to the object,
//  the object's vtable[1] (AddRef) is dispatched, and S_OK (0) is returned.
//  Otherwise *ppv is cleared and 0x80004002 (E_NOINTERFACE) is returned.
//  The original has no ppv-null check (unlike the audio QI).  [NOT
//  byte-identical] placement-dependent (relative E8 call to the 16-byte IID
//  compare sub_5AE060 + the indirect AddRef dispatch through the object's
//  vtable + the high-VA IID globals).
static long __stdcall Win32FileQueryInterface(void *obj, const void *riid, void **ppv)
{
    if (memcmp(riid, &g_riid_1BF7604, sizeof(IID)) != 0 &&
        memcmp(riid, &g_riid_1BF7874, sizeof(IID)) != 0)
    {
        *ppv = 0;
        return (long)0x80004002;   // E_NOINTERFACE
    }
    *ppv = obj;
    ((void (WINAPI *)(void *))F3_VT(obj)[1])(obj);   // AddRef (vtable[1])
    return 0;                                         // S_OK
}


// the CWin32File vtable (original `??_7CWin32File@LHVFS@@6B@`, 13 slots:
// the base vtable's QueryInterface / AddRef / Release, the IFile methods
// (sub_18A3730 / sub_18A36C0 / sub_18A37A0 / sub_18A36B0 / sub_18A37C0 /
// sub_18A3D30 / sub_18A39D0 / sub_18A3BA0 now implemented -- the last two
// build the LHVFS request machinery; Win32AsyncReadRequestCtor (sub_189C0B0)
// is implemented too, the scatter-request ctors remain documented stubs),
// the deleting dtor (sub_5C1550), and the IFile
// base-class descriptor ([12] RTTI stub).
static void *g_Win32FileVtable[13] =
{
    (void *)Win32FileQueryInterface,  // [0] sub_5B57A0
    (void *)Win32FileAddRef,    // [1] sub_5B5700
    (void *)Win32FileRelease,   // [2] sub_5B5740
    (void *)Win32FileRead,      // [3] sub_18A37C0
    (void *)Win32FileReadRequest,  // [4] sub_18A39D0 (the request-wrapped read)
    (void *)Win32FileCreateScatterRequest,  // [5] sub_18A3BA0 (the scatter-request creator)
    (void *)Win32FileWrite,      // [6] sub_18A3D30
    (void *)Win32FileGetFileSize,    // [7] sub_18A3730
    (void *)Win32FileSeekAndTruncate,  // [8] sub_18A36C0
    (void *)Win32FileGetSubobject,    // [9] sub_18A37A0
    (void *)Win32FileGetWidePathPointer,  // [10] sub_18A36B0
    (void *)Win32FileDeletingDtor,  // [11] sub_5C1550
    0                           // [12] the IFile base-class descriptor
};


static void *Win32FileInit(void *obj, DWORD h, DWORD h2, DWORD pathDesc,
                           DWORD fsSub, DWORD hash, DWORD mode)
{
    DWORD *o = (DWORD *)obj;
    o[0]  = (DWORD)g_Win32FileVtable;   // (base-vtable store folded in)
    o[1]  = 0;                          // refcount
    o[2]  = h;                          // +0x08 read handle
    o[3]  = h2;                         // +0x0C write handle (-1 read-only)
    o[4]  = 0x1000;                     // +0x10
    o[5]  = 0xFFFFF000;                 // +0x14
    o[6]  = 0;                          // +0x18
    o[7]  = pathDesc;                   // +0x1C (the +0x24 path description)
    if (pathDesc != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)pathDesc)[1])((void *)pathDesc);
    o[8]  = fsSub;                      // +0x20 (the +0x28 sub-object)
    if (fsSub != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)fsSub)[1])((void *)fsSub);
    o[9]  = 0; o[10] = 0; o[11] = 0;    // +0x24..0x2F
    o[12] = 0; o[13] = 0;               // +0x30..0x37 file position
    o[14] = hash;                       // +0x38 (the path hash)
    o[15] = mode;                       // +0x3C (the open-mode selector)
    ((BYTE *)obj)[0x40] = 0;            // +0x40 (LHAlloc zeroes the rest)
    return obj;
}


//  Win32FileSystemReportOpenFailure  (0x18AB350 - 0x18AB3BB)  -- the
//  CreateFileW-failure report (the open's else branch): classify
//  GetLastError (2/3/5 = access family -> 2; 15/18/21/32/38/161 -> 0;
//  anything else -> 1) and, when the wrapper's +0x28 file-system
//  sub-object is live, dispatch its vt[6] (sub, category, path hash)
//  which returns the status; otherwise XApiErrorReport the code and
//  report success iff the category was 2.  stdcall, 2 args (retn 8).
static int WINAPI Win32FileSystemReportOpenFailure(void *obj,
                                                   const F3WString *path)
{
    DWORD err = GetLastError();
    int hash = GetWideStringHash((F3WString *)path);
    int category;
    switch (err)
    {
    case 2: case 3: case 5:
        category = 2;
        break;
    case 15: case 18: case 21: case 32: case 38: case 161:
        category = 0;
        break;
    default:
        category = 1;
        break;
    }
    DWORD *o = (DWORD *)obj;
    if (o[10] != 0)
        return ((int (WINAPI *)(void *, int, int))F3_VT((void *)o[10])[6])
                   ((void *)o[10], category, hash);
    XApiErrorReport(err, 0);
    return (category == 2);
}


//  Win32FileSystemOpen  (0x18AB470 - 0x18AB768)  -- the CWin32FileSystem
//  vtable slot 4 (vt+16): the wide-path resolve / open.  It builds the
//  normalized wide path (sub_5AF180) into a local 36-byte string, then the
//  disk path: a relative path containing a ':' is used as is, otherwise
//  the wrapper's embedded root path is prefixed.  The path is converted to
//  ANSI and CreateFileW'd with up to 10 attempts (Sleep backoff between
//  failures), the mode selecting the access / disposition / flag combo
//  (0 = read-write OPEN_ALWAYS, 1 = read, 2 = read-write, 3 = read no-
//  buffering-light, 4 = read no-buffering, 5 = read-write CREATE_ALWAYS,
//  anything else = no open).  On success it LHAlloc(72) a CWin32File
//  (Win32FileInit), AddRefs it, Releases the out slot's previous object,
//  prints the verbose "OPEN: ... DISK" line, and stores it in the out
//  slot; on failure it reports through the +0x28 sub-object (or
//  XApiErrorReport) and leaves the out slot null.  Returns the out slot.
//  The original is thiscall + retn 0Ch (the wrapper in ECX, the out slot /
//  path / mode on the stack); here a plain free function per the project
//  convention.  [NOT byte-identical] placement-dependent (the CreateFileW
//  / Sleep / LHAlloc IAT + E8 calls, the GetWideStringHash call the ctor
//  args need, and the high-VA verbose globals dword_20B5FA8 / dword_20B5FB0).
static void *WINAPI Win32FileSystemOpen(void *obj, void **out,
                                        const F3WString *relPath, int mode)
{
    DWORD *o = (DWORD *)obj;

    // sub_5AF180: build the normalized wide string (reset, assign, zero
    // the +28/+32 words, the '/' -> '\\' separator pass).
    F3WString str;
    const wchar_t *src = F3WStringData((F3WString *)relPath);
    F3WStringReset(&str);
    F3WStringAssign(&str, src, (unsigned int)wcslen(src));
    F3WStringNormalizeSeparators(&str);

    // compose the disk path (0x800 wchars) from the root + relative path
    wchar_t destination[0x800];
    if (src[wcscspn(src, L":")] != 0)
        wcsncpy_s(destination, 0x800, src, 0x800);
    else
    {
        const wchar_t *root = (o[8] < 8) ? (const wchar_t *)(o + 3)
                                         : (const wchar_t *)o[3];
        wcsncpy_s(destination, 0x800, root, 0x800);
        wcscat_s(destination, 0x800, src);
    }
    // the original converts the path to ANSI here (a dead store in this
    // build -- the open uses the wide path) and is reproduced for fidelity
    char dst[0x800];
    wcstombs_s(0, dst, 0x800, destination, (size_t)-1);

    // the 10-attempt CreateFileW retry loop with the Sleep backoff (the
    // wide path is what the original opens)
    DWORD h = 0xFFFFFFFF, h2 = 0xFFFFFFFF;
    int retry = 10;
    for (;;)
    {
        --retry;
        switch (mode)
        {
        case 1:
            h = (DWORD)CreateFileW(destination, 0x80000000, 3, 0, 3,
                                   0x48000080, 0);
            break;
        case 4:
            h = (DWORD)CreateFileW(destination, 0x80000000, 3, 0, 3,
                                   0x60000080, 0);
            break;
        case 3:
            h = (DWORD)CreateFileW(destination, 0x80000000, 3, 0, 3,
                                   0x00800080, 0);
            break;
        case 0:
            h = h2 = (DWORD)CreateFileW(destination, 0xC0000000, 3, 0, 2,
                                        0x48000080, 0);
            break;
        case 2:
            h = h2 = (DWORD)CreateFileW(destination, 0xC0000000, 3, 0, 3,
                                        0x00800080, 0);
            break;
        case 5:
            h = h2 = (DWORD)CreateFileW(destination, 0xC0000000, 3, 0, 4,
                                        0x08000000, 0);
            break;
        default:
            break;
        }
        if (h != 0xFFFFFFFF)
            break;
        Sleep((retry >> 1) + 1);
        if (retry == 0)
            break;
    }

    *out = 0;
    void *file = 0;
    if (h != 0xFFFFFFFF)
    {
        void *mem = LHAlloc(72);
        if (mem != 0)
        {
            file = Win32FileInit(mem, h, h2, o[9], o[10],
                                 GetWideStringHash(&str), mode);
            if (file != 0)
                ((void (WINAPI *)(void *))F3_VT(file)[1])(file);   // AddRef
        }
        if (*out != 0)
            ((void (WINAPI *)(void *))F3_VT(*out)[2])(*out);       // Release
        if ((g_VerboseLogFlag & 1) != 0 && g_VerboseLogFn != 0)
        {
            F3WString tmp;
            Win32FileSystemGetPath(obj, &tmp);
            g_VerboseLogFn("OPEN: #%08x \"%S\" #%08x DISK",
                           GetWideStringHash(&str),
                           (const char *)F3WStringData(&tmp), (DWORD)file);
            F3WStringClear(&tmp);
        }
        *out = file;
    }
    else
    {
        Win32FileSystemReportOpenFailure(obj, (const F3WString *)relPath);
    }

    F3WStringFree(&str);
    return out;
}


// ---- LHVFS::CBasicFolder (40 bytes) -- the VFS folder object the wrapper's
//  vt[5] (create-directory) stores in the caller's out slot: the vtable at
//  +0x00, the refcount at +0x04, the owning CWin32FileSystem at +0x08, and
//  the 36-byte F3WString holding the folder's path at +0x0C.

//  BasicFolderAddRef  (sub_5C1960, 0x5C1960 - 0x5C199D) -- the CBasicFolder
//  (and the composed CAddRelQueryImp<IFolder,...> base) AddRef: Interlocked-
//  Increment the +0x04 refcount and return the new count.  stdcall, 1 stack
//  arg.  [NOT byte-identical] placement-dependent (the InterlockedIncrement
//  IAT slot).
static long WINAPI BasicFolderAddRef(void *obj)
{
    return InterlockedIncrement((volatile LONG *)((char *)obj + 4));
}


//  BasicFolderDeletingDtor  (sub_5C1890, 0x5C1890 - 0x5C18EE) -- the
//  releasing-deleting dtor (vt[8], dispatched by BasicFolderRelease at
//  refcount 0 with the free flag 1): drop the embedded +0x0C path string's
//  heap buffer and reset it to the empty SSO layout, Release the +0x08 owner
//  through its vt[2], then LHFree the object when the flag's bit 0 is set.
//  The original also swaps the vtable to the composed
//  CAddRelQueryImp<IFolder,CNULLCompose,CNULLCompose,CNULLCompose,CNULLCompose>
//  base vtable first; the object is freed right after, so it is never
//  re-dispatched through the new vtable (folded, as in
//  FileManifestDeletingDtor).  The original is a thiscall + retn 4 hybrid;
//  here a two-arg WINAPI (stdcall) free function per the project convention,
//  so the callee pops both stack args and balances the BasicFolderRelease
//  vt[8] dispatch.
//  [NOT byte-identical] placement-dependent (the relative E8 calls plus the
//  high-VA heap table dword_2075B24 via LHFree).
static void *WINAPI BasicFolderDeletingDtor(void *obj, int flag)
{
    F3WString *s = (F3WString *)((char *)obj + 0x0C);
    if (s->cap >= 8)
        LHFree((void *)s->u.ptr);
    s->cap = 7;
    s->len = 0;
    s->u.buf[0] = 0;
    void *owner = (void *)((DWORD *)obj)[2];       // +0x08 the owner
    if (owner != 0)
        ((void (WINAPI *)(void *))F3_VT(owner)[2])(owner);
    if ((flag & 1) != 0)
        LHFree(obj);
    return obj;
}


//  BasicFolderRelease  (sub_5C19A0, 0x5C19A0 - 0x5C19F6) -- the CBasicFolder
//  Release (vt[2]): InterlockedDecrement the +0x04 refcount; at zero dispatch
//  vt[8] (the releasing-deleting dtor) with the free flag 1; return the new
//  count.  [NOT byte-identical] placement-dependent (the InterlockedDecrement
//  IAT slot + the indirect vt[8] dispatch).
static long WINAPI BasicFolderRelease(void *obj)
{
    long count = InterlockedDecrement((volatile LONG *)((char *)obj + 4));
    if (count == 0 && obj != 0)
        ((void (WINAPI *)(void *, int))F3_VT(obj)[8])(obj, 1);
    return count;
}


// the CBasicFolder vtable (original `??_7CBasicFolder@LHVFS@@6B@`, 9 slots:
// the composed CAddRelQueryImp<IFolder,...> base vtable's QueryInterface /
// AddRef / Release trio at [0..2] -- sub_5C1A00 / sub_5C1960 / sub_5C19A0,
// the last two implemented above -- followed by the folder's own methods).
// [0] (sub_5C1A00, the IFolder QueryInterface over the IUnknown IID 0x1BF7604
// and the all-0xFF compose IID reached through the 0x1BF7F8C pointer) and
// [3..7] (sub_1A037F0 / sub_1A038A0 / sub_1A03900 / sub_1A037E0 / sub_1A037D0
// -- the three out-slot clears and the two owner-dispatched request builders)
// are remaining stubs: nothing in this build dispatches them (the folder is
// only ever created and AddRef'd here).
static void *g_CBasicFolderVtable[9] =
{
    0,                                  // [0] sub_5C1A00 (IFolder QueryInterface)
    (void *)BasicFolderAddRef,          // [1] sub_5C1960
    (void *)BasicFolderRelease,         // [2] sub_5C19A0
    0,                                  // [3] sub_1A037F0 (clear the out slot)
    0,                                  // [4] sub_1A038A0 (the owner vt[4] request)
    0,                                  // [5] sub_1A03900 (the owner vt[5] request)
    0,                                  // [6] sub_1A037E0 (clear the out slot)
    0,                                  // [7] sub_1A037D0 (clear the out slot)
    (void *)BasicFolderDeletingDtor     // [8] sub_5C1890
};


//  BasicFolderInit  (sub_1A03800, 0x1A03800 - 0x1A0384B) -- build the 40-byte
//  LHVFS::CBasicFolder over the caller's LHAlloc'd block: store the
//  CBasicFolder vtable (the original first stores the composed
//  CAddRelQueryImp<IFolder,...> base vtable, immediately overwritten --
//  folded), zero the refcount, store the owning CWin32FileSystem at +0x08 and
//  AddRef it through its vt[1], reset the embedded 36-byte F3WString at +0x0C,
//  then assign the folder's path into it (SpeechBankWideAssign, offset 0 /
//  count -1).  The original is a register-staged hybrid (the block in ESI, the
//  owner in EAX, the path on the stack, retn 4); here a plain three-arg free
//  function per the project convention.  [NOT byte-identical] placement-
//  dependent (the ESI/EAX staging + the relative E8 calls).
static void *BasicFolderInit(void *obj, void *fs, const F3WString *path)
{
    DWORD *o = (DWORD *)obj;
    o[0] = (DWORD)g_CBasicFolderVtable;   // +0x00 (the base store is folded)
    o[1] = 0;                             // +0x04 refcount
    o[2] = (DWORD)fs;                     // +0x08 the owning file system
    if (fs != 0)
        ((void (WINAPI *)(void *))F3_VT(fs)[1])(fs);
    F3WString *s = (F3WString *)((char *)obj + 0x0C);
    s->cap = 7;
    s->len = 0;
    s->u.buf[0] = 0;
    SpeechBankWideAssign(s, path, 0, 0xFFFFFFFFu);
    return obj;
}


//  BasicFolderCreate  (sub_1A03850, 0x1A03850 - 0x1A03892) -- build a
//  CBasicFolder into the caller's out slot: with a null file system the slot is
//  nulled, otherwise LHAlloc(40) + BasicFolderInit, store the result in the out
//  slot and AddRef it.  Returns the out slot.  The original takes the file
//  system in EDI (its caller's live register) with the out slot / path on the
//  stack and caller cleanup; here a plain three-arg free function per the
//  project convention.  [NOT byte-identical] placement-dependent (the EDI
//  staging + the LHAlloc / BasicFolderInit relative calls).
static void *BasicFolderCreate(void **out, void *fs, const F3WString *path)
{
    if (fs == 0)
    {
        *out = 0;
        return out;
    }
    void *mem = LHAlloc(40);
    void *folder = 0;
    if (mem != 0)
        folder = BasicFolderInit(mem, fs, path);
    *out = folder;
    if (folder != 0)
        ((void (WINAPI *)(void *))F3_VT(folder)[1])(folder);   // AddRef
    return out;
}


//  Win32FileSystemCreateDirectory  (sub_18AB770, 0x18AB770 - 0x18AB82E)  --
//  the CWin32FileSystem wrapper's vt[5] method: make the folder for a
//  relative path.  It joins the wrapper's embedded root path (+0x08) with the
//  caller's relative path and normalizes the result (WideStringJoinNormalize,
//  sub_5AF2E0) into a local string, then -- for the write-capable open modes
//  (0 / 2 / 5, the same set the open gives write / CREATE access to) --
//  CreateDirectoryW's that joined disk path, tolerating ERROR_ALREADY_EXISTS
//  (183); a real failure nulls the out slot and builds no folder.  The
//  read-only modes (1 / 3 / 4) skip the disk create entirely.  Any other mode
//  builds nothing at all (the out slot is just cleared).  Whenever the folder
//  is built it is a 40-byte LHVFS::CBasicFolder over the caller's *relative*
//  path (not the joined disk path), owned by the wrapper
//  (BasicFolderCreate, sub_1A03850), and the local string is dropped
//  (sub_4359A0 -- the free + reset idiom, i.e. F3WStringClear; the original's
//  reset leaves the +28 / +32 hash-cache words alone).
//  Returns the out slot.  The original is thiscall + retn 0Ch (the wrapper in
//  ECX, the out slot / path / mode on the stack); here a plain free function
//  per the project convention.  [NOT byte-identical] placement-dependent (the
//  CreateDirectoryW / GetLastError IAT slots, the E8 calls, the six-case
//  switch jump table, and the __security_cookie prologue).
static void *WINAPI Win32FileSystemCreateDirectory(void *obj, void **out,
                                                   const F3WString *relPath,
                                                   int mode)
{
    DWORD *o = (DWORD *)obj;
    F3WString str;
    str.d0 = 0;
    str.u.ptr = 0;
    str.len = 0;
    str.cap = 7;
    str.e1 = 0;
    str.e2 = 0;
    // the joined + normalized disk path (the wrapper's root path + relPath)
    WideStringJoinNormalize((F3WString *)(o + 2), &str, (F3WString *)relPath);

    switch (mode)
    {
    case 0: case 2: case 5:              // the write-capable open modes
        if (!CreateDirectoryW(F3WStringData(&str), 0) &&
            GetLastError() != ERROR_ALREADY_EXISTS)
        {
            *out = 0;                    // the directory could not be made
            F3WStringClear(&str);        // sub_4359A0 (free + reset)
            break;
        }
        // fall through to the folder build (the create worked, or the
        // directory already existed)
    case 1: case 3: case 4:              // the read-only modes: no disk create
        BasicFolderCreate(out, obj, relPath);
        F3WStringClear(&str);            // sub_4359A0 (free + reset)
        break;
    default:                             // any other mode: no folder at all
        *out = 0;
        F3WStringFree(&str);
        break;
    }
    return out;
}


// Win32FileSystemHashResolve  (0x18AACA0 - 0x18AAC30)  -- the CWin32FileSystem
// vtable's vt[3] (the manifest hash resolve): dispatch vt[4] (the open) on
// the wrapper with the manifest-advanced position.
//
// [NOT byte-identical] placement-dependent (the relative calls to the
// manifest-index helper (sub_5AF880, reimplemented here) and the vt[4]
// dispatch).
//
// The +0x2C member (the 32-byte CFileManifest) wraps a MSVC
// debug-iterator-like dynamic array: the manifest's +0x08 slot (m[0],
// manifest[2]) is a self-tag block whose first DWORD is a metadata pointer
// (the [lower, upper) bounds at +0x0C / +0x10), and the manifest's +0x14
// DWORD (m[3], manifest[5]) is the current position with the end at
// manifest[6] (m[4]).  The index is checked against
// (manifest[6] - manifest[5]) / 36 -- the same out-of-range guard as the
// manifest family (sub_5AF880's magic-constant signed division, throwing
// std::out_of_range on a violation).  The current position is then advanced
// by 36 bytes per index step, and the bounds [DWORD at v4+12, DWORD at v4+16]
// are re-checked (v4 = the first DWORD of the self-tag block, the metadata
// pointer); out-of-range / out-of-bounds paths call the F3InvalidParam
// stand-in for the original's __invalid_parameter_noinfo (which is noreturn
// in the original, so we return gracefully -- the manifest is never null or
// out-of-range in this build).  The vt[4] method is dispatched on the
// wrapper with the out slot / advanced position / mode (the same arguments
// the original passes), and the out slot is returned.
static void *Win32FileSystemHashResolve(void *obj, void **out, int index, int mode)
{
    DWORD *o = (DWORD *)obj;
    DWORD manifest = o[0x2C / 4];
    if (manifest == 0)
    {
        F3InvalidParam();
        return out;
    }
    DWORD *m = (DWORD *)(manifest + 8);   /* T = the manifest + 8 */

    /* sub_5AF880: range = m[4] - m[3];  if (range / 36 <= index) -> throw */
    int range = (int)m[4] - (int)m[3];
    if (range / 36 <= index)
        throw std::out_of_range("invalid vector<T> subscript");

    int pos = (int)m[3];                  /* manifest[5] */
    if (pos > (int)m[4])
    {
        F3InvalidParam();
        return out;
    }

    /* sub_5B11F0: advance the current position by 36 bytes per index */
    pos += 36 * index;

    /* the bounds: [DWORD at (v4 + 12), DWORD at (v4 + 16)] */
    DWORD m0 = m[0];                    /* manifest[2]: the self-tag block */
    if (m0 == 0)
    {
        F3InvalidParam();
        return out;
    }
    DWORD v4 = *(DWORD *)m0;            /* the first DWORD of the sub-object */
    DWORD upper = *(DWORD *)(v4 + 16);
    DWORD lower = *(DWORD *)(v4 + 12);
    if ((DWORD)pos > upper || (DWORD)pos < lower)
    {
        F3InvalidParam();
        return out;
    }
    if ((DWORD)pos >= upper)             /* the final strict >= check */
    {
        F3InvalidParam();
        return out;
    }

    /* dispatch the wrapper's vt[4] (the open) */
    ((void (WINAPI *)(void *, void **, F3WString *, int))F3_VT(obj)[4])(
        obj, out, (F3WString *)(DWORD)pos, mode);

    return out;
}


//  Win32FileSystemClearOutSlot  (0x18AAB50 - 0x18AAB5D)  -- the CWin32FileSystem
//  wrapper's vt[7] method: store 0 into the caller-provided out slot and
//  return it.  stdcall (a1 = the out slot on the stack, a2 unused; callee-
//  cleanup retn 8), result = a1 in EAX.
//
//  [BYTE-IDENTICAL] no E8 call / no E9 jmp / no 0F 8x long conditional / no
//  high-VA globals -- the body is the original's exact instruction sequence
//  (mov eax,[esp+4] / mov dword ptr [eax],0 / retn 8), emitted as naked asm
//  so it matches the original 13 bytes exactly.
static __declspec(naked) void *Win32FileSystemClearOutSlot(void *out)
{
    __asm
    {
        mov     eax, [esp+4]
        mov     dword ptr [eax], 0
        retn    8
    }
}


//  Win32FileSystemDeletingDtor  (0x5AF660)  -- the CWin32FileSystem
//  deleting dtor (the wrapper vtable's vt[10]): the dtor body plus the
//  heap free.
static void *WINAPI Win32FileSystemDeletingDtor(void *obj)
{
    Win32FileSystemDtor(obj);
    LHFree(obj);
    return obj;
}


//  Win32FileSystemGetFileList  (sub_18AB010) -- the wrapper vtable's vt[6]
//  file-list method; defined with the GetFileList helper chain below (its
//  callees are the 28-byte entry-vector family).  Forward-declared here for
//  the vtable.  thiscall + retn 0Ch (WINAPI).
static void *WINAPI Win32FileSystemGetFileList(void *obj, void **out,
                                               int mode, unsigned int flags);


// the wrapper vtable (original `??_7CWin32FileSystem@LHVFS@@6B@`, 11
// slots: the base vtable's QueryInterface / AddRef / Release, the vt[3]
// hash resolve (sub_18AACA0, implemented), the vt[4] open, the vt[5]
// create-directory (sub_18AB770, implemented above), the vt[6] file list
// (sub_18AB010, implemented), the vt[7] out-slot clear (sub_18AAB50,
// implemented), the vt[8] root-path copy, the vt[9] volume-info query
// (sub_18AAB60, implemented), and the vt[10] deleting dtor).
static void *g_Win32FileSystemVtable[11] =
{
    (void *)Win32FileSystemDtor,     // [0] sub_5AFC10 (base dtor shape)
    (void *)Win32FileSystemAddRef,   // [1] sub_5AFB70 (AddRef)
    (void *)Win32FileSystemRelease,  // [2] sub_5AFBB0 (Release)
    (void *)Win32FileSystemHashResolve,  // [3] sub_18AACA0 (the manifest hash resolve)
    (void *)Win32FileSystemOpen,     // [4] sub_18AB470 (vt+16, the open)
    (void *)Win32FileSystemCreateDirectory,  // [5] sub_18AB770 (the create-dir)
    (void *)Win32FileSystemGetFileList,  // [6] sub_18AB010 (the file list)
    (void *)Win32FileSystemClearOutSlot,  // [7] sub_18AAB50 (clear the out slot)
    (void *)Win32FileSystemGetPath,  // [8] sub_5AF5E0 (root-path copy)
    (void *)Win32FileSystemGetVolumeInfo,  // [9] sub_18AAB60
    (void *)Win32FileSystemDeletingDtor  // [10] sub_5AF660
};


// sub_1AD3900 (0x1AD3900 - 0x1AD3912) -- the atexit release of the global
// file-system object.
static void ReleaseGlobalFileSystem(void)
{
    void *o = (void *)g_FileSystemObject;
    if (o != 0)
        ((void (WINAPI *)(void *))F3_VT(o)[2])(o);
}


// ReleaseLegacyFileSystem (0x1AD38E0 - 0x1AD38F2) -- the atexit release of the global
// legacy-file system object (the CLegacyFile open-setup's own wrapper,
// distinct from the CLegacyMemoryFileOpen path's ReleaseGlobalFileSystem).
static void ReleaseLegacyFileSystem(void)
{
    void *o = (void *)g_LegacyFileSystemObject;
    if (o != 0)
        ((void (WINAPI *)(void *))F3_VT(o)[2])(o);
}


// sub_17FDDF0 (0x17FDDF0 - 0x17FDE20) -- the global file-system slot
// getter with lazy init: first use sets the flag byte, nulls the object,
// and registers ReleaseGlobalFileSystem at exit; returns
// &g_FileSystemObject.  [NOT byte-identical] placement-dependent (the
// atexit call) plus the original 0x1E2D7xx high-VA globals.
static DWORD *GetGlobalFileSystemSlot(void)
{
    if ((g_FileSystemFlags & 1) == 0)
    {
        g_FileSystemFlags |= 1;
        g_FileSystemObject = 0;
        atexit(ReleaseGlobalFileSystem);
    }
    return &g_FileSystemObject;
}


// forward decl (the definition is further below in this file, in the
// file-subsystem VFS-config section)
static void ReleaseRecordRange(void *first, void *last);

// forward decl (the real definition is further below in this file; the
// original sub_5AF290 takes the source wide string on the stack)
void F3DescInitSource(void *desc, const wchar_t *source);   // fwd (extern; see gamemain_internal.h)


// ---- LHVFS::CFileManifest (32 bytes) -- the wrapper's +0x2C manifest
//  member: the COM-style {vtable, refcount, 4-byte self-ref wrapper, zeroed
//  record-range triple} object built by FileManifestCtor (sub_5AF390) over
//  the LHAlloc(32) block.  The record-range fields (+0x14 / +0x18) stay
//  zero in this build (no manifest is ever loaded), so the owner reset only
//  clears them.

//  FileManifestQueryInterface  (sub_5AFA70, 0x5AFA70 - 0x5AFAE0) -- the
//  CFileManifest vt[0] QueryInterface: the IUnknown IID (0x1BF7604) only
//  (the original compares the same IID twice -- both branches identical).
//  stdcall, 3 stack args (self / riid / ppv), retn 0x0C.  [NOT
//  byte-identical] placement-dependent (the relative E8 call to the 16-byte
//  IID compare sub_5AE060 + the indirect AddRef dispatch + the high-VA IID
//  global).
static long __stdcall FileManifestQueryInterface(void *obj, const void *riid,
                                                 void **ppv)
{
    if (memcmp(riid, &g_riid_1BF7604, sizeof(IID)) != 0)
    {
        *ppv = 0;
        return (long)0x80004002;   // E_NOINTERFACE
    }
    *ppv = obj;
    ((void (WINAPI *)(void *))F3_VT(obj)[1])(obj);   // AddRef (vtable[1])
    return 0;                                         // S_OK
}


//  sub_5AF9D0 (0x5AF9D0) -- CFileManifest AddRef (vt[1]).
static long WINAPI FileManifestAddRef(void *obj)
{
    return InterlockedIncrement((volatile LONG *)((char *)obj + 4));
}


//  sub_5B0350 (0x5B0350 - 0x5B0397) -- the CFileManifest owner-sub-block
//  reset (run by the deleting dtor on the +0x08 sub-block): release the
//  36-byte record range at +0x0C / +0x10 (ReleaseRecordRange) and LHFree
//  the range pointer when present, then zero the +0x0C / +0x10 / +0x14
//  fields.  [NOT byte-identical] placement-dependent (the relative E8 calls).
static void FileManifestOwnerReset(void *block)
{
    DWORD *b = (DWORD *)block;
    if (b[3] != 0)
    {
        ReleaseRecordRange((void *)b[3], (void *)b[4]);
        LHFree((void *)b[3]);
    }
    b[3] = 0;
    b[4] = 0;
    b[5] = 0;
}


//  FileManifestDeletingDtor  (sub_5AF400, 0x5AF400 - 0x5AF440) -- the
//  CFileManifest releasing-deleting dtor (vt[3], dispatched by
//  FileManifestRelease at refcount 0 with the free flag 1): reset the owner
//  sub-block, LHFree the 4-byte self-ref wrapper at +0x08, and LHFree the
//  object itself when the flag's bit 0 is set.  The original also swaps the
//  vtable to the base CAddRelQueryImp<IUnknown,...> vtable first; the
//  object is freed right after, so it is never re-dispatched (folded).
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  high-VA heap table dword_2075B24 via LHFree).
static void *WINAPI FileManifestDeletingDtor(void *obj, int flag)
{
    DWORD *m = (DWORD *)obj;
    FileManifestOwnerReset((char *)obj + 8);
    if (m[2] != 0)
        LHFree((void *)m[2]);
    if ((flag & 1) != 0)
        LHFree(obj);
    return obj;
}


//  sub_5AFA10 (0x5AFA10 - 0x5AFA68) -- CFileManifest Release (vt[2]):
//  InterlockedDecrement the +4 refcount; at zero dispatch vt[3] (the
//  releasing-deleting dtor) with the free flag 1; return the new count.
//  [NOT byte-identical] placement-dependent (the Interlocked IAT slot + the
//  indirect vt[3] dispatch).
static long WINAPI FileManifestRelease(void *obj)
{
    long count = InterlockedDecrement((volatile LONG *)((char *)obj + 4));
    if (count == 0)
        ((void (WINAPI *)(void *, int))F3_VT(obj)[3])(obj, 1);
    return count;
}


// the CFileManifest vtable (original `??_7CFileManifest@LHVFS@@6B@`, 16
// slots): [0..3] the COM base (QueryInterface / AddRef / Release /
// releasing-deleting dtor, implemented above); [4] the 0x1C62528 data /
// RTTI slot; [5..7] the composed CAddRelQueryImp<IUnknown,...> base vtable
// (sub_5AFC10 / sub_5AFB70 / sub_5AFBB0 -- the same base trio the wrapper
// vtable's [0..2] hold, not implemented here); [8..15] the manifest's own
// methods (sub_18047F0 / sub_1804AE0 / sub_1804750 / sub_18053D0 /
// sub_1804760 / sub_1804BF0 / sub_18099E0 -- remaining stubs (sub_5AF450 is
// the shared `ManifestFileSystemAlwaysOne` body below),
// out of scope: they load / query the manifest records).
static void *g_CFileManifestVtable[16] =
{
    (void *)FileManifestQueryInterface,  // [0] sub_5AFA70
    (void *)FileManifestAddRef,          // [1] sub_5AF9D0
    (void *)FileManifestRelease,         // [2] sub_5AFA10
    (void *)FileManifestDeletingDtor,    // [3] sub_5AF400
    0,                                   // [4] the 0x1C62528 data / RTTI slot
    0, 0, 0,                             // [5..7] the composed base vtable trio
    0, 0, 0, 0, 0, 0, 0, 0               // [8..15] the manifest methods (stubs)
};


//  FileManifestCtor  (sub_5AF390, 0x5AF390 - 0x5AF3CC) -- build the 32-byte
//  CFileManifest over the caller's LHAlloc(32) block: the +0x08 owner
//  sub-block gets a 4-byte self-ref wrapper (LHAlloc(4); the wrapper holds
//  the owner back-pointer), the +0x14 / +0x18 / +0x1C record-range fields
//  are zeroed, the CFileManifest vtable is stored (the original first stores
//  the base CAddRelQueryImp<IUnknown,...> vtable, immediately overwritten --
//  folded), and the refcount is zeroed.  [NOT byte-identical]
//  placement-dependent (the relative E8 call to LHAlloc + the vtable ref).
void *FileManifestCtor(void *obj)
{
    DWORD *m = (DWORD *)obj;
    DWORD *owner = m + 2;                    // the +0x08 owner sub-block
    DWORD *slot = (DWORD *)LHAlloc(4);
    if (slot != 0)
        *slot = (DWORD)owner;                // the owner back-pointer
    owner[0] = (DWORD)slot;                  // +0x08 (the 4-byte self-ref wrapper)
    owner[3] = 0;                            // +0x14
    owner[4] = 0;                            // +0x18
    owner[5] = 0;                            // +0x1C
    m[0] = (DWORD)g_CFileManifestVtable;
    m[1] = 0;                                // refcount
    return obj;
}


// ---- the wide-string helper chain (sub_436610 / sub_5B12A0 / sub_5AF2E0)

// SpeechBankWideResize  (sub_436730, 0x436730 - 0x4367E8, 184 B) -- the 36-byte
// F3WString grow (the shared SSO resize core of the wide-string family).  The
// original is __thiscall + `retn 8`: the string in ECX plus TWO stack args,
// (newCap, curLen) -- all 7 call sites (SpeechBankWideAssign / F3WStringAssign /
// sub_4363D0 / WideStringAppendSlice / sub_436840 / WideStringAppendRaw /
// WideStringInsert) push the required capacity then the string's CURRENT length,
// and only ever when cap < newCap, so curLen == s->len here and the helper takes
// the single argument.
//   - cap = newLen | 7, grown to oldCap + oldCap>>1 (the 1.5x heuristic) when
//     newLen|7 <= 0x7FFFFFFE, cap/3 < oldCap>>1 and oldCap fits the addition;
//   - the fresh buffer is WcharArrayAlloc(cap + 1) (sub_405560, 0x405560 -- the
//     `new wchar_t[n]` helper: LHAlloc(2*n) + a stdext::bad_alloc overflow throw,
//     unreachable here), i.e. LHAlloc(2*(cap + 1));
//   - memcpy_s the curLen chars over from the SSO buffer (old cap < 8) or the
//     heap pointer (skipped when curLen == 0);
//   - release the old heap buffer through the heap-manager table slot
//     (dword_2075AE4 + 16, modelled as LHFree) when the old cap >= 8;
//   - publish the new pointer / cap / len and NUL-terminate at index curLen.
// [NOT byte-identical] placement-dependent (the relative E8 calls to the
// WcharArrayAlloc helper / _memcpy_s / the heap-table free slot, the 1.5x grow
// branch and the original's two-exit epilogue).  Same body as the
// gamemain_banks.cpp / gamemain_gui.cpp copies of this file-local helper.
//  [c0000374 write-site probe] see gamemain_banks.cpp's copy: a stale F3WString*
//  (a field still reads the UAF poison) names the dangling writer via [ebp+4].
static int g_f3UafResizeFs = 0;
__declspec(noinline) static void SpeechBankWideResize(F3WString *s, unsigned int newLen)
{
    if ((s->cap == 0xDDDDDDDDu || s->len == 0xDDDDDDDDu || s->d0 == 0xDDDDDDDDu)
        && g_f3UafResizeFs < 40)
    {
        char  m[176];
        void *caller;
        ++g_f3UafResizeFs;
        __asm mov eax, [ebp+4]
        __asm mov caller, eax
        wsprintfA(m, "[Fable3] UAF-WRITER ResizeFs: s=%p newLen=%u caller=%p\n",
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


//  WideStringAppendSlice  (sub_436610, 0x436610 - 0x43671C) -- append the
//  [offset, offset + count) slice of `src` (count 0xFFFFFFFF = the whole
//  remainder) onto `dst`: clamp the slice, run the original's two overflow
//  guards (the sub_15196EA stand-ins), grow `dst` through SpeechBankWideResize
//  when the capacity is insufficient, memcpy the slice past the current end,
//  advance the length, and NUL-terminate.  The original is thiscall + retn
//  0Ch (the destination in ECX, src / offset / count on the stack).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  overflow guards / SpeechBankWideResize / _memcpy_s).
static int g_f3UafAppendFs = 0;
__declspec(noinline) static F3WString *WideStringAppendSlice(F3WString *dst, const F3WString *src,
                                        unsigned int offset, unsigned int count)
{
    //  [c0000374 write-site probe] a stale dst (a field reads the UAF poison).
    if ((dst->cap == 0xDDDDDDDDu || dst->len == 0xDDDDDDDDu || dst->d0 == 0xDDDDDDDDu)
        && g_f3UafAppendFs < 40)
    {
        char  m[176];
        void *caller;
        ++g_f3UafAppendFs;
        __asm mov eax, [ebp+4]
        __asm mov caller, eax
        wsprintfA(m, "[Fable3] UAF-WRITER AppendFs: dst=%p caller=%p\n",
                  (void *)dst, caller);
        OutputDebugStringA(m);
    }
    if (src->len < offset)
        F3InvalidParam();                       // the original's sub_1519722
    unsigned int sliceLen = src->len - offset;
    if (count < sliceLen)
        sliceLen = count;
    unsigned int room = 0xFFFFFFFFu - dst->len;
    if (room <= sliceLen || dst->len + sliceLen < dst->len)
        F3InvalidParam();                       // the original's sub_15196EA
    if (sliceLen == 0)
        return dst;
    unsigned int newLen = dst->len + sliceLen;
    if (newLen > 0x7FFFFFFEu)
        F3InvalidParam();                       // the original's sub_15196EA
    if (dst->cap < newLen)
        SpeechBankWideResize(dst, newLen);      // the content-preserving grow
    const wchar_t *srcData = F3WStringData((F3WString *)src);
    wchar_t *dstData = F3WStringData(dst);
    memcpy_s(dstData + dst->len, 2u * (dst->cap - dst->len),
             srcData + offset, 2u * sliceLen);
    dst->len = newLen;
    dstData[newLen] = 0;
    return dst;
}


//  WideStringConcat  (sub_5B12A0, 0x5B12A0 - 0x5B1320) -- build `out` as the
//  concatenation of the two source wide strings: copy `s1` into a local
//  temp, append all of `s2` (WideStringAppendSlice), reset `out` to the
//  empty SSO layout (the original's unconditional no-free reset), copy the
//  temp into `out`, and free the temp's heap buffer (cap >= 8).  The
//  sources are
//  typically 28-byte descriptor blocks, read through the 36-byte F3WString
//  layout (len at +0x14, cap at +0x18, data at +0x04).  [NOT byte-identical]
//  placement-dependent (the relative E8 calls).  Made non-static for
//  RegisterAssetLanguages (sub_718250) in engine/gamemain.cpp; declared in
//  gamemain_internal.h.
extern F3WString *WideStringConcat(F3WString *out, const F3WString *s1,
                                   const F3WString *s2)
{
    F3WString tmp;
    tmp.d0 = 0;
    tmp.u.ptr = 0;
    tmp.len = 0;
    tmp.cap = 7;
    tmp.e1 = 0;
    tmp.e2 = 0;
    SpeechBankWideAssign(&tmp, (F3WString *)s1, 0, 0xFFFFFFFFu);
    WideStringAppendSlice(&tmp, (F3WString *)s2, 0, 0xFFFFFFFFu);
    // the original's unconditional out reset (cap 7 / len 0 / the +4 word 0,
    // no free of the old buffer) before the temp is assigned in
    out->cap = 7;
    out->len = 0;
    out->u.buf[0] = 0;
    SpeechBankWideAssign(out, &tmp, 0, 0xFFFFFFFFu);
    if (tmp.cap >= 8)
        LHFree((void *)tmp.u.ptr);
    return out;
}


//  WideStringJoinNormalize  (sub_5AF2E0, 0x5AF2E0 - 0x5AF35C) -- assign the
//  normalized concatenation (WideStringConcat of `desc` + `src`) into `out`,
//  then F3WStringNormalize `out` (the '/' -> '\\' pass + the trailing
//  separator), freeing the temp's heap buffer.  The original is thiscall
//  (the descriptor in ECX, out / src on the stack) and returns out.  [NOT
//  byte-identical] placement-dependent (the relative E8 calls).  Made
//  non-static for RegisterAssetLanguages (sub_718250) in engine/gamemain.cpp;
//  declared in gamemain_internal.h.
extern F3WString *WideStringJoinNormalize(F3WString *desc, F3WString *out,
                                          F3WString *src)
{
    F3WString tmp;
    tmp.d0 = 0;
    tmp.u.ptr = 0;
    tmp.len = 0;
    tmp.cap = 7;
    tmp.e1 = 0;
    tmp.e2 = 0;
    WideStringConcat(&tmp, desc, src);
    SpeechBankWideAssign(out, &tmp, 0, 0xFFFFFFFFu);
    F3WStringNormalize(out);
    if (tmp.cap >= 8)
        LHFree((void *)tmp.u.ptr);
    return out;
}


// ---- LHVFS::CWin32FileSystem wrapper construction (the Group 1 chain)

//  Win32FileSystemBuildRootPath  (sub_5AF470, 0x5AF470 - 0x5AF5AC) -- build
//  the wrapper's root path into the 28-byte out block from the caller's
//  source path (the 36-byte F3WString): when the source contains a ':'
//  (wcscspn against L":" 0x1BF7630) or starts with the two-backslash literal
//  at 0x1BF7650 (wcsstr against L"\\\\" -- 5C 00 5C 00 00 00, a UNC
//  "\\server\share" prefix; a single "\foo" leading backslash does NOT
//  match), it is used as-is (SpeechBankWideAssign); otherwise the path is
//  relative -- the current directory (GetCurrentDirectoryW 0x104 +
//  wcsncat_s L"\\") becomes
//  the descriptor (F3DescInitSource, sub_5AF290), the join is built and
//  normalized (WideStringJoinNormalize, sub_5AF2E0 over sub_5B12A0 / sub_
//  436610), assigned into the out block, and both temp blocks are freed
//  (heap buffers when cap >= 8, through the high-VA heap table).
//  The original is thiscall (the source in ECX, the out block in ESI -- a
//  register-passed out-parameter of its inlined caller's local) and returns
//  the out block.  [NOT byte-identical] placement-dependent (the _wcscspn /
//  _wcsstr / GetCurrentDirectoryW / _wcsncat_s IAT slots, the relative E8
//  calls, the __security_cookie prologue, and the high-VA string globals).
static F3WString28 *Win32FileSystemBuildRootPath(F3WString *src,
                                                 F3WString28 *out)
{
    const wchar_t *data = F3WStringData(src);
    if (data[wcscspn(data, L":")] != 0 || wcsstr(data, L"\\\\") == data)
    {
        out->cap = 7;
        out->pad0 = 0;
        out->sso[0] = 0;
        SpeechBankWideAssign((F3WString *)out, src, 0, 0xFFFFFFFFu);
    }
    else
    {
        wchar_t cwd[0x106];
        GetCurrentDirectoryW(0x104, cwd);
        wcsncat_s(cwd, 0x106, L"\\", 1);
        F3WString28 desc;
        desc.ptr = 0;
        desc.sso[0] = 0;
        desc.pad0 = 0;
        desc.cap = 7;
        F3DescInitSource(&desc, cwd);                    // sub_5AF290
        F3WString28 joined;
        joined.ptr = 0;
        joined.sso[0] = 0;
        joined.pad0 = 0;
        joined.cap = 7;
        F3WString28 *r = (F3WString28 *)WideStringJoinNormalize((F3WString *)&desc,
                                                                (F3WString *)&joined, src);
        out->cap = 7;
        out->pad0 = 0;
        out->sso[0] = 0;
        SpeechBankWideAssign((F3WString *)out, (F3WString *)r,
                             0, 0xFFFFFFFFu);
        if (joined.cap >= 8)
            LHFree((void *)joined.ptr);
        if (desc.cap >= 8)
            LHFree((void *)desc.ptr);
    }
    return out;
}


//  Win32FileSystemCtor  (sub_18AB850, 0x18AB850 - 0x18AB90B) -- the 48-byte
//  LHVFS::CWin32FileSystem wrapper ctor (the original thiscall + retn 0Ch:
//  the object in ECX, the source path / path-description / file-system
//  sub-object on the stack, returning the object).  Stores the
//  CWin32FileSystem vtable (the original first stores the base
//  CAddRelQueryImp<IFileSystem,...> vtable and zeroes the refcount, both
//  immediately overwritten / folded), builds the embedded root-path F3WString
//  at +0x08 from the caller's source path (Win32FileSystemBuildRootPath,
//  sub_5AF470; the pre-init cap 7 / len 0 / low word 0, then the assign, then
//  the temp's heap-buffer free), AddRefs the +0x24 request-manager
//  sub-object and +0x28 CWin32Device members (vtable slot 1), builds the
//  +0x2C 32-byte CFileManifest (LHAlloc(32) + FileManifestCtor, sub_5AF390)
//  and AddRefs it.  [NOT byte-identical] placement-dependent (the relative E8
//  calls + the high-VA heap table dword_2075B24 via LHFree).
//
//  The +0x24 / +0x28 assignment follows the original: sub_18ABA60 pushes the
//  device first and the request-manager sub-object second, so Win32FileSystemCtor's
//  second stack arg (its arg_4, stored at +0x24) is the request-manager
//  sub-object and its third (arg_8, stored at +0x28) is the device -- which is
//  the object Win32FileSystemReportOpenFailure dispatches its vt[6] error
//  report through (the device's sub_18C4460, a thiscall + retn 8, against the
//  sub-object's retn 0Ch QueryInterface).
void *Win32FileSystemCtor(void *obj, F3WString28 *srcPath,
                         void *fsSub, void *device)
{
    DWORD *o = (DWORD *)obj;
    o[0] = (DWORD)g_Win32FileSystemVtable;
    o[1] = 0;                                // refcount
    F3WString28 root;
    root.ptr = 0;
    root.sso[0] = 0;
    root.pad0 = 0;
    root.cap = 7;
    Win32FileSystemBuildRootPath((F3WString *)srcPath, &root);
    F3WString *r = (F3WString *)(o + 2);     // the embedded root path at +0x08
    r->cap = 7;                              // +0x20
    r->len = 0;                              // +0x1C
    r->u.buf[0] = 0;                         // +0x0C (the SSO / data low word)
    SpeechBankWideAssign(r, (F3WString *)&root, 0, 0xFFFFFFFFu);
    if (root.cap >= 8)
        LHFree((void *)root.ptr);
    o[9] = (DWORD)fsSub;                     // +0x24 (the request-manager sub-object)
    if (fsSub != 0)
        ((void (WINAPI *)(void *))F3_VT(fsSub)[1])(fsSub);
    o[10] = (DWORD)device;                   // +0x28 (the CWin32Device singleton)
    if (device != 0)
        ((void (WINAPI *)(void *))F3_VT(device)[1])(device);
    void *m = LHAlloc(32);
    if (m != 0)
        m = FileManifestCtor(m);             // sub_5AF390
    o[11] = (DWORD)m;                        // +0x2C (the CFileManifest)
    if (m != 0)
        ((void (WINAPI *)(void *))F3_VT(m)[1])(m);
    return obj;
}


// ============================================================
//  LHVFS::CWin32Device (0x64 bytes) -- the process-wide LHVFS device
//  singleton (the object global at 0x212304C, the lazy-init flag byte at
//  0x212C1AC).  The device is the CWin32FileSystem wrapper's +0x28 member
//  and the object the front-end error handlers are installed on; it owns
//  two maps behind its critical section:
//
//    +0x00  the vtable (`??_7CWin32Device@LHVFS@@6B@`, 9 slots)
//    +0x04  the refcount (InterlockedIncrement / InterlockedDecrement)
//    +0x08  0 (unused)
//    +0x0C  CRITICAL_SECTION (24 bytes) -- serialises both maps
//    +0x24  the 0x20-byte small-map tree object: the per-level
//           error-handler map (24-byte nodes -- the key at +0x0C, the
//           handler word at +0x10, the sentinel flag at +0x15; the tree's
//           head word at +0x24, the sentinel slot at +0x3C, the count at
//           +0x40)
//    +0x44  the 0x20-byte RB debug-map tree object: the LHVFS_REQSTAT_*
//           status-name map (48-byte nodes -- the head word at +0x44, the
//           sentinel slot at +0x5C, the count at +0x60)
// ============================================================

// 0x212304C: the global CWin32Device singleton object (NULL until the
// first GetWin32DeviceSlot brings it up).
static DWORD g_Win32DeviceObject = 0;

// 0x212C1AC: the CWin32Device lazy-init flag (bit 0 = the singleton has
// been brought up once and ReleaseWin32DeviceSingleton is registered).
static DWORD g_Win32DeviceFlags = 0;

// 0x1BF7614: the device's second accepted IID (IWin32Device).
static const IID g_riid_1BF7614 = { 0x89AB4895, 0xBF45, 0x42C0,
    { 0xA2, 0xA8, 0xF6, 0x51, 0x8E, 0x61, 0x72, 0x24 } };


//  Win32DeviceQueryInterface  (0x5A9F40 - 0x5A9FAC) -- the device vt[0]:
//  the IUnknown IID (0x1BF7604) or the IWin32Device IID (0x1BF7614); on a
//  match *ppv is set to the object, the object's vt[1] (AddRef) is
//  dispatched and S_OK is returned, otherwise *ppv is cleared and
//  E_NOINTERFACE (0x80004002) is returned.  stdcall, 3 stack args
//  (self / riid / ppv), `retn 0Ch`.  [NOT byte-identical] placement-
//  dependent (the relative E8 call to the 16-byte IID compare sub_5AE060,
//  the indirect AddRef dispatch and the high-VA IID globals).
static long __stdcall Win32DeviceQueryInterface(void *obj, const void *riid,
                                                void **ppv)
{
    if (memcmp(riid, &g_riid_1BF7604, sizeof(IID)) != 0 &&
        memcmp(riid, &g_riid_1BF7614, sizeof(IID)) != 0)
    {
        *ppv = 0;
        return (long)0x80004002;   // E_NOINTERFACE
    }
    *ppv = obj;
    ((void (WINAPI *)(void *))F3_VT(obj)[1])(obj);   // AddRef (vtable[1])
    return 0;                                         // S_OK
}


//  Win32DeviceAddRef  (0x5A9EA0 - 0x5A9EDC) -- the device vt[1]:
//  InterlockedIncrement over the +0x04 refcount, the new count returned.
//  [NOT byte-identical] the Interlocked IAT slot.
static long WINAPI Win32DeviceAddRef(void *obj)
{
    return InterlockedIncrement((volatile LONG *)((char *)obj + 4));
}


// forward decls (the vtables below wire them into vt[2] / vt[8]).
static long WINAPI Win32DeviceRelease(void *obj);
static void *WINAPI Win32DeviceDeletingDtor(void *obj, int freeFlag);


// sub_6148C0 (nullsub_162) -- the CNULLCompose base's empty slot body the
// COM base vtable pads with.
static void WINAPI Win32DeviceComposeNop(void)
{
}


// the COM base vtable (original
// `??_7?$CAddRelQueryImp@VIWin32Device@LHVFS@@...6B@` at 0x1B37CF8, 16
// slots): the shared QueryInterface / AddRef / Release trio, the nullsub
// compose slots, the sub_5AA4F0 compose hook (a remaining stub) and the
// two RTTI base-class descriptor words (0x1C6D7BC / 0x1C6D76C).  The
// deleting dtor swaps +0x00 back to it.
static void *g_Win32DeviceBaseVtable[16] =
{
    (void *)Win32DeviceQueryInterface,   // [0] sub_5A9F40
    (void *)Win32DeviceAddRef,           // [1] sub_5A9EA0
    (void *)Win32DeviceRelease,          // [2] sub_5A9EE0
    (void *)Win32DeviceComposeNop,       // [3] nullsub_162 (0x6148C0)
    (void *)Win32DeviceComposeNop,       // [4] nullsub_162
    (void *)Win32DeviceComposeNop,       // [5] nullsub_162
    (void *)Win32DeviceComposeNop,       // [6] nullsub_162
    (void *)Win32DeviceComposeNop,       // [7] nullsub_162
    (void *)Win32DeviceComposeNop,       // [8] sub_5AA4F0 (remaining stub)
    0,                                   // [9] the RTTI base descriptor
    (void *)Win32DeviceComposeNop,       // [10] nullsub_162
    (void *)Win32DeviceComposeNop,       // [11] nullsub_162
    (void *)Win32DeviceComposeNop,       // [12] nullsub_162
    (void *)Win32DeviceComposeNop,       // [13] nullsub_162
    (void *)Win32DeviceComposeNop,       // [14] nullsub_162
    0                                    // [15] the RTTI base descriptor
};


//  Win32DeviceRelease  (0x5A9EE0 - 0x5A9F37) -- the device vt[2]:
//  InterlockedDecrement over the +0x04 refcount; at zero the vt[8]
//  deleting dtor runs with the free flag 1 (thiscall + `retn 4`, the
//  callee cleaning the flag).  Returns the new count.  [NOT
//  byte-identical] placement-dependent (the Interlocked IAT slot + the
//  indirect vt[8] dispatch).
static long WINAPI Win32DeviceRelease(void *obj)
{
    long result = InterlockedDecrement((volatile LONG *)((char *)obj + 4));
    if (result == 0 && obj != 0)
        ((void *(WINAPI *)(void *, int))F3_VT(obj)[8])(obj, 1);
    return result;
}


//  Win32DeviceClearTrees  -- the deleting dtor's two map resets, in the
//  original's order: the +0x44 LHVFS_REQSTAT status-name RB map through
//  NameMapClearStatusTree (0x5AA320 - 0x5AA36F) and then the +0x24
//  per-level error-handler small map through NameMapClearHandlerTree
//  (0x5AA080 - 0x5AA0CB), both in engine/namemap.cpp.  Each reset is the
//  whole-range erase (start = the sentinel's leftmost, end = the sentinel,
//  so the fast path runs) followed by the sentinel + head-block frees and
//  the tree object's +0x18 / +0x1C zero, which for the device's two tree
//  objects are the +0x5C / +0x60 and the +0x3C / +0x40 words.  The +0x24
//  map carries the three default handlers (see CreateWin32DeviceSingleton),
//  but the whole-range erase still frees all three nodes in one
//  NameMapSmallFreeSubtree pass before self-looping the sentinel; the two
//  block frees then run exactly as the original.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls).
static void Win32DeviceClearTrees(void *obj)
{
    char *o = (char *)obj;

    NameMapClearStatusTree(o + 0x44);   // the status-name RB debug map
    NameMapClearHandlerTree(o + 0x24);  // the error-handler small map
}


//  Win32DeviceDeletingDtor  (0x5A9D50 - 0x5A9D8E) -- the device vt[8]:
//  clear the two maps, DeleteCriticalSection the +0x0C section, swap the
//  vtable back to the CAddRelQueryImp COM base, and LHFree the object on
//  the free flag.  thiscall + `retn 4` (the free flag on the stack, the
//  callee cleaning it), declared stdcall object-first here.  [NOT
//  byte-identical] placement-dependent (the E8 calls, the
//  DeleteCriticalSection / LHFree heap-table slots and the high-VA base
//  vtable ref).
static void *WINAPI Win32DeviceDeletingDtor(void *obj, int freeFlag)
{
    Win32DeviceClearTrees(obj);
    DeleteCriticalSection((CRITICAL_SECTION *)((char *)obj + 0x0C));
    *(void **)obj = (void *)g_Win32DeviceBaseVtable;
    if ((freeFlag & 1) != 0)
        LHFree(obj);
    return obj;
}


// The three front-end error paths here all balance against the shared
// wide live-slot counter g_WideSlotCount (0x2075C4C, common/common.cpp --
// the same global SetSlotWide / InitSharedSlotWide bump and
// ReleaseSharedSlotWide drop): Win32DeviceStatusNameFor (0x18C4040)
// brackets its "%u" status-code format with an increment / decrement pair,
// and Win32DeviceLogErrorHandler (0x18B1620) plus XApiErrorReport
// (0x18C42C0, engine/gamemain_package.cpp) drop the counter their own
// SetSlotWide "ERROR" slot registered.  They share the one global rather
// than a file-local copy, exactly as the original does.


//  Win32DeviceLogErrorHandler  (0x18B1620 - 0x18B175F) -- the per-level
//  error-log handler the device installs for levels 0 and 1.  The 319-byte
//  twin of XApiErrorReport (0x18C42C0): SetLastError, the "ERROR" shared
//  slot, GetWin32DeviceSlot, a throw-away +0x44 status tree filled from the
//  device's own +0x44 map, the path-hash lookup through NameMapTreeLowerBound
//  (sub_5AA380) / NameMapTreeFindOrInsert, then the "%s (%u) #%08x" /
//  "REQUEST FAILED (%u) #%08x" format through FormatSharedSlotWide
//  (sub_19FFEC0), the status-tree clear and the two InterlockedDecrement
//  live-slot counters.  It ends `xor eax,eax; retn` (cdecl, the hash in the
//  single stack argument).
//
//  Body (mirrors XApiErrorReport's shape, differing only in the leading
//  GetLastError and the final constant-0 return):
//    - GetLastError into `err`; SetSlotWide over the local message slot with
//      the "ERROR" default (which registers the slot in the wide live-slot
//      counter);
//    - GetWin32DeviceSlot AddRefs the CWin32Device singleton into a local slot;
//      InitNameMapTree builds a stack throw-away 48-byte-node RB tree object
//      (the 4-byte head node + the self-looped sentinel) and NameMapTreeCopy
//      deep-clones the device's +0x44 status-name map into it; the AddRef'd
//      device is then released through its vt[2];
//    - NameMapTreeLowerBound(err) tells "this status code has a display name"
//      from "format the bare code": a hit (a real node) resolves the value
//      through NameMapTreeFindOrInsert and logs "%s (%u) #%08x" (the SSO /
//      heap data pick -- cap +0x18 < 8 -> the inline buffer), a miss (the
//      sentinel) logs "REQUEST FAILED (%u) #%08x";
//    - NameMapClearStatusTree destroys the throw-away tree, the message slot's
//      block is released through its +0x0C refcount (SharedBufferFree at zero)
//      and the wide live-slot counter is dropped.  Returns 0 (what the vt[6]
//      dispatch observes for levels 0 and 1).
//  [NOT byte-identical] placement-dependent (the __security_cookie / `and
//  esp,-8` prologue, the relative E8 calls and the high-VA 0x1BE78DC /
//  0x1BE78F8 format strings and the 0x2075C4C live-slot counter global).
static int Win32DeviceLogErrorHandler(int code)
{
    unsigned int    err  = GetLastError();        // edi -- the last error code
    F3SharedBuffer *slot = 0;                     // v8  -- the wide message slot

    SetSlotWide(&slot, L"ERROR", -1);             // the "ERROR" shared slot

    // the CWin32Device singleton (AddRef'd through its vt[1]).
    void *device = 0;
    GetWin32DeviceSlot(&device);                  // v9 -- the device slot

    // the throw-away +0x44 status-name tree: a 48-byte-node RB map built on
    // the stack (head node + sentinel) and deep-copied from the device's own
    // +0x44 status-name map.
    unsigned int tree[8];                         // v12 -- the 0x20-byte tree obj
    tree[0] = tree[6] = tree[7] = 0;
    InitNameMapTree(tree);                        // the head node + sentinel
    NameMapTreeCopy(tree, (char *)device + 0x44); // clone the device +0x44 map

    if (device != 0)                              // release the AddRef'd device
        ((void (WINAPI *)(void *))F3_VT(device)[2])(device);

    // look `err` up in the throw-away tree: a hit resolves the status display
    // name ("%s (%u) #%08x"), a miss logs "REQUEST FAILED (%u) #%08x".
    DWORD head = tree[0];                         // v3  -- the tree head word
    DWORD it[2];                                  // v11 -- the lower-bound out block
    NameMapTreeLowerBound(tree, it, err);
    char *tag  = (char *)it[0];
    char *node = (char *)it[1];
    char *sent = (char *)tree[6];                 // v10 -- the tree sentinel

    if (tag == 0 || tag != (char *)head)          // the MSVC debug iterator check
        F3InvalidParam();

    if (node == sent)
    {
        FormatSharedSlotWide(&slot, L"REQUEST FAILED (%u) #%08x",
                             err, (unsigned int)code);
    }
    else
    {
        F3WString     *v    = (F3WString *)NameMapTreeFindOrInsert(tree, err);
        const wchar_t *text = (v->cap < 8) ? (const wchar_t *)v->u.buf
                                           : (const wchar_t *)v->u.ptr;
        FormatSharedSlotWide(&slot, L"%s (%u) #%08x", text, err,
                             (unsigned int)code);
    }

    NameMapClearStatusTree(tree);                 // destroy the throw-away tree

    // release the message slot's block and drop the wide live-slot counter.
    if (slot != 0 && InterlockedDecrement(&slot->refcount) <= 0)
        SharedBufferFree(slot);
    InterlockedDecrement(&g_WideSlotCount);
    return 0;
}


//  Win32DeviceHandlerReturnOne  (0x18B15B0 - 0x18B15B6) -- the per-level
//  handler the device installs for level 2: the 3-byte `mov eax,1; retn`
//  (cdecl) constant-1 thunk, i.e. "this level resolved, nothing to log".
//  [NOT byte-identical] placement-dependent.
static int Win32DeviceHandlerReturnOne(int code)
{
    (void)code;
    return 1;
}


//  Win32DeviceReportHandler  (sub_18C4460 - 0x18C4460 - 0x18C450F) -- the
//  CWin32Device vt[6]: the front-end error-handler dispatch.  Takes the
//  last error, enters the device's +0x0C critical section, reports it with
//  XApiErrorReport(lastError, pathHash), then hint-searches the device's
//  +0x24 per-level handler map with the level (NameMapSmallLowerBound,
//  sub_5AA0E0) and -- when that lands on a real node -- resolves the handler
//  through the find-or-insert NameMapSmallFindOrInsert (sub_5A9FE0); an
//  unmapped level (or a null handler) falls back to the key-0 default
//  handler the same way.  The section is then left and the handler is
//  called with the path hash, returning its result (0 when none is
//  installed).  thiscall + retn 8 (the object in ECX, the level and the
//  hash on the stack, the callee cleaning both); the rebuild takes all
//  three on the stack.  [NOT byte-identical] placement-dependent (the
//  GetLastError / Enter- / LeaveCriticalSection IAT slots and the
//  relative E8 calls).
static int WINAPI Win32DeviceReportHandler(void *obj, int level, int hash)
{
    // The +0x24 map's payload word is a cdecl `int f(int)` handler thunk.
    typedef int (*F3DeviceHandler)(int);
    char *o    = (char *)obj;
    char *tree = o + 0x24;                     // the per-level handler map
    int err = GetLastError();
    F3DeviceHandler handler = 0;

    EnterCriticalSection((CRITICAL_SECTION *)(o + 0x0C));
    XApiErrorReport(err, hash);

    DWORD it[2];
    NameMapSmallLowerBound(tree, it, (unsigned int)level);
    char *tag  = (char *)it[0];
    char *node = (char *)it[1];

    if (tag == 0 || tag != *(char **)tree)     // the MSVC debug iterator check
        F3InvalidParam();

    if (node != *(char **)(o + 0x3C))          // a real node: the level is mapped
        handler = *(F3DeviceHandler *)NameMapSmallFindOrInsert(tree,
                                                              (unsigned int)level);
    if (handler == 0)
        handler = *(F3DeviceHandler *)NameMapSmallFindOrInsert(tree, 0);

    LeaveCriticalSection((CRITICAL_SECTION *)(o + 0x0C));
    return handler != 0 ? handler(hash) : 0;
}


// =============================================================
//  the 0x5ACCC0 - 0x5ADD40 request-bucket list cluster
//
//  Five functions that together implement the LHVFS "request bucket"
//  intrusive list container (the sibling sub_5ADF60 clones one, sub_5BB5C0
//  logs one as "PENDINGLIST,%s," and CBasicRequestManagerThread grows one).
//  CWin32Device's vt[4] (sub_18B1600) is the only caller of the top-level
//  merge, so the cluster lives here next to it.
// =============================================================

//  ElementDtorLoop (0x401620) -- defined in engine/luavm.cpp; re-declared here
//  the way every other module does it (sub_5ACCC0 uses it to run ReqBucketInit
//  over its 26-element stack array: push 0x5AD220 / 0x1A / 0x1C / &arr).
extern "C" void __stdcall ElementDtorLoop(void *p, int stride, int count,
                                          void (__thiscall *dtor)(void *));

//  the list node (LHAlloc(12)): { next@0x00, prev@0x04, payload@0x08 }.  The
//  merge compares two nodes' payloads through vtable slot +0x28 (the primary
//  key) and, on a tie, slot +0x14 (the tie-break) against the threshold.
typedef struct F3ReqLink
{
    struct F3ReqLink *next;
    struct F3ReqLink *prev;
    void             *payload;
} F3ReqLink;

//  the 28-byte request bucket the cluster manipulates:
//    +0x00  the 4-byte LHAlloc owner cell, whose +0 points back at the bucket
//           (ReqBucketInit installs it, ReqBucketSwap keeps it consistent);
//    +0x04 .. +0x13  never touched by this cluster;
//    +0x14  the 12-byte LHAlloc list sentinel, self-looped at +0 / +4;
//    +0x18  the live node count.
typedef struct F3ReqBucket
{
    void  *cell;
    char   pad[16];
    void  *head;
    int    count;
} F3ReqBucket;                     // static assert: sizeof == 28

//  ReqBucketInit  (sub_5AD220, 0x5AD220 - 0x5AD260) -- construct one 28-byte
//  request bucket: LHAlloc(4) the owner cell (the cell's +0 points back at the
//  bucket), LHAlloc(12) the list sentinel (self-looped at +0 / +4) and count = 0.
//  sub_5ACCC0 runs it over its 26-element stack array through ElementDtorLoop
//  (push 0x5AD220 / 0x1A / 0x1C / &arr).
//  [NOT byte-identical] placement-dependent (the two relative E8 calls).
static void ReqBucketInit(void *b)
{
    char   *o = (char *)b;
    void  **c = (void **)LHAlloc(4);
    void  **h;

    if (c != 0) { *c = o; *(void **)o = c; }
    else        { *(void **)o = 0; }

    h = (void **)LHAlloc(12);
    if (h != 0) *(void **)h = h;              // h[0] = h
    if (&h[1] != 0) h[1] = h;                 // h[1] = h (the &h[1] != 0 test)

    *(void **)(o + 20) = h;
    *(int *)(o + 24) = 0;
}

//  ReqBucketCountAdd  (sub_5AD750, 0x5AD750 - 0x5AD85D) -- bucket->count += n
//  behind the MSVC debug list's "list<T> too long" guard
//  (0x3FFFFFFF - count < n).  The throw path is unreachable in practice (the
//  count never approaches 2^30) and the rebuild raises std::length_error
//  directly instead of rebuilding the original's std::string / aUnknown
//  message block and its two InterlockedDecrement releases.
//  [NOT byte-identical] (the throw path; the guard itself is a plain compare).
static void ReqBucketCountAdd(void *bucket, unsigned n)
{
    int *c = (int *)((char *)bucket + 24);

    if (0x3FFFFFFFu - (unsigned)*c < n)
        throw std::length_error("list<T> too long");
    *c += (int)n;
}

//  ReqListSplice  (sub_5AD380, 0x5AD380 - 0x5AD3E7) -- unlink `node` from its
//  list and re-link it immediately before `pos`, then move `count` units of
//  size from `src` to `dest` (dest->count += n, src->count -= n) when the two
//  buckets differ.  The three unused words are the caller's owner-cell /
//  first-node arguments that the original pushes but never reads here.
//  [NOT byte-identical] placement-dependent (the E8 call to ReqBucketCountAdd).
static void *ReqListSplice(void *dest, void *src, int count, void *u1,
                           void *pos, void *u2, void *node, void *u3,
                           void *after)
{
    F3ReqLink *x = (F3ReqLink *)pos;
    F3ReqLink *y = (F3ReqLink *)node;
    F3ReqLink *z = (F3ReqLink *)after;

    if (dest != src)
    {
        ReqBucketCountAdd(dest, (unsigned)count);
        *(int *)((char *)src + 24) -= count;
    }

    y->prev->next = z;                 // first->prev->next = after
    z->prev->next = x;                 // after->prev->next = pos
    x->prev->next = y;                 // pos->prev->next  = node
    {
        F3ReqLink *px = x->prev, *py = y->prev, *pz = z->prev;
        x->prev = pz;
        z->prev = py;
        y->prev = px;
    }
    return after;
}

//  ReqListMerge  (sub_5ADB90, 0x5ADB90 - 0x5ADD40) -- merge `src`'s sorted
//  node list into `dest`'s one node at a time: compare the two cursors'
//  payloads through vtable slot +0x28 and, on a tie, slot +0x14 against
//  `threshold` and then against each other; the loser's cursor advances and
//  the winner's node is spliced into `dest` in front of `dest`'s cursor.
//  When one list runs dry the whole remaining run of the other is spliced
//  across in one shot.  The `_M_Nxt != 0` / `_M_Nxt == _My_head` tests are
//  the MSVC debug-iterator verifies (F3InvalidParam on a null owner cell or a
//  cursor that is not the bucket's own sentinel).
//  [NOT byte-identical] placement-dependent (the E8 calls and the indirect
//  vtable dispatches).
static void *ReqListMerge(void *dest, void *src, unsigned threshold)
{
    F3ReqBucket *d = (F3ReqBucket *)dest;
    F3ReqBucket *s = (F3ReqBucket *)src;
    F3ReqLink   *hd, *hs, *nd, *ns;

    if (src == dest)
        return dest;

    hd = (F3ReqLink *)d->head;
    hs = (F3ReqLink *)s->head;
    nd = hd->next;                                // dest's cursor
    ns = hs->next;                                // src's cursor

    for (;;)
    {
        void *itD = d->cell;                      // the debug-iterator owner
        void *itS = s->cell;

        if (itD == 0) F3InvalidParam();
        if (nd == hd) break;
        if (itS == 0) F3InvalidParam();
        if (ns == hs) break;

        if (itD != 0) itD = *(void **)itD;        // the cell points back at dest
        else          F3InvalidParam();
        if (nd == (F3ReqLink *)((F3ReqBucket *)itD)->head) F3InvalidParam();

        if (itS != 0) itS = *(void **)itS;        // the cell points back at src
        else          F3InvalidParam();
        if (ns == (F3ReqLink *)((F3ReqBucket *)itS)->head) F3InvalidParam();

        {
            void *pd = ns->payload;               // the src node's payload
            void *ps = nd->payload;               // the dest node's payload
            int   kd = ((int (WINAPI *)(void *))F3_VT(pd)[10])(pd);   // +0x28
            int   ks = ((int (WINAPI *)(void *))F3_VT(ps)[10])(ps);
            int   td, ts;

            if (kd < ks) goto take_dest;
            if (kd > ks) goto take_src;

            td = ((int (WINAPI *)(void *))F3_VT(pd)[5])(pd);          // +0x14
            ts = ((int (WINAPI *)(void *))F3_VT(ps)[5])(ps);
            if (td < (int)threshold)
            {
                if (ts >= (int)threshold) goto take_dest;
            }
            else if (ts < (int)threshold)
                goto take_src;

            if (td >= ts) goto take_dest;
            goto take_src;
        }

    take_dest:
        if (nd == hd) F3InvalidParam();
        nd = nd->next;
        continue;

    take_src:
        {
            F3ReqLink *nx = ns->next;
            if (ns == hs) F3InvalidParam();
            ReqListSplice(d, s, 1, d->cell, nd, s->cell, ns, s->cell, ns->next);
            ns = nx;
        }
    }

    if (s->cell == 0)
        F3InvalidParam();
    if (ns != hs)
        return ReqListSplice(d, s, s->count, d->cell, hd, s->cell, ns,
                             s->cell, hs);
    return hs;
}

//  the field exchange sub_5ACCC0 performs between the temporary `active`
//  bucket and stack bucket k: swap cell / sentinel / count, and -- when the
//  two owner cells differ -- swap their contents too, so each 4-byte block
//  keeps pointing at the bucket that now owns it.
static void ReqBucketSwap(void *a, void *b)
{
    void *ca = *(void **)a, *cb = *(void **)b;
    void *ha = *(void **)((char *)a + 20), *hb = *(void **)((char *)b + 20);
    int   na = *(int *)((char *)a + 24),   nb = *(int *)((char *)b + 24);

    *(void **)a = cb;                  *(void **)b = ca;
    if (ca != cb)
    {
        void *t = *(void **)ca;
        *(void **)ca = *(void **)cb;
        *(void **)cb = t;
    }
    *(void **)((char *)a + 20) = hb;   *(void **)((char *)b + 20) = ha;
    *(int *)((char *)a + 24) = nb;     *(int *)((char *)b + 24) = na;
}

//  the reverse of ReqBucketInit: empty the bucket's list (freeing every node),
//  free the sentinel and the owner cell and clear both words.  sub_5ACCC0
//  inlines this over its 26 stack buckets and then over `active`.
static void ReqBucketDestroy(void *b)
{
    F3ReqLink *h = (F3ReqLink *)*(void **)((char *)b + 20);
    F3ReqLink *on = h->next;

    h->next = h;
    h->prev = h;
    *(int *)((char *)b + 24) = 0;

    while (on != h)
    {
        F3ReqLink *t = on->next;
        LHFreeCore(on);
        on = t;
    }
    LHFreeCore(h);
    LHFreeCore(*(void **)b);
    *(void **)((char *)b + 20) = 0;
}

//  ReqBucketMergeAll  (sub_5ACCC0, 0x5ACCC0 - 0x5ACFFD) -- the top-level
//  "userpurge map merge" CWin32Device's vt[4] delegates to.  Takes the bucket
//  in ECX and the threshold on the stack, bails out when bucket->count < 2,
//  then builds a temporary `active` bucket plus a 26-element stack array of
//  buckets (ReqBucketInit through ElementDtorLoop) and runs:
//
//      while (bucket->count != 0)
//      {
//          move one node from `bucket` to the front of `active`;   (ReqListSplice)
//          k = 0;  while (k < count) { if (arr[k].count) merge; swap(arr[k], active); k++ }
//          if (k == 25) merge arr[24]; else { swap(arr[k], active); if (k != count) count++ }
//      }
//      if (count > 1) fold arr[1..count-1] into arr[0..count-2];
//      splice slot[count]'s list back into the caller's bucket;
//      destroy the 26 buckets and `active`.
//
//  Note the `count` bookkeeping: `count` is zeroed once before the outer loop
//  and the tail only increments it when k != count -- which never happens
//  (the inner loop always ends with k == count), so `count` stays 0 and the
//  per-element merge pass plus the final fold are dead in this build.  The
//  reachable behaviour is therefore "drain `bucket` one node at a time into
//  `active`, ping-ponging `active` against arr[0], then hand `active`'s list
//  back".  Transcribed as-is so the structure matches the original.
//  [NOT byte-identical] (the 0x304 stack frame, the security cookie and the
//  relative E8 calls; the rebuild is an ordinary cdecl function).
static void ReqBucketMergeAll(void *bucket, int threshold)
{
    F3ReqBucket slots[27];           // slots[0] = `active`, slots[1..26] = arr[]
    F3ReqBucket *p = (F3ReqBucket *)bucket;
    int         count = 0;
    int         k;

    if (p->count < 2)
        return;

    ReqBucketInit(&slots[0]);        // the inlined `active` construction
    //  [DEVIATION] the original runs sub_5AD220 over the 26 array elements via
    //  ElementDtorLoop's thiscall dispatch (the element pointer in ECX).  The
    //  rebuilt ReqBucketInit is a plain cdecl function that reads its argument
    //  from the stack: under the thiscall dispatch it read the loop's saved-ESI
    //  slot instead of the element, so all 26 "inits" wrote the same stale
    //  block and slots[1..26] kept their null stack garbage -- the teardown
    //  then dereferenced the null sentinel (crash #41, second form).  A plain
    //  loop initialises every element correctly and is what the dispatch meant.
    {
        int i;
        for (i = 1; i < 27; i++)
            ReqBucketInit(&slots[i]);
    }

    for (;;)
    {
        F3ReqLink *ph;
        void      *own;

        if (p->count == 0)
            break;

        // the MSVC debug-iterator verifies over p's owner cell: the cell must
        // point back at p, and p's first cursor must not be p's own sentinel.
        ph  = (F3ReqLink *)p->head;
        //  [DEVIATION guard] the fake bucket: at the LookupBnk call sites the
        //  "bucket" is the &queryObj out-slot re-read as a 28-byte bucket, so
        //  count/head are frame words, not a real list.  A null head with a
        //  stale count (crash #41: the gate word read a stale heap pointer and
        //  the head word the zeroed key len) has no list to drain -- stop the
        //  loop instead of dereferencing the null sentinel.  The real buckets
        //  (ReqBucketInit'd) always carry a self-looped sentinel, so this test
        //  never fires for them.
        //  Third form (pass 107, Release+F3_PAGEHEAP): a small-integer head --
        //  the frame word at outSlot+0x14 was 0x2A, and ph->next then read
        //  [0x2E] (c0000005 at ReqBucketMergeAll+0x16f, GameThread).  A real
        //  sentinel is a 12-byte LHAlloc block -- never a sub-page integer --
        //  so the same "no list to drain" break covers it.
        if (ph == 0 || (unsigned int)ph < 0x10000u)
            break;
        own = p->cell;
        if (own != 0) own = *(void **)own;
        else          { own = 0; F3InvalidParam(); }
        if (ph->next != (F3ReqLink *)((F3ReqBucket *)own)->head)
            F3InvalidParam();

        // move p's first node to the front of `active`
        ReqListSplice(&slots[0], p, 1,
                      slots[0].cell, slots[0].head,
                      p->cell, ph->next, p->cell, ph->next->next);

        k = 0;
        if ((unsigned)count > 0u)
        {
            do
            {
                F3ReqBucket *e = &slots[1 + k];
                if (e->count != 0)
                    ReqListMerge(e, &slots[0], (unsigned)threshold);
                ReqBucketSwap(e, &slots[0]);
                k++;
            } while (k < count);
        }
        if (k == 25)
            ReqListMerge(&slots[25], &slots[0], (unsigned)threshold);
        else
        {
            ReqBucketSwap(&slots[1 + k], &slots[0]);
            if (k != count)
                count++;
        }
    }

    if (count > 1)
    {
        int i;
        for (i = 0; i < count - 1; i++)
            ReqListMerge(&slots[2 + i], &slots[1 + i], (unsigned)threshold);
    }

    {
        F3ReqBucket *e  = &slots[count];      // == arr[count - 1]
        F3ReqLink   *eh = (F3ReqLink *)e->head;
        if (e != p && e->count != 0)
            ReqListSplice(p, e, e->count,
                          p->cell, p->head,
                          e->cell, eh->next, e->cell, eh);
    }

    for (k = 25; k >= 0; k--)
        ReqBucketDestroy(&slots[1 + k]);
    ReqBucketDestroy(&slots[0]);
}


//  Win32DeviceNameAssign  (sub_1_18B1750, 0x18B1760 - 0x18B17D5) -- the
//  device vt[3]: the "Win32" device-name assign.  The original is the
//  thiscall + `retn 4` hybrid (the object on the stack, callee cleanup);
//  declared object-first stdcall here like every other slot.
//  Builds the private 28-byte F3WString temporary (the +0x14 = 0 len /
//  +0x18 = 7 cap / +0x04 word = 0 empty-SSO pre-seed), fills it with
//  L"Win32" (F3WStringAssign, 5 chars), resets the object's own embedded
//  wide string to the same empty-SSO layout (+0x18 = 7 / +0x14 = 0 /
//  +0x04 word = 0 -- the OutBlockInit idiom), copies the temporary into it
//  with SpeechBankWideAssign(obj, &tmp, 0, 0xFFFFFFFF), frees the
//  temporary's heap buffer when its cap >= 8 (dead here: cap is 7; the
//  original dispatches the dword_4_2075AE4 + 0x10 heap-table free slot,
//  modelled as LHFree) and returns the object.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  F3WStringAssign / SpeechBankWideAssign / LHFree and the high-VA
//  dword_4_2075AE4 free slot).
static void *WINAPI Win32DeviceNameAssign(void *obj)
{
    F3WString tmp;

    tmp.len = 0;
    tmp.cap = 7;
    tmp.u.buf[0] = 0;                      // the empty-SSO pre-seed
    F3WStringAssign(&tmp, L"Win32", 5);

    F3WString *name = (F3WString *)obj;    // the object's embedded wide string
    name->cap = 7;
    name->len = 0;
    name->u.buf[0] = 0;                    // the original's +0x04 word zero
    SpeechBankWideAssign(name, &tmp, 0, 0xFFFFFFFFu);

    F3WStringFree(&tmp);                   // the cap >= 8 heap-buffer free
    return obj;
}


//  Win32DeviceHandlerDetach  (sub_18B1600 - 0x18B1600 - 0x18B1612) -- the
//  device vt[4]: the original is `mov ecx,[ecx+8]; push ecx; mov ecx,[esp+8];
//  call sub_5ACCC0; xor eax,eax; retn 4` -- it pushes this[2] (the +0x08
//  handler word that the vt[5] store Win32DeviceHandlerStore writes), moves the caller's
//  out-slot pointer into ECX and delegates to ReqBucketMergeAll (sub_5ACCC0,
//  above), then returns 0.
//  The out slot is `&LookupBnk::a2` (the caller's own argument slot), so
//  ReqBucketMergeAll's `bucket` is that stack slot re-read as a request
//  bucket: +0x00 is the query object and +0x14 / +0x18 are the caller's next
//  two stack words.  Its `[bucket+0x18] >= 2` gate therefore depends on the
//  caller's frame, and it never writes *outSlot -- LookupBnk still drives the
//  bank open chain with the device as both query object and entry, exactly as
//  the original does (its v7 = a2 re-read is the untouched device).
//  [NOT byte-identical] (the original is thiscall + retn 4 over
//  (out slot, name, mode), the rebuild is the build-wide stdcall-obj-first
//  convention like Win32FileSystemOpen).
static int WINAPI Win32DeviceHandlerDetach(void *obj, void *outSlot,
                                           void *nameBuf, int mode)
{
    (void)nameBuf; (void)mode;
    ReqBucketMergeAll(outSlot, *(int *)((char *)obj + 0x08));
    return 0;
}


//  Win32DeviceHandlerStore  (sub_1_18B1510, 0x18B1520 - 0x18B152A) -- the
//  device vt[5]: the original is `mov eax,[esp+4]; mov [ecx+8],eax; retn 4`
//  -- the thiscall + `retn 4` hybrid that stores its stack argument into the
//  +0x08 handler word (the threshold word the vt[4] detach pushes into
//  ReqBucketMergeAll, where ReqListMerge compares the payload vtable +0x14
//  results against it) and hands the stored value back.  The ctor
//  (Win32DeviceCtor) zeroes the word at +0x08.  No caller in this build
//  dispatches the slot yet -- it is wired into g_Win32DeviceVtable[5] so the
//  dispatch reaches a real body instead of the NULL stub.  [NOT
//  byte-identical] (the original is the thiscall ECX + `retn 4` over one
//  stack argument; declared object-first stdcall here like every other slot).
static int WINAPI Win32DeviceHandlerStore(void *obj, int value)
{
    *(int *)((char *)obj + 0x08) = value;
    return value;
}


//  Win32DeviceAlwaysOne  (sub_18B1510, 0x18B1510 - 0x18B1512) -- the device
//  vt[7] (`mov al,1; retn`): the constant-1 query the original answers with.
//  It matters on the BankFileSystemOpen guard: with the untouched device
//  flowing in as the entry (the vt[4] detach leaves the out slot alone), the
//  vt[7] size accessor reports 1 < 0xC, so the bank open takes its fail path
//  (*out = 0) exactly as the original does.  [NOT byte-identical] (the stub
//  body; the original is a no-argument thiscall `retn 0`, the rebuild is the
//  build-wide stdcall-obj-first convention like every other slot here).
static unsigned WINAPI Win32DeviceAlwaysOne(void *obj)
{
    (void)obj;
    return 1;
}


// the device vtable (original `??_7CWin32Device@LHVFS@@6B@` at 0x1BF75E0,
// 9 slots: the COM base's QueryInterface / AddRef / Release, the vt[3]
// "Win32" device-name assign (Win32DeviceNameAssign, sub_18B1760 -- above),
// the vt[4] handler detach
// (sub_18B1600 -- Win32DeviceHandlerDetach above), the vt[5] handler store
// (sub_18B1520 -- Win32DeviceHandlerStore above), the vt[6] error report
// (sub_18C4460), the vt[7] `return 1` stub (sub_18B1510 --
// Win32DeviceAlwaysOne above) and the vt[8] deleting dtor).
static void *g_Win32DeviceVtable[9] =
{
    (void *)Win32DeviceQueryInterface,   // [0] sub_5A9F40
    (void *)Win32DeviceAddRef,           // [1] sub_5A9EA0
    (void *)Win32DeviceRelease,          // [2] sub_5A9EE0
    (void *)Win32DeviceNameAssign,       // [3] sub_18B1760 (the vt[3] dispatch)
    (void *)Win32DeviceHandlerDetach,    // [4] sub_18B1600 (the vt[4] dispatch)
    (void *)Win32DeviceHandlerStore,     // [5] sub_18B1520 (the vt[5] dispatch)
    (void *)Win32DeviceReportHandler,    // [6] sub_18C4460 (the vt[6] dispatch)
    (void *)Win32DeviceAlwaysOne,        // [7] sub_18B1510 (the vt[7] size guard)
    (void *)Win32DeviceDeletingDtor      // [8] sub_5A9D50
};


//  InitSmallNameMapSentinel  (0x5AB0B0 - 0x5AB0F6) -- the error-handler
//  small map's sentinel node init (the 24-byte-node sibling of
//  InitNameMapSentinel's 48-byte RB debug node).  The tree object is the
//  first argument (the original threads it in ESI, the node in EAX).
//  Allocates a 24-byte block, zeroes the left / parent / right words,
//  sets the +0x14 colour / +0x15 sentinel-flag bytes to 1, self-loops the
//  three pointers, stores the block in the +0x18 sentinel slot and zeroes
//  the +0x1C node count.  The original's OOM path is a wild write through
//  the NULL node (it stores the flags and the self-loop unconditionally),
//  so the stand-in skips it on failure -- the same approach as
//  InitNameMapSentinel.  [NOT byte-identical] placement-dependent (the
//  relative E8 call to LHAlloc).
static void *InitSmallNameMapSentinel(void *tree)
{
    char *t = (char *)tree;
    char *block = (char *)LHAlloc(24);

    if (block != 0)
        *(DWORD *)block = 0;                     // +0x00 left
    if (block != 0)
        *(DWORD *)(block + 4) = 0;               // +0x04 parent
    if (block != 0)
        *(DWORD *)(block + 8) = 0;               // +0x08 right
    if (block != 0)
    {
        *(BYTE *)(block + 0x14) = 1;             // +0x14 colour = black
        *(void **)(t + 0x18) = block;            // +0x18 the sentinel slot
        *(BYTE *)(block + 0x15) = 1;             // +0x15 the sentinel flag
        *(DWORD *)(block + 4)  = (DWORD)block;   // parent = the block
        *(DWORD *)block        = (DWORD)block;   // left = the block
        *(DWORD *)(block + 8)  = (DWORD)block;   // right = the block
        *(DWORD *)(t + 0x1C)   = 0;              // +0x1C the node count
    }
    else
    {
        *(void **)(t + 0x18) = 0;                // the OOM stand-in
        *(DWORD *)(t + 0x1C) = 0;
    }
    return block;
}


// forward decls for the two wide-string helpers the status-name table fill
// below uses; both are static and defined further down in this file.
static void WideRecordReset(F3WString *r);
static F3WString *F3WStringCopyRaw(F3WString *dst,
                                   const wchar_t *src);


// ============================================================
//  Win32DeviceFillStatusNames  (0x18B17E0 - 0x18C4032)  -- the
//  LHVFS::CWin32Device LHVFS_REQSTAT status-name table fill (the 75858-byte
//  function; 68 percent of the whole reconstructed .text).
//
//  void Win32DeviceFillStatusNames(void *obj)   -- the original's caller
//  pushes the object and the body ends in `retn 4`, i.e. a cdecl free
//  function with callee cleanup; the object is *not* in ECX (the body
//  never reads ECX as `this`), so it is not a thiscall method.
//
//  The original is one fully unrolled 1204-iteration body -- `__alloca_probe
//  0x83B4` reserves 1204 private 28-byte F3WString temporaries (28 bytes
//  apart, plus one shared 4-byte key slot) and every iteration repeats the
//  same four calls:
//
//      F3WStringCopyRaw(&tmp, L"<name>");                  // sub_5A9E20
//      F3WString *v = NameMapTreeFindOrInsert(tree, &key); // sub_5AA1A0
//      SpeechBankWideAssign(v, &tmp, 0, 0xFFFFFFFF);       // sub_435B20
//      F3WStringClear(&tmp);                               // sub_435A10
//
//  (sub_435A10 is the free-then-reset idiom the project already has twice:
//  `WideRecordReset` at sub_435780 and `F3WStringClear` -- this call uses the
//  local sub_435780 twin, the same 4-instruction body.)
//
//  where `tree` is the device's +0x44 name-map tree object.  Every key is
//  distinct, so looping over the g_Win32DeviceStatusNames table below (the
//  original's 1204 hard-coded (LHVFS_REQSTAT_* / Win32 ERROR_* code, name)
//  pairs, in the original's order) builds exactly the same tree, and one
//  reused temporary is observationally identical to 1204 private ones:
//  F3WStringCopyRaw re-initialises the string at the top of every iteration
//  and the reset drops its heap buffer at the bottom.
//  [NOT byte-identical] placement-dependent (the 4817 relative E8 calls,
//  the __alloca_probe frame and the high-VA .rdata string references), so
//  this is a C++ loop over a static table.
// ============================================================

// the (status code, display name) pairs the original unrolls, in order.
typedef struct Win32DeviceStatusName
{
    DWORD           code;
    const wchar_t  *name;
} Win32DeviceStatusName;

static const Win32DeviceStatusName g_Win32DeviceStatusNames[] =
{
    { 0xA0000001u, L"LHVFS_REQSTAT_FAILED" },
    { 0xA0000100u, L"LHVFS_REQSTAT_MEDIA_ERROR" },
    { 0xA0000101u, L"LHVFS_REQSTAT_DEVICE_ERROR" },
    { 0xA0000102u, L"LHVFS_REQSTAT_REQUEST_ERROR" },
    { 0xA0000103u, L"LHVFS_REQSTAT_FILESYSTEM_ERROR" },
    { 0xA0000104u, L"LHVFS_REQSTAT_FILE_ERROR" },
    { 0xA0000105u, L"LHVFS_REQSTAT_SYSTEM_ERROR" },
    { 0xA0000200u, L"LHVFS_REQSTAT_MEDIA_REMOVED" },
    { 0xA0000201u, L"LHVFS_REQSTAT_MEDIA_FULL" },
    { 0xA0000202u, L"LHVFS_REQSTAT_SYSTEM_OUTOFMEM" },
    { 0x00000000u, L"ERROR_SUCCESS" },
    { 0x00000001u, L"ERROR_INVALID_FUNCTION" },
    { 0x00000002u, L"ERROR_FILE_NOT_FOUND" },
    { 0x00000003u, L"ERROR_PATH_NOT_FOUND" },
    { 0x00000004u, L"ERROR_TOO_MANY_OPEN_FILES" },
    { 0x00000005u, L"ERROR_ACCESS_DENIED" },
    { 0x00000006u, L"ERROR_INVALID_HANDLE" },
    { 0x00000007u, L"ERROR_ARENA_TRASHED" },
    { 0x00000008u, L"ERROR_NOT_ENOUGH_MEMORY" },
    { 0x00000009u, L"ERROR_INVALID_BLOCK" },
    { 0x0000000Au, L"ERROR_BAD_ENVIRONMENT" },
    { 0x0000000Bu, L"ERROR_BAD_FORMAT" },
    { 0x0000000Cu, L"ERROR_INVALID_ACCESS" },
    { 0x0000000Du, L"ERROR_INVALID_DATA" },
    { 0x0000000Eu, L"ERROR_OUTOFMEMORY" },
    { 0x0000000Fu, L"ERROR_INVALID_DRIVE" },
    { 0x00000010u, L"ERROR_CURRENT_DIRECTORY" },
    { 0x00000011u, L"ERROR_NOT_SAME_DEVICE" },
    { 0x00000012u, L"ERROR_NO_MORE_FILES" },
    { 0x00000013u, L"ERROR_WRITE_PROTECT" },
    { 0x00000014u, L"ERROR_BAD_UNIT" },
    { 0x00000015u, L"ERROR_NOT_READY" },
    { 0x00000016u, L"ERROR_BAD_COMMAND" },
    { 0x00000017u, L"ERROR_CRC" },
    { 0x00000018u, L"ERROR_BAD_LENGTH" },
    { 0x00000019u, L"ERROR_SEEK" },
    { 0x0000001Au, L"ERROR_NOT_DOS_DISK" },
    { 0x0000001Bu, L"ERROR_SECTOR_NOT_FOUND" },
    { 0x0000001Cu, L"ERROR_OUT_OF_PAPER" },
    { 0x0000001Du, L"ERROR_WRITE_FAULT" },
    { 0x0000001Eu, L"ERROR_READ_FAULT" },
    { 0x0000001Fu, L"ERROR_GEN_FAILURE" },
    { 0x00000020u, L"ERROR_SHARING_VIOLATION" },
    { 0x00000021u, L"ERROR_LOCK_VIOLATION" },
    { 0x00000022u, L"ERROR_WRONG_DISK" },
    { 0x00000024u, L"ERROR_SHARING_BUFFER_EXCEEDED" },
    { 0x00000026u, L"ERROR_HANDLE_EOF" },
    { 0x00000027u, L"ERROR_HANDLE_DISK_FULL" },
    { 0x00000032u, L"ERROR_NOT_SUPPORTED" },
    { 0x00000033u, L"ERROR_REM_NOT_LIST" },
    { 0x00000034u, L"ERROR_DUP_NAME" },
    { 0x00000035u, L"ERROR_BAD_NETPATH" },
    { 0x00000036u, L"ERROR_NETWORK_BUSY" },
    { 0x00000037u, L"ERROR_DEV_NOT_EXIST" },
    { 0x00000038u, L"ERROR_TOO_MANY_CMDS" },
    { 0x00000039u, L"ERROR_ADAP_HDW_ERR" },
    { 0x0000003Au, L"ERROR_BAD_NET_RESP" },
    { 0x0000003Bu, L"ERROR_UNEXP_NET_ERR" },
    { 0x0000003Cu, L"ERROR_BAD_REM_ADAP" },
    { 0x0000003Du, L"ERROR_PRINTQ_FULL" },
    { 0x0000003Eu, L"ERROR_NO_SPOOL_SPACE" },
    { 0x0000003Fu, L"ERROR_PRINT_CANCELLED" },
    { 0x00000040u, L"ERROR_NETNAME_DELETED" },
    { 0x00000041u, L"ERROR_NETWORK_ACCESS_DENIED" },
    { 0x00000042u, L"ERROR_BAD_DEV_TYPE" },
    { 0x00000043u, L"ERROR_BAD_NET_NAME" },
    { 0x00000044u, L"ERROR_TOO_MANY_NAMES" },
    { 0x00000045u, L"ERROR_TOO_MANY_SESS" },
    { 0x00000046u, L"ERROR_SHARING_PAUSED" },
    { 0x00000047u, L"ERROR_REQ_NOT_ACCEP" },
    { 0x00000048u, L"ERROR_REDIR_PAUSED" },
    { 0x00000050u, L"ERROR_FILE_EXISTS" },
    { 0x00000052u, L"ERROR_CANNOT_MAKE" },
    { 0x00000053u, L"ERROR_FAIL_I24" },
    { 0x00000054u, L"ERROR_OUT_OF_STRUCTURES" },
    { 0x00000055u, L"ERROR_ALREADY_ASSIGNED" },
    { 0x00000056u, L"ERROR_INVALID_PASSWORD" },
    { 0x00000057u, L"ERROR_INVALID_PARAMETER" },
    { 0x00000058u, L"ERROR_NET_WRITE_FAULT" },
    { 0x00000059u, L"ERROR_NO_PROC_SLOTS" },
    { 0x00000064u, L"ERROR_TOO_MANY_SEMAPHORES" },
    { 0x00000065u, L"ERROR_EXCL_SEM_ALREADY_OWNED" },
    { 0x00000066u, L"ERROR_SEM_IS_SET" },
    { 0x00000067u, L"ERROR_TOO_MANY_SEM_REQUESTS" },
    { 0x00000068u, L"ERROR_INVALID_AT_INTERRUPT_TIME" },
    { 0x00000069u, L"ERROR_SEM_OWNER_DIED" },
    { 0x0000006Au, L"ERROR_SEM_USER_LIMIT" },
    { 0x0000006Bu, L"ERROR_DISK_CHANGE" },
    { 0x0000006Cu, L"ERROR_DRIVE_LOCKED" },
    { 0x0000006Du, L"ERROR_BROKEN_PIPE" },
    { 0x0000006Eu, L"ERROR_OPEN_FAILED" },
    { 0x0000006Fu, L"ERROR_BUFFER_OVERFLOW" },
    { 0x00000070u, L"ERROR_DISK_FULL" },
    { 0x00000071u, L"ERROR_NO_MORE_SEARCH_HANDLES" },
    { 0x00000072u, L"ERROR_INVALID_TARGET_HANDLE" },
    { 0x00000075u, L"ERROR_INVALID_CATEGORY" },
    { 0x00000076u, L"ERROR_INVALID_VERIFY_SWITCH" },
    { 0x00000077u, L"ERROR_BAD_DRIVER_LEVEL" },
    { 0x00000078u, L"ERROR_CALL_NOT_IMPLEMENTED" },
    { 0x00000079u, L"ERROR_SEM_TIMEOUT" },
    { 0x0000007Au, L"ERROR_INSUFFICIENT_BUFFER" },
    { 0x0000007Bu, L"ERROR_INVALID_NAME" },
    { 0x0000007Cu, L"ERROR_INVALID_LEVEL" },
    { 0x0000007Du, L"ERROR_NO_VOLUME_LABEL" },
    { 0x0000007Eu, L"ERROR_MOD_NOT_FOUND" },
    { 0x0000007Fu, L"ERROR_PROC_NOT_FOUND" },
    { 0x00000080u, L"ERROR_WAIT_NO_CHILDREN" },
    { 0x00000081u, L"ERROR_CHILD_NOT_COMPLETE" },
    { 0x00000082u, L"ERROR_DIRECT_ACCESS_HANDLE" },
    { 0x00000083u, L"ERROR_NEGATIVE_SEEK" },
    { 0x00000084u, L"ERROR_SEEK_ON_DEVICE" },
    { 0x00000085u, L"ERROR_IS_JOIN_TARGET" },
    { 0x00000086u, L"ERROR_IS_JOINED" },
    { 0x00000087u, L"ERROR_IS_SUBSTED" },
    { 0x00000088u, L"ERROR_NOT_JOINED" },
    { 0x00000089u, L"ERROR_NOT_SUBSTED" },
    { 0x0000008Au, L"ERROR_JOIN_TO_JOIN" },
    { 0x0000008Bu, L"ERROR_SUBST_TO_SUBST" },
    { 0x0000008Cu, L"ERROR_JOIN_TO_SUBST" },
    { 0x0000008Du, L"ERROR_SUBST_TO_JOIN" },
    { 0x0000008Eu, L"ERROR_BUSY_DRIVE" },
    { 0x0000008Fu, L"ERROR_SAME_DRIVE" },
    { 0x00000090u, L"ERROR_DIR_NOT_ROOT" },
    { 0x00000091u, L"ERROR_DIR_NOT_EMPTY" },
    { 0x00000092u, L"ERROR_IS_SUBST_PATH" },
    { 0x00000093u, L"ERROR_IS_JOIN_PATH" },
    { 0x00000094u, L"ERROR_PATH_BUSY" },
    { 0x00000095u, L"ERROR_IS_SUBST_TARGET" },
    { 0x00000096u, L"ERROR_SYSTEM_TRACE" },
    { 0x00000097u, L"ERROR_INVALID_EVENT_COUNT" },
    { 0x00000098u, L"ERROR_TOO_MANY_MUXWAITERS" },
    { 0x00000099u, L"ERROR_INVALID_LIST_FORMAT" },
    { 0x0000009Au, L"ERROR_LABEL_TOO_LONG" },
    { 0x0000009Bu, L"ERROR_TOO_MANY_TCBS" },
    { 0x0000009Cu, L"ERROR_SIGNAL_REFUSED" },
    { 0x0000009Du, L"ERROR_DISCARDED" },
    { 0x0000009Eu, L"ERROR_NOT_LOCKED" },
    { 0x0000009Fu, L"ERROR_BAD_THREADID_ADDR" },
    { 0x000000A0u, L"ERROR_BAD_ARGUMENTS" },
    { 0x000000A1u, L"ERROR_BAD_PATHNAME" },
    { 0x000000A2u, L"ERROR_SIGNAL_PENDING" },
    { 0x000000A4u, L"ERROR_MAX_THRDS_REACHED" },
    { 0x000000A7u, L"ERROR_LOCK_FAILED" },
    { 0x000000AAu, L"ERROR_BUSY" },
    { 0x000000ADu, L"ERROR_CANCEL_VIOLATION" },
    { 0x000000AEu, L"ERROR_ATOMIC_LOCKS_NOT_SUPPORTED" },
    { 0x000000B4u, L"ERROR_INVALID_SEGMENT_NUMBER" },
    { 0x000000B6u, L"ERROR_INVALID_ORDINAL" },
    { 0x000000B7u, L"ERROR_ALREADY_EXISTS" },
    { 0x000000BAu, L"ERROR_INVALID_FLAG_NUMBER" },
    { 0x000000BBu, L"ERROR_SEM_NOT_FOUND" },
    { 0x000000BCu, L"ERROR_INVALID_STARTING_CODESEG" },
    { 0x000000BDu, L"ERROR_INVALID_STACKSEG" },
    { 0x000000BEu, L"ERROR_INVALID_MODULETYPE" },
    { 0x000000BFu, L"ERROR_INVALID_EXE_SIGNATURE" },
    { 0x000000C0u, L"ERROR_EXE_MARKED_INVALID" },
    { 0x000000C1u, L"ERROR_BAD_EXE_FORMAT" },
    { 0x000000C2u, L"ERROR_ITERATED_DATA_EXCEEDS_64k" },
    { 0x000000C3u, L"ERROR_INVALID_MINALLOCSIZE" },
    { 0x000000C4u, L"ERROR_DYNLINK_FROM_INVALID_RING" },
    { 0x000000C5u, L"ERROR_IOPL_NOT_ENABLED" },
    { 0x000000C6u, L"ERROR_INVALID_SEGDPL" },
    { 0x000000C7u, L"ERROR_AUTODATASEG_EXCEEDS_64k" },
    { 0x000000C8u, L"ERROR_RING2SEG_MUST_BE_MOVABLE" },
    { 0x000000C9u, L"ERROR_RELOC_CHAIN_XEEDS_SEGLIM" },
    { 0x000000CAu, L"ERROR_INFLOOP_IN_RELOC_CHAIN" },
    { 0x000000CBu, L"ERROR_ENVVAR_NOT_FOUND" },
    { 0x000000CDu, L"ERROR_NO_SIGNAL_SENT" },
    { 0x000000CEu, L"ERROR_FILENAME_EXCED_RANGE" },
    { 0x000000CFu, L"ERROR_RING2_STACK_IN_USE" },
    { 0x000000D0u, L"ERROR_META_EXPANSION_TOO_LONG" },
    { 0x000000D1u, L"ERROR_INVALID_SIGNAL_NUMBER" },
    { 0x000000D2u, L"ERROR_THREAD_1_INACTIVE" },
    { 0x000000D4u, L"ERROR_LOCKED" },
    { 0x000000D6u, L"ERROR_TOO_MANY_MODULES" },
    { 0x000000D7u, L"ERROR_NESTING_NOT_ALLOWED" },
    { 0x000000D8u, L"ERROR_EXE_MACHINE_TYPE_MISMATCH" },
    { 0x000000E6u, L"ERROR_BAD_PIPE" },
    { 0x000000E7u, L"ERROR_PIPE_BUSY" },
    { 0x000000E8u, L"ERROR_NO_DATA" },
    { 0x000000E9u, L"ERROR_PIPE_NOT_CONNECTED" },
    { 0x000000EAu, L"ERROR_MORE_DATA" },
    { 0x000000F0u, L"ERROR_VC_DISCONNECTED" },
    { 0x000000FEu, L"ERROR_INVALID_EA_NAME" },
    { 0x000000FFu, L"ERROR_EA_LIST_INCONSISTENT" },
    { 0x00000103u, L"ERROR_NO_MORE_ITEMS" },
    { 0x0000010Au, L"ERROR_CANNOT_COPY" },
    { 0x0000010Bu, L"ERROR_DIRECTORY" },
    { 0x00000113u, L"ERROR_EAS_DIDNT_FIT" },
    { 0x00000114u, L"ERROR_EA_FILE_CORRUPT" },
    { 0x00000115u, L"ERROR_EA_TABLE_FULL" },
    { 0x00000116u, L"ERROR_INVALID_EA_HANDLE" },
    { 0x0000011Au, L"ERROR_EAS_NOT_SUPPORTED" },
    { 0x00000120u, L"ERROR_NOT_OWNER" },
    { 0x0000012Au, L"ERROR_TOO_MANY_POSTS" },
    { 0x0000012Bu, L"ERROR_PARTIAL_COPY" },
    { 0x0000012Cu, L"ERROR_OPLOCK_NOT_GRANTED" },
    { 0x0000012Du, L"ERROR_INVALID_OPLOCK_PROTOCOL" },
    { 0x0000013Du, L"ERROR_MR_MID_NOT_FOUND" },
    { 0x000001E7u, L"ERROR_INVALID_ADDRESS" },
    { 0x00000216u, L"ERROR_ARITHMETIC_OVERFLOW" },
    { 0x00000217u, L"ERROR_PIPE_CONNECTED" },
    { 0x00000218u, L"ERROR_PIPE_LISTENING" },
    { 0x000003E2u, L"ERROR_EA_ACCESS_DENIED" },
    { 0x000003E3u, L"ERROR_OPERATION_ABORTED" },
    { 0x000003E4u, L"ERROR_IO_INCOMPLETE" },
    { 0x000003E5u, L"ERROR_IO_PENDING" },
    { 0x000003E6u, L"ERROR_NOACCESS" },
    { 0x000003E7u, L"ERROR_SWAPERROR" },
    { 0x000003E9u, L"ERROR_STACK_OVERFLOW" },
    { 0x000003EAu, L"ERROR_INVALID_MESSAGE" },
    { 0x000003EBu, L"ERROR_CAN_NOT_COMPLETE" },
    { 0x000003ECu, L"ERROR_INVALID_FLAGS" },
    { 0x000003EDu, L"ERROR_UNRECOGNIZED_VOLUME" },
    { 0x000003EEu, L"ERROR_FILE_INVALID" },
    { 0x000003EFu, L"ERROR_FULLSCREEN_MODE" },
    { 0x000003F0u, L"ERROR_NO_TOKEN" },
    { 0x000003F1u, L"ERROR_BADDB" },
    { 0x000003F2u, L"ERROR_BADKEY" },
    { 0x000003F3u, L"ERROR_CANTOPEN" },
    { 0x000003F4u, L"ERROR_CANTREAD" },
    { 0x000003F5u, L"ERROR_CANTWRITE" },
    { 0x000003F6u, L"ERROR_REGISTRY_RECOVERED" },
    { 0x000003F7u, L"ERROR_REGISTRY_CORRUPT" },
    { 0x000003F8u, L"ERROR_REGISTRY_IO_FAILED" },
    { 0x000003F9u, L"ERROR_NOT_REGISTRY_FILE" },
    { 0x000003FAu, L"ERROR_KEY_DELETED" },
    { 0x000003FBu, L"ERROR_NO_LOG_SPACE" },
    { 0x000003FCu, L"ERROR_KEY_HAS_CHILDREN" },
    { 0x000003FDu, L"ERROR_CHILD_MUST_BE_VOLATILE" },
    { 0x000003FEu, L"ERROR_NOTIFY_ENUM_DIR" },
    { 0x0000041Bu, L"ERROR_DEPENDENT_SERVICES_RUNNING" },
    { 0x0000041Cu, L"ERROR_INVALID_SERVICE_CONTROL" },
    { 0x0000041Du, L"ERROR_SERVICE_REQUEST_TIMEOUT" },
    { 0x0000041Eu, L"ERROR_SERVICE_NO_THREAD" },
    { 0x0000041Fu, L"ERROR_SERVICE_DATABASE_LOCKED" },
    { 0x00000420u, L"ERROR_SERVICE_ALREADY_RUNNING" },
    { 0x00000421u, L"ERROR_INVALID_SERVICE_ACCOUNT" },
    { 0x00000422u, L"ERROR_SERVICE_DISABLED" },
    { 0x00000423u, L"ERROR_CIRCULAR_DEPENDENCY" },
    { 0x00000424u, L"ERROR_SERVICE_DOES_NOT_EXIST" },
    { 0x00000425u, L"ERROR_SERVICE_CANNOT_ACCEPT_CTRL" },
    { 0x00000426u, L"ERROR_SERVICE_NOT_ACTIVE" },
    { 0x00000427u, L"ERROR_FAILED_SERVICE_CONTROLLER_CONNECT" },
    { 0x00000428u, L"ERROR_EXCEPTION_IN_SERVICE" },
    { 0x00000429u, L"ERROR_DATABASE_DOES_NOT_EXIST" },
    { 0x0000042Au, L"ERROR_SERVICE_SPECIFIC_ERROR" },
    { 0x0000042Bu, L"ERROR_PROCESS_ABORTED" },
    { 0x0000042Cu, L"ERROR_SERVICE_DEPENDENCY_FAIL" },
    { 0x0000042Du, L"ERROR_SERVICE_LOGON_FAILED" },
    { 0x0000042Eu, L"ERROR_SERVICE_START_HANG" },
    { 0x0000042Fu, L"ERROR_INVALID_SERVICE_LOCK" },
    { 0x00000430u, L"ERROR_SERVICE_MARKED_FOR_DELETE" },
    { 0x00000431u, L"ERROR_SERVICE_EXISTS" },
    { 0x00000432u, L"ERROR_ALREADY_RUNNING_LKG" },
    { 0x00000433u, L"ERROR_SERVICE_DEPENDENCY_DELETED" },
    { 0x00000434u, L"ERROR_BOOT_ALREADY_ACCEPTED" },
    { 0x00000435u, L"ERROR_SERVICE_NEVER_STARTED" },
    { 0x00000436u, L"ERROR_DUPLICATE_SERVICE_NAME" },
    { 0x00000437u, L"ERROR_DIFFERENT_SERVICE_ACCOUNT" },
    { 0x00000438u, L"ERROR_CANNOT_DETECT_DRIVER_FAILURE" },
    { 0x00000439u, L"ERROR_CANNOT_DETECT_PROCESS_ABORT" },
    { 0x0000043Au, L"ERROR_NO_RECOVERY_PROGRAM" },
    { 0x0000043Bu, L"ERROR_SERVICE_NOT_IN_EXE" },
    { 0x0000044Cu, L"ERROR_END_OF_MEDIA" },
    { 0x0000044Du, L"ERROR_FILEMARK_DETECTED" },
    { 0x0000044Eu, L"ERROR_BEGINNING_OF_MEDIA" },
    { 0x0000044Fu, L"ERROR_SETMARK_DETECTED" },
    { 0x00000450u, L"ERROR_NO_DATA_DETECTED" },
    { 0x00000451u, L"ERROR_PARTITION_FAILURE" },
    { 0x00000452u, L"ERROR_INVALID_BLOCK_LENGTH" },
    { 0x00000453u, L"ERROR_DEVICE_NOT_PARTITIONED" },
    { 0x00000454u, L"ERROR_UNABLE_TO_LOCK_MEDIA" },
    { 0x00000455u, L"ERROR_UNABLE_TO_UNLOAD_MEDIA" },
    { 0x00000456u, L"ERROR_MEDIA_CHANGED" },
    { 0x00000457u, L"ERROR_BUS_RESET" },
    { 0x00000458u, L"ERROR_NO_MEDIA_IN_DRIVE" },
    { 0x00000459u, L"ERROR_NO_UNICODE_TRANSLATION" },
    { 0x0000045Au, L"ERROR_DLL_INIT_FAILED" },
    { 0x0000045Bu, L"ERROR_SHUTDOWN_IN_PROGRESS" },
    { 0x0000045Cu, L"ERROR_NO_SHUTDOWN_IN_PROGRESS" },
    { 0x0000045Du, L"ERROR_IO_DEVICE" },
    { 0x0000045Eu, L"ERROR_SERIAL_NO_DEVICE" },
    { 0x0000045Fu, L"ERROR_IRQ_BUSY" },
    { 0x00000460u, L"ERROR_MORE_WRITES" },
    { 0x00000461u, L"ERROR_COUNTER_TIMEOUT" },
    { 0x00000462u, L"ERROR_FLOPPY_ID_MARK_NOT_FOUND" },
    { 0x00000463u, L"ERROR_FLOPPY_WRONG_CYLINDER" },
    { 0x00000464u, L"ERROR_FLOPPY_UNKNOWN_ERROR" },
    { 0x00000465u, L"ERROR_FLOPPY_BAD_REGISTERS" },
    { 0x00000466u, L"ERROR_DISK_RECALIBRATE_FAILED" },
    { 0x00000467u, L"ERROR_DISK_OPERATION_FAILED" },
    { 0x00000468u, L"ERROR_DISK_RESET_FAILED" },
    { 0x00000469u, L"ERROR_EOM_OVERFLOW" },
    { 0x0000046Au, L"ERROR_NOT_ENOUGH_SERVER_MEMORY" },
    { 0x0000046Bu, L"ERROR_POSSIBLE_DEADLOCK" },
    { 0x0000046Cu, L"ERROR_MAPPED_ALIGNMENT" },
    { 0x00000474u, L"ERROR_SET_POWER_STATE_VETOED" },
    { 0x00000475u, L"ERROR_SET_POWER_STATE_FAILED" },
    { 0x00000476u, L"ERROR_TOO_MANY_LINKS" },
    { 0x0000047Eu, L"ERROR_OLD_WIN_VERSION" },
    { 0x0000047Fu, L"ERROR_APP_WRONG_OS" },
    { 0x00000480u, L"ERROR_SINGLE_INSTANCE_APP" },
    { 0x00000481u, L"ERROR_RMODE_APP" },
    { 0x00000482u, L"ERROR_INVALID_DLL" },
    { 0x00000483u, L"ERROR_NO_ASSOCIATION" },
    { 0x00000484u, L"ERROR_DDE_FAIL" },
    { 0x00000485u, L"ERROR_DLL_NOT_FOUND" },
    { 0x00000486u, L"ERROR_NO_MORE_USER_HANDLES" },
    { 0x00000487u, L"ERROR_MESSAGE_SYNC_ONLY" },
    { 0x00000488u, L"ERROR_SOURCE_ELEMENT_EMPTY" },
    { 0x00000489u, L"ERROR_DESTINATION_ELEMENT_FULL" },
    { 0x0000048Au, L"ERROR_ILLEGAL_ELEMENT_ADDRESS" },
    { 0x0000048Bu, L"ERROR_MAGAZINE_NOT_PRESENT" },
    { 0x0000048Cu, L"ERROR_DEVICE_REINITIALIZATION_NEEDED" },
    { 0x0000048Du, L"ERROR_DEVICE_REQUIRES_CLEANING" },
    { 0x0000048Eu, L"ERROR_DEVICE_DOOR_OPEN" },
    { 0x0000048Fu, L"ERROR_DEVICE_NOT_CONNECTED" },
    { 0x00000490u, L"ERROR_NOT_FOUND" },
    { 0x00000491u, L"ERROR_NO_MATCH" },
    { 0x00000492u, L"ERROR_SET_NOT_FOUND" },
    { 0x00000493u, L"ERROR_POINT_NOT_FOUND" },
    { 0x00000494u, L"ERROR_NO_TRACKING_SERVICE" },
    { 0x00000495u, L"ERROR_NO_VOLUME_ID" },
    { 0x00000497u, L"ERROR_UNABLE_TO_REMOVE_REPLACED" },
    { 0x00000498u, L"ERROR_UNABLE_TO_MOVE_REPLACEMENT" },
    { 0x00000499u, L"ERROR_UNABLE_TO_MOVE_REPLACEMENT_2" },
    { 0x0000049Au, L"ERROR_JOURNAL_DELETE_IN_PROGRESS" },
    { 0x0000049Bu, L"ERROR_JOURNAL_NOT_ACTIVE" },
    { 0x0000049Cu, L"ERROR_POTENTIAL_FILE_FOUND" },
    { 0x0000049Du, L"ERROR_JOURNAL_ENTRY_DELETED" },
    { 0x000004B0u, L"ERROR_BAD_DEVICE" },
    { 0x000004B1u, L"ERROR_CONNECTION_UNAVAIL" },
    { 0x000004B2u, L"ERROR_DEVICE_ALREADY_REMEMBERED" },
    { 0x000004B3u, L"ERROR_NO_NET_OR_BAD_PATH" },
    { 0x000004B4u, L"ERROR_BAD_PROVIDER" },
    { 0x000004B5u, L"ERROR_CANNOT_OPEN_PROFILE" },
    { 0x000004B6u, L"ERROR_BAD_PROFILE" },
    { 0x000004B7u, L"ERROR_NOT_CONTAINER" },
    { 0x000004B8u, L"ERROR_EXTENDED_ERROR" },
    { 0x000004B9u, L"ERROR_INVALID_GROUPNAME" },
    { 0x000004BAu, L"ERROR_INVALID_COMPUTERNAME" },
    { 0x000004BBu, L"ERROR_INVALID_EVENTNAME" },
    { 0x000004BCu, L"ERROR_INVALID_DOMAINNAME" },
    { 0x000004BDu, L"ERROR_INVALID_SERVICENAME" },
    { 0x000004BEu, L"ERROR_INVALID_NETNAME" },
    { 0x000004BFu, L"ERROR_INVALID_SHARENAME" },
    { 0x000004C0u, L"ERROR_INVALID_PASSWORDNAME" },
    { 0x000004C1u, L"ERROR_INVALID_MESSAGENAME" },
    { 0x000004C2u, L"ERROR_INVALID_MESSAGEDEST" },
    { 0x000004C3u, L"ERROR_SESSION_CREDENTIAL_CONFLICT" },
    { 0x000004C4u, L"ERROR_REMOTE_SESSION_LIMIT_EXCEEDED" },
    { 0x000004C5u, L"ERROR_DUP_DOMAINNAME" },
    { 0x000004C6u, L"ERROR_NO_NETWORK" },
    { 0x000004C7u, L"ERROR_CANCELLED" },
    { 0x000004C8u, L"ERROR_USER_MAPPED_FILE" },
    { 0x000004C9u, L"ERROR_CONNECTION_REFUSED" },
    { 0x000004CAu, L"ERROR_GRACEFUL_DISCONNECT" },
    { 0x000004CBu, L"ERROR_ADDRESS_ALREADY_ASSOCIATED" },
    { 0x000004CCu, L"ERROR_ADDRESS_NOT_ASSOCIATED" },
    { 0x000004CDu, L"ERROR_CONNECTION_INVALID" },
    { 0x000004CEu, L"ERROR_CONNECTION_ACTIVE" },
    { 0x000004CFu, L"ERROR_NETWORK_UNREACHABLE" },
    { 0x000004D0u, L"ERROR_HOST_UNREACHABLE" },
    { 0x000004D1u, L"ERROR_PROTOCOL_UNREACHABLE" },
    { 0x000004D2u, L"ERROR_PORT_UNREACHABLE" },
    { 0x000004D3u, L"ERROR_REQUEST_ABORTED" },
    { 0x000004D4u, L"ERROR_CONNECTION_ABORTED" },
    { 0x000004D5u, L"ERROR_RETRY" },
    { 0x000004D6u, L"ERROR_CONNECTION_COUNT_LIMIT" },
    { 0x000004D7u, L"ERROR_LOGIN_TIME_RESTRICTION" },
    { 0x000004D8u, L"ERROR_LOGIN_WKSTA_RESTRICTION" },
    { 0x000004D9u, L"ERROR_INCORRECT_ADDRESS" },
    { 0x000004DAu, L"ERROR_ALREADY_REGISTERED" },
    { 0x000004DBu, L"ERROR_SERVICE_NOT_FOUND" },
    { 0x000004DCu, L"ERROR_NOT_AUTHENTICATED" },
    { 0x000004DDu, L"ERROR_NOT_LOGGED_ON" },
    { 0x000004DEu, L"ERROR_CONTINUE" },
    { 0x000004DFu, L"ERROR_ALREADY_INITIALIZED" },
    { 0x000004E0u, L"ERROR_NO_MORE_DEVICES" },
    { 0x000004E1u, L"ERROR_NO_SUCH_SITE" },
    { 0x000004E2u, L"ERROR_DOMAIN_CONTROLLER_EXISTS" },
    { 0x000004E3u, L"ERROR_ONLY_IF_CONNECTED" },
    { 0x000004E4u, L"ERROR_OVERRIDE_NOCHANGES" },
    { 0x000004E5u, L"ERROR_BAD_USER_PROFILE" },
    { 0x000004E6u, L"ERROR_NOT_SUPPORTED_ON_SBS" },
    { 0x00000500u, L"ERROR_ALREADY_FIBER" },
    { 0x00000501u, L"ERROR_ALREADY_THREAD" },
    { 0x00000507u, L"ERROR_UNIDENTIFIED_ERROR" },
    { 0x00000514u, L"ERROR_NOT_ALL_ASSIGNED" },
    { 0x00000515u, L"ERROR_SOME_NOT_MAPPED" },
    { 0x00000516u, L"ERROR_NO_QUOTAS_FOR_ACCOUNT" },
    { 0x00000517u, L"ERROR_LOCAL_USER_SESSION_KEY" },
    { 0x00000518u, L"ERROR_NULL_LM_PASSWORD" },
    { 0x00000519u, L"ERROR_UNKNOWN_REVISION" },
    { 0x0000051Au, L"ERROR_REVISION_MISMATCH" },
    { 0x0000051Bu, L"ERROR_INVALID_OWNER" },
    { 0x0000051Cu, L"ERROR_INVALID_PRIMARY_GROUP" },
    { 0x0000051Du, L"ERROR_NO_IMPERSONATION_TOKEN" },
    { 0x0000051Eu, L"ERROR_CANT_DISABLE_MANDATORY" },
    { 0x0000051Fu, L"ERROR_NO_LOGON_SERVERS" },
    { 0x00000520u, L"ERROR_NO_SUCH_LOGON_SESSION" },
    { 0x00000521u, L"ERROR_NO_SUCH_PRIVILEGE" },
    { 0x00000522u, L"ERROR_PRIVILEGE_NOT_HELD" },
    { 0x00000523u, L"ERROR_INVALID_ACCOUNT_NAME" },
    { 0x00000524u, L"ERROR_USER_EXISTS" },
    { 0x00000525u, L"ERROR_NO_SUCH_USER" },
    { 0x00000526u, L"ERROR_GROUP_EXISTS" },
    { 0x00000527u, L"ERROR_NO_SUCH_GROUP" },
    { 0x00000528u, L"ERROR_MEMBER_IN_GROUP" },
    { 0x00000529u, L"ERROR_MEMBER_NOT_IN_GROUP" },
    { 0x0000052Au, L"ERROR_LAST_ADMIN" },
    { 0x0000052Bu, L"ERROR_WRONG_PASSWORD" },
    { 0x0000052Cu, L"ERROR_ILL_FORMED_PASSWORD" },
    { 0x0000052Du, L"ERROR_PASSWORD_RESTRICTION" },
    { 0x0000052Eu, L"ERROR_LOGON_FAILURE" },
    { 0x0000052Fu, L"ERROR_ACCOUNT_RESTRICTION" },
    { 0x00000530u, L"ERROR_INVALID_LOGON_HOURS" },
    { 0x00000531u, L"ERROR_INVALID_WORKSTATION" },
    { 0x00000532u, L"ERROR_PASSWORD_EXPIRED" },
    { 0x00000533u, L"ERROR_ACCOUNT_DISABLED" },
    { 0x00000534u, L"ERROR_NONE_MAPPED" },
    { 0x00000535u, L"ERROR_TOO_MANY_LUIDS_REQUESTED" },
    { 0x00000536u, L"ERROR_LUIDS_EXHAUSTED" },
    { 0x00000537u, L"ERROR_INVALID_SUB_AUTHORITY" },
    { 0x00000538u, L"ERROR_INVALID_ACL" },
    { 0x00000539u, L"ERROR_INVALID_SID" },
    { 0x0000053Au, L"ERROR_INVALID_SECURITY_DESCR" },
    { 0x0000053Cu, L"ERROR_BAD_INHERITANCE_ACL" },
    { 0x0000053Du, L"ERROR_SERVER_DISABLED" },
    { 0x0000053Eu, L"ERROR_SERVER_NOT_DISABLED" },
    { 0x0000053Fu, L"ERROR_INVALID_ID_AUTHORITY" },
    { 0x00000540u, L"ERROR_ALLOTTED_SPACE_EXCEEDED" },
    { 0x00000541u, L"ERROR_INVALID_GROUP_ATTRIBUTES" },
    { 0x00000542u, L"ERROR_BAD_IMPERSONATION_LEVEL" },
    { 0x00000543u, L"ERROR_CANT_OPEN_ANONYMOUS" },
    { 0x00000544u, L"ERROR_BAD_VALIDATION_CLASS" },
    { 0x00000545u, L"ERROR_BAD_TOKEN_TYPE" },
    { 0x00000546u, L"ERROR_NO_SECURITY_ON_OBJECT" },
    { 0x00000547u, L"ERROR_CANT_ACCESS_DOMAIN_INFO" },
    { 0x00000548u, L"ERROR_INVALID_SERVER_STATE" },
    { 0x00000549u, L"ERROR_INVALID_DOMAIN_STATE" },
    { 0x0000054Au, L"ERROR_INVALID_DOMAIN_ROLE" },
    { 0x0000054Bu, L"ERROR_NO_SUCH_DOMAIN" },
    { 0x0000054Cu, L"ERROR_DOMAIN_EXISTS" },
    { 0x0000054Du, L"ERROR_DOMAIN_LIMIT_EXCEEDED" },
    { 0x0000054Eu, L"ERROR_INTERNAL_DB_CORRUPTION" },
    { 0x0000054Fu, L"ERROR_INTERNAL_ERROR" },
    { 0x00000550u, L"ERROR_GENERIC_NOT_MAPPED" },
    { 0x00000551u, L"ERROR_BAD_DESCRIPTOR_FORMAT" },
    { 0x00000552u, L"ERROR_NOT_LOGON_PROCESS" },
    { 0x00000553u, L"ERROR_LOGON_SESSION_EXISTS" },
    { 0x00000554u, L"ERROR_NO_SUCH_PACKAGE" },
    { 0x00000555u, L"ERROR_BAD_LOGON_SESSION_STATE" },
    { 0x00000556u, L"ERROR_LOGON_SESSION_COLLISION" },
    { 0x00000557u, L"ERROR_INVALID_LOGON_TYPE" },
    { 0x00000558u, L"ERROR_CANNOT_IMPERSONATE" },
    { 0x00000559u, L"ERROR_RXACT_INVALID_STATE" },
    { 0x0000055Au, L"ERROR_RXACT_COMMIT_FAILURE" },
    { 0x0000055Bu, L"ERROR_SPECIAL_ACCOUNT" },
    { 0x0000055Cu, L"ERROR_SPECIAL_GROUP" },
    { 0x0000055Du, L"ERROR_SPECIAL_USER" },
    { 0x0000055Eu, L"ERROR_MEMBERS_PRIMARY_GROUP" },
    { 0x0000055Fu, L"ERROR_TOKEN_ALREADY_IN_USE" },
    { 0x00000560u, L"ERROR_NO_SUCH_ALIAS" },
    { 0x00000561u, L"ERROR_MEMBER_NOT_IN_ALIAS" },
    { 0x00000562u, L"ERROR_MEMBER_IN_ALIAS" },
    { 0x00000563u, L"ERROR_ALIAS_EXISTS" },
    { 0x00000564u, L"ERROR_LOGON_NOT_GRANTED" },
    { 0x00000565u, L"ERROR_TOO_MANY_SECRETS" },
    { 0x00000566u, L"ERROR_SECRET_TOO_LONG" },
    { 0x00000567u, L"ERROR_INTERNAL_DB_ERROR" },
    { 0x00000568u, L"ERROR_TOO_MANY_CONTEXT_IDS" },
    { 0x00000569u, L"ERROR_LOGON_TYPE_NOT_GRANTED" },
    { 0x0000056Au, L"ERROR_NT_CROSS_ENCRYPTION_REQUIRED" },
    { 0x0000056Bu, L"ERROR_NO_SUCH_MEMBER" },
    { 0x0000056Cu, L"ERROR_INVALID_MEMBER" },
    { 0x0000056Du, L"ERROR_TOO_MANY_SIDS" },
    { 0x0000056Eu, L"ERROR_LM_CROSS_ENCRYPTION_REQUIRED" },
    { 0x0000056Fu, L"ERROR_NO_INHERITANCE" },
    { 0x00000570u, L"ERROR_FILE_CORRUPT" },
    { 0x00000571u, L"ERROR_DISK_CORRUPT" },
    { 0x00000572u, L"ERROR_NO_USER_SESSION_KEY" },
    { 0x00000573u, L"ERROR_LICENSE_QUOTA_EXCEEDED" },
    { 0x00000574u, L"ERROR_WRONG_TARGET_NAME" },
    { 0x00000575u, L"ERROR_MUTUAL_AUTH_FAILED" },
    { 0x00000576u, L"ERROR_TIME_SKEW" },
    { 0x00000578u, L"ERROR_INVALID_WINDOW_HANDLE" },
    { 0x00000579u, L"ERROR_INVALID_MENU_HANDLE" },
    { 0x0000057Au, L"ERROR_INVALID_CURSOR_HANDLE" },
    { 0x0000057Bu, L"ERROR_INVALID_ACCEL_HANDLE" },
    { 0x0000057Cu, L"ERROR_INVALID_HOOK_HANDLE" },
    { 0x0000057Du, L"ERROR_INVALID_DWP_HANDLE" },
    { 0x0000057Eu, L"ERROR_TLW_WITH_WSCHILD" },
    { 0x0000057Fu, L"ERROR_CANNOT_FIND_WND_CLASS" },
    { 0x00000580u, L"ERROR_WINDOW_OF_OTHER_THREAD" },
    { 0x00000581u, L"ERROR_HOTKEY_ALREADY_REGISTERED" },
    { 0x00000582u, L"ERROR_CLASS_ALREADY_EXISTS" },
    { 0x00000583u, L"ERROR_CLASS_DOES_NOT_EXIST" },
    { 0x00000584u, L"ERROR_CLASS_HAS_WINDOWS" },
    { 0x00000585u, L"ERROR_INVALID_INDEX" },
    { 0x00000586u, L"ERROR_INVALID_ICON_HANDLE" },
    { 0x00000587u, L"ERROR_PRIVATE_DIALOG_INDEX" },
    { 0x00000588u, L"ERROR_LISTBOX_ID_NOT_FOUND" },
    { 0x00000589u, L"ERROR_NO_WILDCARD_CHARACTERS" },
    { 0x0000058Au, L"ERROR_CLIPBOARD_NOT_OPEN" },
    { 0x0000058Bu, L"ERROR_HOTKEY_NOT_REGISTERED" },
    { 0x0000058Cu, L"ERROR_WINDOW_NOT_DIALOG" },
    { 0x0000058Du, L"ERROR_CONTROL_ID_NOT_FOUND" },
    { 0x0000058Eu, L"ERROR_INVALID_COMBOBOX_MESSAGE" },
    { 0x0000058Fu, L"ERROR_WINDOW_NOT_COMBOBOX" },
    { 0x00000590u, L"ERROR_INVALID_EDIT_HEIGHT" },
    { 0x00000591u, L"ERROR_DC_NOT_FOUND" },
    { 0x00000592u, L"ERROR_INVALID_HOOK_FILTER" },
    { 0x00000593u, L"ERROR_INVALID_FILTER_PROC" },
    { 0x00000594u, L"ERROR_HOOK_NEEDS_HMOD" },
    { 0x00000595u, L"ERROR_GLOBAL_ONLY_HOOK" },
    { 0x00000596u, L"ERROR_JOURNAL_HOOK_SET" },
    { 0x00000597u, L"ERROR_HOOK_NOT_INSTALLED" },
    { 0x00000598u, L"ERROR_INVALID_LB_MESSAGE" },
    { 0x00000599u, L"ERROR_SETCOUNT_ON_BAD_LB" },
    { 0x0000059Au, L"ERROR_LB_WITHOUT_TABSTOPS" },
    { 0x0000059Bu, L"ERROR_DESTROY_OBJECT_OF_OTHER_THREAD" },
    { 0x0000059Cu, L"ERROR_CHILD_WINDOW_MENU" },
    { 0x0000059Du, L"ERROR_NO_SYSTEM_MENU" },
    { 0x0000059Eu, L"ERROR_INVALID_MSGBOX_STYLE" },
    { 0x0000059Fu, L"ERROR_INVALID_SPI_VALUE" },
    { 0x000005A0u, L"ERROR_SCREEN_ALREADY_LOCKED" },
    { 0x000005A1u, L"ERROR_HWNDS_HAVE_DIFF_PARENT" },
    { 0x000005A2u, L"ERROR_NOT_CHILD_WINDOW" },
    { 0x000005A3u, L"ERROR_INVALID_GW_COMMAND" },
    { 0x000005A4u, L"ERROR_INVALID_THREAD_ID" },
    { 0x000005A5u, L"ERROR_NON_MDICHILD_WINDOW" },
    { 0x000005A6u, L"ERROR_POPUP_ALREADY_ACTIVE" },
    { 0x000005A7u, L"ERROR_NO_SCROLLBARS" },
    { 0x000005A8u, L"ERROR_INVALID_SCROLLBAR_RANGE" },
    { 0x000005A9u, L"ERROR_INVALID_SHOWWIN_COMMAND" },
    { 0x000005AAu, L"ERROR_NO_SYSTEM_RESOURCES" },
    { 0x000005ABu, L"ERROR_NONPAGED_SYSTEM_RESOURCES" },
    { 0x000005ACu, L"ERROR_PAGED_SYSTEM_RESOURCES" },
    { 0x000005ADu, L"ERROR_WORKING_SET_QUOTA" },
    { 0x000005AEu, L"ERROR_PAGEFILE_QUOTA" },
    { 0x000005AFu, L"ERROR_COMMITMENT_LIMIT" },
    { 0x000005B0u, L"ERROR_MENU_ITEM_NOT_FOUND" },
    { 0x000005B1u, L"ERROR_INVALID_KEYBOARD_HANDLE" },
    { 0x000005B2u, L"ERROR_HOOK_TYPE_NOT_ALLOWED" },
    { 0x000005B3u, L"ERROR_REQUIRES_INTERACTIVE_WINDOWSTATION" },
    { 0x000005B4u, L"ERROR_TIMEOUT" },
    { 0x000005B5u, L"ERROR_INVALID_MONITOR_HANDLE" },
    { 0x000005DCu, L"ERROR_EVENTLOG_FILE_CORRUPT" },
    { 0x000005DDu, L"ERROR_EVENTLOG_CANT_START" },
    { 0x000005DEu, L"ERROR_LOG_FILE_FULL" },
    { 0x000005DFu, L"ERROR_EVENTLOG_FILE_CHANGED" },
    { 0x00000641u, L"ERROR_INSTALL_SERVICE_FAILURE" },
    { 0x00000642u, L"ERROR_INSTALL_USEREXIT" },
    { 0x00000643u, L"ERROR_INSTALL_FAILURE" },
    { 0x00000644u, L"ERROR_INSTALL_SUSPEND" },
    { 0x00000645u, L"ERROR_UNKNOWN_PRODUCT" },
    { 0x00000646u, L"ERROR_UNKNOWN_FEATURE" },
    { 0x00000647u, L"ERROR_UNKNOWN_COMPONENT" },
    { 0x00000648u, L"ERROR_UNKNOWN_PROPERTY" },
    { 0x00000649u, L"ERROR_INVALID_HANDLE_STATE" },
    { 0x0000064Au, L"ERROR_BAD_CONFIGURATION" },
    { 0x0000064Bu, L"ERROR_INDEX_ABSENT" },
    { 0x0000064Cu, L"ERROR_INSTALL_SOURCE_ABSENT" },
    { 0x0000064Du, L"ERROR_INSTALL_PACKAGE_VERSION" },
    { 0x0000064Eu, L"ERROR_PRODUCT_UNINSTALLED" },
    { 0x0000064Fu, L"ERROR_BAD_QUERY_SYNTAX" },
    { 0x00000650u, L"ERROR_INVALID_FIELD" },
    { 0x00000651u, L"ERROR_DEVICE_REMOVED" },
    { 0x00000652u, L"ERROR_INSTALL_ALREADY_RUNNING" },
    { 0x00000653u, L"ERROR_INSTALL_PACKAGE_OPEN_FAILED" },
    { 0x00000654u, L"ERROR_INSTALL_PACKAGE_INVALID" },
    { 0x00000655u, L"ERROR_INSTALL_UI_FAILURE" },
    { 0x00000656u, L"ERROR_INSTALL_LOG_FAILURE" },
    { 0x00000657u, L"ERROR_INSTALL_LANGUAGE_UNSUPPORTED" },
    { 0x00000658u, L"ERROR_INSTALL_TRANSFORM_FAILURE" },
    { 0x00000659u, L"ERROR_INSTALL_PACKAGE_REJECTED" },
    { 0x0000065Au, L"ERROR_FUNCTION_NOT_CALLED" },
    { 0x0000065Bu, L"ERROR_FUNCTION_FAILED" },
    { 0x0000065Cu, L"ERROR_INVALID_TABLE" },
    { 0x0000065Du, L"ERROR_DATATYPE_MISMATCH" },
    { 0x0000065Eu, L"ERROR_UNSUPPORTED_TYPE" },
    { 0x0000065Fu, L"ERROR_CREATE_FAILED" },
    { 0x00000660u, L"ERROR_INSTALL_TEMP_UNWRITABLE" },
    { 0x00000661u, L"ERROR_INSTALL_PLATFORM_UNSUPPORTED" },
    { 0x00000662u, L"ERROR_INSTALL_NOTUSED" },
    { 0x00000663u, L"ERROR_PATCH_PACKAGE_OPEN_FAILED" },
    { 0x00000664u, L"ERROR_PATCH_PACKAGE_INVALID" },
    { 0x00000665u, L"ERROR_PATCH_PACKAGE_UNSUPPORTED" },
    { 0x00000666u, L"ERROR_PRODUCT_VERSION" },
    { 0x00000667u, L"ERROR_INVALID_COMMAND_LINE" },
    { 0x00000668u, L"ERROR_INSTALL_REMOTE_DISALLOWED" },
    { 0x00000669u, L"ERROR_SUCCESS_REBOOT_INITIATED" },
    { 0x0000066Au, L"ERROR_PATCH_TARGET_NOT_FOUND" },
    { 0x000006F8u, L"ERROR_INVALID_USER_BUFFER" },
    { 0x000006F9u, L"ERROR_UNRECOGNIZED_MEDIA" },
    { 0x000006FAu, L"ERROR_NO_TRUST_LSA_SECRET" },
    { 0x000006FBu, L"ERROR_NO_TRUST_SAM_ACCOUNT" },
    { 0x000006FCu, L"ERROR_TRUSTED_DOMAIN_FAILURE" },
    { 0x000006FDu, L"ERROR_TRUSTED_RELATIONSHIP_FAILURE" },
    { 0x000006FEu, L"ERROR_TRUST_FAILURE" },
    { 0x00000700u, L"ERROR_NETLOGON_NOT_STARTED" },
    { 0x00000701u, L"ERROR_ACCOUNT_EXPIRED" },
    { 0x00000702u, L"ERROR_REDIRECTOR_HAS_OPEN_HANDLES" },
    { 0x00000703u, L"ERROR_PRINTER_DRIVER_ALREADY_INSTALLED" },
    { 0x00000704u, L"ERROR_UNKNOWN_PORT" },
    { 0x00000705u, L"ERROR_UNKNOWN_PRINTER_DRIVER" },
    { 0x00000706u, L"ERROR_UNKNOWN_PRINTPROCESSOR" },
    { 0x00000707u, L"ERROR_INVALID_SEPARATOR_FILE" },
    { 0x00000708u, L"ERROR_INVALID_PRIORITY" },
    { 0x00000709u, L"ERROR_INVALID_PRINTER_NAME" },
    { 0x0000070Au, L"ERROR_PRINTER_ALREADY_EXISTS" },
    { 0x0000070Bu, L"ERROR_INVALID_PRINTER_COMMAND" },
    { 0x0000070Cu, L"ERROR_INVALID_DATATYPE" },
    { 0x0000070Du, L"ERROR_INVALID_ENVIRONMENT" },
    { 0x0000070Fu, L"ERROR_NOLOGON_INTERDOMAIN_TRUST_ACCOUNT" },
    { 0x00000710u, L"ERROR_NOLOGON_WORKSTATION_TRUST_ACCOUNT" },
    { 0x00000711u, L"ERROR_NOLOGON_SERVER_TRUST_ACCOUNT" },
    { 0x00000712u, L"ERROR_DOMAIN_TRUST_INCONSISTENT" },
    { 0x00000713u, L"ERROR_SERVER_HAS_OPEN_HANDLES" },
    { 0x00000714u, L"ERROR_RESOURCE_DATA_NOT_FOUND" },
    { 0x00000715u, L"ERROR_RESOURCE_TYPE_NOT_FOUND" },
    { 0x00000716u, L"ERROR_RESOURCE_NAME_NOT_FOUND" },
    { 0x00000717u, L"ERROR_RESOURCE_LANG_NOT_FOUND" },
    { 0x00000718u, L"ERROR_NOT_ENOUGH_QUOTA" },
    { 0x0000076Du, L"ERROR_INVALID_TIME" },
    { 0x0000076Eu, L"ERROR_INVALID_FORM_NAME" },
    { 0x0000076Fu, L"ERROR_INVALID_FORM_SIZE" },
    { 0x00000770u, L"ERROR_ALREADY_WAITING" },
    { 0x00000771u, L"ERROR_PRINTER_DELETED" },
    { 0x00000772u, L"ERROR_INVALID_PRINTER_STATE" },
    { 0x00000773u, L"ERROR_PASSWORD_MUST_CHANGE" },
    { 0x00000774u, L"ERROR_DOMAIN_CONTROLLER_NOT_FOUND" },
    { 0x00000775u, L"ERROR_ACCOUNT_LOCKED_OUT" },
    { 0x0000077Fu, L"ERROR_NO_SITENAME" },
    { 0x00000780u, L"ERROR_CANT_ACCESS_FILE" },
    { 0x00000781u, L"ERROR_CANT_RESOLVE_FILENAME" },
    { 0x000017E6u, L"ERROR_NO_BROWSER_SERVERS_FOUND" },
    { 0x000007D0u, L"ERROR_INVALID_PIXEL_FORMAT" },
    { 0x000007D1u, L"ERROR_BAD_DRIVER" },
    { 0x000007D2u, L"ERROR_INVALID_WINDOW_STYLE" },
    { 0x000007D3u, L"ERROR_METAFILE_NOT_SUPPORTED" },
    { 0x000007D4u, L"ERROR_TRANSFORM_NOT_SUPPORTED" },
    { 0x000007D5u, L"ERROR_CLIPPING_NOT_SUPPORTED" },
    { 0x000007DAu, L"ERROR_INVALID_CMM" },
    { 0x000007DBu, L"ERROR_INVALID_PROFILE" },
    { 0x000007DCu, L"ERROR_TAG_NOT_FOUND" },
    { 0x000007DDu, L"ERROR_TAG_NOT_PRESENT" },
    { 0x000007DEu, L"ERROR_DUPLICATE_TAG" },
    { 0x000007DFu, L"ERROR_PROFILE_NOT_ASSOCIATED_WITH_DEVICE" },
    { 0x000007E0u, L"ERROR_PROFILE_NOT_FOUND" },
    { 0x000007E1u, L"ERROR_INVALID_COLORSPACE" },
    { 0x000007E2u, L"ERROR_ICM_NOT_ENABLED" },
    { 0x000007E3u, L"ERROR_DELETING_ICM_XFORM" },
    { 0x000007E4u, L"ERROR_INVALID_TRANSFORM" },
    { 0x000007E5u, L"ERROR_COLORSPACE_MISMATCH" },
    { 0x000007E6u, L"ERROR_INVALID_COLORINDEX" },
    { 0x0000083Cu, L"ERROR_CONNECTED_OTHER_PASSWORD" },
    { 0x0000089Au, L"ERROR_BAD_USERNAME" },
    { 0x000008CAu, L"ERROR_NOT_CONNECTED" },
    { 0x00000961u, L"ERROR_OPEN_FILES" },
    { 0x00000962u, L"ERROR_ACTIVE_CONNECTIONS" },
    { 0x00000964u, L"ERROR_DEVICE_IN_USE" },
    { 0x00000BB8u, L"ERROR_UNKNOWN_PRINT_MONITOR" },
    { 0x00000BB9u, L"ERROR_PRINTER_DRIVER_IN_USE" },
    { 0x00000BBAu, L"ERROR_SPOOL_FILE_NOT_FOUND" },
    { 0x00000BBBu, L"ERROR_SPL_NO_STARTDOC" },
    { 0x00000BBCu, L"ERROR_SPL_NO_ADDJOB" },
    { 0x00000BBDu, L"ERROR_PRINT_PROCESSOR_ALREADY_INSTALLED" },
    { 0x00000BBEu, L"ERROR_PRINT_MONITOR_ALREADY_INSTALLED" },
    { 0x00000BBFu, L"ERROR_INVALID_PRINT_MONITOR" },
    { 0x00000BC0u, L"ERROR_PRINT_MONITOR_IN_USE" },
    { 0x00000BC1u, L"ERROR_PRINTER_HAS_JOBS_QUEUED" },
    { 0x00000BC2u, L"ERROR_SUCCESS_REBOOT_REQUIRED" },
    { 0x00000BC3u, L"ERROR_SUCCESS_RESTART_REQUIRED" },
    { 0x00000BC4u, L"ERROR_PRINTER_NOT_FOUND" },
    { 0x00000FA0u, L"ERROR_WINS_INTERNAL" },
    { 0x00000FA1u, L"ERROR_CAN_NOT_DEL_LOCAL_WINS" },
    { 0x00000FA2u, L"ERROR_STATIC_INIT" },
    { 0x00000FA3u, L"ERROR_INC_BACKUP" },
    { 0x00000FA4u, L"ERROR_FULL_BACKUP" },
    { 0x00000FA5u, L"ERROR_REC_NON_EXISTENT" },
    { 0x00000FA6u, L"ERROR_RPL_NOT_ALLOWED" },
    { 0x00001004u, L"ERROR_DHCP_ADDRESS_CONFLICT" },
    { 0x00001068u, L"ERROR_WMI_GUID_NOT_FOUND" },
    { 0x00001069u, L"ERROR_WMI_INSTANCE_NOT_FOUND" },
    { 0x0000106Au, L"ERROR_WMI_ITEMID_NOT_FOUND" },
    { 0x0000106Bu, L"ERROR_WMI_TRY_AGAIN" },
    { 0x0000106Cu, L"ERROR_WMI_DP_NOT_FOUND" },
    { 0x0000106Du, L"ERROR_WMI_UNRESOLVED_INSTANCE_REF" },
    { 0x0000106Eu, L"ERROR_WMI_ALREADY_ENABLED" },
    { 0x0000106Fu, L"ERROR_WMI_GUID_DISCONNECTED" },
    { 0x00001070u, L"ERROR_WMI_SERVER_UNAVAILABLE" },
    { 0x00001071u, L"ERROR_WMI_DP_FAILED" },
    { 0x00001072u, L"ERROR_WMI_INVALID_MOF" },
    { 0x00001073u, L"ERROR_WMI_INVALID_REGINFO" },
    { 0x00001074u, L"ERROR_WMI_ALREADY_DISABLED" },
    { 0x00001075u, L"ERROR_WMI_READ_ONLY" },
    { 0x00001076u, L"ERROR_WMI_SET_FAILURE" },
    { 0x000010CCu, L"ERROR_INVALID_MEDIA" },
    { 0x000010CDu, L"ERROR_INVALID_LIBRARY" },
    { 0x000010CEu, L"ERROR_INVALID_MEDIA_POOL" },
    { 0x000010CFu, L"ERROR_DRIVE_MEDIA_MISMATCH" },
    { 0x000010D0u, L"ERROR_MEDIA_OFFLINE" },
    { 0x000010D1u, L"ERROR_LIBRARY_OFFLINE" },
    { 0x000010D2u, L"ERROR_EMPTY" },
    { 0x000010D3u, L"ERROR_NOT_EMPTY" },
    { 0x000010D4u, L"ERROR_MEDIA_UNAVAILABLE" },
    { 0x000010D5u, L"ERROR_RESOURCE_DISABLED" },
    { 0x000010D6u, L"ERROR_INVALID_CLEANER" },
    { 0x000010D7u, L"ERROR_UNABLE_TO_CLEAN" },
    { 0x000010D8u, L"ERROR_OBJECT_NOT_FOUND" },
    { 0x000010D9u, L"ERROR_DATABASE_FAILURE" },
    { 0x000010DAu, L"ERROR_DATABASE_FULL" },
    { 0x000010DBu, L"ERROR_MEDIA_INCOMPATIBLE" },
    { 0x000010DCu, L"ERROR_RESOURCE_NOT_PRESENT" },
    { 0x000010DDu, L"ERROR_INVALID_OPERATION" },
    { 0x000010DEu, L"ERROR_MEDIA_NOT_AVAILABLE" },
    { 0x000010DFu, L"ERROR_DEVICE_NOT_AVAILABLE" },
    { 0x000010E0u, L"ERROR_REQUEST_REFUSED" },
    { 0x000010E1u, L"ERROR_INVALID_DRIVE_OBJECT" },
    { 0x000010E2u, L"ERROR_LIBRARY_FULL" },
    { 0x000010E3u, L"ERROR_MEDIUM_NOT_ACCESSIBLE" },
    { 0x000010E4u, L"ERROR_UNABLE_TO_LOAD_MEDIUM" },
    { 0x000010E5u, L"ERROR_UNABLE_TO_INVENTORY_DRIVE" },
    { 0x000010E6u, L"ERROR_UNABLE_TO_INVENTORY_SLOT" },
    { 0x000010E7u, L"ERROR_UNABLE_TO_INVENTORY_TRANSPORT" },
    { 0x000010E8u, L"ERROR_TRANSPORT_FULL" },
    { 0x000010E9u, L"ERROR_CONTROLLING_IEPORT" },
    { 0x000010EAu, L"ERROR_UNABLE_TO_EJECT_MOUNTED_MEDIA" },
    { 0x000010EBu, L"ERROR_CLEANER_SLOT_SET" },
    { 0x000010ECu, L"ERROR_CLEANER_SLOT_NOT_SET" },
    { 0x000010EDu, L"ERROR_CLEANER_CARTRIDGE_SPENT" },
    { 0x000010EEu, L"ERROR_UNEXPECTED_OMID" },
    { 0x000010EFu, L"ERROR_CANT_DELETE_LAST_ITEM" },
    { 0x000010F0u, L"ERROR_MESSAGE_EXCEEDS_MAX_SIZE" },
    { 0x000010F1u, L"ERROR_VOLUME_CONTAINS_SYS_FILES" },
    { 0x000010F2u, L"ERROR_INDIGENOUS_TYPE" },
    { 0x000010F3u, L"ERROR_NO_SUPPORTING_DRIVES" },
    { 0x000010FEu, L"ERROR_FILE_OFFLINE" },
    { 0x000010FFu, L"ERROR_REMOTE_STORAGE_NOT_ACTIVE" },
    { 0x00001100u, L"ERROR_REMOTE_STORAGE_MEDIA_ERROR" },
    { 0x00001126u, L"ERROR_NOT_A_REPARSE_POINT" },
    { 0x00001127u, L"ERROR_REPARSE_ATTRIBUTE_CONFLICT" },
    { 0x00001128u, L"ERROR_INVALID_REPARSE_DATA" },
    { 0x00001129u, L"ERROR_REPARSE_TAG_INVALID" },
    { 0x0000112Au, L"ERROR_REPARSE_TAG_MISMATCH" },
    { 0x00001194u, L"ERROR_VOLUME_NOT_SIS_ENABLED" },
    { 0x00001389u, L"ERROR_DEPENDENT_RESOURCE_EXISTS" },
    { 0x0000138Au, L"ERROR_DEPENDENCY_NOT_FOUND" },
    { 0x0000138Bu, L"ERROR_DEPENDENCY_ALREADY_EXISTS" },
    { 0x0000138Cu, L"ERROR_RESOURCE_NOT_ONLINE" },
    { 0x0000138Du, L"ERROR_HOST_NODE_NOT_AVAILABLE" },
    { 0x0000138Eu, L"ERROR_RESOURCE_NOT_AVAILABLE" },
    { 0x0000138Fu, L"ERROR_RESOURCE_NOT_FOUND" },
    { 0x00001390u, L"ERROR_SHUTDOWN_CLUSTER" },
    { 0x00001391u, L"ERROR_CANT_EVICT_ACTIVE_NODE" },
    { 0x00001392u, L"ERROR_OBJECT_ALREADY_EXISTS" },
    { 0x00001393u, L"ERROR_OBJECT_IN_LIST" },
    { 0x00001394u, L"ERROR_GROUP_NOT_AVAILABLE" },
    { 0x00001395u, L"ERROR_GROUP_NOT_FOUND" },
    { 0x00001396u, L"ERROR_GROUP_NOT_ONLINE" },
    { 0x00001397u, L"ERROR_HOST_NODE_NOT_RESOURCE_OWNER" },
    { 0x00001398u, L"ERROR_HOST_NODE_NOT_GROUP_OWNER" },
    { 0x00001399u, L"ERROR_RESMON_CREATE_FAILED" },
    { 0x0000139Au, L"ERROR_RESMON_ONLINE_FAILED" },
    { 0x0000139Bu, L"ERROR_RESOURCE_ONLINE" },
    { 0x0000139Cu, L"ERROR_QUORUM_RESOURCE" },
    { 0x0000139Du, L"ERROR_NOT_QUORUM_CAPABLE" },
    { 0x0000139Eu, L"ERROR_CLUSTER_SHUTTING_DOWN" },
    { 0x0000139Fu, L"ERROR_INVALID_STATE" },
    { 0x000013A0u, L"ERROR_RESOURCE_PROPERTIES_STORED" },
    { 0x000013A1u, L"ERROR_NOT_QUORUM_CLASS" },
    { 0x000013A2u, L"ERROR_CORE_RESOURCE" },
    { 0x000013A3u, L"ERROR_QUORUM_RESOURCE_ONLINE_FAILED" },
    { 0x000013A4u, L"ERROR_QUORUMLOG_OPEN_FAILED" },
    { 0x000013A5u, L"ERROR_CLUSTERLOG_CORRUPT" },
    { 0x000013A6u, L"ERROR_CLUSTERLOG_RECORD_EXCEEDS_MAXSIZE" },
    { 0x000013A7u, L"ERROR_CLUSTERLOG_EXCEEDS_MAXSIZE" },
    { 0x000013A8u, L"ERROR_CLUSTERLOG_CHKPOINT_NOT_FOUND" },
    { 0x000013A9u, L"ERROR_CLUSTERLOG_NOT_ENOUGH_SPACE" },
    { 0x000013AAu, L"ERROR_QUORUM_OWNER_ALIVE" },
    { 0x000013ABu, L"ERROR_NETWORK_NOT_AVAILABLE" },
    { 0x000013ACu, L"ERROR_NODE_NOT_AVAILABLE" },
    { 0x000013ADu, L"ERROR_ALL_NODES_NOT_AVAILABLE" },
    { 0x000013AEu, L"ERROR_RESOURCE_FAILED" },
    { 0x000013AFu, L"ERROR_CLUSTER_INVALID_NODE" },
    { 0x000013B0u, L"ERROR_CLUSTER_NODE_EXISTS" },
    { 0x000013B1u, L"ERROR_CLUSTER_JOIN_IN_PROGRESS" },
    { 0x000013B2u, L"ERROR_CLUSTER_NODE_NOT_FOUND" },
    { 0x000013B3u, L"ERROR_CLUSTER_LOCAL_NODE_NOT_FOUND" },
    { 0x000013B4u, L"ERROR_CLUSTER_NETWORK_EXISTS" },
    { 0x000013B5u, L"ERROR_CLUSTER_NETWORK_NOT_FOUND" },
    { 0x000013B6u, L"ERROR_CLUSTER_NETINTERFACE_EXISTS" },
    { 0x000013B7u, L"ERROR_CLUSTER_NETINTERFACE_NOT_FOUND" },
    { 0x000013B8u, L"ERROR_CLUSTER_INVALID_REQUEST" },
    { 0x000013B9u, L"ERROR_CLUSTER_INVALID_NETWORK_PROVIDER" },
    { 0x000013BAu, L"ERROR_CLUSTER_NODE_DOWN" },
    { 0x000013BBu, L"ERROR_CLUSTER_NODE_UNREACHABLE" },
    { 0x000013BCu, L"ERROR_CLUSTER_NODE_NOT_MEMBER" },
    { 0x000013BDu, L"ERROR_CLUSTER_JOIN_NOT_IN_PROGRESS" },
    { 0x000013BEu, L"ERROR_CLUSTER_INVALID_NETWORK" },
    { 0x000013C0u, L"ERROR_CLUSTER_NODE_UP" },
    { 0x000013C1u, L"ERROR_CLUSTER_IPADDR_IN_USE" },
    { 0x000013C2u, L"ERROR_CLUSTER_NODE_NOT_PAUSED" },
    { 0x000013C3u, L"ERROR_CLUSTER_NO_SECURITY_CONTEXT" },
    { 0x000013C4u, L"ERROR_CLUSTER_NETWORK_NOT_INTERNAL" },
    { 0x000013C5u, L"ERROR_CLUSTER_NODE_ALREADY_UP" },
    { 0x000013C6u, L"ERROR_CLUSTER_NODE_ALREADY_DOWN" },
    { 0x000013C7u, L"ERROR_CLUSTER_NETWORK_ALREADY_ONLINE" },
    { 0x000013C8u, L"ERROR_CLUSTER_NETWORK_ALREADY_OFFLINE" },
    { 0x000013C9u, L"ERROR_CLUSTER_NODE_ALREADY_MEMBER" },
    { 0x000013CAu, L"ERROR_CLUSTER_LAST_INTERNAL_NETWORK" },
    { 0x000013CBu, L"ERROR_CLUSTER_NETWORK_HAS_DEPENDENTS" },
    { 0x000013CCu, L"ERROR_INVALID_OPERATION_ON_QUORUM" },
    { 0x000013CDu, L"ERROR_DEPENDENCY_NOT_ALLOWED" },
    { 0x000013CEu, L"ERROR_CLUSTER_NODE_PAUSED" },
    { 0x000013CFu, L"ERROR_NODE_CANT_HOST_RESOURCE" },
    { 0x000013D0u, L"ERROR_CLUSTER_NODE_NOT_READY" },
    { 0x000013D1u, L"ERROR_CLUSTER_NODE_SHUTTING_DOWN" },
    { 0x000013D2u, L"ERROR_CLUSTER_JOIN_ABORTED" },
    { 0x000013D3u, L"ERROR_CLUSTER_INCOMPATIBLE_VERSIONS" },
    { 0x000013D4u, L"ERROR_CLUSTER_MAXNUM_OF_RESOURCES_EXCEEDED" },
    { 0x000013D5u, L"ERROR_CLUSTER_SYSTEM_CONFIG_CHANGED" },
    { 0x000013D6u, L"ERROR_CLUSTER_RESOURCE_TYPE_NOT_FOUND" },
    { 0x000013D7u, L"ERROR_CLUSTER_RESTYPE_NOT_SUPPORTED" },
    { 0x000013D8u, L"ERROR_CLUSTER_RESNAME_NOT_FOUND" },
    { 0x000013D9u, L"ERROR_CLUSTER_NO_RPC_PACKAGES_REGISTERED" },
    { 0x000013DAu, L"ERROR_CLUSTER_OWNER_NOT_IN_PREFLIST" },
    { 0x000013DBu, L"ERROR_CLUSTER_DATABASE_SEQMISMATCH" },
    { 0x000013DCu, L"ERROR_RESMON_INVALID_STATE" },
    { 0x000013DDu, L"ERROR_CLUSTER_GUM_NOT_LOCKER" },
    { 0x000013DEu, L"ERROR_QUORUM_DISK_NOT_FOUND" },
    { 0x000013DFu, L"ERROR_DATABASE_BACKUP_CORRUPT" },
    { 0x000013E0u, L"ERROR_CLUSTER_NODE_ALREADY_HAS_DFS_ROOT" },
    { 0x000013E1u, L"ERROR_RESOURCE_PROPERTY_UNCHANGEABLE" },
    { 0x00001770u, L"ERROR_ENCRYPTION_FAILED" },
    { 0x00001771u, L"ERROR_DECRYPTION_FAILED" },
    { 0x00001772u, L"ERROR_FILE_ENCRYPTED" },
    { 0x00001773u, L"ERROR_NO_RECOVERY_POLICY" },
    { 0x00001774u, L"ERROR_NO_EFS" },
    { 0x00001775u, L"ERROR_WRONG_EFS" },
    { 0x00001776u, L"ERROR_NO_USER_KEYS" },
    { 0x00001777u, L"ERROR_FILE_NOT_ENCRYPTED" },
    { 0x00001778u, L"ERROR_NOT_EXPORT_FORMAT" },
    { 0x00001779u, L"ERROR_FILE_READ_ONLY" },
    { 0x0000177Au, L"ERROR_DIR_EFS_DISALLOWED" },
    { 0x0000177Bu, L"ERROR_EFS_SERVER_NOT_TRUSTED" },
    { 0x00001B59u, L"ERROR_CTX_WINSTATION_NAME_INVALID" },
    { 0x00001B5Au, L"ERROR_CTX_INVALID_PD" },
    { 0x00001B5Bu, L"ERROR_CTX_PD_NOT_FOUND" },
    { 0x00001B5Cu, L"ERROR_CTX_WD_NOT_FOUND" },
    { 0x00001B5Du, L"ERROR_CTX_CANNOT_MAKE_EVENTLOG_ENTRY" },
    { 0x00001B5Eu, L"ERROR_CTX_SERVICE_NAME_COLLISION" },
    { 0x00001B5Fu, L"ERROR_CTX_CLOSE_PENDING" },
    { 0x00001B60u, L"ERROR_CTX_NO_OUTBUF" },
    { 0x00001B61u, L"ERROR_CTX_MODEM_INF_NOT_FOUND" },
    { 0x00001B62u, L"ERROR_CTX_INVALID_MODEMNAME" },
    { 0x00001B63u, L"ERROR_CTX_MODEM_RESPONSE_ERROR" },
    { 0x00001B64u, L"ERROR_CTX_MODEM_RESPONSE_TIMEOUT" },
    { 0x00001B65u, L"ERROR_CTX_MODEM_RESPONSE_NO_CARRIER" },
    { 0x00001B66u, L"ERROR_CTX_MODEM_RESPONSE_NO_DIALTONE" },
    { 0x00001B67u, L"ERROR_CTX_MODEM_RESPONSE_BUSY" },
    { 0x00001B68u, L"ERROR_CTX_MODEM_RESPONSE_VOICE" },
    { 0x00001B69u, L"ERROR_CTX_TD_ERROR" },
    { 0x00001B6Eu, L"ERROR_CTX_WINSTATION_NOT_FOUND" },
    { 0x00001B6Fu, L"ERROR_CTX_WINSTATION_ALREADY_EXISTS" },
    { 0x00001B70u, L"ERROR_CTX_WINSTATION_BUSY" },
    { 0x00001B71u, L"ERROR_CTX_BAD_VIDEO_MODE" },
    { 0x00001B7Bu, L"ERROR_CTX_GRAPHICS_INVALID" },
    { 0x00001B7Du, L"ERROR_CTX_LOGON_DISABLED" },
    { 0x00001B7Eu, L"ERROR_CTX_NOT_CONSOLE" },
    { 0x00001B80u, L"ERROR_CTX_CLIENT_QUERY_TIMEOUT" },
    { 0x00001B81u, L"ERROR_CTX_CONSOLE_DISCONNECT" },
    { 0x00001B82u, L"ERROR_CTX_CONSOLE_CONNECT" },
    { 0x00001B84u, L"ERROR_CTX_SHADOW_DENIED" },
    { 0x00001B85u, L"ERROR_CTX_WINSTATION_ACCESS_DENIED" },
    { 0x00001B89u, L"ERROR_CTX_INVALID_WD" },
    { 0x00001B8Au, L"ERROR_CTX_SHADOW_INVALID" },
    { 0x00001B8Bu, L"ERROR_CTX_SHADOW_DISABLED" },
    { 0x00001B8Cu, L"ERROR_CTX_CLIENT_LICENSE_IN_USE" },
    { 0x00001B8Du, L"ERROR_CTX_CLIENT_LICENSE_NOT_SET" },
    { 0x00001B8Eu, L"ERROR_CTX_LICENSE_NOT_AVAILABLE" },
    { 0x00001B8Fu, L"ERROR_CTX_LICENSE_CLIENT_INVALID" },
    { 0x00001B90u, L"ERROR_CTX_LICENSE_EXPIRED" },
    { 0x00002008u, L"ERROR_DS_NOT_INSTALLED" },
    { 0x00002009u, L"ERROR_DS_MEMBERSHIP_EVALUATED_LOCALLY" },
    { 0x0000200Au, L"ERROR_DS_NO_ATTRIBUTE_OR_VALUE" },
    { 0x0000200Bu, L"ERROR_DS_INVALID_ATTRIBUTE_SYNTAX" },
    { 0x0000200Cu, L"ERROR_DS_ATTRIBUTE_TYPE_UNDEFINED" },
    { 0x0000200Du, L"ERROR_DS_ATTRIBUTE_OR_VALUE_EXISTS" },
    { 0x0000200Eu, L"ERROR_DS_BUSY" },
    { 0x0000200Fu, L"ERROR_DS_UNAVAILABLE" },
    { 0x00002010u, L"ERROR_DS_NO_RIDS_ALLOCATED" },
    { 0x00002011u, L"ERROR_DS_NO_MORE_RIDS" },
    { 0x00002012u, L"ERROR_DS_INCORRECT_ROLE_OWNER" },
    { 0x00002013u, L"ERROR_DS_RIDMGR_INIT_ERROR" },
    { 0x00002014u, L"ERROR_DS_OBJ_CLASS_VIOLATION" },
    { 0x00002015u, L"ERROR_DS_CANT_ON_NON_LEAF" },
    { 0x00002016u, L"ERROR_DS_CANT_ON_RDN" },
    { 0x00002017u, L"ERROR_DS_CANT_MOD_OBJ_CLASS" },
    { 0x00002018u, L"ERROR_DS_CROSS_DOM_MOVE_ERROR" },
    { 0x00002019u, L"ERROR_DS_GC_NOT_AVAILABLE" },
    { 0x0000201Au, L"ERROR_SHARED_POLICY" },
    { 0x0000201Bu, L"ERROR_POLICY_OBJECT_NOT_FOUND" },
    { 0x0000201Cu, L"ERROR_POLICY_ONLY_IN_DS" },
    { 0x0000201Du, L"ERROR_PROMOTION_ACTIVE" },
    { 0x0000201Eu, L"ERROR_NO_PROMOTION_ACTIVE" },
    { 0x00002020u, L"ERROR_DS_OPERATIONS_ERROR" },
    { 0x00002021u, L"ERROR_DS_PROTOCOL_ERROR" },
    { 0x00002022u, L"ERROR_DS_TIMELIMIT_EXCEEDED" },
    { 0x00002023u, L"ERROR_DS_SIZELIMIT_EXCEEDED" },
    { 0x00002024u, L"ERROR_DS_ADMIN_LIMIT_EXCEEDED" },
    { 0x00002025u, L"ERROR_DS_COMPARE_FALSE" },
    { 0x00002026u, L"ERROR_DS_COMPARE_TRUE" },
    { 0x00002027u, L"ERROR_DS_AUTH_METHOD_NOT_SUPPORTED" },
    { 0x00002028u, L"ERROR_DS_STRONG_AUTH_REQUIRED" },
    { 0x00002029u, L"ERROR_DS_INAPPROPRIATE_AUTH" },
    { 0x0000202Au, L"ERROR_DS_AUTH_UNKNOWN" },
    { 0x0000202Bu, L"ERROR_DS_REFERRAL" },
    { 0x0000202Cu, L"ERROR_DS_UNAVAILABLE_CRIT_EXTENSION" },
    { 0x0000202Du, L"ERROR_DS_CONFIDENTIALITY_REQUIRED" },
    { 0x0000202Eu, L"ERROR_DS_INAPPROPRIATE_MATCHING" },
    { 0x0000202Fu, L"ERROR_DS_CONSTRAINT_VIOLATION" },
    { 0x00002030u, L"ERROR_DS_NO_SUCH_OBJECT" },
    { 0x00002031u, L"ERROR_DS_ALIAS_PROBLEM" },
    { 0x00002032u, L"ERROR_DS_INVALID_DN_SYNTAX" },
    { 0x00002033u, L"ERROR_DS_IS_LEAF" },
    { 0x00002034u, L"ERROR_DS_ALIAS_DEREF_PROBLEM" },
    { 0x00002035u, L"ERROR_DS_UNWILLING_TO_PERFORM" },
    { 0x00002036u, L"ERROR_DS_LOOP_DETECT" },
    { 0x00002037u, L"ERROR_DS_NAMING_VIOLATION" },
    { 0x00002038u, L"ERROR_DS_OBJECT_RESULTS_TOO_LARGE" },
    { 0x00002039u, L"ERROR_DS_AFFECTS_MULTIPLE_DSAS" },
    { 0x0000203Au, L"ERROR_DS_SERVER_DOWN" },
    { 0x0000203Bu, L"ERROR_DS_LOCAL_ERROR" },
    { 0x0000203Cu, L"ERROR_DS_ENCODING_ERROR" },
    { 0x0000203Du, L"ERROR_DS_DECODING_ERROR" },
    { 0x0000203Eu, L"ERROR_DS_FILTER_UNKNOWN" },
    { 0x0000203Fu, L"ERROR_DS_PARAM_ERROR" },
    { 0x00002040u, L"ERROR_DS_NOT_SUPPORTED" },
    { 0x00002041u, L"ERROR_DS_NO_RESULTS_RETURNED" },
    { 0x00002042u, L"ERROR_DS_CONTROL_NOT_FOUND" },
    { 0x00002043u, L"ERROR_DS_CLIENT_LOOP" },
    { 0x00002044u, L"ERROR_DS_REFERRAL_LIMIT_EXCEEDED" },
    { 0x0000206Du, L"ERROR_DS_ROOT_MUST_BE_NC" },
    { 0x0000206Eu, L"ERROR_DS_ADD_REPLICA_INHIBITED" },
    { 0x0000206Fu, L"ERROR_DS_ATT_NOT_DEF_IN_SCHEMA" },
    { 0x00002070u, L"ERROR_DS_MAX_OBJ_SIZE_EXCEEDED" },
    { 0x00002071u, L"ERROR_DS_OBJ_STRING_NAME_EXISTS" },
    { 0x00002072u, L"ERROR_DS_NO_RDN_DEFINED_IN_SCHEMA" },
    { 0x00002073u, L"ERROR_DS_RDN_DOESNT_MATCH_SCHEMA" },
    { 0x00002074u, L"ERROR_DS_NO_REQUESTED_ATTS_FOUND" },
    { 0x00002075u, L"ERROR_DS_USER_BUFFER_TO_SMALL" },
    { 0x00002076u, L"ERROR_DS_ATT_IS_NOT_ON_OBJ" },
    { 0x00002077u, L"ERROR_DS_ILLEGAL_MOD_OPERATION" },
    { 0x00002078u, L"ERROR_DS_OBJ_TOO_LARGE" },
    { 0x00002079u, L"ERROR_DS_BAD_INSTANCE_TYPE" },
    { 0x0000207Au, L"ERROR_DS_MASTERDSA_REQUIRED" },
    { 0x0000207Bu, L"ERROR_DS_OBJECT_CLASS_REQUIRED" },
    { 0x0000207Cu, L"ERROR_DS_MISSING_REQUIRED_ATT" },
    { 0x0000207Du, L"ERROR_DS_ATT_NOT_DEF_FOR_CLASS" },
    { 0x0000207Eu, L"ERROR_DS_ATT_ALREADY_EXISTS" },
    { 0x00002080u, L"ERROR_DS_CANT_ADD_ATT_VALUES" },
    { 0x00002081u, L"ERROR_DS_SINGLE_VALUE_CONSTRAINT" },
    { 0x00002082u, L"ERROR_DS_RANGE_CONSTRAINT" },
    { 0x00002083u, L"ERROR_DS_ATT_VAL_ALREADY_EXISTS" },
    { 0x00002084u, L"ERROR_DS_CANT_REM_MISSING_ATT" },
    { 0x00002085u, L"ERROR_DS_CANT_REM_MISSING_ATT_VAL" },
    { 0x00002086u, L"ERROR_DS_ROOT_CANT_BE_SUBREF" },
    { 0x00002087u, L"ERROR_DS_NO_CHAINING" },
    { 0x00002088u, L"ERROR_DS_NO_CHAINED_EVAL" },
    { 0x00002089u, L"ERROR_DS_NO_PARENT_OBJECT" },
    { 0x0000208Au, L"ERROR_DS_PARENT_IS_AN_ALIAS" },
    { 0x0000208Bu, L"ERROR_DS_CANT_MIX_MASTER_AND_REPS" },
    { 0x0000208Cu, L"ERROR_DS_CHILDREN_EXIST" },
    { 0x0000208Du, L"ERROR_DS_OBJ_NOT_FOUND" },
    { 0x0000208Eu, L"ERROR_DS_ALIASED_OBJ_MISSING" },
    { 0x0000208Fu, L"ERROR_DS_BAD_NAME_SYNTAX" },
    { 0x00002090u, L"ERROR_DS_ALIAS_POINTS_TO_ALIAS" },
    { 0x00002091u, L"ERROR_DS_CANT_DEREF_ALIAS" },
    { 0x00002092u, L"ERROR_DS_OUT_OF_SCOPE" },
    { 0x00002094u, L"ERROR_DS_CANT_DELETE_DSA_OBJ" },
    { 0x00002095u, L"ERROR_DS_GENERIC_ERROR" },
    { 0x00002096u, L"ERROR_DS_DSA_MUST_BE_INT_MASTER" },
    { 0x00002097u, L"ERROR_DS_CLASS_NOT_DSA" },
    { 0x00002098u, L"ERROR_DS_INSUFF_ACCESS_RIGHTS" },
    { 0x00002099u, L"ERROR_DS_ILLEGAL_SUPERIOR" },
    { 0x0000209Au, L"ERROR_DS_ATTRIBUTE_OWNED_BY_SAM" },
    { 0x0000209Bu, L"ERROR_DS_NAME_TOO_MANY_PARTS" },
    { 0x0000209Cu, L"ERROR_DS_NAME_TOO_LONG" },
    { 0x0000209Du, L"ERROR_DS_NAME_VALUE_TOO_LONG" },
    { 0x0000209Eu, L"ERROR_DS_NAME_UNPARSEABLE" },
    { 0x0000209Fu, L"ERROR_DS_NAME_TYPE_UNKNOWN" },
    { 0x000020A0u, L"ERROR_DS_NOT_AN_OBJECT" },
    { 0x000020A1u, L"ERROR_DS_SEC_DESC_TOO_SHORT" },
    { 0x000020A2u, L"ERROR_DS_SEC_DESC_INVALID" },
    { 0x000020A3u, L"ERROR_DS_NO_DELETED_NAME" },
    { 0x000020A4u, L"ERROR_DS_SUBREF_MUST_HAVE_PARENT" },
    { 0x000020A5u, L"ERROR_DS_NCNAME_MUST_BE_NC" },
    { 0x000020A6u, L"ERROR_DS_CANT_ADD_SYSTEM_ONLY" },
    { 0x000020A7u, L"ERROR_DS_CLASS_MUST_BE_CONCRETE" },
    { 0x000020A8u, L"ERROR_DS_INVALID_DMD" },
    { 0x000020A9u, L"ERROR_DS_OBJ_GUID_EXISTS" },
    { 0x000020AAu, L"ERROR_DS_NOT_ON_BACKLINK" },
    { 0x000020ABu, L"ERROR_DS_NO_CROSSREF_FOR_NC" },
    { 0x000020ACu, L"ERROR_DS_SHUTTING_DOWN" },
    { 0x000020ADu, L"ERROR_DS_UNKNOWN_OPERATION" },
    { 0x000020AEu, L"ERROR_DS_INVALID_ROLE_OWNER" },
    { 0x000020AFu, L"ERROR_DS_COULDNT_CONTACT_FSMO" },
    { 0x000020B0u, L"ERROR_DS_CROSS_NC_DN_RENAME" },
    { 0x000020B1u, L"ERROR_DS_CANT_MOD_SYSTEM_ONLY" },
    { 0x000020B2u, L"ERROR_DS_REPLICATOR_ONLY" },
    { 0x000020B3u, L"ERROR_DS_OBJ_CLASS_NOT_DEFINED" },
    { 0x000020B4u, L"ERROR_DS_OBJ_CLASS_NOT_SUBCLASS" },
    { 0x000020B5u, L"ERROR_DS_NAME_REFERENCE_INVALID" },
    { 0x000020B6u, L"ERROR_DS_CROSS_REF_EXISTS" },
    { 0x000020B7u, L"ERROR_DS_CANT_DEL_MASTER_CROSSREF" },
    { 0x000020B8u, L"ERROR_DS_SUBTREE_NOTIFY_NOT_NC_HEAD" },
    { 0x000020B9u, L"ERROR_DS_NOTIFY_FILTER_TOO_COMPLEX" },
    { 0x000020BAu, L"ERROR_DS_DUP_RDN" },
    { 0x000020BBu, L"ERROR_DS_DUP_OID" },
    { 0x000020BCu, L"ERROR_DS_DUP_MAPI_ID" },
    { 0x000020BDu, L"ERROR_DS_DUP_SCHEMA_ID_GUID" },
    { 0x000020BEu, L"ERROR_DS_DUP_LDAP_DISPLAY_NAME" },
    { 0x000020BFu, L"ERROR_DS_SEMANTIC_ATT_TEST" },
    { 0x000020C0u, L"ERROR_DS_SYNTAX_MISMATCH" },
    { 0x000020C1u, L"ERROR_DS_EXISTS_IN_MUST_HAVE" },
    { 0x000020C2u, L"ERROR_DS_EXISTS_IN_MAY_HAVE" },
    { 0x000020C3u, L"ERROR_DS_NONEXISTENT_MAY_HAVE" },
    { 0x000020C4u, L"ERROR_DS_NONEXISTENT_MUST_HAVE" },
    { 0x000020C5u, L"ERROR_DS_AUX_CLS_TEST_FAIL" },
    { 0x000020C6u, L"ERROR_DS_NONEXISTENT_POSS_SUP" },
    { 0x000020C7u, L"ERROR_DS_SUB_CLS_TEST_FAIL" },
    { 0x000020C8u, L"ERROR_DS_BAD_RDN_ATT_ID_SYNTAX" },
    { 0x000020C9u, L"ERROR_DS_EXISTS_IN_AUX_CLS" },
    { 0x000020CAu, L"ERROR_DS_EXISTS_IN_SUB_CLS" },
    { 0x000020CBu, L"ERROR_DS_EXISTS_IN_POSS_SUP" },
    { 0x000020CCu, L"ERROR_DS_RECALCSCHEMA_FAILED" },
    { 0x000020CDu, L"ERROR_DS_TREE_DELETE_NOT_FINISHED" },
    { 0x000020CEu, L"ERROR_DS_CANT_DELETE" },
    { 0x000020CFu, L"ERROR_DS_ATT_SCHEMA_REQ_ID" },
    { 0x000020D0u, L"ERROR_DS_BAD_ATT_SCHEMA_SYNTAX" },
    { 0x000020D1u, L"ERROR_DS_CANT_CACHE_ATT" },
    { 0x000020D2u, L"ERROR_DS_CANT_CACHE_CLASS" },
    { 0x000020D3u, L"ERROR_DS_CANT_REMOVE_ATT_CACHE" },
    { 0x000020D4u, L"ERROR_DS_CANT_REMOVE_CLASS_CACHE" },
    { 0x000020D5u, L"ERROR_DS_CANT_RETRIEVE_DN" },
    { 0x000020D6u, L"ERROR_DS_MISSING_SUPREF" },
    { 0x000020D7u, L"ERROR_DS_CANT_RETRIEVE_INSTANCE" },
    { 0x000020D8u, L"ERROR_DS_CODE_INCONSISTENCY" },
    { 0x000020D9u, L"ERROR_DS_DATABASE_ERROR" },
    { 0x000020DAu, L"ERROR_DS_GOVERNSID_MISSING" },
    { 0x000020DBu, L"ERROR_DS_MISSING_EXPECTED_ATT" },
    { 0x000020DCu, L"ERROR_DS_NCNAME_MISSING_CR_REF" },
    { 0x000020DDu, L"ERROR_DS_SECURITY_CHECKING_ERROR" },
    { 0x000020DEu, L"ERROR_DS_SCHEMA_NOT_LOADED" },
    { 0x000020DFu, L"ERROR_DS_SCHEMA_ALLOC_FAILED" },
    { 0x000020E0u, L"ERROR_DS_ATT_SCHEMA_REQ_SYNTAX" },
    { 0x000020E1u, L"ERROR_DS_GCVERIFY_ERROR" },
    { 0x000020E2u, L"ERROR_DS_DRA_SCHEMA_MISMATCH" },
    { 0x000020E3u, L"ERROR_DS_CANT_FIND_DSA_OBJ" },
    { 0x000020E4u, L"ERROR_DS_CANT_FIND_EXPECTED_NC" },
    { 0x000020E5u, L"ERROR_DS_CANT_FIND_NC_IN_CACHE" },
    { 0x000020E6u, L"ERROR_DS_CANT_RETRIEVE_CHILD" },
    { 0x000020E7u, L"ERROR_DS_SECURITY_ILLEGAL_MODIFY" },
    { 0x000020E8u, L"ERROR_DS_CANT_REPLACE_HIDDEN_REC" },
    { 0x000020E9u, L"ERROR_DS_BAD_HIERARCHY_FILE" },
    { 0x000020EAu, L"ERROR_DS_BUILD_HIERARCHY_TABLE_FAILED" },
    { 0x000020EBu, L"ERROR_DS_CONFIG_PARAM_MISSING" },
    { 0x000020ECu, L"ERROR_DS_COUNTING_AB_INDICES_FAILED" },
    { 0x000020EDu, L"ERROR_DS_HIERARCHY_TABLE_MALLOC_FAILED" },
    { 0x000020EEu, L"ERROR_DS_INTERNAL_FAILURE" },
    { 0x000020EFu, L"ERROR_DS_UNKNOWN_ERROR" },
    { 0x000020F0u, L"ERROR_DS_ROOT_REQUIRES_CLASS_TOP" },
    { 0x000020F1u, L"ERROR_DS_REFUSING_FSMO_ROLES" },
    { 0x000020F2u, L"ERROR_DS_MISSING_FSMO_SETTINGS" },
    { 0x000020F3u, L"ERROR_DS_UNABLE_TO_SURRENDER_ROLES" },
    { 0x000020F4u, L"ERROR_DS_DRA_GENERIC" },
    { 0x000020F5u, L"ERROR_DS_DRA_INVALID_PARAMETER" },
    { 0x000020F6u, L"ERROR_DS_DRA_BUSY" },
    { 0x000020F7u, L"ERROR_DS_DRA_BAD_DN" },
    { 0x000020F8u, L"ERROR_DS_DRA_BAD_NC" },
    { 0x000020F9u, L"ERROR_DS_DRA_DN_EXISTS" },
    { 0x000020FAu, L"ERROR_DS_DRA_INTERNAL_ERROR" },
    { 0x000020FBu, L"ERROR_DS_DRA_INCONSISTENT_DIT" },
    { 0x000020FCu, L"ERROR_DS_DRA_CONNECTION_FAILED" },
    { 0x000020FDu, L"ERROR_DS_DRA_BAD_INSTANCE_TYPE" },
    { 0x000020FEu, L"ERROR_DS_DRA_OUT_OF_MEM" },
    { 0x000020FFu, L"ERROR_DS_DRA_MAIL_PROBLEM" },
    { 0x00002100u, L"ERROR_DS_DRA_REF_ALREADY_EXISTS" },
    { 0x00002101u, L"ERROR_DS_DRA_REF_NOT_FOUND" },
    { 0x00002102u, L"ERROR_DS_DRA_OBJ_IS_REP_SOURCE" },
    { 0x00002103u, L"ERROR_DS_DRA_DB_ERROR" },
    { 0x00002104u, L"ERROR_DS_DRA_NO_REPLICA" },
    { 0x00002105u, L"ERROR_DS_DRA_ACCESS_DENIED" },
    { 0x00002106u, L"ERROR_DS_DRA_NOT_SUPPORTED" },
    { 0x00002107u, L"ERROR_DS_DRA_RPC_CANCELLED" },
    { 0x00002108u, L"ERROR_DS_DRA_SOURCE_DISABLED" },
    { 0x00002109u, L"ERROR_DS_DRA_SINK_DISABLED" },
    { 0x0000210Au, L"ERROR_DS_DRA_NAME_COLLISION" },
    { 0x0000210Bu, L"ERROR_DS_DRA_SOURCE_REINSTALLED" },
    { 0x0000210Cu, L"ERROR_DS_DRA_MISSING_PARENT" },
    { 0x0000210Du, L"ERROR_DS_DRA_PREEMPTED" },
    { 0x0000210Eu, L"ERROR_DS_DRA_ABANDON_SYNC" },
    { 0x0000210Fu, L"ERROR_DS_DRA_SHUTDOWN" },
    { 0x00002110u, L"ERROR_DS_DRA_INCOMPATIBLE_PARTIAL_SET" },
    { 0x00002111u, L"ERROR_DS_DRA_SOURCE_IS_PARTIAL_REPLICA" },
    { 0x00002112u, L"ERROR_DS_DRA_EXTN_CONNECTION_FAILED" },
    { 0x00002113u, L"ERROR_DS_INSTALL_SCHEMA_MISMATCH" },
    { 0x00002114u, L"ERROR_DS_DUP_LINK_ID" },
    { 0x00002115u, L"ERROR_DS_NAME_ERROR_RESOLVING" },
    { 0x00002116u, L"ERROR_DS_NAME_ERROR_NOT_FOUND" },
    { 0x00002117u, L"ERROR_DS_NAME_ERROR_NOT_UNIQUE" },
    { 0x00002118u, L"ERROR_DS_NAME_ERROR_NO_MAPPING" },
    { 0x00002119u, L"ERROR_DS_NAME_ERROR_DOMAIN_ONLY" },
    { 0x0000211Au, L"ERROR_DS_NAME_ERROR_NO_SYNTACTICAL_MAPPING" },
    { 0x0000211Bu, L"ERROR_DS_CONSTRUCTED_ATT_MOD" },
    { 0x0000211Cu, L"ERROR_DS_WRONG_OM_OBJ_CLASS" },
    { 0x0000211Du, L"ERROR_DS_DRA_REPL_PENDING" },
    { 0x0000211Eu, L"ERROR_DS_DS_REQUIRED" },
    { 0x0000211Fu, L"ERROR_DS_INVALID_LDAP_DISPLAY_NAME" },
    { 0x00002120u, L"ERROR_DS_NON_BASE_SEARCH" },
    { 0x00002121u, L"ERROR_DS_CANT_RETRIEVE_ATTS" },
    { 0x00002122u, L"ERROR_DS_BACKLINK_WITHOUT_LINK" },
    { 0x00002123u, L"ERROR_DS_EPOCH_MISMATCH" },
    { 0x00002124u, L"ERROR_DS_SRC_NAME_MISMATCH" },
    { 0x00002125u, L"ERROR_DS_SRC_AND_DST_NC_IDENTICAL" },
    { 0x00002126u, L"ERROR_DS_DST_NC_MISMATCH" },
    { 0x00002127u, L"ERROR_DS_NOT_AUTHORITIVE_FOR_DST_NC" },
    { 0x00002128u, L"ERROR_DS_SRC_GUID_MISMATCH" },
    { 0x00002129u, L"ERROR_DS_CANT_MOVE_DELETED_OBJECT" },
    { 0x0000212Au, L"ERROR_DS_PDC_OPERATION_IN_PROGRESS" },
    { 0x0000212Bu, L"ERROR_DS_CROSS_DOMAIN_CLEANUP_REQD" },
    { 0x0000212Cu, L"ERROR_DS_ILLEGAL_XDOM_MOVE_OPERATION" },
    { 0x0000212Du, L"ERROR_DS_CANT_WITH_ACCT_GROUP_MEMBERSHPS" },
    { 0x0000212Eu, L"ERROR_DS_NC_MUST_HAVE_NC_PARENT" },
    { 0x0000212Fu, L"ERROR_DS_CR_IMPOSSIBLE_TO_VALIDATE" },
    { 0x00002130u, L"ERROR_DS_DST_DOMAIN_NOT_NATIVE" },
    { 0x00002131u, L"ERROR_DS_MISSING_INFRASTRUCTURE_CONTAINER" },
    { 0x00002132u, L"ERROR_DS_CANT_MOVE_ACCOUNT_GROUP" },
    { 0x00002133u, L"ERROR_DS_CANT_MOVE_RESOURCE_GROUP" },
    { 0x00002134u, L"ERROR_DS_INVALID_SEARCH_FLAG" },
    { 0x00002135u, L"ERROR_DS_NO_TREE_DELETE_ABOVE_NC" },
    { 0x00002136u, L"ERROR_DS_COULDNT_LOCK_TREE_FOR_DELETE" },
    { 0x00002137u, L"ERROR_DS_COULDNT_IDENTIFY_OBJECTS_FOR_TREE_DELETE" },
    { 0x00002138u, L"ERROR_DS_SAM_INIT_FAILURE" },
    { 0x00002139u, L"ERROR_DS_SENSITIVE_GROUP_VIOLATION" },
    { 0x0000213Au, L"ERROR_DS_CANT_MOD_PRIMARYGROUPID" },
    { 0x0000213Bu, L"ERROR_DS_ILLEGAL_BASE_SCHEMA_MOD" },
    { 0x0000213Cu, L"ERROR_DS_NONSAFE_SCHEMA_CHANGE" },
    { 0x0000213Du, L"ERROR_DS_SCHEMA_UPDATE_DISALLOWED" },
    { 0x0000213Eu, L"ERROR_DS_CANT_CREATE_UNDER_SCHEMA" },
    { 0x0000213Fu, L"ERROR_DS_INSTALL_NO_SRC_SCH_VERSION" },
    { 0x00002140u, L"ERROR_DS_INSTALL_NO_SCH_VERSION_IN_INIFILE" },
    { 0x00002141u, L"ERROR_DS_INVALID_GROUP_TYPE" },
    { 0x00002142u, L"ERROR_DS_NO_NEST_GLOBALGROUP_IN_MIXEDDOMAIN" },
    { 0x00002143u, L"ERROR_DS_NO_NEST_LOCALGROUP_IN_MIXEDDOMAIN" },
    { 0x00002144u, L"ERROR_DS_GLOBAL_CANT_HAVE_LOCAL_MEMBER" },
    { 0x00002145u, L"ERROR_DS_GLOBAL_CANT_HAVE_UNIVERSAL_MEMBER" },
    { 0x00002146u, L"ERROR_DS_UNIVERSAL_CANT_HAVE_LOCAL_MEMBER" },
    { 0x00002147u, L"ERROR_DS_GLOBAL_CANT_HAVE_CROSSDOMAIN_MEMBER" },
    { 0x00002148u, L"ERROR_DS_LOCAL_CANT_HAVE_CROSSDOMAIN_LOCAL_MEMBER" },
    { 0x00002149u, L"ERROR_DS_HAVE_PRIMARY_MEMBERS" },
    { 0x0000214Au, L"ERROR_DS_STRING_SD_CONVERSION_FAILED" },
    { 0x0000214Bu, L"ERROR_DS_NAMING_MASTER_GC" },
    { 0x0000214Cu, L"ERROR_DS_DNS_LOOKUP_FAILURE" },
    { 0x0000214Du, L"ERROR_DS_COULDNT_UPDATE_SPNS" },
    { 0x0000214Eu, L"ERROR_DS_CANT_RETRIEVE_SD" },
    { 0x0000214Fu, L"ERROR_DS_KEY_NOT_UNIQUE" },
    { 0x00002150u, L"ERROR_DS_WRONG_LINKED_ATT_SYNTAX" },
    { 0x00002151u, L"ERROR_DS_SAM_NEED_BOOTKEY_PASSWORD" },
    { 0x00002152u, L"ERROR_DS_SAM_NEED_BOOTKEY_FLOPPY" },
    { 0x00002153u, L"ERROR_DS_CANT_START" },
    { 0x00002154u, L"ERROR_DS_INIT_FAILURE" },
    { 0x00002155u, L"ERROR_DS_NO_PKT_PRIVACY_ON_CONNECTION" },
    { 0x00002156u, L"ERROR_DS_SOURCE_DOMAIN_IN_FOREST" },
    { 0x00002157u, L"ERROR_DS_DESTINATION_DOMAIN_NOT_IN_FOREST" },
    { 0x00002158u, L"ERROR_DS_DESTINATION_AUDITING_NOT_ENABLED" },
    { 0x00002159u, L"ERROR_DS_CANT_FIND_DC_FOR_SRC_DOMAIN" },
    { 0x0000215Au, L"ERROR_DS_SRC_OBJ_NOT_GROUP_OR_USER" },
    { 0x0000215Bu, L"ERROR_DS_SRC_SID_EXISTS_IN_FOREST" },
    { 0x0000215Cu, L"ERROR_DS_SRC_AND_DST_OBJECT_CLASS_MISMATCH" },
    { 0x0000215Du, L"ERROR_SAM_INIT_FAILURE" },
    { 0x0000215Eu, L"ERROR_DS_DRA_SCHEMA_INFO_SHIP" },
    { 0x0000215Fu, L"ERROR_DS_DRA_SCHEMA_CONFLICT" },
    { 0x00002160u, L"ERROR_DS_DRA_EARLIER_SCHEMA_CONFLICT" },
    { 0x00002161u, L"ERROR_DS_DRA_OBJ_NC_MISMATCH" },
    { 0x00002162u, L"ERROR_DS_NC_STILL_HAS_DSAS" },
    { 0x00002163u, L"ERROR_DS_GC_REQUIRED" },
    { 0x00002164u, L"ERROR_DS_LOCAL_MEMBER_OF_LOCAL_ONLY" },
    { 0x00002165u, L"ERROR_DS_NO_FPO_IN_UNIVERSAL_GROUPS" },
    { 0x00002166u, L"ERROR_DS_CANT_ADD_TO_GC" },
    { 0x00002167u, L"ERROR_DS_NO_CHECKPOINT_WITH_PDC" },
    { 0x00002168u, L"ERROR_DS_SOURCE_AUDITING_NOT_ENABLED" },
    { 0x00002169u, L"ERROR_DS_CANT_CREATE_IN_NONDOMAIN_NC" },
    { 0x0000216Au, L"ERROR_DS_INVALID_NAME_FOR_SPN" },
    { 0x0000216Bu, L"ERROR_DS_FILTER_USES_CONTRUCTED_ATTRS" },
    { 0x0000216Cu, L"ERROR_DS_UNICODEPWD_NOT_IN_QUOTES" },
    { 0x0000216Du, L"ERROR_DS_MACHINE_ACCOUNT_QUOTA_EXCEEDED" },
    { 0x0000216Eu, L"ERROR_DS_MUST_BE_RUN_ON_DST_DC" },
    { 0x0000216Fu, L"ERROR_DS_SRC_DC_MUST_BE_SP4_OR_GREATER" },
    { 0x00002170u, L"ERROR_DS_CANT_TREE_DELETE_CRITICAL_OBJ" },
};

static void Win32DeviceFillStatusNames(void *obj)
{
    char *tree = (char *)obj + 0x44;                 // the status-name RB map
    const unsigned int count =
        sizeof(g_Win32DeviceStatusNames) / sizeof(g_Win32DeviceStatusNames[0]);
    F3WString tmp;

    for (unsigned int i = 0; i < count; i++)
    {
        F3WStringCopyRaw(&tmp, g_Win32DeviceStatusNames[i].name);
        SpeechBankWideAssign((F3WString *)NameMapTreeFindOrInsert(tree,
                                 g_Win32DeviceStatusNames[i].code),
                             &tmp, 0, 0xFFFFFFFFu);
        WideRecordReset(&tmp);
    }
}


//  Win32DeviceCtor  (0x18C4130 - 0x18C41AD) -- the 0x64-byte
//  LHVFS::CWin32Device ctor.  usercall in the original (the object in EDI,
//  the object returned in EAX); declared object-first here returning the
//  object.  Stores the COM base vtable then overwrites +0x00 with the
//  CWin32Device vtable (the base store is folded away by the compiler),
//  zeroes the +0x04 refcount and +0x08, InitializeCriticalSection's the
//  +0x0C section, builds the +0x24 error-handler small map (the 4-byte
//  self-referencing head word + the 24-byte-node sentinel through
//  InitSmallNameMapSentinel) and the +0x44 status-name RB map (InitNameMapTree:
//  the 4-byte head word + the 48-byte-node sentinel + the count zero), then
//  runs the 75858-byte status-name table fill Win32DeviceFillStatusNames
//  (0x18B17E0) over the +0x44 map.
//  [NOT byte-identical] placement-dependent (the InitializeCriticalSection /
//  LHAlloc / Win32DeviceFillStatusNames E8 calls and the high-VA vtable refs).
static void *Win32DeviceCtor(void *obj)
{
    char *o = (char *)obj;

    *(void **)o = (void *)g_Win32DeviceBaseVtable;   // the base vtable (folded)
    *(DWORD *)(o + 0x04) = 0;                        // the refcount
    *(void **)o = (void *)g_Win32DeviceVtable;       // the CWin32Device vtable
    *(DWORD *)(o + 0x08) = 0;
    InitializeCriticalSection((CRITICAL_SECTION *)(o + 0x0C));

    // +0x24: the per-level error-handler small map -- the 4-byte
    // self-referencing head word, then the 24-byte-node sentinel.
    {
        DWORD *head = (DWORD *)LHAlloc(4);
        if (head != 0)
            head[0] = (DWORD)(o + 0x24);
        *(DWORD *)(o + 0x24) = (DWORD)head;
        InitSmallNameMapSentinel(o + 0x24);
    }

    // +0x44: the LHVFS_REQSTAT status-name RB debug map.
    InitNameMapTree(o + 0x44);

    // 0x18B17E0: fill it with the 1204 status-code -> name entries.
    Win32DeviceFillStatusNames(obj);

    return obj;
}


//  CreateWin32DeviceSingleton  (0x18C41B0 - 0x18C426E) -- bring up the
//  global device: LHAlloc(0x64) + Win32DeviceCtor, install the three
//  default error handlers into the +0x24 map under the +0x0C critical
//  section (the keys 0 / 2 / 1 -> Win32DeviceLogErrorHandler 0x18B1620 the
//  log-error report / Win32DeviceHandlerReturnOne 0x18B15B0 the
//  `return 1` thunk / Win32DeviceLogErrorHandler again), store the object
//  in the global slot and take a reference on it.  Returns the global slot
//  (the original's return value, which every caller ignores).  [NOT
//  byte-identical] placement-dependent (the E8 calls to LHAlloc /
//  EnterCriticalSection / LeaveCriticalSection / NameMapSmallFindOrInsert
//  and the high-VA global).
static DWORD *CreateWin32DeviceSingleton(void)
{
    void *obj = LHAlloc(0x64);

    if (obj != 0)
        obj = Win32DeviceCtor(obj);

    if (obj != 0)
    {
        // The three default per-level handlers, each installed under the
        // map's critical section through the find-or-insert value slot.
        EnterCriticalSection((CRITICAL_SECTION *)((char *)obj + 0x0C));
        *(int *)NameMapSmallFindOrInsert((char *)obj + 0x24, 0) =
            (int)Win32DeviceLogErrorHandler;
        LeaveCriticalSection((CRITICAL_SECTION *)((char *)obj + 0x0C));

        EnterCriticalSection((CRITICAL_SECTION *)((char *)obj + 0x0C));
        *(int *)NameMapSmallFindOrInsert((char *)obj + 0x24, 2) =
            (int)Win32DeviceHandlerReturnOne;
        LeaveCriticalSection((CRITICAL_SECTION *)((char *)obj + 0x0C));

        EnterCriticalSection((CRITICAL_SECTION *)((char *)obj + 0x0C));
        *(int *)NameMapSmallFindOrInsert((char *)obj + 0x24, 1) =
            (int)Win32DeviceLogErrorHandler;
        LeaveCriticalSection((CRITICAL_SECTION *)((char *)obj + 0x0C));
    }

    g_Win32DeviceObject = (DWORD)obj;
    if (obj != 0)
        ((void (WINAPI *)(void *))F3_VT(obj)[1])(obj);
    return &g_Win32DeviceObject;
}


// sub_1AC1C00 (0x1AC1C00 - 0x1AC1C12) -- the atexit release of the global
// CWin32Device singleton: release the object through its vt[2].
static void ReleaseWin32DeviceSingleton(void)
{
    void *o = (void *)g_Win32DeviceObject;
    if (o != 0)
        ((void (WINAPI *)(void *))F3_VT(o)[2])(o);
}


//  GetWin32DeviceSlot  (0x18C4270 - 0x18C42BA) -- the global device
//  accessor: on first use set the 0x212C1AC flag bit, run
//  CreateWin32DeviceSingleton and register ReleaseWin32DeviceSingleton
//  with atexit; then store the global object into the caller's out slot,
//  take a reference on it through its vt[1] (AddRef) and return the out
//  slot (every caller reads the object back with `*GetWin32DeviceSlot(&s)`).
//  [NOT byte-identical] placement-dependent (the two E8 calls, the atexit
//  IAT slot, the high-VA 0x212304C / 0x212C1AC globals and the indirect
//  vt[1] dispatch).
void **GetWin32DeviceSlot(void **out)
{
    if ((g_Win32DeviceFlags & 1) == 0)
    {
        g_Win32DeviceFlags |= 1;
        CreateWin32DeviceSingleton();
        atexit(ReleaseWin32DeviceSingleton);
    }

    void *obj = (void *)g_Win32DeviceObject;
    *out = obj;
    if (obj != 0)
        ((void (WINAPI *)(void *))F3_VT(obj)[1])(obj);
    return out;
}


// sub_18A4670 (0x18A4670 - 0x18A4732) -- the request-manager singleton
// accessor (engine/gamemain_vfs.cpp): the +0x14 IRequestOperationManager COM
// base of the 304-byte LHVFS::CBasicRequestManager at dword_20B5FB4.
extern void **GetRequestManagerSlot(void **out);


//  CreateFileSystemWrapper  (0x18ABA60 - 0x18ABB45) -- the lazy builder of
//  the process-wide 48-byte LHVFS::CWin32FileSystem wrapper (cdecl, one
//  `void **out` argument, returning that same out pointer in EAX).
//
//  The original's shape, instruction for instruction:
//    - zero the two local singleton slots, then LHAlloc(48); on a null
//      result the wrapper stays 0 and the whole body is skipped;
//    - set the unwind guard byte to 7 (bits 1 / 2 / 4 = "the device slot is
//      live" / "the request-manager slot is live" / "the source-path SSO
//      buffer may need freeing"), then reference the two singletons --
//      GetWin32DeviceSlot (sub_18C4270) into the first local slot and
//      GetRequestManagerSlot (sub_18A4670, the +0x14 IRequestOperationManager
//      COM base of the 304-byte CBasicRequestManager at dword_20B5FB4) into
//      the second -- reading each accessor's returned out pointer back with
//      `*out` (the device is read into a register before the second accessor
//      overwrites its slot, exactly as the original does);
//    - pre-init the 28-byte source-path F3WString local empty (len 0, cap 7,
//      the SSO low word 0) and run Win32FileSystemCtor (sub_18AB850) over it:
//      the request-manager sub-object is the ctor's arg_4 and lands at the
//      wrapper's +0x24, the CWin32Device is its arg_8 and lands at +0x28 (the
//      ctor AddRefs both through vt[1]);
//    - store the result into the caller's out slot and AddRef it (vt[1]) when
//      non-null;
//    - unwind the guard byte highest bit first: bit 4 frees the source-path
//      SSO heap buffer when its cap >= 8 (through the high-VA heap table
//      dword_2075B24 + 16) and resets the string, bit 2 releases the
//      request-manager sub-object through its vt[2], bit 1 releases the device
//      through its vt[2].  Those are the two references the ctor took on the
//      singletons, so the wrapper ends up owning them alone.
//
//  The source path is empty here (as in the original), so the wrapper's root
//  path is CWD-resolved by Win32FileSystemBuildRootPath (sub_5AF470) and the
//  +0x2C 32-byte CFileManifest is built for real by FileManifestCtor
//  (sub_5AF390).  Callers: CLegacyFileOpen / CLegacyMemoryFileOpen /
//  sub_17FE480 / sub_17FE8F0 / sub_180B030 / sub_180B120 /
//  VirtualFileSystemCreateDirectory (sub_18AA770) /
//  VirtualFileSystemNameExists (sub_18AA7C0) / sub_18AA930 / sub_19D4FC0.
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls to LHAlloc /
//  GetWin32DeviceSlot / GetRequestManagerSlot / Win32FileSystemCtor, the
//  high-VA heap table dword_2075B24 behind the SSO free, and the indirect
//  vt[1] / vt[2] dispatches), so C++ reimplementation.  Functionally
//  identical: same allocation size, same singleton order, same argument
//  order, same guard-bit unwind order, same returned value.
// Non-static: VirtualFileSystemOpen (sub_18AA930, engine/gamemain_vfs.cpp)
// delegates the wrapper-routed opens through it.
void *CreateFileSystemWrapper(void **out)
{
    void *w = LHAlloc(48);
    void *r = 0;
    if (w != 0)
    {
        // the original's empty 28-byte F3WString source path (len 0, cap 7)
        F3WString28 emptyPath;
        emptyPath.ptr = 0;
        emptyPath.sso[0] = 0;
        emptyPath.pad0 = 0;
        emptyPath.cap = 7;
        void *device = 0;
        GetWin32DeviceSlot(&device);          // sub_18C4270 -> the wrapper's +0x28
        void *fsSub = 0;
        GetRequestManagerSlot(&fsSub);        // sub_18A4670 -> the wrapper's +0x24
        r = Win32FileSystemCtor(w, &emptyPath, fsSub, device);
        if (fsSub != 0)
            ((void (WINAPI *)(void *))F3_VT(fsSub)[2])(fsSub);
        if (device != 0)
            ((void (WINAPI *)(void *))F3_VT(device)[2])(device);
    }
    *out = r;
    if (r != 0)
        Win32FileSystemAddRef(r);
    return out;
}


// forward decls (defined further below in this file)
extern void F3WStringReset(F3WString *s);

extern void F3WStringClear(F3WString *s);


//  CLegacyMemoryFileReleaseFileHandle  (0x17FDC60 - 0x17FDC7B) -- the
//  CLegacyMemoryFile's vtable slot 2: release the object's +8 file handle
//  through that handle's own vtable slot 2 (stdcall, the handle object as
//  the argument), then null +8, and return the release result.  thiscall
//  (obj in ECX, plain `retn`), result in EAX.
//
//  [BYTE-IDENTICAL] no calls / no absolute refs / no high-VA globals -- the
//  body is the original's exact instruction sequence (push esi / mov esi,ecx /
//  mov eax,[esi+8] / test/jz / mov ecx,[eax] / mov edx,[ecx+8] / push eax /
//  call edx / [skip:] mov dword ptr [esi+8],0 / pop esi / retn), emitted as
//  naked asm so it matches the original 27 bytes exactly.
extern __declspec(naked) int CLegacyMemoryFileReleaseFileHandle(void *obj)
{
    __asm
    {
        push    esi
        mov     esi, ecx
        mov     eax, [esi+8]          ; eax = the +8 file handle
        test    eax, eax
        jz      short f3_rmfrf_skip
        mov     ecx, [eax]            ; ecx = the handle's vftable
        mov     edx, [ecx+8]          ; edx = the handle's vtable slot 2 (offset 8)
        push    eax                   ; the handle as the stdcall arg
        call    edx                   ; the handle's vt[2] release (stdcall)
    f3_rmfrf_skip:
        mov     dword ptr [esi+8], 0  ; null the +8 handle
        pop     esi
        retn
    }
}


//  CLegacyMemoryFileReadChunk  (0x17FDC80 - 0x17FDCC8) -- the
//  CLegacyMemoryFile's vtable slot 3 (an IFile read/seek-style method):
//  when the caller's count argument (the first stack arg, a3) is > 0 and the
//  object's +8 file handle is non-null, stage an {out-pointer, 0} buffer,
//  dispatch the handle's own vtable slot 3 (offset 0x0C, thiscall, the handle
//  object as the argument) with (out=&buffer, extra=this+0x0C, extra>>31,
//  count, 0), and then bump this+0x0C by the count.  thiscall (obj in ECX,
//  3 stack args, callee-cleanup `retn 0Ch`), result in EAX.  The return is
//  the vt[3] call's result; on the bail path EAX is whatever the caller left
//  in it.
//
//  [BYTE-IDENTICAL] no E8 calls / no E9 jumps / no 0F 8x long conditionals /
//  no high-VA globals -- the body is the original's exact instruction
//  sequence (sub esp,8 / push esi / push edi / mov edi,[esp+0x18] /
//  mov esi,ecx / test/jle / mov ecx,[esi+8] / test/jz / mov eax,[esp+0x14] /
//  push ebx / mov [esp+0xc],eax / mov eax,[esi+0xc] / push 0 / cdq / push
//  edi / push edx / mov [esp+0x1c],0 / mov ebx,[ecx] / push eax / mov
//  eax,[ebx+0xc] / lea edx,[esp+0x1c] / push edx / call eax / add
//  [esi+0xc],edi / pop ebx / pop edi / pop esi / add esp,8 / retn 0Ch), emitted
//  as naked asm so it matches the original 72 bytes exactly.
extern __declspec(naked) int CLegacyMemoryFileReadChunk(void *obj)
{
    __asm
    {
        sub     esp, 8
        push    esi
        push    edi
        mov     edi, [esp+0x18]       ; arg1 -- the count (a3)
        mov     esi, ecx              ; esi = obj
        test    edi, edi
        jle     short f3_mrc_skip     ; a3 <= 0 -> bail
        mov     ecx, [esi+8]          ; ecx = the +8 file handle
        test    ecx, ecx
        jz      short f3_mrc_skip     ; null handle -> bail
        mov     eax, [esp+0x14]       ; eax = arg0 (a2, the out pointer)
        push    ebx
        mov     dword ptr [esp+0xc], eax   ; buffer[0] = arg0
        mov     eax, [esi+0xc]        ; eax = the +0xC extra counter
        push    0                     ; a6 = 0
        cdq                           ; edx = extra >> 31
        push    edi                   ; a5 = the count
        push    edx                   ; a4 = extra >> 31
        mov     dword ptr [esp+0x1c], 0   ; buffer[1] = 0
        mov     ebx, [ecx]            ; ebx = the handle's vtable
        push    eax                   ; a3 = the extra counter
        mov     eax, [ebx+0xc]        ; eax = vt slot 3
        lea     edx, [esp+0x1c]       ; edx = &buffer
        push    edx                   ; a2 = &buffer
        call    eax                   ; the handle's vt[3] (thiscall)
        add     dword ptr [esi+0xc], edi   ; this+0xC += count
        pop     ebx
    f3_mrc_skip:
        pop     edi
        pop     esi
        add     esp, 8
        retn    0Ch
    }
}


//  CLegacyMemoryFileWrite  (0x17FDCD0 - 0x17FDD12) -- the
//  CLegacyMemoryFile's vtable slot 4 (the handle's own vtable slot 6, an
//  IFile write-style method): when the object's +8 file handle is non-null,
//  stage an {a2, 0} buffer, dispatch the handle's own vtable slot 6 (offset
//  0x18, thiscall, the handle object as the argument) with
//  (out=&buffer, extra=this+0x0C, extra>>31, count=a3), and then bump
//  this+0x0C by a3.  thiscall (obj in ECX, 3 stack args, callee-cleanup
//  `retn 0Ch`), result in EAX.  The return is the vt[6] call's result; on
//  the bail path EAX is whatever the caller left in it.
//
//  [BYTE-IDENTICAL] no E8 calls / no E9 jumps / no 0F 8x long conditionals /
//  no high-VA globals -- the body is the original's exact instruction
//  sequence (sub esp,8 / push esi / mov esi,ecx / mov ecx,[esi+8] / test,ecx /
//  jz short / mov eax,[esp+0x10] / push ebx / push edi / mov edi,[esp+0x1c] /
//  mov [esp+0xc],eax / mov eax,[esi+0xc] / cdq / push edi / push edx / mov
//  dword ptr [esp+0x18],0 / mov ebx,[ecx] / push eax / mov eax,[ebx+0x18] /
//  lea edx,[esp+0x18] / push edx / call eax / add [esi+0xc],edi / pop edi /
//  pop ebx / pop esi / add esp,8 / retn 0Ch), emitted as naked asm so it
//  matches the original 66 bytes exactly.
static __declspec(naked) int CLegacyMemoryFileWrite(void *obj)
{
    __asm
    {
        sub     esp, 8
        push    esi
        mov     esi, ecx              ; esi = obj
        mov     ecx, [esi+8]          ; ecx = the +8 file handle
        test    ecx, ecx
        jz      short f3_mlfw_skip    ; null handle -> bail
        mov     eax, [esp+0x10]       ; eax = arg0 (a2)
        push    ebx
        push    edi
        mov     edi, [esp+0x1c]       ; edi = arg1 (a3)
        mov     dword ptr [esp+0xc], eax   ; buffer[0] = arg0
        mov     eax, [esi+0xc]        ; eax = the +0xC extra counter
        cdq                           ; edx = extra >> 31
        push    edi                   ; a4 = the count
        push    edx                   ; a3 = extra >> 31
        mov     dword ptr [esp+0x18], 0   ; buffer[1] = 0
        mov     ebx, [ecx]            ; ebx = the handle's vtable
        push    eax                   ; a2 = the extra counter
        mov     eax, [ebx+0x18]       ; eax = vt slot 6
        lea     edx, [esp+0x18]       ; edx = &buffer
        push    edx                   ; a1 = &buffer
        call    eax                   ; the handle's vt[6] (thiscall)
        add     dword ptr [esi+0xc], edi   ; this+0xC += count
        pop     edi
        pop     ebx
    f3_mlfw_skip:
        pop     esi
        add     esp, 8
        retn    0Ch
    }
}



//  CLegacyMemoryFileSetCounter  (0x17FDD20 - 0x17FDD30) -- the
//  CLegacyMemoryFile's vtable slot 5: when the object's +8 file handle is
//  non-null, store the caller's value (a2) into the +0xC extra counter and
//  return it (thiscall: obj in ECX, one stack arg, callee-cleanup retn 4,
//  result in EAX; on the bail path EAX is whatever the caller left in it).
//  The sibling slots are the counter-adder (sub_17FDD30 ->
//  CLegacyMemoryFileAddCounter) and the counter-getter (sub_17FDD40 ->
//  CLegacyMemoryFileGetCounter, returns +0xC or 0).
//
//  [BYTE-IDENTICAL] no calls / no absolute refs / no high-VA globals --
//  the body is the original's exact instruction sequence (cmp [ecx+8],0 /
//  jz / mov eax,[esp+4] / mov [ecx+0Ch],eax / retn 4), emitted as naked asm
//  so it matches the original 16 bytes exactly.
static __declspec(naked) int CLegacyMemoryFileSetCounter(void *obj)
{
    __asm
    {
        cmp     dword ptr [ecx+8], 0
        jz      short f3_mlfc_exit
        mov     eax, [esp+4]
        mov     dword ptr [ecx+0Ch], eax
    f3_mlfc_exit:
        retn    4
    }
}



//  CLegacyMemoryFileAddCounter  (0x17FDD30 - 0x17FDD40) -- the
//  CLegacyMemoryFile's vtable slot 6: when the object's +8 file handle is
//  non-null, add the caller's value (a2) into the +0xC extra counter and
//  return the added value (thiscall: obj in ECX, one stack arg,
//  callee-cleanup retn 4, result in EAX; on the bail path EAX is whatever
//  the caller left in it).
//
//  [BYTE-IDENTICAL] no calls / no absolute refs / no high-VA globals --
//  the body is the original's exact instruction sequence (cmp [ecx+8],0 /
//  jz / mov eax,[esp+4] / add [ecx+0Ch],eax / retn 4), emitted as naked asm
//  so it matches the original 16 bytes exactly.
static __declspec(naked) int CLegacyMemoryFileAddCounter(void *obj)
{
    __asm
    {
        cmp     dword ptr [ecx+8], 0
        jz      short f3_mlfc_add_exit
        mov     eax, [esp+4]
        add     dword ptr [ecx+0Ch], eax
    f3_mlfc_add_exit:
        retn    4
    }
}



//  CLegacyMemoryFileGetCounter  (0x17FDD40 - 0x17FDD4D) -- the
//  CLegacyMemoryFile's vtable slot 7: when the object's +8 file handle is
//  non-null, return the +0xC extra counter; otherwise return 0 (thiscall:
//  obj in ECX, no stack args, plain retn, result in EAX).
//
//  [BYTE-IDENTICAL] no calls / no absolute refs / no high-VA globals --
//  the body is the original's exact instruction sequence (cmp [ecx+8],0 /
//  jz / mov eax,[ecx+0Ch] / retn / xor eax,eax / retn), emitted as naked
//  asm so it matches the original 13 bytes exactly.
static __declspec(naked) int CLegacyMemoryFileGetCounter(void *obj)
{
    __asm
    {
        cmp     dword ptr [ecx+8], 0
        jz      short f3_mlfc_get_exit
        mov     eax, [ecx+0Ch]
        retn
    f3_mlfc_get_exit:
        xor     eax, eax
        retn
    }
}


//  CLegacyMemoryFileSlot8Stub  (0x17FD6F0 - 0x17FD6F3) -- the
//  CLegacyMemoryFile's vtable slot 8: a no-op IFile stub -- thiscall: obj in
//  ECX, one stack arg, callee-cleanup retn 4, no result (result value is
//  whatever the caller left in EAX).
//
//  [BYTE-IDENTICAL] no calls / no absolute refs / no high-VA globals --
//  the body is the original's exact instruction sequence (retn 4), emitted
//  as naked asm so it matches the original 3 bytes exactly.
static __declspec(naked) int CLegacyMemoryFileSlot8Stub(void *obj)
{
    __asm
    {
        retn    4
    }
}


//  CLegacyMemoryFileGetLength  (0x17FDD50 - 0x17FDD5A) -- the
//  CLegacyMemoryFile's vtable slot 9: a tail-dispatch forwarder -- unlike
//  the slots above (which read this object's own +0xC counter), this one
//  forwards to the object's +8 file handle (the inner LHVFS::CMemoryFile):
//  tail-call the inner object's vtable slot 7 (offset 0x1C) with the inner
//  object as `this` (thiscall: obj in ECX, obj = the inner object), and
//  return that slot's result.  The inner object's slot 7 (sub_18A8A40) reads
//  the inner object's +0x20 field and returns it -- the in-memory file's
//  length (set from the source file's size by MemoryFileReadFromSource, or
//  0 for an empty file).  The tail jump forwards any stack args to the inner
//  slot, so the ABI is the inner slot's thiscall + cdecl hybrid.
//
//  [BYTE-IDENTICAL] no E8 calls / no E9 jmps / no 0F 8x long conditionals /
//  no absolute refs / no high-VA globals -- the body is the original's
//  exact instruction sequence (mov ecx,[ecx+8] / mov eax,[ecx] / mov
//  edx,[eax+1Ch] / jmp edx), emitted as naked asm so it matches the original
//  10 bytes exactly.
__declspec(naked) int CLegacyMemoryFileGetLength(void *obj)
{
    __asm
    {
        mov     ecx, [ecx+8]
        mov     eax, [ecx]
        mov     edx, [eax+1Ch]
        jmp     edx
    }
}


//  MemoryFileReleaseStreamMember  (0x18A8C30 - 0x18A8C91)  -- the
//  LHVFS::CMemoryFile's +0x24 stream-member release: guard the +0x28
//  critical section, read the +0x24 stream member; when it is non-null,
//  dispatch its vtable slot 4 (offset 0x10, thiscall, the member object as
//  `this`) and -- when that returns >= 0 -- re-read the +0x24 member and
//  dispatch its vtable slot 2 (offset 8, stdcall, the member object as the
//  argument), then null +0x24; otherwise zero the +0x0C / +0x10 fields.
//  Write the +0x0C / +0x10 words into the caller's 8-byte buffer (a2) and
//  leave the critical section.  Returns the buffer.  [NOT byte-identical]
//  placement-dependent (the E8 calls to EnterCriticalSection /
//  LeaveCriticalSection + the vtable dispatches).
DWORD *MemoryFileReleaseStreamMember(void *obj, DWORD *buf)
{
    DWORD *o = (DWORD *)obj;
    EnterCriticalSection((CRITICAL_SECTION *)(o + 10));
    DWORD member = o[9];
    if (member != 0)
    {
        int (__thiscall *vt4)(void *) = (int (__thiscall *)(void *))F3_VT((void *)member)[4];
        if (vt4((void *)member) >= 0)
        {
            DWORD m2 = o[9];
            if (m2 != 0)
            {
                ((void (__stdcall *)(void *))F3_VT((void *)m2)[2])((void *)m2);
                o[9] = 0;
            }
        }
        else
        {
            o[3] = 0;
            o[4] = 0;
        }
    }
    buf[0] = o[3];
    buf[1] = o[4];
    LeaveCriticalSection((CRITICAL_SECTION *)(o + 10));
    return buf;
}


//  CLegacyMemoryFileReleaseInnerStream  (0x17FDD60 - 0x17FDD83)  -- the
//  CLegacyMemoryFile's vtable slot 10: read the +8 file handle (the inner
//  LHVFS::CMemoryFile); when it is non-null, run the inner file's
//  +0x24 stream-member release (MemoryFileReleaseStreamMember) and return
//  whether the inner buffer-start word (+0x0C) is non-zero; otherwise return
//  0 (result in EAX as bool).  WINAPI (crash #26): the original is thiscall
//  with no stack args, but this build's FileDataInputStreamDtor dispatches the
//  slot through a stdcall cast that pushes the object -- the plain-retn cdecl
//  form left that argument on the stack, so the dtor's epilogue popped one
//  slot short and its final `retn` consumed the caller's zeroed EBX and jumped
//  to 0.  [NOT byte-identical] placement-dependent (the E8 call to
//  MemoryFileReleaseStreamMember).
int WINAPI CLegacyMemoryFileReleaseInnerStream(void *obj)
{
    DWORD *o = (DWORD *)obj;
    DWORD handle = o[2];
    if (handle == 0)
        return 0;
    DWORD buf[2];
    MemoryFileReleaseStreamMember((void *)handle, buf);
    return (buf[0] != 0) ? 1 : 0;
}


// the CLegacyMemoryFile vtable (original 0x1BC7FBC, 12 slots): the dtor
// (sub_18004B0), the open-setup (sub_17FE290), the real release-file
// (sub_17FDC60 -> CLegacyMemoryFileReleaseFileHandle), the real read-chunk
// (sub_17FDC80 -> CLegacyMemoryFileReadChunk), the real write (sub_17FDCD0
// -> CLegacyMemoryFileWrite), the real counter-setter (sub_17FDD20 ->
// CLegacyMemoryFileSetCounter, byte-identical), the real counter-adder
// (sub_17FDD30 -> CLegacyMemoryFileAddCounter, byte-identical), the real
// counter-getter (sub_17FDD40 -> CLegacyMemoryFileGetCounter,
// byte-identical), the real slot-8 no-op (sub_17FD6F0 ->
// CLegacyMemoryFileSlot8Stub, byte-identical), the real slot-9 tail-dispatch
// (sub_17FDD50 -> CLegacyMemoryFileGetLength, byte-identical), the real
// slot-10 inner stream release (sub_17FDD60 ->
// CLegacyMemoryFileReleaseInnerStream, [NOT byte-identical]), and the
// remaining IFile method slot (sub_17FD700 -> WidePathToAnsiSlot).
//
//  WidePathToAnsiSlot  (0x17FD700 - 0x17FD712)  -- the LHSFS::CLegacyMemoryFile's
//  vtable slot 11: convert the object's +4 wide path slot into an ANSI slot
//  (AnsiFromWideSlot) and return the out slot.
//  [NOT byte-identical] placement-dependent (the E8 call to AnsiFromWideSlot).
//
//  F3SharedBuffer ** WidePathToAnsiSlot(F3SharedBuffer **obj, F3SharedBuffer **out)
//
//  thiscall in the original (obj in ECX, out on the stack, retn 4); obj is
//  the LHSFS::CLegacyMemoryFile whose +4 field holds the wide path slot, so
//  `obj + 1` (this + 1, +4 bytes) is the address of that slot.
static F3SharedBuffer ** WidePathToAnsiSlot(F3SharedBuffer **obj, F3SharedBuffer **out)
{
    AnsiFromWideSlot(obj + 1, out);
    return out;
}

static void *CLegacyMemoryFileDtorAddress(void);

int CLegacyMemoryFileOpen(void *obj, F3SharedBuffer **slot, int mode, int a4);


extern void *g_CLegacyMemoryFileVtable[12] =
{
    CLegacyMemoryFileDtorAddress(),      // [0] sub_18004B0
    (void *)CLegacyMemoryFileOpen,       // [1] sub_17FE290
    (void *)CLegacyMemoryFileReleaseFileHandle,  // [2] sub_17FDC60
    (void *)CLegacyMemoryFileReadChunk,  // [3] sub_17FDC80
    (void *)CLegacyMemoryFileWrite,   // [4] sub_17FDCD0
    (void *)CLegacyMemoryFileSetCounter,  // [5] sub_17FDD20
    (void *)CLegacyMemoryFileAddCounter,  // [6] sub_17FDD30
    (void *)CLegacyMemoryFileGetCounter,  // [7] sub_17FDD40
    (void *)CLegacyMemoryFileSlot8Stub,  // [8] sub_17FD6F0
    (void *)CLegacyMemoryFileGetLength,  // [9] sub_17FDD50
    (void *)CLegacyMemoryFileReleaseInnerStream,  // [10] sub_17FDD60
    (void *)WidePathToAnsiSlot           // [11] sub_17FD700
};


// sub_17FE290 (0x17FE290 - 0x17FE46B) -- the open-setup (vtable slot 1):
// take the caller's path-slot block into a private lowercased block (the
// original aliases its a2 parameter location; modelled with a local),
// mirror it into the
// object's +4 wide path slot, and -- when the path starts with the global
// shape-spawn prefix (an empty slot -> empty prefix -> always matches) --
// rebuild it as the prefix-stripped substring.  The mode selects: 1/2 =
// ensure the global CWin32FileSystem wrapper exists, convert the path to
// the wide string, resolve it through the wrapper's vtable slot 4 (which
// writes the source IFile back into the mode argument), and when a source
// came back, open it as a CMemoryFile into +8; 3/4 = swap a fresh EMPTY
// CMemoryFile into +8; otherwise do nothing.  +0xC is zeroed and the path
// block released in all cases.  The original is thiscall + retn 0Ch (the
// object in ECX, the three args on the stack, callee-cleans); here a plain
// free function per the project convention.  [NOT byte-identical]
// placement-dependent (the E8 calls) plus the high-VA globals
// (g_ShapeSpawnPrefixSlot 0x1E2D7BC, the 0x1BD44D7 default string, and the
// Interlocked IAT slots).
int CLegacyMemoryFileOpen(void *obj, F3SharedBuffer **slot, int mode, int a4)
{
    (void)a4;
    DWORD *o = (DWORD *)obj;

    // The original aliases its own a2 parameter location here: the slot's
    // block is copied into the (a2) parameter location as a private
    // lowercased block while the caller's slot keeps its original block.
    // Modelled with a local slot location.
    F3SharedBuffer *privateBlock = 0;
    DetachToLowerSharedSlot(slot, &privateBlock);
    F3SharedBuffer **blockLoc = &privateBlock;

    F3SharedBuffer *wide = 0;
    SharedSlotToWide(blockLoc, &wide);
    AssignSharedSlotWide((F3SharedBuffer **)(o + 1), &wide);
    ReleaseSharedSlotWide(&wide);

    // The prefix check: compare the path against the global prefix
    // (strncmp over the prefix length; empty slot -> empty prefix).
    DWORD prefixLen = (g_ShapeSpawnPrefixSlot != 0) ? g_ShapeSpawnPrefixSlot->length : 0;
    const char *prefixStr = (g_ShapeSpawnPrefixSlot != 0) ? g_ShapeSpawnPrefixSlot->data : g_ShapeSpawnDefaultStr;
    const char *pathStr = (*blockLoc != 0) ? (*blockLoc)->data : g_ShapeSpawnDefaultStr;
    int prefixMatch = (strncmp(pathStr, prefixStr, prefixLen) == 0);
    if (prefixMatch)
    {
        DWORD pathLen = (*blockLoc != 0) ? (*blockLoc)->length : 0;
        F3SharedBuffer *sub = 0;
        SubstringSharedSlot(blockLoc, &sub, (int)prefixLen, (int)pathLen);
        CopySharedSlot(blockLoc, &sub);
        ReleaseSharedSlot(&sub);
    }

    // The original re-reads the a2 location for the wide-string build (the
    // prefix branch swapped the block, freeing the pre-branch string).
    pathStr = (*blockLoc != 0) ? (*blockLoc)->data : g_ShapeSpawnDefaultStr;

    switch (mode)
    {
    case 1:
    case 2:
    {
        DWORD *fsSlot = GetGlobalFileSystemSlot();
        if (*fsSlot == 0)
        {
            DWORD wrapper = 0;
            CreateFileSystemWrapper((void **)&wrapper);
            SharedRefAssign((void **)fsSlot, (void **)&wrapper);
            if (wrapper != 0)
                ((void (WINAPI *)(void *))F3_VT((void *)wrapper)[2])((void *)wrapper);
        }
        F3WString wpath;
        F3WStringReset(&wpath);
        F3WStringFromAnsi(&wpath, pathStr);
        // The original writes the resolved source IFile back into the mode
        // argument location; modelled with a local.
        void *src = 0;
        if (*fsSlot != 0)
            // the original dispatches the wrapper's vt[4] as a virtual
            // (thiscall) method: the wrapper in ECX, the out slot / path /
            // mode (1 = read) on the stack.
            ((void (WINAPI *)(void *, void **, F3WString *, int))
                F3_VT((void *)*fsSlot)[4])((void *)*fsSlot, &src, &wpath, 1);
        F3WStringClear(&wpath);
        if (src != 0)
        {
            DWORD handle = 0;
            OpenMemoryFile((void **)&handle, src, 1);
            SharedRefAssign((void **)(o + 2), (void **)&handle);
            if (handle != 0)
                ((void (WINAPI *)(void *))F3_VT((void *)handle)[2])((void *)handle);
        }
        break;
    }
    case 3:
    case 4:
    {
        DWORD memFile = 0;
        CreateEmptyMemoryFile((void **)&memFile);
        if (memFile != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)memFile)[1])((void *)memFile);
        if (o[2] != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)o[2])[2])((void *)o[2]);
        o[2] = memFile;
        if (memFile != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)memFile)[2])((void *)memFile);
        break;
    }
    default:
        break;
    }

    o[3] = 0;
    return (int)(DWORD)ReleaseSharedSlot(blockLoc);
}


// the dtor's code address (the member-function-pointer -> void* bit copy;
// a non-virtual member function pointer is a plain code address)
static void *CLegacyMemoryFileDtorAddress(void)
{
    union
    {
        int (CLegacyMemoryFile::*pm)(int);
        void *p;
    } u;
    u.pm = &CLegacyMemoryFile::Dtor;
    return u.p;
}


// sub_17FDC40 (0x17FDC40 - 0x17FDC5C) -- the LHSFS::CLegacyMemoryFile's
// initialisation step (no open-setup): store the CLegacyMemoryFile vtable,
// run the wide null-ctor on the +4 path slot (InitSharedSlotWide,
// sub_19FF580), zero the +8 file handle, and return the object.  This is the
// ctor that LogScriptError (sub_629660) runs on its stack CLegacyMemoryFile
// before the open-setup, and it is kept separate from CLegacyMemoryFileCtor
// (sub_17FE8B0, which runs the open-setup itself).  [NOT byte-identical]
// placement-dependent (the E8 call to the wide null-ctor) plus the CLegacyMemoryFile
// vtable ref (original 0x1BC7FBC).
void *CLegacyMemoryFileCtorInit(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0] = (DWORD)g_CLegacyMemoryFileVtable;
    InitSharedSlotWide((F3SharedBuffer **)(o + 1));
    o[2] = 0;
    return obj;
}


// sub_17FE8B0 (0x17FE8B0 - 0x17FE8E4) -- the LHSFS::CLegacyMemoryFile ctor
// over the 16-byte object: store the CLegacyMemoryFile vtable, run the
// wide null-ctor on the +4 path slot (InitSharedSlotWide, sub_19FF580),
// zero the +8 file handle, then run the open-setup (CLegacyMemoryFileOpen,
// sub_17FE290) over (path slot, mode, flag) and return the object.  The
// original is thiscall + retn 0Ch (the object in ECX, the three args on
// the stack, callee-cleans); here a plain free function per the project
// convention.  [NOT byte-identical] placement-dependent (the E8 calls to
// the wide null-ctor and the open-setup) plus the CLegacyMemoryFile
// vtable ref (original 0x1BC7FBC).
extern void *CLegacyMemoryFileCtor(void *obj, F3SharedBuffer **slot, int mode, int a4)
{
    DWORD *o = (DWORD *)obj;
    o[0] = (DWORD)g_CLegacyMemoryFileVtable;
    InitSharedSlotWide((F3SharedBuffer **)(o + 1));
    o[2] = 0;
    CLegacyMemoryFileOpen(obj, slot, mode, a4);
    return obj;
}


// CLegacyFileOpen (0x17FE0A0 - 0x17FE271) -- the LHSFS::CLegacyFile open-setup:
// take the caller's path-slot
// block into a private lowercased block (the original aliases its a2
// parameter location; modelled with a local), mirror it into the object's
// +4 path slot, and -- when the path starts with the global data-path
// prefix (an empty/null record -> empty prefix -> always matches) --
// rebuild it as the prefix-stripped substring.  The mode selects the
// vt[4] open mode (1 -> the caller's flag decides 4 or 1; 2/3 -> 5; 4 ->
// 0; anything else -> the slot value).  Then the one-time atexit registration
// (ReleaseLegacyFileSystem) and the lazy 48-byte file-system wrapper, resolves the path through the wrapper's vt[4] (which writes the
// resolved source IFile into the out slot), stores the resolved source in
// +8, and releases the path block.  [NOT byte-identical] placement-
// dependent (E8 calls) plus the original 0x1E2D7xx high-VA globals and
// the Interlocked IAT slots.
static int CLegacyFileOpen(void *obj, F3SharedBuffer **slot, int mode, int a4)
{
    DWORD *o = (DWORD *)obj;

    // the original aliases its own a2 parameter location: the slot's block
    // is copied into the (a2) parameter location as a private lowercased
    // block while the caller's slot keeps its original block.  Modelled
    // with a local slot location.
    F3SharedBuffer *privateBlock = 0;
    DetachToLowerSharedSlot(slot, &privateBlock);
    F3SharedBuffer **blockLoc = &privateBlock;

    CopySharedSlot((F3SharedBuffer **)(o + 1), blockLoc);

    // the prefix check: strncmp over the prefix length (empty record ->
    // empty prefix) against the (lowercased) path.
    const char *prefixStr = g_ShapeSpawnDefaultStr;
    DWORD prefixLen = 0;
    if (g_LegacyDataPathRecord != 0)
    {
        DWORD *rec = (DWORD *)g_LegacyDataPathRecord;
        prefixStr = (const char *)rec[0];
        prefixLen = (DWORD)rec[1];
        if (prefixStr == 0)
            prefixStr = g_ShapeSpawnDefaultStr;
    }
    const char *pathStr = (*blockLoc != 0) ? (*blockLoc)->data : g_ShapeSpawnDefaultStr;
    if (strncmp(pathStr, prefixStr, prefixLen) == 0)
    {
        DWORD pathLen = (*blockLoc != 0) ? (*blockLoc)->length : 0;
        F3SharedBuffer *sub = 0;
        SubstringSharedSlot(blockLoc, &sub, (int)prefixLen, (int)pathLen);
        CopySharedSlot(blockLoc, &sub);
        ReleaseSharedSlot(&sub);
    }

    // the mode value: 1 -> (a4 & 8) ? 4 : 1; 2/3 -> 5; 4 -> 0; default ->
    // the slot value (the private block pointer).
    int v11;
    switch (mode)
    {
    case 1:
        v11 = (a4 & 8) ? 4 : 1;
        break;
    case 2:
    case 3:
        v11 = 5;
        break;
    case 4:
        v11 = 0;
        break;
    default:
        v11 = (int)*blockLoc;
        break;
    }

    // one-time atexit registration (the flag + the handler).
    if ((g_LegacyFileSystemFlags & 1) == 0)
    {
        g_LegacyFileSystemFlags |= 1;
        g_LegacyFileSystemObject = 0;
        atexit(ReleaseLegacyFileSystem);
    }

    // the lazy 48-byte wrapper (first call only): add a ref, release the
    // old global (dead in the first-call path), store the new wrapper,
    // and release the slot-held reference.
    if (g_LegacyFileSystemObject == 0)
    {
        DWORD wrapper = 0;
        CreateFileSystemWrapper((void **)&wrapper);
        if (wrapper != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)wrapper)[1])((void *)wrapper);
        if (g_LegacyFileSystemObject != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)g_LegacyFileSystemObject)[2])((void *)g_LegacyFileSystemObject);
        g_LegacyFileSystemObject = wrapper;
        if (wrapper != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)wrapper)[2])((void *)wrapper);
    }

    // the wide string build (re-read the block -- the prefix branch may
    // have swapped it), then the wrapper's vt[4] resolve: the resolved
    // source IFile is written into the out slot.
    pathStr = (*blockLoc != 0) ? (*blockLoc)->data : g_ShapeSpawnDefaultStr;
    F3WString wstr;
    F3WStringReset(&wstr);
    F3WStringFromAnsi(&wstr, pathStr);
    void *source = 0;
    if (g_LegacyFileSystemObject != 0)
        ((void (WINAPI *)(void *, void **, F3WString *, int))
            F3_VT((void *)g_LegacyFileSystemObject)[4])((void *)g_LegacyFileSystemObject, &source, &wstr, v11);
    F3WStringFree(&wstr);

    if (source != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)source)[1])((void *)source);   // AddRef
    if (o[2] != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)o[2])[2])((void *)o[2]);       // release old +8
    o[2] = (DWORD)source;
    if (source != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)source)[2])((void *)source);   // release the out-slot copy

    return (int)(DWORD)ReleaseSharedSlot(blockLoc);
}


// ============================================================
//  The +0x30 video vector  -- a 24-byte object holding an array of 8-byte
//  {obj, refblock} pairs (the mounted videos).  Layout (dword offsets):
//    +0x00  buffer   a 4-byte self-referencing wrapper; buffer[0] == &vector
//    +0x0C  begin    first element (storage base)
//    +0x10  current  one past the last element
//    +0x14  cap_end  one past the end of the allocation
//
//  Each refblock is an F3SehBlock {refcount, dtor, obj}; releasing it
//  decrements the refcount and, at zero, runs dtor(obj) then LHFree's the
//  block.  CGameEngineCtor sets buffer to the self-ref wrapper and zeroes
//  begin / current / cap_end.  The original methods are thiscall + `retn N`
//  (the vector in ECX, the rest on the stack, callee-cleans); here they are
//  plain free functions with the vector as the first argument, so they are
//  [NOT byte-identical] but functionally equivalent.
// ============================================================

// sub_620120 (thiscall) -- destruct one 8-byte {obj, refblock} pair: release
// the refblock (zero -> dtor + LHFree), then zero both words.
extern void *SehVecDestructElem(void *elem)
{
    DWORD *t = (DWORD *)elem;
    DWORD rb = t[1];
    if (rb != 0 && InterlockedDecrement((volatile LONG *)rb) == 0)
    {
        void **b = (void **)rb;
        ((void (*)(void *))b[1])(b[2]);
        LHFree((void *)rb);
    }
    t[0] = 0;
    t[1] = 0;
    return 0;
}


// sub_18B03A0: GetFileAttributesA test on the slot's (resolved) path:
// 1 = existing directory, 2 = not found, 6 = exists but not a directory.
static int ExeDirSlotIsDirectory(F3SharedBuffer *slot)
{
    if (slot == 0 || slot->data == 0)
        return 2;
    DWORD attr = GetFileAttributesA(slot->data);
    if (attr == 0xFFFFFFFF)
        return 2;
    if ((attr & 0x10) != 0)
        return 1;
    return 6;
}


// ============================================================
//  The wide scratch-vector family (the 0x404Axx / 0x404Dxx / 0x404Exx trio
//  plus its five allocation / memmove / fill leaves) that FormatSharedSlotWide's
//  long-format path grows its formatting buffer through.  It is the 2-byte
//  (wchar_t) twin of the 4-byte SpeechBankVectorGrow object family in
//  engine/gamemain_banks.cpp -- same {begin, fill, capacityEnd} roles, same
//  "myvector<T> too long" overflow, same "capacity = cap + cap / 2, never less
//  than count + 1" growth rule -- with the element stride halved.
// ============================================================

// F3WcharVec -- the 20-byte wide scratch-vector descriptor: two opaque leading
// DWORDs the family never reads or writes (FormatSharedSlotWide leaves them
// uninitialised on its stack frame), then the {begin, fill, capacityEnd} triple
// at +0x08 / +0x0C / +0x10 -- words [2] / [3] / [4] of the array below.  The
// element stride is 2 (wchar_t), so every element count here is a byte delta
// halved with `sar 1`, exactly as in the original.
typedef DWORD *F3WcharVec;

//  WcharVectorInit  (sub_1_404A70, 0x404A80 - 0x404A8C) -- the wide-vector
//  empty / construct primitive: zero the F3WcharVec {begin, fill,
//  capacityEnd} triple (words [2] / [3] / [4], offsets +0x08 / +0x0C /
//  +0x10) and return the vector pointer unchanged (EAX is untouched -- only
//  ECX and the three slots are written).  __usercall in the original (the
//  vector in EAX, the vector returned in EAX).  It is an orphan in the binary:
//  no call sites and no table / vtable references carry its address, because
//  every real init inlines the three stores directly (e.g.
//  FormatSharedSlotWide's scratch-vector setup below), so this standalone copy
//  is reproduced faithfully as the family's construct-empty leaf.  Unlike the
//  rest of the family it is NOT `static`: an unused file-local function is
//  dropped by the compiler, whereas the original carries this body at
//  0x404A80 in the linked image, so external linkage keeps the byte-identical
//  body emitted (and objdiff-verifiable) without inventing a call site.
//  [byte-identical] naked asm -- no E8 / E9 / 0F 8x and no high-VA refs, so the
//  emitted bytes (33 C9 89 48 08 89 48 0C 89 48 10 C3) match the original.
__declspec(naked) void *WcharVectorInit(void)
{
    __asm {
        xor     ecx, ecx
        mov     [eax+8],  ecx
        mov     [eax+0Ch], ecx
        mov     [eax+10h], ecx
        retn
    }
}

//  WcharVectorSize  (sub_1_404D90, 0x404DA0 - 0x404DA9) -- the wide-vector
//  live element count: (fill - begin) >> 1, i.e. the element count the
//  F3WcharVec family itself computes inline everywhere else
//  (WcharVectorResize's `size`, WcharVectorInsertGrow's `used`,
//  WcharVectorTruncate's `count`).  thiscall in the original (the vector in
//  ECX, the signed element count returned in EAX -- `sar 1`, so an empty
//  {0, 0} triple reads 0 and an uninitialised frame reads whatever the
//  pointers happen to differ by).  Another orphan in the binary: no call
//  sites and no table / vtable references carry its address, exactly like
//  WcharVectorInit above, so -- for the same reason -- it is NOT `static`:
//  external linkage keeps the byte-identical body emitted at 0x404DA0 in the
//  linked image (and objdiff-verifiable) without inventing a call site.
//  [byte-identical] naked asm -- no E8 / E9 / 0F 8x and no high-VA refs, so the
//  emitted bytes (8B 41 0C 2B 41 08 D1 F8 C3) match the original.
__declspec(naked) int WcharVectorSize(void)
{
    __asm {
        mov     eax, [ecx+0Ch]
        sub     eax, [ecx+8]
        sar     eax, 1
        retn
    }
}

//  WcharThrowVectorTooLong  (sub_1_405150, 0x405160 - 0x4051C3) -- the vector
//  capacity-overflow throw: builds the std::length_error("myvector<T> too long")
//  record (the F3AString message + the stdext machinery + the dword_1DDCF88
//  report hook + the vftable slot-+8 dtor + std::_Throw).  Emulated with a
//  plain C++ throw, per this file's convention (see VectorTooLongThrow below).
static __declspec(noreturn) void WcharThrowVectorTooLong(void)
{
    throw 1;   // the original throws std::length_error("myvector<T> too long")
}

//  WcharArrayAlloc  (sub_405560, 0x405560 - 0x4055D9) -- the `new wchar_t[n]`
//  helper: n == 0 -> LHAlloc(0); otherwise when 0xFFFFFFFF / n < 2 the
//  stdext::bad_alloc record is thrown; else LHAlloc(2 * n).  Emulated with a
//  plain C++ throw.  cdecl, 1 stack arg, returns the buffer.
//  [NOT byte-identical] placement-dependent (the LHAlloc call and the high-VA
//  stdext::bad_alloc vftable + the dword_1DDCF88 new-handler hook).
static wchar_t *WcharArrayAlloc(unsigned int n)
{
    if (n != 0 && 0xFFFFFFFFu / n < 2u)
        throw 1;                       // the original throws stdext::bad_alloc
    return (wchar_t *)LHAlloc(2u * n);
}

//  WcharCopyRange  (sub_1_4054B0, 0x4054C0 - 0x4054EF) -- the memmove_s range
//  helper: count = (a2 - src) / 2 elements, memmove_s [src, src + 2*count) over
//  [dest, ...) and return dest + 2*count (the advanced cursor); the memmove is
//  skipped when count == 0 but the cursor is still returned.  userpurge in the
//  original (dest in ECX, a2 in EAX, src on the stack, the caller cleans 4).
//  [NOT byte-identical] placement-dependent (the E8 call to _memmove_s).
static wchar_t *WcharCopyRange(wchar_t *dest, wchar_t *a2, wchar_t *src)
{
    int count = ((int)a2 - (int)src) >> 1;
    wchar_t *cursor = dest + count;
    if (count != 0)
        memmove_s(dest, 2 * count, src, 2 * count);
    return cursor;
}

//  WcharFillN  (sub_1_405120, 0x405130 - 0x405150) -- the count-fill helper:
//  write *val into the `count` slots at [dest, dest + count) and return
//  dest + count.  The loop runs while count != 0 (no positivity guard, unlike
//  the DWORD twin SpeechBankFillN in engine/gamemain_banks.cpp), so a negative
//  count would run the full unsigned range in the original.  userpurge in the
//  original (val in EDX, dest in EDI, count in ESI); no stack args.
//  [NOT byte-identical] placement-dependent (nothing to call -- the difference
//  is only the register-based calling convention).
static wchar_t *WcharFillN(wchar_t *dest, int count, const wchar_t *val)
{
    wchar_t *i = dest;
    int n = count;
    for (; n != 0; ++i)
    {
        *i = *val;
        --n;
    }
    return dest + count;
}

//  WcharFillRange  (sub_1_4054E0, 0x4054F0 - 0x405510) -- the range-fill
//  helper: write *val into every slot [start, end) (start == end is a no-op)
//  and return the end cursor.  userpurge in the original (start in EAX, end in
//  ECX, val on the stack, the caller cleans 4).
//  [NOT byte-identical] placement-dependent (the register calling convention).
static wchar_t *WcharFillRange(wchar_t *start, wchar_t *end, const wchar_t *val)
{
    wchar_t *i = start;
    if (i != end)
    {
        wchar_t v = *val;
        do
            *i++ = v;
        while (i != end);
    }
    return i;
}

//  WcharShiftRange  (sub_1_405500, 0x405510 - 0x40552F) -- the memmove_s
//  shift-back helper: count = (a1 - src) / 2, memmove_s [src, src + 2*count)
//  down to [a2 - 2*count, ...) and return a2 - 2*count.  userpurge in the
//  original (a1 in EAX, a2 in ECX, src in EDI); no stack args.
//  [NOT byte-identical] placement-dependent (the E8 call to _memmove_s).
static wchar_t *WcharShiftRange(wchar_t *a1, wchar_t *a2, wchar_t *src)
{
    int count = ((int)a1 - (int)src) >> 1;
    wchar_t *shifted = a2 - count;
    if (count > 0)
        memmove_s(shifted, 2 * count, src, 2 * count);
    return shifted;
}

//  WcharVectorTruncate  (sub_1_404DA0, 0x404DB0 - 0x404DFF) -- the resize
//  erase arm: move the tail [src, fill) down onto `dest` and re-point the
//  vector's fill at dest + count, then publish the pair {a3, dest} into the
//  caller's out block and return it.  stdcall + `retn 18h` in the original
//  (six stack args); here a plain free function per project convention.
//  The dst == src case leaves the vector untouched (both out words are still
//  published).  [NOT byte-identical] placement-dependent (the E8 call to
//  _memmove_s and the retn 18h frame).
static DWORD *WcharVectorTruncate(F3WcharVec vec, DWORD *out, int a3,
                                  wchar_t *dest, int unused, wchar_t *src)
{
    (void)unused;

    if (dest != src)
    {
        int count = ((int)vec[3] - (int)src) >> 1;   // the tail element count
        wchar_t *newFill = dest + count;
        if (count > 0)
            memmove_s(dest, 2 * count, src, 2 * count);
        vec[3] = (DWORD)newFill;
    }

    out[0] = (DWORD)a3;
    out[1] = (DWORD)dest;
    return out;
}

//  WcharVectorInsertGrow  (sub_1_404E30, 0x404E40 - 0x404FCB) -- the vector
//  grow core: insert `count` slots filled with *val at the fill cursor and
//  keep the {begin, fill, capacityEnd} triple consistent.  fastcall in the
//  original (the vector in the first stack arg, the element count in ECX, the
//  fill-value pointer in EAX, `retn 0Ch`); here a plain free function per
//  project convention (the `unused` slot is the original's dead second stack
//  arg, and `fill` is the third -- the caller passes the vector's own fill
//  pointer, so the two in-place arms below always take the count2 == 0 branch).
//  The three arms, in the original's order:
//    - fits in place and (fill - src) / 2 >= count -- the copy-back arm:
//      WcharCopyRange the [fill - 2*count, fill) window over [fill, ...),
//      WcharShiftRange the remainder back, WcharFillRange the inserted slots;
//    - fits in place otherwise -- the grow-in-place arm: WcharCopyRange the
//      tail [fill, fillPtr) up past the inserted window, WcharFillN the
//      still-free slots at fillPtr, advance the fill by 2*count and
//      WcharFillRange the (empty) [fill, oldFill) window;
//    - capacity too small -- the deep arm: newCap = cap + cap / 2 (clamped
//      against 0x7FFFFFFF and raised to used + count), WcharArrayAlloc the new
//      buffer, memmove_s the live range over, WcharFillN the inserted slots,
//      memmove_s any tail after them, free the old buffer through the
//      [dword_2075AE4 + 0x10] heap-table slot (LHFreeCore) and rebind all
//      three words.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  throw / WcharArrayAlloc / memmove_s / fill / copy / shift leaves, the high-VA
//  heap table dword_2075AE4 whose +0x10 free slot is modelled as LHFreeCore,
//  and the `retn 0Ch` frame).  The original returns the new buffer on the deep
//  arm and the fill-value pointer when count == 0; both are discarded by the
//  callers.
static wchar_t *WcharVectorInsertGrow(F3WcharVec vec, int unused, wchar_t *fill,
                                      int count, const wchar_t *val)
{
    (void)unused;

    int fillValue = *val;                        // the original's stack slot
    int begin = (int)vec[2];
    int capacity = 0;
    if (begin != 0)
        capacity = ((int)vec[4] - begin) >> 1;   // the capacity in elements
    int fillPtr = (int)vec[3];

    if (count == 0)
        return 0;                                // the dead count == 0 exit

    {
        int used = (fillPtr - begin) >> 1;       // the live element count
        if (0x7FFFFFFF - used < count)
            WcharThrowVectorTooLong();           // noreturn

        if (capacity >= used + count)
        {
            int bytes = 2 * count;               // the inserted window, in bytes
            if ((fillPtr - (int)fill) >> 1 >= count)
            {
                // === the copy-back arm (unreachable from FormatSharedSlotWide:
                // the caller passes the vector's own fill pointer, so the
                // (fillPtr - fill) / 2 term is 0 and count > 0)
                vec[3] = (DWORD)WcharCopyRange((wchar_t *)fillPtr, (wchar_t *)fillPtr,
                                               (wchar_t *)(fillPtr - bytes));
                (void)WcharShiftRange((wchar_t *)(fillPtr - bytes), (wchar_t *)fillPtr, fill);
                return WcharFillRange(fill, fill + count, (const wchar_t *)&fillValue);
            }

            // === the grow-in-place arm (the reachable "fits" branch)
            (void)WcharCopyRange((wchar_t *)fillPtr, fill, fill + count);
            (void)WcharFillN((wchar_t *)fillPtr, count - ((fillPtr - (int)fill) >> 1),
                             (const wchar_t *)&fillValue);
            vec[3] = (DWORD)(fillPtr + bytes);   // the fill advances by count
            return WcharFillRange(fill, (wchar_t *)fillPtr, (const wchar_t *)&fillValue);
        }

        // === the deep-grow arm
        int half = capacity >> 1;
        int newCap = 0;
        if (0x7FFFFFFF - half >= capacity)
        {
            newCap = capacity + half;
            if (newCap < used + count)
                newCap = used + count;
        }

        wchar_t *newBuf = WcharArrayAlloc((unsigned int)newCap);
        int moved = ((int)fill - begin) >> 1;    // the live elements carried over
        wchar_t *cursor = newBuf + moved;
        if (moved != 0)
            memmove_s(newBuf, 2 * moved, (void *)begin, 2 * moved);
        cursor = WcharFillN(cursor, count, (const wchar_t *)&fillValue);
        {
            int tail = ((int)vec[3] - (int)fill) >> 1;   // anything past the window
            if (tail != 0)
                memmove_s(cursor, 2 * tail, fill, 2 * tail);
        }
        {
            int newFillIndex = ((int)vec[3] - begin) >> 1;   // the live count
            newFillIndex += count;
            if (begin != 0)
                LHFreeCore((void *)begin);        // the [dword_2075AE4+0x10] free slot
            vec[4] = (DWORD)(newBuf + newCap);    // the new capacity end
            vec[3] = (DWORD)(newBuf + newFillIndex);
            vec[2] = (DWORD)newBuf;
        }
        return newBuf;
    }
}

//  WcharVectorResize  (sub_1_404A80, 0x404A90 - 0x404AF0) -- the wide
//  scratch-vector resize dispatch: size = (fill - begin) / 2, and
//    - newSize > size -- WcharVectorInsertGrow by (newSize - size) slots filled
//      with *val;
//    - newSize < size -- WcharVectorTruncate at begin + newSize (the original
//      pre-loads its 2-word out block's second word with the old begin, which
//      the callee then overwrites, so the block is dead here);
//    - newSize == size -- nothing at all, the begin pointer is returned.
//  fastcall in the original (the vector in EDX, the new size in ECX, the
//  fill-value pointer in the single stack arg, `retn 4`); here a plain free
//  function per project convention.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the two
//  arms and the `and esp, -8` / `retn 4` frame).
static void *WcharVectorResize(F3WcharVec vec, int newSize, const wchar_t *val)
{
    wchar_t *begin = (wchar_t *)vec[2];
    int size = ((int)vec[3] - (int)begin) >> 1;

    if (newSize > size)
        return WcharVectorInsertGrow(vec, 0, (wchar_t *)vec[3], newSize - size, val);

    if (newSize < size)
    {
        DWORD outPair[2];
        outPair[0] = 0;
        outPair[1] = (DWORD)begin;
        return WcharVectorTruncate(vec, outPair, 0, begin + newSize, 0,
                                   (wchar_t *)vec[3]);
    }

    return begin;
}


//  FormatSharedSlotWide  (sub_19FFEC0, 0x19FFED0 - 0x1A00010) -- the wide
//  varargs formatter of the WIDE (WCHAR) shared-slot family: vswprintf_s the
//  (fmt, ...) pair into a wide buffer and, when the result fits, replace the
//  slot's block with a fresh 16-byte counted buffer holding a copy of it.
//
//  F3SharedBuffer **FormatSharedSlotWide(F3SharedBuffer **slot,
//                                        const wchar_t *fmt, ...)
//  -- cdecl varargs; `slot` is the InitSharedSlotWide / ReleaseSharedSlotWide
//  family slot (the original's a1: `*slot` is the F3SharedBuffer block the
//  slot holds).  Returns the temporary buffer it frees at the end -- 0 on the
//  stack-buffer path -- which is all any caller reads.
//
//  Body, in the original's order:
//    - the format length picks the buffer: wcslen(fmt) <= 4096 formats into
//      an 8192-code-unit stack buffer (the original's 0x402C-byte
//      __alloca_probe frame), the long path grows a (len + 4096)-code-unit
//      block through the wide scratch-vector family above (WcharVectorResize
//      over an empty {begin, fill, capacityEnd} triple -> the deep-grow arm of
//      WcharVectorInsertGrow -> WcharArrayAlloc), freed through the heap
//      table's free slot -- LHFreeCore -- at the end;
//    - n = vswprintf_s(buf, cap, fmt, ...); only when n <= cap does the slot
//      get replaced: a fresh LHAlloc(16) block with data / length / capacity
//      zeroed, SharedBufferAssignWideCopy over (buf, wcslen(buf)) and the
//      refcount set to 1 (the CreateSharedBufferWide idiom with a known
//      length);
//    - the block the slot held is released first: InterlockedDecrement over
//      its +0x0C refcount, SharedBufferFree at zero, then the slot nulled;
//      the new block is stored only when one was actually built (a null or
//      empty result leaves the slot empty).
//  [NOT byte-identical] placement-dependent (the __alloca_probe frame, the
//  relative E8 calls to vswprintf_s / LHAlloc / SharedBufferAssignWideCopy /
//  SharedBufferFree, the InterlockedDecrement IAT slot and the high-VA heap
//  table at 0x2075AE4).
//  Exported through engine/gamemain_internal.h for FrontendLogError (0x61A840)
//  and Win32DeviceStatusNameFor (0x18C4040) below.
F3SharedBuffer **FormatSharedSlotWide(F3SharedBuffer **slot,
                                      const wchar_t *fmt, ...)
{
    va_list ap;
    unsigned int fmtLen;
    wchar_t stackBuf[8192];
    wchar_t *buf;
    unsigned int cap;
    void *temp = 0;
    DWORD scratchVec[5];        // the 20-byte {opaque, opaque, begin, fill, capEnd}
                                // scratch vector the original builds on its frame
    wchar_t fillValue = 0;      // the original's `v11 = 0` fill-character slot
    int written;

    va_start(ap, fmt);
    fmtLen = (unsigned int)wcslen(fmt);
    if (fmtLen <= 4096u)
    {
        buf = stackBuf;
        cap = 0x2000u;                         // 8192 code units
    }
    else
    {
        cap = fmtLen + 0x1000u;
        // sub_1_404A80 (WcharVectorResize) over the empty scratch vector:
        // the deep-grow arm allocates 2 * cap bytes through WcharArrayAlloc,
        // zero-fills the cap new slots and leaves begin = the new buffer.
        scratchVec[0] = 0;                     // the two opaque leading words
        scratchVec[1] = 0;                     // (uninitialised in the original)
        scratchVec[2] = 0;
        scratchVec[3] = 0;
        scratchVec[4] = 0;
        WcharVectorResize(scratchVec, (int)cap, &fillValue);
        buf = (wchar_t *)scratchVec[2];
        temp = (void *)buf;
    }
    written = vswprintf_s(buf, cap, fmt, ap);
    va_end(ap);

    if (written <= (int)cap)
    {
        F3SharedBuffer *blk = 0;
        if (buf != 0 && buf[0] != 0)
        {
            blk = (F3SharedBuffer *)LHAlloc(16);
            if (blk != 0)
            {
                blk->data     = 0;
                blk->length   = 0;
                blk->capacity = 0;
                SharedBufferAssignWideCopy(blk, buf, (unsigned int)wcslen(buf));
                blk->refcount = 1;
            }
        }
        if ((*slot) != 0)
        {
            if (InterlockedDecrement(&(*slot)->refcount) <= 0 && (*slot) != 0)
                SharedBufferFree(*slot);
            *slot = 0;
        }
        if (blk != 0)
            *slot = blk;
    }

    if (temp != 0)
        LHFreeCore(temp);
    return (F3SharedBuffer **)temp;
}


//  Win32DeviceStatusNameFor  (sub_18C4030, 0x18C4040 - 0x18C4129) -- the
//  LHVFS::CWin32Device LHVFS_REQSTAT status-name resolver: look the
//  request-status code up in the device's +0x44 status-name map and write its
//  display name into the caller's wide record, formatting the bare "%u" code
//  when the map has no entry for it.
//
//  void *Win32DeviceStatusNameFor(void *obj, F3WString *out, unsigned int code)
//  -- thiscall + `retn 8` in the original (the device in ECX, the out record
//  and the code on the stack, the callee cleaning both), declared object-first
//  per the project convention.  Returns `out`.
//
//  Both arms read the +0x44 map's head tag word and its +0x5C sentinel first
//  (the original loads all three words before the search), then run
//  NameMapTreeLowerBound (sub_5AA380) and validate the returned iterator tag
//  against the head word (F3InvalidParam).  A hit (the hint node is a real
//  node) resets the out record to the empty SSO layout and assigns the tree
//  node's wide-string payload through SpeechBankWideAssign (offset 0 /
//  count -1 -- the whole string); a miss lands on the sentinel and instead
//  bumps the wide live-slot counter, formats the bare code with
//  FormatSharedSlotWide(slot, L"%u", code), copies the slot's string over the
//  out record with F3WStringCopyRaw (GetSharedSlotWide supplying the empty
//  default when the format produced nothing), releases the temporary block and
//  drops the counter.  Every path leaves the out record initialised through
//  +0x18, so the caller can read it and reset it directly.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  NameMapTreeLowerBound / __invalid_parameter_noinfo / FormatSharedSlotWide /
//  F3WStringCopyRaw / SpeechBankWideAssign and the high-VA g_WideSlotCount
//  global).
void *Win32DeviceStatusNameFor(void *obj, F3WString *out, unsigned int code)
{
    char *o    = (char *)obj;
    char *tree = o + 0x44;                       // the status-name RB map
    char *sent = *(char **)(o + 0x5C);           // the map's sentinel
    char *head = *(char **)(o + 0x44);           // the map's head tag word
    DWORD hintIt[2];

    NameMapTreeLowerBound(tree, hintIt, code);

    if ((char *)hintIt[0] == 0 || (char *)hintIt[0] != head)
        F3InvalidParam();

    if ((char *)hintIt[1] == sent)
    {
        // no entry for this code: log the bare number instead.
        F3SharedBuffer *blk = 0;
        InterlockedIncrement(&g_WideSlotCount);
        FormatSharedSlotWide(&blk, L"%u", code);
        F3WStringCopyRaw(out, GetSharedSlotWide(&blk));
        if (blk != 0 && InterlockedDecrement(&blk->refcount) <= 0)
            SharedBufferFree(blk);
        InterlockedDecrement(&g_WideSlotCount);
    }
    else
    {
        F3WString *v = (F3WString *)NameMapTreeFindOrInsert(tree, code);
        out->cap      = 7;                       // the empty-SSO sentinel
        out->len      = 0;
        out->u.buf[0] = 0;
        SpeechBankWideAssign(out, v, 0, 0xFFFFFFFFu);
    }
    return out;
}


// sub_6199B0 (0x6199B0 - 0x6199B3): the level-1 fatal-error handler the
// front end installs -- the 3-byte `xor eax,eax; retn` no-op returning 0.
// cdecl with the path hash in the (ignored) stack argument, matching the
// Win32DeviceReportHandler vt[6] dispatch that calls every installed handler
// as `int f(int)`.  [NOT byte-identical] placement-dependent.
static int FrontendFatalErrorNoop(int code) { (void)code; return 0; }


//  FrontendLogError  (sub_61A840, 0x61A840 - 0x61A8F8) -- the level-0
//  front-end error handler InitFrontendData installs on the CWin32Device
//  (0x61B12C): GetLastError, the device's LHVFS_REQSTAT display name for that
//  code, then the "%s (%u) #%08x" wide log message through
//  FormatSharedSlotWide.  cdecl with the path hash in the single stack
//  argument (the Win32DeviceReportHandler vt[6] dispatch calls every
//  installed handler that way); returns 0.
//
//  Shape: GetLastError first (before anything can clobber it), then
//  InitSharedSlotWide over the local message slot and GetWin32DeviceSlot into
//  the local device slot -- the device is read back out of its slot before
//  Win32DeviceStatusNameFor (sub_18C4030) fills the status-name record, exactly
//  as the original does.  The record's string is then picked SSO-vs-heap (the
//  +0x18 capacity < 8 test, the same idiom Win32DeviceLogErrorHandler uses)
//  and formatted into the message slot.  Teardown runs WideRecordReset on the
//  record (the cap >= 8 LHFree plus cap 7 / len 0 / SSO word 0), releases the
//  device through its vt[2] and destroys the message slot through
//  ReleaseSharedSlotWide.
//  [NOT byte-identical] placement-dependent (the __security_cookie prologue /
//  epilogue, the relative E8 calls and the high-VA 0x1BE78DC format string).
int FrontendLogError(int hash)
{
    unsigned int  err    = GetLastError();
    F3SharedBuffer *msg  = 0;                    // the wide message slot
    void           *device = 0;                  // the CWin32Device singleton
    F3WString       name;                        // the status-name record

    InitSharedSlotWide(&msg);                    // sub_19FF580
    GetWin32DeviceSlot(&device);                 // sub_18C4270
    Win32DeviceStatusNameFor(device, &name, err);

    // the SSO-vs-heap data pick (cap < 8 -> the inline buffer)
    const wchar_t *text = (name.cap < 8) ? (const wchar_t *)name.u.buf
                                         : (const wchar_t *)name.u.ptr;
    FormatSharedSlotWide(&msg, L"%s (%u) #%08x", text, err, hash);

    WideRecordReset(&name);                      // sub_435780
    if (device != 0)
        ((void (WINAPI *)(void *))F3_VT(device)[2])(device);   // Release
    ReleaseSharedSlotWide(&msg);
    return 0;
}


//  RegisterFrontendErrorHandler  (sub_18B15C0, 0x18B15C0 - 0x18B15F6) --
//  install the front-end error handler for a level (0 = log, 1 = fatal,
//  2 = resolved) under the CWin32Device's +0x0C critical section, into that
//  level's slot in the +0x24 per-level handler map through the find-or-insert
//  value slot (sub_5A9FE0 / NameMapSmallFindOrInsert -- the same map
//  Win32DeviceReportHandler dispatches through and CreateWin32DeviceSingleton
//  seeds with the three defaults).  thiscall + `retn 8` in the original (the
//  device in ECX, the level and the handler thunk on the stack), declared
//  object-first.  The handler is the `int f(int)` thunk Win32DeviceReportHandler
//  calls with the path hash.  [NOT byte-identical] placement-dependent (the
//  relative E8 call + the Enter- / LeaveCriticalSection IAT slots).  Replaces
//  the `g_frontendErrorHandlers[2]` scratch array (written but never read).
//  The two installed thunks are `FrontendFatalErrorNoop` (sub_6199B0) and
//  `FrontendLogError` (sub_61A840), both implemented -- see their own notes.
extern void RegisterFrontendErrorHandler(void *cwdObj, int level,
                                         int (*handler)(int))
{
    if (cwdObj == 0)
        return;
    EnterCriticalSection((CRITICAL_SECTION *)((char *)cwdObj + 0x0C));
    *(int *)NameMapSmallFindOrInsert((char *)cwdObj + 0x24, (unsigned int)level) =
        (int)handler;
    LeaveCriticalSection((CRITICAL_SECTION *)((char *)cwdObj + 0x0C));
}


// sub_180B520: reserve / grow the 128 KB data region (dword_1E2D868).
static int ReserveDataRegion(unsigned int size) { (void)size; return 0; }


// ============================================================
//  File-subsystem (LHSFS) globals -- the embedded global object at
//  0x1E2D7C8 and the word globals that sit around it.
// ============================================================
// 0x1E2D7C8 -- the embedded global file-subsystem object (0x8C bytes,
// image-initialized to 0; the init-flag word at 0x1E2D854 sits right after
// it).
static DWORD g_fileSubsys[0x23];

// 0x1E2D854 -- the file-subsystem init flag (bit 0 = constructed).
static DWORD g_dword_1E2D854 = 0;

// 0x1E2D864 -- the archive-manager handle slot: the file subsystem is
// constructed around it. 0 here while the archive framework is stubbed.
static void *g_dword_1E2D864 = 0;

// 0x1E2D870 / 0x1E2D890 -- the two global VFS archive-collection objects
// (each a 0x20-byte {4-byte wrapper, sentinel node at +0x18, count at +0x1C}
// record): the 44-byte red-black tree collection and its 24-byte vector
// sibling, both lazily initialized by GetVfsArchiveCollection (sub_180D9B0).
static DWORD g_unk_1E2D870[8];    // 0x1E2D870 (0x20 bytes)

static DWORD g_unk_1E2D890[8];    // 0x1E2D890 (0x20 bytes)

// 0x1E2D8B0 -- the archive handle held by the collection (AddRef'd; 0 while
// the archive framework is stubbed).
static void *g_dword_1E2D8B0 = 0;

// 0x1E2D8B4 -- the archive-collection init flag (bit 0 = constructed).
static DWORD g_dword_1E2D8B4 = 0;


// sub_180AC90 (0x180AC90 - 0x180ACAC): the archive manager slot (the
// g_dword_1E2D864 handle) with a reference: *out = the slot handle (AddRef'd
// through vtable slot 1 when non-null); returns the out slot.  The original's
// 28 bytes are A1 64 D8 E2 01 / 56 / 8B 74 24 08 / 89 06 / 85 C0 / 74 08 /
// 8B 08 / 8B 51 04 / 50 / FF D2 / 8B C6 / 5E / C3 -- i.e. exactly the
// instruction sequence below (the vt[1] AddRef through F3CallVtable emits the
// same mov ecx,[eax] / mov edx,[ecx+4] / push eax / call edx), with no E8
// call, no E9 jmp and only a short 74 conditional.  [NOT byte-identical]
// high-VA absolute operand: the slot global sits at 0x1E2D864 in the original
// while this build's .data (0x48F000 .. 0x8E15AC) places g_dword_1E2D864
// elsewhere, so the four operand bytes of the leading `mov eax, [slot]`
// differ (the deferred PE post-processor placement would fix it).
extern F3SharedBuffer **GetArchiveSlot(F3SharedBuffer **out)
{
    F3SharedBuffer *h = (F3SharedBuffer *)g_dword_1E2D864;
    *out = h;
    if (h != 0)
        F3CallVtable(h, 1);           // vtable slot 1 (AddRef)
    return out;
}


//  CreateFileSystemFromPath  (sub_18AB910, 0x18AB910 - 0x18ABA55) -- build a
//  fresh 48-byte LHVFS::CWin32FileSystem wrapper rooted at the caller's source
//  path (the 36-byte F3WString), with optional request-manager / device
//  overrides (0 = take the corresponding singleton slot).  Resolves the
//  wrapper's +0x24 request-manager sub-object and +0x28 CWin32Device member
//  first: a caller override is AddRef'd through its vt[1]; a null one is taken
//  from GetRequestManagerSlot (sub_18A4670) / GetWin32DeviceSlot (sub_18C4270)
//  -- the accessor's own AddRef'd slot reference is then dropped through
//  vt[2] -- so the reference the ctor takes is the only one left.  Then
//  LHAlloc(48) + Win32FileSystemBuildRootPath (sub_5AF470 -- the CWD-joined
//  root path built into the original's 28-byte stack block, the F3WString
//  layout minus e1/e2) + Win32FileSystemCtor (sub_18AB850) over the built
//  block as its source path (the ctor re-runs the root-path build over it --
//  an as-is copy now that the block is absolute).  The result is stored into
//  the caller's out slot and AddRef'd, the root block's heap buffer is freed
//  (cap >= 8, through the high-VA heap table dword_2075B24 + 16) and reset
//  (cap 7 / len 0 / the SSO low word 0), and both member references are
//  dropped -- device first, then the request manager (the original's guard-
//  bit unwind order).  Returns the out slot (every caller reads the wrapper
//  back with `*out`), like CreateFileSystemWrapper.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls to LHAlloc / the two singleton
//  accessors / Win32FileSystemBuildRootPath / Win32FileSystemCtor, the
//  high-VA heap table behind the SSO free, and the indirect vt[1] / vt[2]
//  dispatches).
static void *CreateFileSystemFromPath(void **out, F3WString *srcPath,
                                      void *reqMgr, void *device)
{
    // The +0x24 request-manager sub-object: the caller's override or the
    // request-manager singleton slot.  The temporary reference taken here is
    // dropped again at the tail; the ctor's own AddRef is what keeps it alive.
    void *reqSlot = 0;
    if (reqMgr == 0)
    {
        GetRequestManagerSlot(&reqSlot);      // sub_18A4670 (AddRef'd into the slot)
        reqMgr = reqSlot;
    }
    if (reqMgr != 0)
        ((void (WINAPI *)(void *))F3_VT(reqMgr)[1])(reqMgr);   // AddRef (vt[1])
    if (reqSlot != 0)
        ((void (WINAPI *)(void *))F3_VT(reqSlot)[2])(reqSlot); // drop the slot ref

    // The +0x28 CWin32Device member: the same override / singleton-slot
    // pattern (GetWin32DeviceSlot AddRefs into the slot itself).
    void *devSlot = 0;
    if (device == 0)
    {
        GetWin32DeviceSlot(&devSlot);         // sub_18C4270 (AddRef'd into the slot)
        device = devSlot;
    }
    if (device != 0)
        ((void (WINAPI *)(void *))F3_VT(device)[1])(device);   // AddRef (vt[1])
    if (devSlot != 0)
        ((void (WINAPI *)(void *))F3_VT(devSlot)[2])(devSlot); // drop the slot ref

    void *w = LHAlloc(48);
    void *r = 0;
    int rootLive = 0;
    // The original's 28-byte root-path block (the F3WString layout minus
    // e1/e2; pre-seeded empty -- the build resets cap 7 / len 0 / the SSO
    // low word itself): resolve the source path into it (the CWD join when
    // the path is relative), then hand the built block to the ctor as its
    // source path.
    F3WString root;
    root.d0 = 0;
    root.u.ptr = 0;
    root.len = 0;
    root.cap = 7;
    if (w != 0)
    {
        Win32FileSystemBuildRootPath(srcPath, (F3WString28 *)&root);
        rootLive = 1;
        r = Win32FileSystemCtor(w, (F3WString28 *)&root, reqMgr, device);
    }
    *out = r;
    if (r != 0)
        Win32FileSystemAddRef(r);             // the caller's own reference
    if (rootLive != 0)
    {
        // the original's guard-bit-4 unwind step (runs after the result
        // AddRef): free the root block's heap buffer, then reset the block.
        if (root.cap >= 8)
            LHFree((void *)root.u.ptr);
        root.cap = 7;
        root.len = 0;
        root.u.buf[0] = 0;
    }
    if (device != 0)
        ((void (WINAPI *)(void *))F3_VT(device)[2])(device);
    if (reqMgr != 0)
        ((void (WINAPI *)(void *))F3_VT(reqMgr)[2])(reqMgr);
    return out;
}


// ============================================================
//  The dir.manifest directory listing (sub_180A240) and its record-vector
//  machinery -- the 36-byte F3WString record family of the 32-byte
//  LHVFS::CFileManifest (the MSVC vector<T> insert / grow / assign helpers
//  over the manifest owner block's +0x14 / +0x18 / +0x1C record-range triple).
// ============================================================

//  VectorTooLongThrow  (sub_5B03E0, 0x5B03E0 - 0x5B0469) -- the vector
//  overflow throw: builds the std::length_error("vector<T> too long") record
//  (the F3AString message + the stdext machinery + std::_Throw).  Emulated
//  with a plain C++ throw (the project convention -- the high-VA length_error
//  vftable / the stdext string machinery are not present in this build).
static void VectorTooLongThrow(void)
{
    throw 1;   // the original throws std::length_error("vector<T> too long")
}

//  VectorAllocRecords  (sub_5B14B0, 0x5B14B0 - 0x5B151E) -- allocate
//  36 * count bytes through the game heap for the record vector; the original
//  throws stdext::bad_alloc when the size overflows (0xFFFFFFFF / count < 36).
//  Emulated with a plain C++ throw (the project convention).  cdecl.
static void *VectorAllocRecords(unsigned int count)
{
    unsigned int v1 = count;
    if (count != 0)
    {
        if (0xFFFFFFFFu / count < 36u)
            throw 1;   // the original throws stdext::bad_alloc
    }
    else
    {
        v1 = 0;
    }
    return LHAlloc(36 * v1);
}

//  WideRecordReset  (sub_435780, 0x435780 - 0x4357B1) -- the record's string
//  reset: free the heap buffer when cap >= 8 (through the high-VA heap table
//  dword_2075B24 + 16 -- modelled as LHFree), then cap = 7 / len = 0 / the
//  +4 SSO word = 0.  Returns 0 in the original (unused).  thiscall.
static void WideRecordReset(F3WString *r)
{
    if (r->cap >= 8)
        LHFree((void *)r->u.ptr);
    r->cap = 7;
    r->len = 0;
    r->u.buf[0] = 0;
}

//  FileManifestRecordInit  (sub_1808070, 0x1808070 - 0x18080A9) -- write one
//  36-byte record: reset the SSO layout (cap 7 / len 0 / the +4 word 0),
//  assign the source wide string (SpeechBankWideAssign, offset 0 / count
//  0xFFFFFFFF), copy the source's e1 (+0x1C, the wide-hash cache) and store
//  the caller's e2 (+0x20 -- the record index in the dir.manifest loader).
//  Returns the record.  thiscall + retn 8 in the original.
static void *FileManifestRecordInit(F3WString *rec, F3WString *src, DWORD e2)
{
    rec->cap = 7;
    rec->len = 0;
    rec->u.buf[0] = 0;
    SpeechBankWideAssign(rec, src, 0, 0xFFFFFFFFu);
    rec->e1 = src->e1;
    rec->e2 = e2;
    return rec;
}

//  VectorFillRecords  (sub_5B1800, 0x5B1800 - 0x5B184E) -- construct `count`
//  records at `dest`, each a full copy of `src` (FileManifestRecordInit with
//  the source's own e2); the per-record null guard is kept (a null dest skips
//  every write).  The original's extra a4 / a5 / a6 arguments (the allocator
//  pair -- owner+8 / 0 / 0 at the push site) are unused by the body.  cdecl.
static void VectorFillRecords(void *dest, unsigned int count, F3WString *src)
{
    char *p = (char *)dest;
    for (unsigned int i = 0; i < count; i++, p += 36)
    {
        if (p != 0)
            FileManifestRecordInit((F3WString *)p, src, src->e2);
    }
}

//  VectorCopyRecordRange  (sub_5B1F60, 0x5B1F60 - 0x5B1FB9) -- copy the
//  [srcFirst, srcLast) record range into `dest` (each record a full copy --
//  FileManifestRecordInit with the source's own e2; the per-record null
//  guard kept) and return the dest end.  sub_5B15E0 (0x5B15E0) is the
//  stdcall + retn 0Ch convention wrapper around it (its extra ecx / zero
//  arguments are unused by the body) -- folded into the direct calls.
//  cdecl.
static void *VectorCopyRecordRange(void *dest, void *srcFirst, void *srcLast)
{
    char *s = (char *)srcFirst;
    char *d = (char *)dest;
    while (s != (char *)srcLast)
    {
        if (d != 0)
            FileManifestRecordInit((F3WString *)d, (F3WString *)s, ((F3WString *)s)->e2);
        s += 36;
        d += 36;
    }
    return d;
}

//  VectorFillRecordsN  (sub_5B03A0, 0x5B03A0 - 0x5B03D9) -- VectorFillRecords
//  plus the dest-end return (dest + 36 * count).  stdcall + retn 0Ch.
static void *VectorFillRecordsN(void *dest, unsigned int count, F3WString *src)
{
    VectorFillRecords(dest, count, src);
    return (char *)dest + 36 * count;
}

//  VectorAssignRecordRange  (sub_5B1920, 0x5B1920 - 0x5B1956) -- assign-copy
//  `src` into the already-initialized records of [dest, end) (no re-init:
//  SpeechBankWideAssign + the e1 / e2 copy); returns the last source e1 read
//  (unused).  cdecl.
static void *VectorAssignRecordRange(void *dest, void *end, F3WString *src)
{
    char *d = (char *)dest;
    DWORD result = 0;
    while (d != (char *)end)
    {
        SpeechBankWideAssign((F3WString *)d, src, 0, 0xFFFFFFFFu);
        ((F3WString *)d)->e1 = src->e1;
        ((F3WString *)d)->e2 = src->e2;
        result = src->e1;
        d += 36;
    }
    return (void *)result;
}

//  VectorAssignRecordRangeBack  (sub_5B1EF0, 0x5B1EF0 - 0x5B1F32) -- the
//  backward assign-copy: walk [srcFirst, srcLast) and the dest region ending
//  at `destEnd` backward in lockstep, assign-copying each record (no re-init);
//  returns the final dest pointer.  The empty-range guard returns destEnd.
//  cdecl.
static void *VectorAssignRecordRangeBack(void *srcFirst, void *srcLast, void *destEnd)
{
    char *s = (char *)srcLast;
    char *d = (char *)destEnd;
    if (srcFirst == srcLast)
        return destEnd;
    for (;;)
    {
        s -= 36;
        d -= 36;
        SpeechBankWideAssign((F3WString *)d, (F3WString *)s, 0, 0xFFFFFFFFu);
        ((F3WString *)d)->e1 = ((F3WString *)s)->e1;
        ((F3WString *)d)->e2 = ((F3WString *)s)->e2;
        if (s == (char *)srcFirst)
            break;
    }
    return d;
}

//  VectorAssignBackAdvance  (sub_5B1C90, 0x5B1C90 - 0x5B1CED) --
//  VectorAssignRecordRangeBack plus the adjusted-end return
//  (destEnd - 36 * ((srcLast - srcFirst) / 36)).  sub_5B1620 (0x5B1620) is
//  its plain-retn convention wrapper -- folded into the direct call.  cdecl.
static void *VectorAssignBackAdvance(void *srcFirst, void *srcLast, void *destEnd)
{
    VectorAssignRecordRangeBack(srcFirst, srcLast, destEnd);
    return (char *)destEnd - 36 * (((DWORD)srcLast - (DWORD)srcFirst) / 36);
}

//  VectorIterAdvance  (sub_5B11F0, 0x5B11F0 - 0x5B123E) -- the bounds-checked
//  vector iterator advance: `pair` is the 2-word {wrapper, position} stack
//  pair; the position + 36 * count is checked against the owner block's
//  [+0xC, +0x10] record range (the owner = the wrapper's first word -- the
//  self-ref back-pointer) and the position advanced.  The original's
//  __invalid_parameter_noinfo paths (noreturn there) reproduce as F3InvalidParam
//  with a graceful return.  thiscall.
static void VectorIterAdvance(void **pair, unsigned int count)
{
    DWORD *wrapper = (DWORD *)pair[0];
    DWORD *owner = 0;
    if (wrapper != 0)
        owner = (DWORD *)*wrapper;
    else
    {
        F3InvalidParam();
        return;
    }
    DWORD np = (DWORD)pair[1] + 36 * count;
    if (np > owner[4] || np < owner[3])
    {
        F3InvalidParam();
        return;
    }
    pair[1] = (void *)(DWORD)np;
}

//  FileManifestReserveInsert  (sub_5B0AC0, 0x5B0AC0 - 0x5B0D49) -- the record
//  vector's reserve-insert: insert `count` copies of `record` at `pos`.
//  When the capacity suffices, the temp record copy (the
//  VfsEntryWriteWideString-shape record write, sub_56E080's body) is made and
//  the range shifted / assigned in place (the two sub-branches of the
//  original, both kept -- the push_back path always takes the second); when
//  it does not, the 1.5x grow runs (VectorAllocRecords + the fill / copy
//  ranges + the old-buffer release through ReleaseRecordRange and the heap
//  table free + the triple rebind).  The 119304647 overflow guards and the
//  std::length_error throw are kept.  thiscall + retn in the original (the
//  result unused).  [NOT byte-identical] placement-dependent (the relative
//  E8 calls + the high-VA heap table behind the old-buffer free).
static void *FileManifestReserveInsert(void *owner, void *wrapper,
                                       void *pos, unsigned int count,
                                       F3WString *record)
{
    DWORD *o = (DWORD *)owner;
    DWORD begin = o[3];                        // +0xC
    DWORD capacity = (begin != 0) ? ((int)o[5] - (int)begin) / 36 : 0;   // +0x14
    if (count == 0)
        return record;                         // the original's initial result
    DWORD curCount = ((int)o[4] - (int)begin) / 36;
    if (119304647u - curCount < count)
        VectorTooLongThrow();
    DWORD newCount = curCount + count;
    if (capacity >= newCount)
    {
        F3WString tmp;
        // the temp record copy (VfsEntryWriteWideString, sub_56E080: the
        // reset + the assign + the e1 / e2 copy == FileManifestRecordInit)
        FileManifestRecordInit(&tmp, record, record->e2);
        // sub_5B15E0 (0x5B15E0, the stdcall + retn 0Ch convention thunk) is
        // folded into the direct calls below: it permutes its arguments --
        // VectorCopyRecordRange(a3, a1, a2) -- at every call site.
        if (((int)o[4] - (int)pos) / 36 >= (int)count)
        {
            DWORD v17 = o[4];                  // the original's cached end
            // shift the tail [end-36c, end) right to [end, end+36c); the
            // thunk's return (the new end) lands in +0x10.
            o[4] = (DWORD)VectorCopyRecordRange(
                (void *)v17, (void *)(v17 - 36 * count), (void *)v17);
            VectorAssignBackAdvance(pos, (void *)(v17 - 36 * count), (void *)v17);
            VectorAssignRecordRange(pos, (char *)pos + 36 * count, &tmp);
        }
        else
        {
            // shift [pos, end) right by 36c (an empty range on the push_back
            // path, where pos == end).
            VectorCopyRecordRange((char *)pos + 36 * count, pos, (void *)o[4]);
            VectorFillRecordsN((void *)o[4],
                               count - (unsigned int)(((int)o[4] - (int)pos) / 36),
                               &tmp);
            o[4] = o[4] + 36 * count;
            VectorAssignRecordRange(pos, (char *)o[4] - 36 * count, &tmp);
        }
        WideRecordReset(&tmp);
        return 0;
    }
    // the grow: newCap = max(capacity + capacity / 2, newCount) behind the
    // original's overflow guard, then the fresh buffer + the fill / copy
    // ranges + the old-buffer release + the triple rebind.
    {
        DWORD half = capacity >> 1;
        DWORD newCap = (119304647u - half >= capacity) ? (half + capacity) : 0;
        if (newCap < newCount)
            newCap = newCount;
        char *nb = (char *)VectorAllocRecords(newCap);
        int idx = ((int)pos - (int)begin) / 36;
        VectorFillRecordsN((void *)(nb + 36 * idx), count, record);
        // [begin, pos) -> the new buffer, then [pos, end) -> the new buffer
        // after the inserted records (again through the sub_5B15E0
        // VectorCopyRecordRange(a3, a1, a2) permutation).
        VectorCopyRecordRange((void *)nb, (void *)begin, pos);
        VectorCopyRecordRange((void *)(nb + 36 * (count + idx)), pos, (void *)o[4]);
        if (begin != 0)
        {
            ReleaseRecordRange((void *)begin, (void *)o[4]);   // sub_5B0330
            LHFree((void *)begin);          // the heap table's free slot
        }
        // the original re-reads the triple for the new end; the copies leave
        // it untouched, so newCount is the same value.
        o[3] = (DWORD)nb;
        o[5] = (DWORD)(nb + 36 * newCap);
        o[4] = (DWORD)(nb + 36 * newCount);
        return (void *)(nb + 36 * newCap);
    }
}

//  FileManifestInsertAtEnd  (sub_5B0210, 0x5B0210 - 0x5B02CF) -- the
//  grow-path insert: the wrapper consistency check (the passed wrapper must
//  be the owner block's +0 word -- FileManifestPushRecord always passes
//  owner[0], so the check never fires), the begin bounds check, the
//  reserve-insert of one record at the position, the begin bounds re-check,
//  and the bounds-checked iterator advance (VectorIterAdvance) that writes
//  the {wrapper, advanced-position} pair into the out slot (the vector::insert
//  iterator; the caller ignores it).  thiscall + retn 10h in the original.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  F3InvalidParam stand-ins).
static void *FileManifestInsertAtEnd(void *owner, void **out, void *wrapper,
                                     void *pos, F3WString *record)
{
    DWORD *o = (DWORD *)owner;
    int idx = 0;
    DWORD begin = o[3];
    if (((int)o[4] - (int)begin) / 36 != 0)
    {
        if (begin > o[4])
            F3InvalidParam();
        // the original fires invalid_parameter when the wrapper is null too
        // (the push path always passes owner[0], so it never happens there)
        if (wrapper == 0 || wrapper != (void *)o[0])
            F3InvalidParam();
        idx = ((int)pos - (int)begin) / 36;
    }
    FileManifestReserveInsert(owner, wrapper, pos, 1u, record);
    begin = o[3];
    if (begin > o[4])
        F3InvalidParam();
    void *pair[2];
    pair[0] = (void *)o[0];
    pair[1] = (void *)begin;
    VectorIterAdvance(pair, (unsigned int)idx);
    out[0] = pair[0];
    out[1] = pair[1];
    return out;
}

//  FileManifestPushRecord  (sub_5AF900, 0x5AF900 - 0x5AF9A2) -- the record
//  vector's push_back over the manifest owner block (manifest + 8): when the
//  record count is below the capacity, the record is constructed in place at
//  the end (VectorFillRecords -- the original's sub_5B1800 with its unused
//  allocator arguments folded) and the end advanced; otherwise the grow path
//  (FileManifestInsertAtEnd) runs.  The original returns the {wrapper,
//  advanced-position} pair the grow path writes into a stack local (the
//  vector::insert iterator); both callers ignore it, so 0 is returned.  thiscall
//  + retn 4 in the original.  [NOT byte-identical] placement-dependent.
void *FileManifestPushRecord(void *owner, F3WString *record)
{
    DWORD *o = (DWORD *)owner;
    DWORD begin = o[3];
    DWORD capacity = (begin != 0) ? ((int)o[5] - (int)begin) / 36 : 0;
    DWORD end = o[4];
    DWORD count = ((int)end - (int)begin) / 36;
    if (count < capacity)
    {
        VectorFillRecords((void *)end, 1u, record);
        o[4] = end + 36;
        return 0;
    }
    void *outPair[2];
    FileManifestInsertAtEnd(owner, outPair, (void *)o[0], (void *)end, record);
    return 0;
}

//  NewFileManifest  (sub_5AF360, 0x5AF360 - 0x5AF390) -- LHAlloc(32) +
//  FileManifestCtor + the AddRef (vt[1]) of the fresh object; returns the out
//  slot.  [NOT byte-identical] placement-dependent (the relative E8 calls).
static void *NewFileManifest(void **out)
{
    void *m = LHAlloc(32);
    if (m != 0)
        m = FileManifestCtor(m);               // sub_5AF390
    *out = m;
    if (m != 0)
        ((void (WINAPI *)(void *))F3_VT(m)[1])(m);
    return out;
}

//  FileManifestNewPushCollection  (sub_1_180D770, 0x180D780 - 0x180D7A6) --
//  the VFS-collection manifest anchor used by the standard-asset registration
//  (RegisterAssetLanguages, sub_718250): NewFileManifest over the caller's
//  block (the fresh 32-byte CFileManifest is stored at the block's +0 and
//  AddRef'd, replacing whatever the +0 word held), then the collection's +8
//  record block is pushed into the manifest's record vector (FileManifestPushRecord
//  over manifest + 8).  The remaining two stack arguments are never read.
//  The original is a thiscall (the collection in ECX) + `retn 0Ch`; declared
//  object-first per the project convention.  Made non-static for
//  engine/gamemain.cpp; declared in gamemain_internal.h.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  NewFileManifest / FileManifestPushRecord + the push / pop frame).
extern void *FileManifestNewPushCollection(void *collection, void **outBlock)
{
    void *m;

    NewFileManifest(outBlock);                       // sub_5AF360
    m = *outBlock;
    FileManifestPushRecord((char *)m + 8,            // the manifest's record vector
                           (F3WString *)((char *)collection + 8));   // sub_5AF900
    return outBlock;
}

// ============================================================
//  The GetFileList chain (sub_18AB010, the CWin32FileSystem vt[6]
//  method): the 28-byte entry-vector family (the enumeration buffer),
//  the record-vector reserve, the wide-string join / append helpers and
//  the recursive directory enumeration.  The 28-byte entry family mirrors
//  the 36-byte record-vector family above function for function; the
//  substantive difference is the swap-based move (EntrySwap /
//  EntryMoveRange / EntryShiftRange) instead of the plain record copy.
//  [NOT byte-identical] throughout (placement-dependent relative E8
//  calls + the high-VA heap table dword_2075B24 + 16 behind the frees).
// ============================================================

//  StringTooLongThrow  (sub_15196EA, 0x15196EA - 0x1519721) -- the string
//  overflow throw: std::length_error("string too long").  Emulated with a
//  plain C++ throw (the project convention).  noreturn in the original.
static void StringTooLongThrow(void)
{
    throw 1;   // the original throws std::length_error("string too long")
}

//  StringOutOfRangeThrow  (sub_1519722, 0x1519722 - 0x1519759) -- the
//  string position guard throw: std::out_of_range("invalid string
//  position").  noreturn in the original.
static void StringOutOfRangeThrow(void)
{
    throw std::out_of_range("invalid string position");
}

//  WideCompareRange  (sub_436100, 0x436100 - 0x436136) -- compare the
//  first `count` wide chars of the two buffers; returns 0 when equal (or
//  count == 0), otherwise -1 / +1 from the first differing pair compared
//  as an unsigned 16-bit value.  cdecl.
static int WideCompareRange(const wchar_t *a, const wchar_t *b, int count)
{
    if (count == 0)
        return 0;
    for (;;)
    {
        if (*a != *b)
            return ((unsigned short)*a < (unsigned short)*b) ? -1 : 1;
        a++;
        b++;
        if (--count == 0)
            return 0;
    }
}

//  WideSliceCompare  (sub_5B0160, 0x5B0160 - 0x5B01CE) -- compare the
//  [offset, offset + count) slice of `s` against `str` (at most maxLen
//  chars): the compared length is clamped to min(count, s->len - offset,
//  maxLen) and the slices compared with WideCompareRange; when they are
//  equal up to the clamp the shorter side wins (-1), a tie is 0 and a
//  longer slice is +1.  The offset guard is the original's sub_1519722
//  (StringOutOfRangeThrow).  thiscall + retn 10h in the original.
static int WideSliceCompare(F3WString *s, unsigned int offset,
                            unsigned int count, const wchar_t *str,
                            unsigned int maxLen)
{
    if (s->len < offset)
        StringOutOfRangeThrow();
    unsigned int v5 = count;
    if (s->len - offset < count)
        v5 = s->len - offset;
    unsigned int v6 = v5;
    if (v5 >= maxLen)
        v6 = maxLen;
    int result = WideCompareRange(F3WStringData(s) + offset, str, (int)v6);
    if (result == 0)
    {
        if (v5 >= maxLen)
            return v5 != maxLen;
        return -1;
    }
    return result;
}

//  WideStringAppendRaw  (sub_436A00, 0x436A00 - 0x436B19) -- append
//  Source[0..count) in place: when Source points inside the destination's
//  own character range it delegates to WideStringAppendSlice with the
//  adjusted offset, otherwise it runs the two overflow guards (the
//  sub_15196EA stand-ins), grows with SpeechBankWideResize, memcpy_s the
//  source past the current end, NUL-terminates and advances the length.
//  Returns dst.  The original is fastcall (the destination in ECX); its
//  second register argument is unused by the body.  [NOT byte-identical]
//  placement-dependent.
static F3WString *WideStringAppendRaw(F3WString *dst, const wchar_t *src,
                                      unsigned int count)
{
    if (src != 0)
    {
        const wchar_t *data = F3WStringData(dst);
        if (src >= data && data + dst->len > src)
            return WideStringAppendSlice(dst, dst,
                                         (unsigned int)(src - data), count);
    }
    if (0xFFFFFFFFu - dst->len <= count || dst->len + count < dst->len)
        StringTooLongThrow();
    if (count == 0)
        return dst;
    unsigned int newLen = dst->len + count;
    if (newLen > 0x7FFFFFFEu)
        StringTooLongThrow();
    if (dst->cap < newLen)
        SpeechBankWideResize(dst, newLen);
    if (newLen != 0)
    {
        wchar_t *data = F3WStringData(dst);
        memcpy_s(data + dst->len, 2u * (dst->cap - dst->len), src,
                 2u * count);
        dst->len = newLen;
        data = F3WStringData(dst);
        data[newLen] = 0;
        return dst;
    }
    dst->len = 0;
    if (dst->cap < 8)
        dst->u.buf[0] = 0;
    else
        *(wchar_t *)dst->u.ptr = 0;
    return dst;
}

//  WideStringJoin  (sub_5B1330, 0x5B1330 - 0x5B13C3) -- build `dst` as
//  `src` + the wide literal: copy src into a local temp, append the
//  literal in place (WideStringAppendRaw), reset dst unconditionally
//  (cap 7 / len 0 / the +4 word 0 -- no free of the old buffer, which is
//  what makes a freed-but-not-reset dst slot safe), assign the temp in,
//  and free the temp's heap buffer.  Returns dst.  cdecl.
static F3WString *WideStringJoin(F3WString *dst, const F3WString *src,
                                 const wchar_t *literal)
{
    F3WString tmp;
    tmp.cap = 7;
    tmp.len = 0;
    tmp.u.buf[0] = 0;
    SpeechBankWideAssign(&tmp, (F3WString *)src, 0, 0xFFFFFFFFu);
    WideStringAppendRaw(&tmp, literal, (unsigned int)wcslen(literal));
    dst->cap = 7;
    dst->len = 0;
    dst->u.buf[0] = 0;
    SpeechBankWideAssign(dst, &tmp, 0, 0xFFFFFFFFu);
    if (tmp.cap >= 8)
        LHFree((void *)tmp.u.ptr);
    return dst;
}

//  EntryAlloc  (sub_5B1560, 0x5B1560 - 0x5B15D2) -- allocate 28 * count
//  bytes through the game heap for the entry vector; the original throws
//  stdext::bad_alloc when the size overflows (0xFFFFFFFF / count < 28).
//  Emulated with a plain C++ throw (the project convention).  The 28-byte
//  twin of VectorAllocRecords.  cdecl.
static void *EntryAlloc(unsigned int count)
{
    unsigned int v1 = count;
    if (count != 0)
    {
        if (0xFFFFFFFFu / count < 28u)
            throw 1;   // the original throws stdext::bad_alloc
    }
    else
    {
        v1 = 0;
    }
    return LHAlloc(28 * v1);
}

//  EntryTooLongThrow  (sub_5B0810, 0x5B0810 - 0x5B0899) -- the entry
//  vector overflow throw: std::length_error("vector<T> too long").  The
//  28-byte twin of VectorTooLongThrow.  noreturn in the original.
static void EntryTooLongThrow(void)
{
    throw 1;   // the original throws std::length_error("vector<T> too long")
}

//  EntryReleaseRange  (sub_5B1860, 0x5B1860 - 0x5B189C) -- release the
//  [first, last) entry range: free each entry's heap buffer (cap >= 8,
//  through the high-VA heap table), then reset it to the empty SSO layout
//  (cap 7 / len 0 / the +4 word 0).  The 28-byte twin of
//  ReleaseRecordRange (7-dword steps instead of 9).  usercall.
static void EntryReleaseRange(void *first, void *last)
{
    DWORD *i = (DWORD *)first;
    DWORD *end = (DWORD *)last;
    for (; i != end; i += 7)
    {
        if (i[6] >= 8u)
            LHFree((void *)i[1]);
        i[6] = 7;
        i[5] = 0;
        *(WORD *)(i + 1) = 0;
    }
}

//  EntrySwap  (sub_5B1FD0, 0x5B1FD0 - 0x5B2033) -- swap two 28-byte
//  entries' 16-byte SSO/heap union (+4), length (+0x14) and capacity
//  (+0x18) with movq pairs; the +0 word is left untouched (it is never
//  initialised for 28-byte entries).  A no-op when the pointers are
//  equal.  thiscall + retn in the original.
static void EntrySwap(F3WString28 *a, F3WString28 *b)
{
    if (a == b)
        return;
    wchar_t tmp[8];
    int i;
    for (i = 0; i < 8; i++)
        tmp[i] = a->sso[i];
    for (i = 0; i < 8; i++)
        a->sso[i] = b->sso[i];
    for (i = 0; i < 8; i++)
        b->sso[i] = tmp[i];
    DWORD la = a->pad0;
    a->pad0 = b->pad0;
    b->pad0 = la;
    DWORD ca = a->cap;
    a->cap = b->cap;
    b->cap = ca;
}

//  EntryShiftRange  (sub_5B1A30, 0x5B1A30 - 0x5B1A7F) -- right-shift the
//  [a2, a1) entry range by (a3 - a1) bytes via a backward swap walk
//  (EntrySwap), leaving slot a2 free for the entry assigned afterwards;
//  the final swap is at v3 == a2 (inclusive) and the walk is skipped when
//  a2 == a1.  Returns a3 - 28 * ((a1 - a2) / 28).  usercall in the
//  original; its sub_5B16C0 convention wrapper is folded into the call.
//  [NOT byte-identical] placement-dependent.
static void *EntryShiftRange(void *a1, void *a2, void *a3)
{
    void *ret = (char *)a3 - 28 * (((int)a1 - (int)a2) / 28);
    if (a2 != a1)
    {
        int shift = (int)a3 - (int)a1;
        char *v3 = (char *)a1;
        do
        {
            v3 -= 28;
            EntrySwap((F3WString28 *)v3, (F3WString28 *)(v3 + shift));
        } while (v3 != (char *)a2);
    }
    return ret;
}

//  EntryMoveRange  (sub_5B1BE0, 0x5B1BE0 - 0x5B1C7B) -- move-copy the
//  [src, limit) entry range into `dst`: reset each destination entry,
//  assign an empty stack temp into it (redundant after the reset), then
//  EntrySwap src and dst so the destination takes the content and the
//  source becomes empty -- which prevents a double free when the old
//  range is later released.  Returns the final dst cursor.  sub_5B1660
//  (0x5B1660) is its argument-permuting fastcall wrapper -- folded into
//  the direct calls.  fastcall.
static void *EntryMoveRange(void *src, void *dst, void *limit)
{
    F3WString28 temp;
    temp.cap = 7;
    temp.pad0 = 0;
    temp.sso[0] = 0;
    if (src != limit)
    {
        do
        {
            if (dst != 0)
            {
                F3WString28 *d = (F3WString28 *)dst;
                d->cap = 7;
                d->pad0 = 0;
                d->sso[0] = 0;
                SpeechBankWideAssign((F3WString *)d, (F3WString *)&temp,
                                     0, 0xFFFFFFFFu);
            }
            EntrySwap((F3WString28 *)src, (F3WString28 *)dst);
            src = (char *)src + 28;
            dst = (char *)dst + 28;
        } while (src != limit);
        if (temp.cap >= 8)
            LHFree((void *)temp.ptr);   // dead: temp.cap stays 7
    }
    return dst;
}

//  EntryAssignCopy  (sub_56E520, 0x56E520 - 0x56E54C) -- reset the entry
//  to the empty SSO layout (cap 7 / len 0 / the +4 word 0) then assign a
//  full copy of the source wide string (SpeechBankWideAssign, offset 0 /
//  count 0xFFFFFFFF).  Returns this.  The FileManifestRecordInit twin
//  minus the e1 / e2 copy.  thiscall.
static F3WString *EntryAssignCopy(F3WString *dst, const F3WString *src)
{
    dst->cap = 7;
    dst->len = 0;
    dst->u.buf[0] = 0;
    SpeechBankWideAssign(dst, src, 0, 0xFFFFFFFFu);
    return dst;
}

//  EntryFill  (sub_5B18A0, 0x5B18A0 - 0x5B18DF) -- construct `count`
//  entries at `dest`, each a full copy of `record` (reset the empty SSO
//  layout, then SpeechBankWideAssign); the per-entry null guard is kept.
//  sub_5B07E0 (0x5B07E0) is its thunk (which additionally returns
//  dest + 28 * count -- unused at both call sites) -- folded into the
//  direct calls.  usercall.
static void EntryFill(void *dest, unsigned int count, const F3WString *record)
{
    char *p = (char *)dest;
    for (unsigned int i = 0; i < count; i++, p += 28)
    {
        if (p != 0)
        {
            F3WString28 *e = (F3WString28 *)p;
            e->cap = 7;
            e->pad0 = 0;
            e->sso[0] = 0;
            SpeechBankWideAssign((F3WString *)e, (F3WString *)record,
                                 0, 0xFFFFFFFFu);
        }
    }
}

//  EntryAssignRange  (sub_5B1690, 0x5B1690 - 0x5B16B6) -- assign `record`
//  into each entry of the [first, last) range (SpeechBankWideAssign -- no
//  reset; the 28-byte entries carry no e1 / e2).  usercall.
static void EntryAssignRange(void *first, void *last, const F3WString *record)
{
    for (char *p = (char *)first; p != (char *)last; p += 28)
        SpeechBankWideAssign((F3WString *)p, (F3WString *)record,
                             0, 0xFFFFFFFFu);
}

//  EntryVectorReserveInsert  (sub_5B0DA0, 0x5B0DA0 - 0x5B104B) -- the
//  entry vector's reserve-insert: insert one copy of `entry` at `pos`.
//  When the capacity suffices, the temp entry copy (EntryAssignCopy) is
//  made and the range is shifted / assigned in place (the two sub-branches
//  are both kept -- the push_back path always takes the second); when it
//  does not, the 1.5x grow runs (EntryAlloc + the fill / move ranges + the
//  old-buffer release + the begin / end / cap triple rebind).  The
//  153391689 overflow guards and the EntryTooLongThrow are kept.  The
//  `wrapper` argument is unused by the original's body.  The 28-byte twin
//  of FileManifestReserveInsert -- the substantive difference being the
//  swap-based move (EntryMoveRange / EntryShiftRange) instead of the plain
//  record copy.  stdcall-like in the original (the result unused).
//  [NOT byte-identical] placement-dependent.
static void *EntryVectorReserveInsert(void *owner, void *wrapper,
                                      void *pos, F3WString *entry)
{
    DWORD *o = (DWORD *)owner;
    DWORD begin = o[3];
    DWORD capacity = (begin != 0) ? ((int)o[5] - (int)begin) / 28 : 0;
    DWORD end = o[4];
    int curCount = ((int)end - (int)begin) / 28;
    if (curCount == 153391689)
        EntryTooLongThrow();
    int newCount = curCount + 1;
    if ((unsigned int)capacity >= (unsigned int)newCount)
    {
        F3WString28 temp;
        EntryAssignCopy((F3WString *)&temp, (F3WString *)entry);
        if (((int)end - (int)pos) / 28 != 0)
        {
            // pos < end: move the last entry [end-28, end) to [end, end+28)
            // and store the new end back (the sub_5B1660 thunk folded),
            // shift [pos, end-28) right by 28 to free slot pos (the
            // sub_5B16C0 thunk folded into the direct call), then write the
            // temp entry at pos.
            DWORD v17 = end;
            o[4] = (DWORD)EntryMoveRange((void *)(v17 - 28), (void *)v17,
                                         (void *)v17);
            EntryShiftRange((void *)(v17 - 28), pos, (void *)v17);
            EntryAssignRange(pos, (char *)pos + 28, (F3WString *)&temp);
        }
        else
        {
            // pos == end (the push_back path): the shift is a no-op.
            EntryMoveRange(pos, (char *)pos + 28, (void *)o[4]);
            // fill the slot at end with the temp entry (the sub_5B07E0
            // thunk folded -- the original's count = 1 - tailCount = 1).
            EntryFill((void *)o[4], 1u, (F3WString *)&temp);
            o[4] = o[4] + 28;
            // defensive no-op: first == last == end (empty range).
            EntryAssignRange(pos, (char *)o[4] - 28, (F3WString *)&temp);
        }
        WideRecordReset((F3WString *)&temp);   // sub_435A10
        return 0;
    }
    // the grow: newCap = max(capacity + capacity / 2, newCount) behind the
    // original's overflow guard, then the fresh buffer + the fill / move
    // ranges + the old-buffer release + the triple rebind.
    DWORD half = capacity >> 1;
    DWORD newCap = (153391689u - half >= capacity) ? (half + capacity) : 0;
    if (newCap < (DWORD)newCount)
        newCap = (DWORD)newCount;
    char *nb = (char *)EntryAlloc(newCap);
    int idx = ((int)pos - (int)begin) / 28;
    // fill the insert slot FIRST.
    EntryFill((void *)(nb + 28 * idx), 1u, entry);
    // [begin, pos) -> the new buffer, then [pos, end) -> the new buffer
    // after the inserted entry.
    EntryMoveRange((void *)begin, (void *)nb, pos);
    EntryMoveRange(pos, (void *)(nb + 28 * (idx + 1)), (void *)o[4]);
    int newCount2 = ((int)o[4] - (int)begin) / 28 + 1;
    if (begin != 0)
    {
        EntryReleaseRange((void *)begin, (void *)o[4]);
        LHFree((void *)begin);              // the heap table's free slot
    }
    void *result = (void *)(nb + 28 * newCap);
    o[3] = (DWORD)nb;
    o[5] = (DWORD)result;
    o[4] = (DWORD)(nb + 28 * newCount2);
    return result;
}

//  EntryIterAdvance  (sub_5B1240, 0x5B1240 - 0x5B1292) -- the bounds-checked
//  entry iterator advance: `pair` is the 2-word {wrapper, position} stack
//  pair; the position + 28 * count is checked against the owner block's
//  [+0xC, +0x10] entry range (the owner = the wrapper's first word -- the
//  self-ref back-pointer) and the position advanced.  The 28-byte twin of
//  VectorIterAdvance.  userpurge.
static void EntryIterAdvance(void **pair, unsigned int count)
{
    DWORD *wrapper = (DWORD *)pair[0];
    DWORD *owner = 0;
    if (wrapper != 0)
        owner = (DWORD *)*wrapper;
    else
    {
        F3InvalidParam();
        return;
    }
    DWORD np = (DWORD)pair[1] + 28 * count;
    if (np > owner[4] || np < owner[3])
    {
        F3InvalidParam();
        return;
    }
    pair[1] = (void *)(DWORD)np;
}

//  EntryVectorInsertAtEnd  (sub_5B0690, 0x5B0690 - 0x5B0745) -- the
//  grow-path insert: the wrapper consistency check, the begin bounds check,
//  the reserve-insert of one entry at the position, the begin bounds
//  re-check, and the bounds-checked iterator advance (EntryIterAdvance)
//  that writes the {wrapper, advanced-position} pair into the out slot.
//  The 28-byte twin of FileManifestInsertAtEnd.  userpurge + retn 10h in
//  the original (the owner in EAX).  [NOT byte-identical] placement-
//  dependent.
static void *EntryVectorInsertAtEnd(void *owner, void **out,
                                    F3WString *entry, void *wrapper,
                                    void *pos)
{
    DWORD *o = (DWORD *)owner;
    int idx = 0;
    DWORD begin = o[3];
    if (((int)o[4] - (int)begin) / 28 != 0)
    {
        if (begin > o[4])
            F3InvalidParam();
        if (wrapper == 0 || wrapper != (void *)o[0])
            F3InvalidParam();
        idx = ((int)pos - (int)begin) / 28;
    }
    EntryVectorReserveInsert(owner, wrapper, pos, entry);
    begin = o[3];
    if (begin > o[4])
        F3InvalidParam();
    void *pair[2];
    pair[0] = (void *)o[0];
    pair[1] = (void *)begin;
    EntryIterAdvance(pair, (unsigned int)idx);
    out[0] = pair[0];
    out[1] = pair[1];
    return out;
}

//  EntryVectorPush  (sub_5AFF50, 0x5AFF50 - 0x5AFFF C) -- the entry
//  vector's push_back over the owner block: when the entry count is below
//  the capacity, the entry is constructed in place at the end (reset the
//  empty SSO layout, then SpeechBankWideAssign) and the end advanced;
//  otherwise the grow path (EntryVectorInsertAtEnd) runs.  The original
//  returns the {wrapper, advanced-position} pair the grow path writes into
//  a stack local (the vector::insert iterator); both callers ignore it, so
//  the count is returned.  cdecl + retn 8.  [NOT byte-identical]
//  placement-dependent.
static unsigned int EntryVectorPush(void *owner, F3WString *entry)
{
    DWORD *o = (DWORD *)owner;
    DWORD begin = o[3];
    unsigned int capacity = (begin != 0) ? ((int)o[5] - (int)begin) / 28 : 0;
    DWORD end = o[4];
    unsigned int count = ((int)end - (int)begin) / 28;
    if (count >= capacity)
    {
        if (begin > end)
            F3InvalidParam();
        void *outPair[2];
        EntryVectorInsertAtEnd(owner, outPair, entry, (void *)o[0],
                               (void *)end);
        return count;   // the original returns the grow path's out pair
    }
    if (end != 0)   // dead: end == 0 implies begin == 0, so the grow path runs
    {
        F3WString28 *slot = (F3WString28 *)end;
        slot->cap = 7;
        slot->pad0 = 0;
        slot->sso[0] = 0;
        SpeechBankWideAssign((F3WString *)slot, (F3WString *)entry,
                             0, 0xFFFFFFFFu);
    }
    o[4] = end + 28;
    return count;
}

//  EntryVectorReserve  (sub_5AFE10, 0x5AFE10 - 0x5AFEEE) -- reserve 10000
//  entries (280000 bytes) for the entry vector: when the block is already
//  allocated with capacity >= 10000 it returns, otherwise it allocates the
//  fresh buffer (EntryAlloc), move-copies every entry across
//  (EntryMoveRange), releases + frees the old buffer, and rebinds the
//  begin / end / cap triple (the new end preserving the old entry count).
//  thiscall + retn.  [NOT byte-identical] placement-dependent.
static void *EntryVectorReserve(void *owner)
{
    DWORD *o = (DWORD *)owner;
    DWORD begin = o[3];
    if (begin != 0 && (unsigned int)(((int)o[5] - (int)begin) / 28) >= 0x2710u)
        return 0;
    char *nb = (char *)EntryAlloc(10000);
    if (begin > o[4])
        F3InvalidParam();
    if (begin > o[4])
        F3InvalidParam();
    EntryMoveRange((void *)begin, (void *)nb, (void *)o[4]);
    int count = ((int)o[4] - (int)begin) / 28;
    if (begin != 0)
    {
        EntryReleaseRange((void *)begin, (void *)o[4]);
        LHFree((void *)begin);              // the heap table's free slot
    }
    o[5] = (DWORD)nb + 280000;
    o[4] = (DWORD)nb + 28 * count;
    o[3] = (DWORD)nb;
    return nb;
}

//  EntryVectorRelease  (sub_5AFDC0, 0x5AFDC0 - 0x5AFE0D) -- release the
//  entry vector: release + free the old entry buffer (when allocated),
//  zero the begin / end / cap triple, and free the self-ref wrapper block.
//  thiscall + retn.  [NOT byte-identical] placement-dependent.
static void EntryVectorRelease(void *owner)
{
    DWORD *o = (DWORD *)owner;
    if (o[3] != 0)
    {
        EntryReleaseRange((void *)o[3], (void *)o[4]);
        LHFree((void *)o[3]);              // the heap table's free slot
    }
    DWORD *wrapper = (DWORD *)o[0];
    o[3] = 0;
    o[4] = 0;
    o[5] = 0;
    LHFree((void *)wrapper);
}

//  RecordVectorReserve  (sub_5AF760, 0x5AF760 - 0x5AF857) -- the record
//  vector's reserve: when the capacity is below `count`, allocate the
//  fresh buffer (VectorAllocRecords), copy every record across
//  (VectorCopyRecordRange), release + free the old buffer, and rebind the
//  begin / end / cap triple (the new end preserving the old record count).
//  The 119304647 overflow guard (VectorTooLongThrow) is kept.  The
//  original's copy thunk (sub_5B13F0) is folded into the direct call.  The
//  36-byte sibling of EntryVectorReserve.  thiscall + retn.  [NOT
//  byte-identical] placement-dependent.
void *RecordVectorReserve(void *owner, unsigned int count)
{
    DWORD *o = (DWORD *)owner;
    if (count > 0x71C71C7u)
        VectorTooLongThrow();
    int capacity = (o[3] != 0) ? ((int)o[5] - (int)o[3]) / 36 : 0;
    if (capacity < (int)count)
    {
        char *nb = (char *)VectorAllocRecords(count);
        if (o[3] > o[4])
            F3InvalidParam();
        if (o[3] > o[4])
            F3InvalidParam();
        VectorCopyRecordRange((void *)nb, (void *)o[3], (void *)o[4]);
        int curCount = ((int)o[4] - (int)o[3]) / 36;
        if (o[3] != 0)
        {
            ReleaseRecordRange((void *)o[3], (void *)o[4]);
            LHFree((void *)o[3]);          // the heap table's free slot
        }
        o[5] = (DWORD)nb + 36 * (DWORD)count;
        o[4] = (DWORD)nb + 36 * curCount;
        o[3] = (DWORD)nb;
        return nb;
    }
    return 0;
}

//  F3WStringCopyRaw  (sub_5A9E20, 0x5A9E20 - 0x5A9E60) -- reset the wide
//  string to the empty SSO layout (cap 7 / len 0 / the +4 word 0) then
//  assign a full copy of the source (F3WStringAssign over the inline
//  wcslen).  Never frees the prior buffer, so it is only safe on
//  uninitialized stack storage.  Returns this.  thiscall + retn 4.
//  [NOT byte-identical] placement-dependent.
static F3WString *F3WStringCopyRaw(F3WString *dst, const wchar_t *src)
{
    dst->cap = 7;
    dst->len = 0;
    dst->u.buf[0] = 0;
    F3WStringAssign(dst, src, (unsigned int)wcslen(src));
    return dst;
}

//  Win32FileSystemEnumerateDir  (sub_18AACD0, 0x18AACD0 - 0x18AB004) --
//  recursively enumerate the directory tree under `prefix` (the search
//  pattern being prefix + pattern), pushing one 28-byte entry per file into
//  the owner block's entry vector.  The recorded path is the prefix
//  truncated to the root path's length (path->len) plus the file name, so
//  the entries are relative to the root directory.  A directory is skipped
//  unless `includeDirs` is set; when it is, the directory's own path
//  (prefix + name + "\\") becomes the recursion's prefix and includeDirs is
//  forced to 1.  The "." / ".." names are skipped (WideSliceCompare).
//  Returns E_FAIL (0x80004005) when FindFirstFileW fails, else 0.  cdecl.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  high-VA heap table + the FindFirstFileW / FindNextFileW / FindClose IAT
//  slots).
static int Win32FileSystemEnumerateDir(F3WString *path, F3WString *prefix,
                                       F3WString *pattern, DWORD *owner,
                                       int includeDirs)
{
    // search = prefix + pattern (WideStringConcat resets `out`)
    F3WString search;
    WideStringConcat(&search, prefix, pattern);
    WIN32_FIND_DATAW findFileData;
    HANDLE hFind = FindFirstFileW(F3WStringData(&search), &findFileData);
    if (hFind == INVALID_HANDLE_VALUE)
    {
        if (search.cap >= 8)
            LHFree((void *)search.u.ptr);
        return 0x80004005;                 // E_FAIL
    }
    do
    {
        // nameA = cFileName
        F3WString nameA;
        nameA.cap = 7;
        nameA.len = 0;
        nameA.u.buf[0] = 0;
        F3WStringAssign(&nameA, findFileData.cFileName,
                        (unsigned int)wcslen(findFileData.cFileName));
        int process = 1;
        if (WideSliceCompare(&nameA, 0, nameA.len, L".", 1) == 0)
        {
            // nameB = cFileName; skip ".." too
            F3WString nameB;
            nameB.cap = 7;
            nameB.len = 0;
            nameB.u.buf[0] = 0;
            F3WStringAssign(&nameB, findFileData.cFileName,
                            (unsigned int)wcslen(findFileData.cFileName));
            if (WideSliceCompare(&nameB, 0, nameB.len, L"..", 2) == 0)
                process = 0;
            if (nameB.cap >= 8)
                LHFree((void *)nameB.u.ptr);   // free nameB (no reset)
        }
        if (nameA.cap >= 8)
            LHFree((void *)nameA.u.ptr);       // free nameA (no reset)
        if (process)
        {
            if (findFileData.dwFileAttributes & 0x10)   // a directory
            {
                if (includeDirs == 0)
                    continue;
                // dirPath = prefix + cFileName; nameA = dirPath + "\\"
                F3WString dirPath;
                WideStringJoin(&dirPath, prefix, findFileData.cFileName);
                WideStringJoin(&nameA, &dirPath, L"\\");
                if (dirPath.cap >= 8)
                    LHFree((void *)dirPath.u.ptr);
                Win32FileSystemEnumerateDir(path, &nameA, pattern, owner, 1);
            }
            else                                        // a file
            {
                // nameA = prefix[path->len..end] (strip the root)
                nameA.cap = 7;
                nameA.len = 0;
                nameA.u.buf[0] = 0;
                SpeechBankWideAssign(&nameA, prefix, path->len,
                                     0xFFFFFFFFu);
                // entryPath = nameA + cFileName; push it
                F3WString entryPath;
                WideStringJoin(&entryPath, &nameA, findFileData.cFileName);
                EntryVectorPush(owner, &entryPath);
                if (entryPath.cap >= 8)
                    LHFree((void *)entryPath.u.ptr);
            }
            if (nameA.cap >= 8)
                LHFree((void *)nameA.u.ptr);   // free nameA (no reset)
        }
    } while (FindNextFileW(hFind, &findFileData));
    FindClose(hFind);
    if (search.cap >= 8)
        LHFree((void *)search.u.ptr);
    return 0;
}

//  Win32FileSystemGetFileList  (sub_18AB010, 0x18AB010 - 0x18AB347) --
//  the CWin32FileSystem vtable slot 6 (vt+18h): return the file-system's
//  manifest of every file under the root directory.  When the manifest at
//  obj+0x2C already holds records it is returned AddRef'd into the out
//  slot; otherwise the entry vector is built (a 24-byte stack owner block
//  + the LHAlloc(4) self-ref wrapper, pre-reserved for 10000 entries), the
//  directory tree is enumerated (Win32FileSystemEnumerateDir -- the search
//  pattern being root + "*", includeDirs = (mode == 1)), the record vector
//  is reserved for the entry count, and one 36-byte manifest record per
//  entry is pushed (F3WStringNormalizeSeparators + FileManifestPushRecord,
//  the record's e2 = the record index).  The entry vector is then released
//  and the manifest returned AddRef'd.  The third stack argument is unused.
//  thiscall + retn 0Ch (WINAPI).  [NOT byte-identical] placement-dependent.
static void *WINAPI Win32FileSystemGetFileList(void *obj, void **out,
                                               int mode, unsigned int flags)
{
    void *manifest = *(void **)((char *)obj + 0x2C);
    DWORD *mv = (DWORD *)((char *)manifest + 8);   // the record vector owner
    if ((mv[4] - mv[3]) / 36 != 0)
    {
        // the manifest is already populated: return it AddRef'd
        *out = manifest;
        if (manifest != 0)
            ((void (WINAPI *)(void *))F3_VT(manifest)[1])(manifest);
        return out;
    }
    // the 24-byte enumeration owner block + the LHAlloc(4) self-ref wrapper
    DWORD owner[6];
    DWORD *wrap = (DWORD *)LHAlloc(4);
    if (wrap != 0)
    {
        *wrap = (DWORD)owner;
        owner[0] = (DWORD)wrap;
    }
    else
        owner[0] = 0;
    owner[3] = 0;
    owner[4] = 0;
    owner[5] = 0;
    EntryVectorReserve(owner);              // pre-reserve 10000 entries
    // the search pattern L"*"
    F3WString pattern;
    pattern.cap = 7;
    pattern.len = 0;
    pattern.u.buf[0] = 0;
    F3WStringAssign(&pattern, L"*", 1);
    // two independent root-path copies (the truncation path + the growing
    // directory prefix)
    const wchar_t *rootData = F3WStringData((F3WString *)((char *)obj + 0x08));
    F3WString prefixCopy;
    F3WString pathCopy;
    F3WStringCopyRaw(&prefixCopy, rootData);
    F3WStringCopyRaw(&pathCopy, rootData);
    Win32FileSystemEnumerateDir(&pathCopy, &prefixCopy, &pattern, owner,
                                (mode == 1) ? 1 : 0);
    // free + reset the path / prefix blocks; free the pattern block (no
    // reset -- it is reused as the per-entry record below)
    if (pathCopy.cap >= 8)
        LHFree((void *)pathCopy.u.ptr);
    pathCopy.cap = 7;
    pathCopy.len = 0;
    pathCopy.u.buf[0] = 0;
    if (prefixCopy.cap >= 8)
        LHFree((void *)prefixCopy.u.ptr);
    prefixCopy.cap = 7;
    prefixCopy.len = 0;
    prefixCopy.u.buf[0] = 0;
    if (pattern.cap >= 8)
        LHFree((void *)pattern.u.ptr);
    // reserve the record vector for the entry count
    if (owner[3] > owner[4])
        F3InvalidParam();
    RecordVectorReserve(mv, (unsigned int)(((int)owner[4] - (int)owner[3]) / 28));
    // push one manifest record per entry
    DWORD *wrapper = (DWORD *)owner[0];
    char *cursor = (char *)owner[3];
    for (;;)
    {
        DWORD end = owner[4];
        if (owner[3] > end)
            F3InvalidParam();
        if (wrapper == 0 || wrapper != (DWORD *)owner[0])
            F3InvalidParam();
        if ((DWORD)cursor == end)
            break;
        unsigned int recordIndex = (unsigned int)((mv[4] - mv[3]) / 36);
        DWORD *selfTag;
        if (wrapper != 0)
            selfTag = (DWORD *)*wrapper;
        else
        {
            F3InvalidParam();
            selfTag = 0;
        }
        if ((DWORD)cursor >= selfTag[4])
            F3InvalidParam();
        // the entry's name
        const wchar_t *name = F3WStringData((F3WString *)cursor);
        // record = name (the pattern block reused; re-pre-initialized)
        pattern.cap = 7;
        pattern.len = 0;
        pattern.u.buf[0] = 0;
        F3WStringAssign(&pattern, name, (unsigned int)wcslen(name));
        pattern.e1 = 0;
        pattern.e2 = recordIndex;
        F3WStringNormalizeSeparators(&pattern);
        FileManifestPushRecord(mv, &pattern);
        if (pattern.cap >= 8)
            LHFree((void *)pattern.u.ptr);   // free (no reset -- re-pre-init)
        // the second self-tag / cursor-bound check
        DWORD *selfTag2;
        if (wrapper != 0)
            selfTag2 = (DWORD *)*wrapper;
        else
        {
            F3InvalidParam();
            selfTag2 = 0;
        }
        if ((DWORD)cursor >= selfTag2[4])
            F3InvalidParam();
        cursor += 28;
    }
    // the epilogue: return the manifest AddRef'd + release the entry vector
    *out = manifest;
    if (manifest != 0)
        ((void (WINAPI *)(void *))F3_VT(manifest)[1])(manifest);
    EntryVectorRelease(owner);
    return out;
}

//  NewBasicStream  (sub_18A6660, 0x18A6660 - 0x18A66B7) -- wrap `entry` in
//  the 72-byte LHVFS::CBasicStream reloaded object: 0 when the entry is null
//  or the LHAlloc(72) fails, otherwise BuildReloadedObject (sub_18A65B0, the
//  shared gamemain_gui.cpp build) over the block; the out slot gets the
//  result with an AddRef (vt[1]).  Returns the out slot.  The dir.manifest
//  call site passes (0, 0, 0x10000) -- the 64 KiB stream width.  cdecl.
//  Exposed (non-static) for the LoadAudioObjectFromDocument family in
//  engine/gamemain_banks.cpp; declared in gamemain_internal.h.
//  [NOT byte-identical] placement-dependent (the relative E8 calls).
void *NewBasicStream(void **out, void *entry, int a3, int a4,
                     unsigned int bitscanValue)
{
    void *s = 0;
    if (entry != 0)
    {
        char *blk = (char *)LHAlloc(72);
        s = (blk != 0)
            ? (void *)BuildReloadedObject(blk, entry, bitscanValue, a3, a4)
            : 0;
    }
    *out = s;
    if (s != 0)
        ((void (WINAPI *)(void *))F3_VT(s)[1])(s);
    return out;
}

// ============================================================
//  LHVFS::CManifestFileSystem vtable (original
//  `??_7CManifestFileSystem@LHVFS@@6B@` at 0x1BC8268, 11 slots) -- the
//  manifest-backed file-system facade installed by ManifestFileSystemCtor.
//  The rebuild used to store the bare 0x1BC8268 original-VA tag, which is
//  only dispatchable when the tag happens to be mapped: ResolveDirManifest's
//  post-ctor AddRef (the vt[1] dispatch at sub_180A240+0x205) faulted on
//  [0x1BC826C] -- unmapped.  The local array below backs the same slots.
// ============================================================

// 0x1BF76EC: the IFileSystem IID (the CManifestFileSystem QI's second
// accepted IID; the first is the IUnknown IID g_riid_1BF7604).
static const IID g_riid_1BF76EC = { 0xE924CF78, 0x42EB, 0x487B,
    { 0x9F, 0xDC, 0xE9, 0xC4, 0x8A, 0x95, 0xEF, 0xA6 } };

//  ManifestFileSystemQueryInterface  (sub_5AFC10) -- the vt[0] QI: the
//  IUnknown / IFileSystem IIDs, the AddRef-on-match idiom.  stdcall, 3
//  stack args, retn 0Ch.
static long __stdcall ManifestFileSystemQueryInterface(void *obj, const void *riid,
                                                       void **ppv)
{
    if (memcmp(riid, &g_riid_1BF7604, sizeof(IID)) != 0 &&
        memcmp(riid, &g_riid_1BF76EC, sizeof(IID)) != 0)
    {
        *ppv = 0;
        return (long)0x80004002;   // E_NOINTERFACE
    }
    *ppv = obj;
    ((void (WINAPI *)(void *))F3_VT(obj)[1])(obj);   // AddRef
    return 0;
}

//  ManifestFileSystemAddRef  (sub_5AFB70) -- the vt[1]: the +0x04 refcount.
static long WINAPI ManifestFileSystemAddRef(void *obj)
{
    return InterlockedIncrement((volatile LONG *)((char *)obj + 4));
}

// forward decls (the vtable below wires them into vt[2] / vt[10]).
static long WINAPI ManifestFileSystemRelease(void *obj);
static void *WINAPI ManifestFileSystemDeletingDtor(void *obj, int freeFlag);

//  ManifestFileSystemDeletingDtor  (sub_180A710) -- the vt[10]: release the
//  +0xC manifest then the +8 file system through their vt[2], swap the vtable
//  back to the CAddRelQueryImp<IFileSystem,...> base tag (0x1BC814C), and
//  LHFree the block on the free flag.  thiscall + the flag on the stack, the
//  callee cleaning it; declared stdcall object-first here.
static void *WINAPI ManifestFileSystemDeletingDtor(void *obj, int freeFlag)
{
    DWORD *o = (DWORD *)obj;
    if (o[3] != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)o[3])[2])((void *)o[3]);
    if (o[2] != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)o[2])[2])((void *)o[2]);
    o[0] = 0x1BC814C;               // the CAddRelQueryImp<IFileSystem,...> tag
    if ((freeFlag & 1) != 0)
        LHFree(obj);
    return obj;
}

//  ManifestFileSystemRelease  (sub_5AFBB0) -- the vt[2]: the +0x04 refcount;
//  at zero the vt[10] deleting dtor runs with the free flag 1.
static long WINAPI ManifestFileSystemRelease(void *obj)
{
    LONG n = InterlockedDecrement((volatile LONG *)((char *)obj + 4));
    if (n == 0 && obj != 0)
        ((void *(WINAPI *)(void *, int))F3_VT(obj)[10])(obj, 1);
    return n;
}

//  ManifestFileSystemHashResolve  (sub_180A160) -- the vt[3]: the manifest
//  hash resolve.  When (index - 1) is within the record count the manifest's
//  position is advanced by 36 bytes per index step (the sub_5AF880 idiom --
//  the same bounds walk Win32FileSystemHashResolve reproduces inline) and the
//  +8 file system's vt[4] open runs over the advanced position; otherwise the
//  out slot is nulled.  [NOT byte-identical] placement-dependent.
static void *WINAPI ManifestFileSystemHashResolve(void *obj, void **out,
                                                  int index, int mode)
{
    DWORD *o = (DWORD *)obj;
    DWORD manifest = o[3];              // +0xC
    if (manifest == 0)
    {
        F3InvalidParam();
        return out;
    }
    DWORD *m = (DWORD *)(manifest + 8); /* T = the manifest + 8 */
    int range = (int)m[4] - (int)m[3];
    if ((unsigned)(index - 1) >= (unsigned)(range / 36))
    {
        *out = 0;
        return out;
    }

    // sub_5AF880: the bounds-checked position advance.
    int pos = (int)m[3] + 36 * (index - 1);
    if ((int)m[3] > (int)m[4])
    {
        F3InvalidParam();
        return out;
    }
    DWORD m0 = m[0];                    /* manifest[2]: the self-tag block */
    if (m0 != 0)
    {
        DWORD v4 = *(DWORD *)m0;
        DWORD upper = *(DWORD *)(v4 + 16);
        DWORD lower = *(DWORD *)(v4 + 12);
        if ((DWORD)pos > upper || (DWORD)pos < lower || (DWORD)pos >= upper)
        {
            F3InvalidParam();
            return out;
        }
    }

    // the +8 file system's vt[4] over the resolved position.
    if (o[2] != 0)
        ((void (WINAPI *)(void *, void **, void *, int))F3_VT((void *)o[2])[4])(
            (void *)o[2], out, (void *)pos, mode);
    else
        *out = 0;
    return out;
}

//  ManifestRecordFind  (sub_180A7C0) -- the 36-byte-record linear search:
//  each record's +4 F3WString28 name (cap at +0x18 within the record, the
//  length at +0x14) compared against the key's name with the min-length
//  prefix walk then the length tie-break.  Returns the first matching record
//  or `end`.
static void *ManifestRecordFind(void *begin, void *end, void *key)
{
    char *r = (char *)begin;
    char *k = (char *)key;
    unsigned keyLen = *(unsigned *)(k + 0x14);
    unsigned keyCap = *(unsigned *)(k + 0x18);
    char *kd = (keyCap < 8) ? (k + 4) : *(char **)(k + 4);

    while (r != (char *)end)
    {
        unsigned recLen = *(unsigned *)(r + 0x14);
        unsigned recCap = *(unsigned *)(r + 0x18);
        char *rd = (recCap < 8) ? (r + 4) : *(char **)(r + 4);
        unsigned n = (recLen < keyLen) ? recLen : keyLen;
        int cmp = 0;
        unsigned i;

        if (n != 0)
        {
            for (i = 0; i < n; i++)
            {
                unsigned short a = *(unsigned short *)(rd + i * 2);
                unsigned short b = *(unsigned short *)(kd + i * 2);
                if (a != b)
                {
                    cmp = (a < b) ? -1 : 1;
                    break;
                }
            }
        }
        else
        {
            if (recLen < keyLen)
            {
                r += 36;
                continue;
            }
            cmp = (recLen != keyLen);
        }
        if (cmp == 0)
            return (void *)r;
        r += 36;
    }
    return end;
}

//  ManifestFileSystemOpen  (sub_180A0B0) -- the vt[4]: the manifest-backed
//  open.  The record search (sub_180A7C0 over the +0xC manifest's record
//  vector) finds the named record; a miss nulls the out slot, a hit delegates
//  to the +8 file system's vt[4] with the same arguments.  The original's
//  MSVC debug-iterator bound checks are F3InvalidParam stand-ins (noreturn in
//  the original).  [NOT byte-identical] placement-dependent.
static void *WINAPI ManifestFileSystemOpen(void *obj, void **out, void *key,
                                           int mode)
{
    DWORD *o = (DWORD *)obj;
    DWORD manifest = o[3];              // +0xC
    if (manifest == 0)
    {
        F3InvalidParam();
        *out = 0;
        return out;
    }
    DWORD *m = (DWORD *)(manifest + 8);
    if ((int)m[3] > (int)m[4])
        F3InvalidParam();

    void *found = ManifestRecordFind((void *)m[3], (void *)m[4], key);
    if (found == (void *)m[4])
    {
        *out = 0;
    }
    else if (o[2] != 0)
    {
        ((void (WINAPI *)(void *, void **, void *, int))F3_VT((void *)o[2])[4])(
            (void *)o[2], out, key, mode);
    }
    else
    {
        *out = 0;
    }
    return out;
}

//  ManifestFileSystemGetNull3 / GetNull2  (sub_180A010 / sub_180A040) -- the
//  vt[5] / vt[7] null-out accessors: *out = 0, the out slot returned (the
//  original's retn 0Ch / retn 8 over the stack args; declared object-first
//  here with the same arity minus the this).
static void *WINAPI ManifestFileSystemGetNull3(void *obj, void **out,
                                               int a2, int a3)
{
    (void)obj; (void)a2; (void)a3;
    *out = 0;
    return out;
}

static void *WINAPI ManifestFileSystemGetNull2(void *obj, void **out, int a2)
{
    (void)obj; (void)a2;
    *out = 0;
    return out;
}

//  ManifestFileSystemGetManifest  (sub_180A020) -- the vt[6]: the +0xC
//  manifest into the out slot with a vt[1] reference, and the +16 flag byte
//  set to 1.  Arity-matched: the original is thiscall + `retn 0Ch` (three
//  stack args), so the object-first form takes two extra params -- the
//  VirtualFileSystemReindexArchives vt[6] dispatch pushes 16 bytes and a
//  two-param stub would leave 8 behind, drifting every later frame read.
//  [NOT byte-identical] placement-dependent.
static void *WINAPI ManifestFileSystemGetManifest(void *obj, void **out,
                                                  int a2, int a3)
{
    (void)a2; (void)a3;
    DWORD *o = (DWORD *)obj;
    ((BYTE *)o)[16] = 1;
    *out = (void *)o[3];
    if (o[3] != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)o[3])[1])((void *)o[3]);
    return out;
}

//  ManifestFileSystemResetName  (sub_180A8A0 - 0x180A8CD) -- the vt[8]:
//  re-init the +0x04 wide-string member to the fixed name L"MANIFEST".
//  The object itself is the 20-byte LHAlloc(0x14) CManifestFileSystem block
//  (vtable / +0x04 refcount / +0x08 file system / +0x0C manifest / +0x10 flag
//  byte), while sub_435C10 (F3WStringAssign) reads and writes the same
//  offsets as a 28-byte SSO wide string -- data pointer at +0x04, length at
//  +0x14, capacity at +0x18 -- so the +0x14 / +0x18 stores land past the
//  block (the original's heap-slop idiom) and the +0x04 word is zeroed as the
//  empty-string data pointer.  The 8-character name does not fit the 7-wchar
//  inline buffer, so F3WStringAssign heap-allocates it and stores the pointer
//  at +0x04 (the +0x08 / +0x0C members survive); the returned pointer is the
//  object (the original is a `retn 4` stack-arg function, not a true
//  thiscall -- declared object-first per the build convention).
//  [NOT byte-identical] placement-dependent (the E8 call into
//  F3WStringAssign and the high-VA 0x1BC8294 L"MANIFEST" literal ref).
static void *WINAPI ManifestFileSystemResetName(void *obj)
{
    F3WString *name = (F3WString *)obj;
    name->cap = 7;                      // +0x18 (past the 20-byte block)
    name->len = 0;                      // +0x14 (past the 20-byte block)
    name->u.buf[0] = 0;                 // +0x04 (the data pointer / refcount)
    F3WStringAssign(name, L"MANIFEST", 8);
    return obj;
}

//  ManifestFileSystemAlwaysOne  (sub_1_5AF440, 0x5AF450 - 0x5AF452) -- the
//  constant-1 query slot: the original is a no-argument `mov al,1; retn` that
//  never reads `this`, declared object-first per the build convention.
//  Ten vtables share these exact 3 bytes as their slot-9 / slot-11 style
//  "always one" answer (0x1B6F3B4 NLHAudio::CFallbackVFS, 0x1BC8170 /
//  0x1BC81C4 / 0x1BC824C / 0x1BC828C / 0x1BC82E4 the LHVFS request + manifest
//  file-system bases, 0x1BF7764 / 0x1BF779C / 0x1BF77D8 the VFS bases and
//  0x1BF7A1C), which is why it is a free body rather than a per-class thunk.
//  [BYTE-IDENTICAL] no E8 call / no E9 jmp / no `0F 8x` long conditional /
//  no high-VA global or IAT ref -- the original's exact 3 bytes (B0 01 C3),
//  emitted as naked asm.
static __declspec(naked) unsigned ManifestFileSystemAlwaysOne(void *obj)
{
    __asm
    {
        mov al, 1
        retn
    }
}

static void *g_ManifestFileSystemVtable[11] =
{
    (void *)ManifestFileSystemQueryInterface,  // [0]  sub_5AFC10
    (void *)ManifestFileSystemAddRef,          // [1]  sub_5AFB70
    (void *)ManifestFileSystemRelease,         // [2]  sub_5AFBB0
    (void *)ManifestFileSystemHashResolve,     // [3]  sub_180A160
    (void *)ManifestFileSystemOpen,            // [4]  sub_180A0B0
    (void *)ManifestFileSystemGetNull3,        // [5]  sub_180A010
    (void *)ManifestFileSystemGetManifest,     // [6]  sub_180A020
    (void *)ManifestFileSystemGetNull2,        // [7]  sub_180A040
    (void *)ManifestFileSystemResetName,       // [8]  sub_180A8A0
    (void *)ManifestFileSystemAlwaysOne,       // [9]  sub_5AF450
    (void *)ManifestFileSystemDeletingDtor     // [10] sub_180A710
};


//  ManifestFileSystemCtor  (sub_180A050, 0x180A050 - 0x180A0A9) -- build the
//  20-byte LHVFS::CManifestFileSystem block: the CManifestFileSystem vtable
//  (the local g_ManifestFileSystemVtable standing in for the original's
//  0x1BC8268 `??_7CManifestFileSystem@LHVFS@@6B@`; the original's first
//  base CAddRelQueryImp<IFileSystem,...> vtable store (0x1BC814C) is
//  immediately overwritten -- folded), the +4 refcount 0, +8 = the file
//  system (AddRef'd through vt[1]), +0xC = the manifest (the AddRef-then-
//  Release idiom -- the member absorbs the caller's reference), and the
//  +16 flag byte.  thiscall + retn 0Ch in the original.
//  [NOT byte-identical] placement-dependent (the vtable refs + the vt[1] /
//  vt[2] dispatches).
static void *ManifestFileSystemCtor(void *obj, void *fileSystem, void *manifest,
                                    int flag)
{
    DWORD *o = (DWORD *)obj;
    o[0] = (DWORD)g_ManifestFileSystemVtable;  // LHVFS::CManifestFileSystem::`vftable'
    o[1] = 0;                       // the refcount
    o[2] = (DWORD)fileSystem;
    if (fileSystem != 0)
        ((void (WINAPI *)(void *))F3_VT(fileSystem)[1])(fileSystem);
    o[3] = (DWORD)manifest;
    if (manifest != 0)
        ((void (WINAPI *)(void *))F3_VT(manifest)[1])(manifest);
    ((BYTE *)o)[16] = (BYTE)flag;
    if (manifest != 0)
        ((void (WINAPI *)(void *))F3_VT(manifest)[2])(manifest);
    return obj;
}

//  SharedSlotCopyInit  (sub_5AFB00, 0x5AFB00 - 0x5AFB1D) -- *dest = *srcSlot,
//  AddRef (vt[1]) when non-null.  thiscall + retn 4 in the original.
static void SharedSlotCopyInit(void **dest, void **srcSlot)
{
    void *v = *srcSlot;
    *dest = v;
    if (v != 0)
        ((void (WINAPI *)(void *))F3_VT(v)[1])(v);
}

//  SharedSlotAssign  (sub_56F9A0, 0x56F9A0 - 0x56F9BB) -- *slot = v, AddRef
//  (vt[1]) when non-null.  thiscall in the original.
static void SharedSlotAssign(void **slot, void *v)
{
    *slot = v;
    if (v != 0)
        ((void (WINAPI *)(void *))F3_VT(v)[1])(v);
}

//  FileManifestPushLine  (the ResolveDirManifest line flush, shared by the
//  two push sites) -- push one wide line as a record: the record count is
//  (manifest end - begin) / 36 (the +0x18 / +0x14 triple), the record's e2 is
//  the 1-based record index (count + 1); FileManifestRecordInit +
//  FileManifestPushRecord over the owner block (manifest + 8).  After the
//  push the record's heap buffer is freed and its SSO layout reset (the
//  original's cap 7 / len 0 / +4 word 0 idiom), and the wide temp's heap
//  buffer is freed (no field reset).
static void FileManifestPushLine(void *manifest, F3WString *wide, F3WString *rec)
{
    DWORD *m = (DWORD *)manifest;
    DWORD count = (DWORD)(((int)m[6] - (int)m[5]) / 36);
    FileManifestRecordInit(rec, wide, count + 1);
    FileManifestPushRecord((char *)manifest + 8, rec);
    if (rec->cap >= 8)
        LHFree((void *)rec->u.ptr);
    rec->cap = 7;
    rec->len = 0;
    rec->u.buf[0] = 0;
    if (wide->cap >= 8)
        LHFree((void *)wide->u.ptr);
}

//  ResolveDirManifest  (sub_180A240, 0x180A240 - 0x180A612) -- the
//  dir.manifest directory-listing resolver (the sole caller: InitFrontendData
//  0x61B24A).  Opens `name` (the "dir.manifest" wide string) through the dir
//  handle's vt[4] (Win32FileSystemOpen, thiscall + retn 0Ch: (dirHandle,
//  &file, name, 1)); when the open fails the out slot gets the AddRef'd dir
//  handle itself (the plain-directory fallback).  Otherwise the file is wrapped
//  in the 72-byte LHVFS::CBasicStream (NewBasicStream, the 0x10000 width) and
//  streamed through the 0x20000-byte LHAlloc'd read buffer in 128 KiB chunks
//  (the stream's vt[7] length + the vt[3] read, both thiscall callee-cleanup),
//  splitting every '\r' / '\n' byte into a line; each line is ANSI->wide
//  converted (F3WStringFromAnsi) and pushed as a 36-byte record onto a fresh
//  32-byte CFileManifest (NewFileManifest) through FileManifestPushLine (the
//  e2 = the 1-based index).  A line longer than 2048 chars or a negative read
//  result abandons the listing (the out slot 0).  On success the 20-byte
//  LHVFS::CManifestFileSystem block (ManifestFileSystemCtor: +8 = the AddRef'd
//  dir handle, +0xC = the manifest -- absorbing the slot-copy reference,
//  +16 = the flag 1) is stored into the out slot with a reference
//  (SharedSlotAssign); the cleanup frees the read buffer and releases the
//  stream / file / manifest.  The original returns the out slot; the
//  __security_cookie prologue is not modelled.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls, the vtable dispatches and the
//  __security_cookie prologue).
static void *ResolveDirManifest(void **out, void *dirHandle, F3WString *name)
{
    void   *file     = 0;     // v19 -- the opened file handle
    void   *manifest = 0;     // v21 -- the fresh CFileManifest
    void   *stream   = 0;     // v18 -- the CBasicStream wrap
    char   *buf      = 0;     // v20 -- the 0x20000-byte read buffer
    char    lineBuf[2049];    // the line accumulator (the original's SrcBuf)
    char   *line     = lineBuf;
    char   *lineEnd  = lineBuf + 2049;   // v37 -- the line-overflow marker
    F3WString wide;           // the ANSI->wide line conversion temp
    F3WString rec;            // the 36-byte record temp

    if (dirHandle == 0)
    {
        *out = 0;
        return out;
    }

    NewFileManifest(&manifest);                          // sub_5AF360 (the manifest lives in its own slot, as the original's v24)

    // the dir handle's vt[4] (Win32FileSystemOpen): (dirHandle, &file, name, 1)
    ((void (WINAPI *)(void *, void **, F3WString *, int))F3_VT(dirHandle)[4])(
        dirHandle, &file, name, 1);

    if (file == 0)
    {
        // the directory fallback: the out slot gets the AddRef'd dir handle
        *out = dirHandle;
        ((void (WINAPI *)(void *))F3_VT(dirHandle)[1])(dirHandle);
        goto cleanup;
    }

    NewBasicStream(&stream, file, 0, 0, 0x10000u);       // sub_18A6660
    if (stream == 0)
    {
        *out = dirHandle;
        ((void (WINAPI *)(void *))F3_VT(dirHandle)[1])(dirHandle);
        goto cleanup;
    }

    buf = (char *)LHAlloc(0x20000);
    if (buf == 0)
    {
        *out = dirHandle;
        ((void (WINAPI *)(void *))F3_VT(dirHandle)[1])(dirHandle);
        goto cleanup;            // the original's LHFree(0) == LHFree(buf) here
    }

    {
        // the size query is the stream's vt[7] (thiscall in the original --
        // the project's WINAPI-cast convention, the frame absorbs the pop)
        unsigned int remaining = (unsigned int)((int (WINAPI *)(void *))F3_VT(stream)[7])(stream);
        if (remaining != 0)
        {
            for (;;)
            {
                unsigned int chunk = remaining;
                if (chunk >= 0x20000u)
                    chunk = 0x20000u;
                void *desc[2];
                desc[0] = buf;
                desc[1] = 0;
                if (((int (WINAPI *)(void *, void **, unsigned int))
                        F3_VT(stream)[3])(stream, desc, chunk) < 0)
                {
                    *out = 0;
                    goto cleanup;
                }
                unsigned int left = remaining - chunk;
                char *p = buf;
                char *pEnd = buf + chunk;
                for (;;)
                {
                    char c = *p;
                    if (c == '\n' || c == '\r')
                    {
                        if (line != lineBuf)
                        {
                            *line = 0;
                            F3WStringFromAnsi(&wide, lineBuf);
                            FileManifestPushLine(manifest, &wide, &rec);
                            line = lineBuf;
                        }
                    }
                    else
                        *line++ = c;
                    if (++p == pEnd)
                        break;
                    if (line == lineEnd)
                    {
                        *out = 0;
                        goto cleanup;
                    }
                }
                if (line == lineEnd)
                {
                    *out = 0;
                    goto cleanup;
                }
                if (left != 0)
                {
                    remaining = left;
                    continue;
                }
                // EOF: flush the trailing line (the original's sub_1808070
                // + sub_5AF900 site -- the same record write)
                if (line != lineBuf)
                {
                    *line = 0;
                    F3WStringFromAnsi(&wide, lineBuf);
                    FileManifestPushLine(manifest, &wide, &rec);
                }
                break;
            }
        }
        // build the 20-byte CManifestFileSystem block (the original's LABEL_44)
        {
            void *block = LHAlloc(20);
            void *result = 0;
            if (block != 0)
            {
                void *slot = 0;
                SharedSlotCopyInit(&slot, &manifest);           // sub_5AFB00
                result = ManifestFileSystemCtor(block, dirHandle, manifest, 1);
            }
            SharedSlotAssign(out, result);                      // sub_56F9A0
        }
    }

cleanup:
    LHFree(buf);
    if (stream != 0)
        ((void (WINAPI *)(void *))F3_VT(stream)[2])(stream);
    if (file != 0)
        ((void (WINAPI *)(void *))F3_VT(file)[2])(file);
    if (manifest != 0)
        ((void (WINAPI *)(void *))F3_VT(manifest)[2])(manifest);
    return out;
}


// The InitFrontendData variant of sub_18A9970 (the 84-byte streaming
// manager / LHVFS::CVirtualFileSystem): the same LHAlloc + VirtualFileSystemCtor
// (0x18A98F0) construction + the vt[1] AddRef, but taken over a whole page.
// The front-end writes a flag byte at manager+0x161 (0x61B4C4 sets it, 0x61B502
// clears it), 269 bytes past the 0x54-byte object the original allocates, so
// the page keeps that write inside the allocation instead of spilling into the
// next heap block.  See CreateStreamingManager84 below for the raw 0x54 path.
static void *CreateStreamingManager(void **out)
{
    void *m = LHAlloc(0x300);
    if (m != 0)
    {
        memset(m, 0, 0x300);
        m = VirtualFileSystemCtor(m);                   // 0x18A98F0
    }
    *out = m;
    if (m != 0)
        F3CallVtable(m, 1);                             // vtable slot 1 (AddRef)
    return m;
}


// ============================================================
//  BankFileSystemOpen leaf chain (sub_1805950's helpers)
// ============================================================

//  small refcount shorthands over the VFS object vtable (slot 1 = AddRef,
//  slot 2 = Release), matching the project's F3_VT dispatch idiom.
static void BankEntryAddRef(void *o)   { if (o) ((void (WINAPI *)(void *))F3_VT(o)[1])(o); }
static void BankEntryRelease(void *o)  { if (o) ((void (WINAPI *)(void *))F3_VT(o)[2])(o); }

//  the entry's vt[7] (offset 0x1C) size accessor -- the bank / stream length.
static unsigned BankEntrySize(void *o) { return ((unsigned (WINAPI *)(void *))F3_VT(o)[7])(o); }

//  VfsEntryAssign  (sub_4CB8D0, 0x4CB8D0 - 0x4CB8FF) -- the slot-to-slot
//  refcounted assign: AddRef the source's object, Release the destination's
//  old object, store the source object into the destination.  Both arguments
//  are slots (the original dereferences each with a single indirect load).
//  [NOT byte-identical] placement-dependent (the two E8 vtable dispatches).
// Non-static: VirtualFileSystemOpen (sub_18AA930, engine/gamemain_vfs.cpp)
// folds the vt[3] resolve result through it.
void VfsEntryAssign(void **dst, void **src)
{
    void *s = *src;
    if (s != 0)
        BankEntryAddRef(s);
    if (*dst != 0)
        BankEntryRelease(*dst);
    *dst = s;
}

//  VfsEntrySet  (sub_5AFD30 == sub_1806290, both 0x5AFD30 / 0x1806290,
//  byte-identical) -- the object-into-slot assign: AddRef the source object,
//  Release the destination's old object, store.  (The source is the object
//  itself, not a slot -- unlike VfsEntryAssign.)
//  [NOT byte-identical] placement-dependent (the two E8 vtable dispatches).
static void VfsEntrySet(void **dst, void *src)
{
    if (src != 0)
        BankEntryAddRef(src);
    if (*dst != 0)
        BankEntryRelease(*dst);
    *dst = src;
}

//  VfsEntryTake  (sub_5AFD10, 0x5AFD10 - 0x5AFD2A) -- store the source object
//  into the destination slot and AddRef it (no Release of the old value).
//  [NOT byte-identical] placement-dependent (the E8 vtable dispatch).
static void VfsEntryTake(void **dst, void *src)
{
    *dst = src;
    if (src != 0)
        BankEntryAddRef(src);
}

//  VfsEntryMove  (sub_1465A20, 0x1465A20 - 0x1465A3C) -- store the source
//  slot's object into the destination and AddRef it (the BankFileSystemOpen
//  final "*out = clone" idiom).
//  [NOT byte-identical] placement-dependent (the E8 vtable dispatch).
static void VfsEntryMove(void **dst, void **src)
{
    void *s = *src;
    *dst = s;
    if (s != 0)
        BankEntryAddRef(s);
}

//  WideStringInitCopy  (sub_5B2050, 0x5B2050 - 0x5B2090) -- reset the
//  destination to the empty SSO layout, wide-assign the source (the whole
//  string), zero the +28 / +32 cache words, then the '/' -> '\\' separator
//  pass.  the F3WString-init-from-another-string idiom.
//  [NOT byte-identical] placement-dependent (the E8 calls).
static void WideStringInitCopy(F3WString *dst, F3WString *src)
{
    dst->cap = 7;
    dst->len = 0;
    dst->u.buf[0] = 0;
    SpeechBankWideAssign(dst, src, 0, 0xFFFFFFFFu);
    dst->e1 = 0;
    dst->e2 = 0;
    F3WStringNormalizeSeparators(dst);
}

//  BankFlagRecheck  (sub_4C3E70, 0x4C3E70 - 0x4C3EAD) -- when the block's
//  flag byte at +0x04 is set, re-decode it through ObjectFlagCodec (the
//  sub_4C4BC0 thunk) and store the result back into the +0x04 byte.
//  [NOT byte-identical] placement-dependent (the E8 call).
static void BankFlagRecheck(void *block, int *buffer)
{
    BYTE *b = (BYTE *)block;
    if (b[4] != 0)
        b[4] = (BYTE)ObjectFlagCodec((DWORD *)block, buffer);
}

//  BankHeaderBlockFree  (sub_4B88F0, 0x4B88F0 - 0x4B890A) -- release the
//  bank header block: run the self-ref collection iteration over the +0x08
//  self-ref block, then Release the +0x00 header object.
//  [NOT byte-identical] placement-dependent (the two E8 calls).
static void BankHeaderBlockFree(void *block)
{
    SelfRefCollectionIterate((DWORD *)((char *)block + 8));
    BankEntryRelease(*(void **)block);
}

//  BankUncachedStreamRead  (sub_1_18072B0, 0x18072C0 - 0x18072FE) -- the
//  LHVFS::CBasicUncachedStream vt[3] read (thiscall + `retn 8`): forward the
//  caller's descriptor to the +0x08 wrapped file's vt[3] together with the
//  +0x10 / +0x14 position and the +0x18 cached window end -- the file's
//  Read(desc, posLo, posHi, count, end).  A negative result is
//  E_INVALIDARG (0x80004005); otherwise the position advances by `count`
//  (64-bit, the carry into +0x14) and 0 is returned.
//  [NOT byte-identical] placement-dependent (the indirect vt[3] dispatch).
static int WINAPI BankUncachedStreamRead(void *stream, void **desc,
                                         unsigned int count)
{
    DWORD *o = (DWORD *)stream;
    void *file = (void *)o[2];                    // +0x08 the wrapped file
    if (((int (WINAPI *)(void *, void *, int, int, unsigned int, int))
         F3_VT(file)[3])(file, desc, (int)o[4], (int)o[5], count, (int)o[6]) < 0)
        return 0x80004005;                        // E_INVALIDARG
    *(unsigned long long *)(o + 4) += count;      // the +0x10 / +0x14 position
    return 0;
}

//  The remaining LHVFS::CBasicUncachedStream slots (all of them leaf-sized in
//  the original): the write always rejects, the seek stores the +0x10 / +0x14
//  position pair, the position getter returns it, the size tail-jumps the
//  wrapped file's vt[7], the flush is `xor eax,eax; retn`, and the vt[9]
//  scalar deleting dtor releases the +0x08 member, re-stores the
//  CAddRelQueryImp<IFileStream,...> base vtable and frees on the flag.
//  [NOT byte-identical] placement-dependent (the indirect vt[7] / vt[2]
//  dispatches + the LHFree call).
static int WINAPI BankUncachedStreamWrite(void *stream, void **desc,
                                          unsigned int count)
{
    (void)stream; (void)desc; (void)count;
    return 0x80004005;                            // E_INVALIDARG
}

static int WINAPI BankUncachedStreamSeek(void *stream, int posLo, int posHi)
{
    DWORD *o = (DWORD *)stream;
    o[4] = (DWORD)posLo;                          // +0x10
    o[5] = (DWORD)posHi;                          // +0x14
    return 0;
}

static unsigned __int64 WINAPI BankUncachedStreamGetPos(void *stream)
{
    const DWORD *o = (const DWORD *)stream;
    return (unsigned __int64)o[4] | ((unsigned __int64)o[5] << 32);
}

static int WINAPI BankUncachedStreamGetSize(void *stream)
{
    void *file = (void *)((DWORD *)stream)[2];    // +0x08 the wrapped file
    return ((int (WINAPI *)(void *))F3_VT(file)[7])(file);
}

static int WINAPI BankUncachedStreamFlush(void *stream)
{
    (void)stream;
    return 0;
}

static void *WINAPI BankUncachedStreamDeletingDtor(void *self, int flag)
{
    DWORD *o = (DWORD *)self;
    void *file = (void *)o[2];                    // +0x08 the wrapped file
    if (file != 0)
        ((void (WINAPI *)(void *))F3_VT(file)[2])(file);
    o[0] = 0x01AF5B9C;    // CAddRelQueryImp<IFileStream,CNULLCompose,CNULLCompose,CNULLCompose>::`vftable'
    if (flag & 1)
        LHFree(self);
    return self;
}

//  The CBasicUncachedStream vftable (original 0x1BC81CC).  Its vt[1] /
//  vt[2] slots are the very same sub_5B6170 / sub_5B61B0 COM trio the
//  CBasicStream vftable (0x1BF79AC) uses, so CBasicStreamAddRef /
//  CBasicStreamRelease (engine/gamemain_gui.cpp) back them here; a real
//  array replaces the original's raw literal so the bank stream chain can
//  actually be dispatched (BankStreamCtor used to store the bare
//  0x1BC81CC address, which is not a vtable in this build).
static void *g_CBasicUncachedStreamVtable[10] =
{
    0,                                              // [0] sub_5B6210 (QueryInterface)
    (void *)CBasicStreamAddRef,                     // [1] sub_5B6170
    (void *)CBasicStreamRelease,                    // [2] sub_5B61B0
    (void *)BankUncachedStreamRead,                 // [3] sub_18072C0
    (void *)BankUncachedStreamWrite,                // [4] sub_1807270
    (void *)BankUncachedStreamSeek,                 // [5] sub_1807280
    (void *)BankUncachedStreamGetPos,               // [6] sub_18072A0
    (void *)BankUncachedStreamGetSize,              // [7] sub_1807300
    (void *)BankUncachedStreamFlush,                // [8] sub_18072B0
    (void *)BankUncachedStreamDeletingDtor          // [9] sub_1807330
};


//  BankStreamCtor  (sub_1807210, 0x1807220 - 0x1807269) -- construct the
//  32-byte LHVFS::CBasicUncachedStream over an already-allocated block: the
//  CAddRelQueryImp<IFileStream,...> vftable then the CBasicUncachedStream
//  vftable, hold + AddRef the source stream, zero the +0x10 / +0x14 words,
//  and cache the source length (the vt[10] / offset 0x28 accessor) at +0x18.
//  Returns the block.
//  [NOT byte-identical] placement-dependent (the vftable addresses + the
//  AddRef / length-dispatch E8 calls).
static void *BankStreamCtor(void *obj, void *src)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0x01AF5B9C;              // CAddRelQueryImp<IFileStream,CNULLCompose,CNULLCompose,CNULLCompose>::`vftable'
    o[1] = 0;
    o[0] = (DWORD)g_CBasicUncachedStreamVtable;   // CBasicUncachedStream::`vftable' (original 0x1BC81CC)
    o[2] = (DWORD)src;
    if (src != 0)
        BankEntryAddRef(src);
    DWORD *s = (DWORD *)o[2];
    o[4] = 0;
    o[5] = 0;
    o[6] = (DWORD)((int (WINAPI *)(void *))F3_VT(s)[10])(s);   // the source length (vt[10])
    return obj;
}

//  BankStreamAlloc  (sub_1807850, 0x1807860 - 0x18078A0) -- LHAlloc(32) the
//  header block and construct the CBasicUncachedStream over it (BankStreamCtor)
//  when the source stream is non-null; store the block in the out slot and
//  AddRef it.  Returns the out slot.
//  [NOT byte-identical] placement-dependent (the LHAlloc / BankStreamCtor /
//  AddRef E8 calls).
static void *BankStreamAlloc(void **out, void *src)
{
    void *r = 0;
    if (src != 0)
    {
        r = LHAlloc(32);
        if (r != 0)
            r = BankStreamCtor(r, src);
    }
    *out = r;
    if (r != 0)
        BankEntryAddRef(r);
    return out;
}

//  BankFileWindowCtor  (sub_18A4140, 0x18A4150 - 0x18A4192) -- construct the
//  LHVFS::CBasicFileWindow over an already-allocated 32-byte block: the
//  CAddRelQueryImp<IFile,...> vftable then the CBasicFileWindow vftable, hold
//  + AddRef the source file, and cache the [start, end) window (two qwords)
//  at +0x10 (start) / +0x18 (end).  Returns the block.
//  [NOT byte-identical] placement-dependent (the vftable addresses + the
//  AddRef E8 call).
static void *BankFileWindowCtor(void *obj, void *block, unsigned __int64 start,
                                unsigned __int64 end)
{
    DWORD *w = (DWORD *)block;
    w[0] = 0x01B38AA8;              // CAddRelQueryImp<IFile,CNULLCompose,CNULLCompose,CNULLCompose>::`vftable'
    w[1] = 0;
    w[0] = 0x01BF7E14;              // CBasicFileWindow::`vftable'
    w[2] = (DWORD)obj;
    if (obj != 0)
        BankEntryAddRef(obj);
    w[4] = (DWORD)start;
    w[7] = (DWORD)(end >> 32);
    w[5] = (DWORD)(start >> 32);
    w[6] = (DWORD)end;
    return block;
}

//  BankRangeAlloc  (sub_18A4190, 0x18A41A0 - 0x18A4219) -- when the file is
//  non-null and start <= end, LHAlloc(32) the descriptor block and construct
//  the CBasicFileWindow over [start, end) (BankFileWindowCtor); store the
//  result in the out slot and AddRef it.  Returns the out slot.
//  [NOT byte-identical] placement-dependent (the LHAlloc / BankFileWindowCtor /
//  AddRef E8 calls).
static void *BankRangeAlloc(void **out, void *obj, unsigned __int64 start,
                            unsigned __int64 end)
{
    void *r = 0;
    if (obj != 0 && start <= end)
    {
        void *block = LHAlloc(32);
        if (block != 0)
            r = BankFileWindowCtor(obj, block, start, end);
    }
    *out = r;
    if (r != 0)
        BankEntryAddRef(r);
    return out;
}

// ============================================================
//  BankFileSystemClone leaf family (sub_1804D50's helpers)
// ============================================================
//
//  The CBankFileSystem clone ctor (sub_1804D50, implemented below) drives a
//  family of std::vector / basic_string template instantiations over the
//  12 / 28 / 32-byte record vectors plus the F3AString assign / erase / grow
//  core.  Every helper carries its original IDA address and a
//  `[NOT byte-identical]` note.  StreamReadByteFlag's vt[3] stream read is a
//  real dispatch now (the LHVFS::CBasicUncachedStream vftable is a real
//  array -- g_CBasicUncachedStreamVtable -- forwarding into MemoryFileRead),
//  and so is StreamReadUnits' (byte-identical naked asm -- see its entry).
//  StreamReadWord8's vt[3] dispatch is real too now (over the same +0x00
//  stream, plus the +0x05-gated Swap8Bytes rearrange -- see its entry); only
//  ObjectFlagCodec still follows the inert-dispatch precedent.

//  VecTooLongThrow  (sub_18080B0 == sub_1808270 == sub_17DFB00 ==
//  sub_1808190 -- the four identical "vector<T> too long" copies) -- the
//  length_error throw of the vector reserve / insert guards.
//  [NOT byte-identical] placement-dependent (the std::length_error throw).
static __declspec(noreturn) void VecTooLongThrow(void)
{
    throw std::length_error("vector<T> too long");
}

// ---- the F3AString family (sub_401BD0 / sub_4022F0 / sub_402C00) ----

//  AStringAlloc  (sub_403400) -- the bad_alloc-guarded LHAlloc: a zero size
//  allocates 0, the size overflow throws std::bad_alloc, else LHAlloc(n).
//  [NOT byte-identical] placement-dependent (the std::bad_alloc throw).
static void *AStringAlloc(unsigned int n)
{
    if (n == 0)
        return LHAlloc(0);
    if (0xFFFFFFFFu / n == 0)
        throw std::bad_alloc();             // the original throws stdext::bad_alloc
    return LHAlloc(n);
}

//  AStringReserve  (sub_402C00) -- grow the F3AString's capacity so it holds
//  at least `count` chars: round the capacity up (| 0xF, the (cap/2 + cap)
//  growth when it fits), allocate count+1, copy `copyLen` leading bytes from
//  the old data, free the old heap buffer through the heap-table free slot
//  ([dword_2075AE4 + 0x10] -- the LHFreeCore idiom) and rebind +4 / +20 / +24
//  with the null-termination at `copyLen`.
//  [NOT byte-identical] placement-dependent (the AStringAlloc / LHFreeCore /
//  memcpy_s calls).
static void AStringReserve(F3AString *s, unsigned int count, unsigned int copyLen)
{
    unsigned int cap = count | 0xF;
    if (cap == 0xFFFFFFFFu)
        cap = count;
    else
    {
        unsigned int oldCap = s->cap;
        unsigned int half = oldCap >> 1;
        if (cap / 3 < half && oldCap <= 0xFFFFFFFEu - half)
            cap = half + oldCap;
    }
    char *nb = (char *)AStringAlloc(cap + 1);
    if (copyLen != 0)
    {
        char *src = (s->cap < 16) ? (char *)s->u.buf : (char *)s->u.ptr;
        memcpy_s(nb, cap + 1, src, copyLen);
    }
    if (s->cap >= 16)
        LHFreeCore((void *)s->u.ptr);       // the [dword_2075AE4+0x10] free slot
    s->u.ptr = (DWORD)nb;
    s->cap = cap;
    s->len = copyLen;
    if (cap < 16)
        s->u.buf[copyLen] = 0;
    else
        nb[copyLen] = 0;
}

//  AStringErase  (sub_4022F0) -- erase `count` chars at `offset` (the
//  F3AString erase range): the out-of-range offset throws (StringOutOfRangeThrow
//  -- sub_1519722, the F3InvalidParam stand-in), the count clamps to the
//  available tail, memmove_s the tail down over the erased range, shrink len
//  and null-terminate.
//  [NOT byte-identical] placement-dependent (the _memmove_s call).
static F3AString *AStringErase(F3AString *s, unsigned int offset, unsigned int count)
{
    if (s->len < offset)
        F3InvalidParam();                   // StringOutOfRangeThrow (sub_1519722)
    unsigned int avail = s->len - offset;
    if (count > avail)
        count = avail;
    if (count != 0)
    {
        char *base = (s->cap < 16) ? (char *)s->u.buf : (char *)s->u.ptr;
        memmove_s(base + offset, s->cap - offset, base + offset + count, avail - count);
    }
    s->len -= count;
    if (s->cap >= 16)
        ((char *)s->u.ptr)[s->len] = 0;
    return s;
}

//  AStringAssignRange  (sub_401BD0) -- assign `dst` the range
//  [offset, offset + count) of `src` (count clamped to the available tail;
//  0xFFFFFFFF = the whole tail): the out-of-range offset / the -1 count throw
//  (the F3InvalidParam stand-ins), the self-assign erases the tail + head,
//  the capacity grows through AStringReserve and the range is memcpy_s'd in.
//  [NOT byte-identical] placement-dependent (the AStringReserve /
//  AStringErase / _memcpy_s calls).
static F3AString *AStringAssignRange(F3AString *dst, F3AString *src,
                                     unsigned int offset, unsigned int count)
{
    if (src->len < offset)
        F3InvalidParam();                   // StringOutOfRangeThrow (sub_1519722)
    unsigned int avail = src->len - offset;
    if (count < avail)
        count = avail;
    if (dst == src)
    {
        AStringErase(dst, offset + count, 0xFFFFFFFFu);
        AStringErase(dst, 0, offset);
        return dst;
    }
    if (count == 0xFFFFFFFFu)
        F3InvalidParam();                   // StringTooLongThrow (sub_15196EA)
    if (dst->cap < count)
        AStringReserve(dst, count, dst->len);
    if (count != 0)
    {
        const char *srcData = (src->cap < 16) ? (const char *)src->u.buf
                                              : (const char *)src->u.ptr;
        char *dstData = (dst->cap < 16) ? (char *)dst->u.buf : (char *)dst->u.ptr;
        memcpy_s(dstData, dst->cap, srcData + offset, count);
    }
    dst->len = count;
    if (dst->cap >= 16)
        ((char *)dst->u.ptr)[count] = 0;
    else
        dst->u.buf[count] = 0;
    return dst;
}

//  AStringResetAssign  (sub_401660) -- reset the F3AString's SSO layout
//  (len 0 / cap 15 / buf[0] 0), then assign the whole source range.
//  [NOT byte-identical] placement-dependent (the AStringAssignRange call).
static F3AString *AStringResetAssign(F3AString *s, F3AString *src)
{
    s->len = 0;
    s->cap = 15;
    s->u.buf[0] = 0;
    AStringAssignRange(s, src, 0, 0xFFFFFFFFu);
    return s;
}

//  AStringFreeReset  (sub_401690) -- free the heap buffer (cap >= 16) and
//  reset the SSO layout.  Returns 0 (the original's eax).
//  [NOT byte-identical] placement-dependent (the LHFreeCore call).
static int AStringFreeReset(F3AString *s)
{
    if (s->cap >= 16)
        LHFreeCore((void *)s->u.ptr);       // the [dword_2075AE4+0x10] free slot
    s->cap = 15;
    s->len = 0;
    s->u.buf[0] = 0;
    return 0;
}

//  AStringFillRange  (sub_17DE1A0) -- fill [offset, offset + count) with the
//  byte `ch` (the SSO / heap base select).  [NOT byte-identical]
//  placement-dependent (the fill loop).
static void AStringFillRange(F3AString *s, unsigned int offset,
                             unsigned int count, char ch)
{
    char *base = (s->cap < 16) ? (char *)s->u.buf : (char *)s->u.ptr;
    unsigned int i = 0;
    while (i != count)
    {
        base[offset + i] = ch;
        ++i;
    }
}

//  AStringAppendFill  (sub_17DF100) -- append `count` copies of the byte
//  `ch`: the too-long guards, the capacity grow through AStringReserve, the
//  fill at the old len, the new len and the null-termination.
//  [NOT byte-identical] placement-dependent (the AStringReserve /
//  AStringFillRange calls).
static F3AString *AStringAppendFill(F3AString *s, unsigned int count, char ch)
{
    if (0xFFFFFFFFu - s->len <= count)
        F3InvalidParam();                   // StringTooLongThrow
    if (count == 0)
        return s;
    unsigned int newLen = count + s->len;
    if (newLen == 0xFFFFFFFFu)
        F3InvalidParam();                   // StringTooLongThrow
    if (s->cap < newLen)
        AStringReserve(s, newLen, s->len);
    if (newLen != 0)
    {
        AStringFillRange(s, s->len, count, ch);
        s->len = newLen;
        if (s->cap >= 16)
            ((char *)s->u.ptr)[newLen] = 0;
        else
            s->u.buf[newLen] = 0;
    }
    else
    {
        s->len = 0;
        if (s->cap < 16)
            s->u.buf[0] = 0;
        else
            *(char *)s->u.ptr = 0;
    }
    return s;
}

//  RecordSwap28  (sub_17E0430) -- swap the 28-byte record's dwords +4 ..
//  +0x18 (word0 untouched) between the two records.
static void RecordSwap28(DWORD *a, DWORD *b)
{
    if (a != b)
    {
        int i;
        for (i = 1; i <= 6; ++i)
        {
            DWORD t = a[i];
            a[i] = b[i];
            b[i] = t;
        }
    }
}

// ---- the 12-byte record vector (the +0x60 vector) ----

//  VecAlloc12  (sub_1806750) -- the bad_alloc-guarded 12*n allocation.
//  [NOT byte-identical] placement-dependent (the std::bad_alloc throw).
static void *VecAlloc12(unsigned int n)
{
    if (n != 0 && 0xFFFFFFFFu / n < 12u)
        throw std::bad_alloc();             // the original throws stdext::bad_alloc
    return LHAlloc(12u * n);
}

//  VecCopy12  (sub_18077E0) -- copy the 12-byte records of [src, end) to
//  dst; returns the advanced dst.  (The original's callers push a fourth
//  descriptor argument the callee never reads.)
//  [NOT byte-identical] placement-dependent (the copy loop).
static void *VecCopy12(void *src, void *end, void *dst)
{
    char *s = (char *)src;
    char *d = (char *)dst;
    while (s != (char *)end)
    {
        if (d != 0)
            memcpy(d, s, 12);
        s += 12;
        d += 12;
    }
    return d;
}

//  VecCopy12Rev  (sub_1807090) -- reverse-order 12-byte record copy: copy
//  [pos, cut) so that record i lands at dst - (n - i) * 12 ... the original
//  walks the source down from `cut` writing (dst - a2) + s per record.
//  Returns dst - 12 * n.  [NOT byte-identical] placement-dependent.
static int VecCopy12Rev(void *pos, void *cut, void *dst)
{
    char *s = (char *)cut;
    int result = (int)dst - 12 * (((int)cut - (int)pos) / 12);
    if (pos != cut)
    {
        do
        {
            s -= 12;
            memcpy((char *)dst + (s - (char *)cut), s, 12);
        } while (s != (char *)pos);
    }
    return result;
}

//  VecFill12  (0x1807630) -- fill [dst, end) with the 12-byte record;
//  returns the advanced dst.  [NOT byte-identical] placement-dependent.
static void *VecFill12(void *dst, void *end, const void *rec)
{
    char *d = (char *)dst;
    while (d != (char *)end)
    {
        memcpy(d, rec, 12);
        d += 12;
    }
    return d;
}

//  VecFill12N  (sub_1807C70) -- fill `count` records with the 12-byte
//  record; returns dst + 12 * count.  [NOT byte-identical]
//  placement-dependent.
static void *VecFill12N(void *dst, int count, const void *rec)
{
    char *d = (char *)dst;
    while (count-- != 0)
    {
        if (d != 0)
            memcpy(d, rec, 12);
        d += 12;
    }
    return d;
}

//  VecReserve12  (sub_18088D0) -- reserve `count` 12-byte slots: the
//  0x15555555 guard (VecTooLongThrow), the capacity check, the fresh
//  allocation + record copy + the old-buffer free.  Returns 3 * oldUsed
//  (unused at the call site).  [NOT byte-identical] placement-dependent
//  (the VecAlloc12 / VecCopy12 / VecTooLongThrow / LHFree calls).
static unsigned int VecReserve12(DWORD *vec, unsigned int count)
{
    if (count > 0x15555555u)
        VecTooLongThrow();
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) / 12) : 0;
    if (capUsed >= count)
        return capUsed;
    void *nb = VecAlloc12(count);
    DWORD end = vec[4];
    if (begin > end)
        F3InvalidParam();
    if (begin > end)
        F3InvalidParam();                   // the original repeats the guard
    VecCopy12((void *)begin, (void *)end, nb);
    unsigned int oldUsed = (vec[4] - vec[3]) / 12;    // recomputed post-copy
    if (vec[3] != 0)
        LHFree((void *)vec[3]);
    vec[3] = (DWORD)nb;
    vec[5] = (DWORD)nb + 12 * count;
    vec[4] = (DWORD)nb + 12 * oldUsed;
    return 3 * oldUsed;
}

//  VecInsert12  (sub_1808350) -- the 12-byte insert core: thiscall +
//  `retn 10h` (the vector block in ECX, 4 stack args), declared
//  object-first; the original's first stack arg (the tag) is dead.  Inserts
//  `count` copies of *src at the element position `pos` (a pointer into the
//  buffer): the in-place shift paths when the capacity suffices, the fresh
//  1.5x allocation + three-range rebuild otherwise.  The original's return
//  (the fill result / 3 * newUsed) is unused.  [NOT byte-identical]
//  placement-dependent (the VecAlloc12 / VecCopy12 / VecFill12* / LHFree
//  calls).
static void VecInsert12(DWORD *vec, DWORD *tag, DWORD pos,
                        unsigned int count, const DWORD *src)
{
    (void)tag;                      // the original's dead first stack arg
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) / 12) : 0;
    if (count == 0)
        return;
    DWORD end = vec[4];
    unsigned int usedBefore = (end - begin) / 12;
    if (0x15555555u - usedBefore < count)
        VecTooLongThrow();
    unsigned int total = usedBefore + count;
    if (capUsed >= total)
    {
        DWORD tmp[3];
        tmp[0] = src[0];
        tmp[1] = src[1];
        tmp[2] = src[2];
        if ((end - pos) / 12 >= count)
        {
            // shift the last count records up, then the rest, then fill
            vec[4] = (DWORD)VecCopy12((char *)end - 12 * count, (void *)end, (void *)end);
            VecCopy12Rev((void *)pos, (char *)end - 12 * count, (void *)end);
            VecFill12((void *)pos, (char *)pos + 12 * count, tmp);
        }
        else
        {
            VecCopy12((void *)pos, (void *)end, (char *)pos + 12 * count);
            VecFill12N((void *)vec[4], (int)(count - (vec[4] - pos) / 12), tmp);
            vec[4] += 12 * count;
            VecFill12((void *)pos, (char *)vec[4] - 12 * count, tmp);
        }
    }
    else
    {
        unsigned int newCap = (capUsed >> 1) + capUsed;
        if (0x15555555u - (capUsed >> 1) < capUsed)
            newCap = 0;
        if (newCap < total)
            newCap = total;
        DWORD *nb = (DWORD *)VecAlloc12(newCap);
        unsigned int posIdx = (pos - begin) / 12;
        VecFill12N((char *)nb + 12 * posIdx, (int)count, src);
        VecCopy12((void *)vec[3], (void *)pos, nb);
        VecCopy12((void *)pos, (void *)vec[4], (char *)nb + 12 * (count + posIdx));
        DWORD oldBegin = vec[3];
        unsigned int newUsed = (vec[4] - oldBegin) / 12 + count;
        if (oldBegin != 0)
            LHFree((void *)oldBegin);
        vec[3] = (DWORD)nb;
        vec[5] = (DWORD)nb + 12 * newCap;
        vec[4] = (DWORD)nb + 12 * newUsed;
    }
}

//  VecGrow12  (sub_1808A50) -- the 12-byte _Grow wrapper: the existing-count
//  computation + the guards, the single-record insert at `pos`, and the
//  {descriptor, new cursor} out pair (the cursor bounds-checked against the
//  descriptor's begin / capacity end).  The out pair is unused.  
//  [NOT byte-identical] placement-dependent (the VecInsert12 call).
static void *VecGrow12(DWORD *vec, DWORD **a2, DWORD *tag,
                       DWORD pos, const DWORD *src)
{
    DWORD begin = vec[3];
    int v7;
    if ((vec[4] - begin) / 12 != 0)
    {
        if (begin > vec[4])
            F3InvalidParam();
        if (tag == 0 || tag != (DWORD *)vec[0])
            F3InvalidParam();
        v7 = ((int)pos - (int)begin) / 12;
    }
    else
        v7 = 0;
    VecInsert12(vec, tag, pos, 1, src);
    DWORD newBegin = vec[3];
    if (newBegin > vec[4])
        F3InvalidParam();
    DWORD *desc = (DWORD *)vec[0];
    if (desc == 0)
        F3InvalidParam();
    DWORD *hdr = (DWORD *)desc[0];
    DWORD newCur = newBegin + 12 * v7;
    if (newCur > hdr[4] || newCur < hdr[3])
        F3InvalidParam();
    a2[1] = (DWORD *)newCur;
    a2[0] = desc;
    return a2;
}

//  VecPush12  (sub_1808E10) -- push_back the 12-byte record: the in-place
//  3-dword copy + the end advance when the capacity suffices, the VecGrow12
//  insert otherwise.  [NOT byte-identical] placement-dependent (the
//  VecGrow12 call).
static unsigned int VecPush12(DWORD *vec, const DWORD *rec)
{
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) / 12) : 0;
    DWORD end = vec[4];
    unsigned int used = (end - begin) / 12;
    if (used >= capUsed)
    {
        if (begin > end)
            F3InvalidParam();
        DWORD *pair[2];
        VecGrow12(vec, pair, (DWORD *)vec[0], end, rec);
        return used;
    }
    if (end != 0)
    {
        ((DWORD *)end)[0] = rec[0];
        ((DWORD *)end)[1] = rec[1];
        ((DWORD *)end)[2] = rec[2];
    }
    vec[4] = end + 12;
    return used;
}

// ---- the 28-byte record vectors (the +0x78 / +0x90 vectors) ----

//  VecAlloc28  (sub_17DDE80 == sub_18067C0 -- the two identical 28-byte
//  allocators) -- the bad_alloc-guarded 28*n allocation.
//  [NOT byte-identical] placement-dependent (the std::bad_alloc throw).
static void *VecAlloc28(unsigned int n)
{
    if (n != 0 && 0xFFFFFFFFu / n < 28u)
        throw std::bad_alloc();             // the original throws stdext::bad_alloc
    return LHAlloc(28u * n);
}

//  VecMove28A  (sub_17E10B0) -- the swap-based 28-byte record move: for
//  each (src, dst) pair, reset the destination record's F3AString layout,
//  assign it the empty temp record, then swap the records' dwords +4 ..
//  +0x18 (word0 untouched -- RecordSwap28), so the source slot ends up
//  holding a clean empty record.  Returns the advanced dst.  The trailing
//  `if (temp.cap >= 16) LHFree` never fires (the temp cap is 15).
//  [NOT byte-identical] placement-dependent (the AStringAssignRange /
//  RecordSwap28 calls).
static void *VecMove28A(void *src, void *srcEnd, void *dst)
{
    char *s = (char *)src;
    char *d = (char *)dst;
    F3AString emptyRec;                     // the empty swap-target record
    emptyRec.len = 0;
    emptyRec.cap = 15;
    emptyRec.u.buf[0] = 0;
    while (s != (char *)srcEnd)
    {
        if (d != 0)
        {
            F3AString *dstRec = (F3AString *)d;
            dstRec->cap = 15;
            dstRec->len = 0;
            dstRec->u.buf[0] = 0;
            AStringAssignRange(dstRec, &emptyRec, 0, 0xFFFFFFFFu);
        }
        RecordSwap28((DWORD *)d, (DWORD *)s);
        s += 28;
        d += 28;
    }
    return d;
}

//  VecMove28ARev  (sub_17E13B0) -- the reverse-order 28-byte record swap
//  walk: for the source walking down from `cut` to `pos`, swap the record
//  at s with the record at s + (end - cut) (the 28 * count shift delta).
//  Returns end - 28 * n.  [NOT byte-identical] placement-dependent.
static int VecMove28ARev(void *pos, void *cut, void *end)
{
    char *s = (char *)cut;
    int n = ((int)cut - (int)pos) / 28;
    int result = (int)end - 28 * n;
    if (pos != cut)
    {
        int base = (int)end - (int)cut;
        do
        {
            s -= 28;
            RecordSwap28((DWORD *)(s + base), (DWORD *)s);
        } while (s != (char *)pos);
    }
    return result;
}

//  VecFree28A  (sub_17E0340) -- free each record's F3AString heap buffer
//  (cap >= 16) and reset the SSO layout over [begin, end).
//  [NOT byte-identical] placement-dependent (the LHFree call).
static void VecFree28A(void *begin, void *end)
{
    char *r = (char *)begin;
    while (r != (char *)end)
    {
        F3AString *rec = (F3AString *)r;
        if (rec->cap >= 16)
            LHFree((void *)rec->u.ptr);
        rec->cap = 15;
        rec->len = 0;
        rec->u.buf[0] = 0;
        r += 28;
    }
}

//  VecConstruct28A  (sub_17E0A80) -- construct `count` 28-byte records at
//  dst from the source record: the SSO reset + the whole-range assign per
//  record.  [NOT byte-identical] placement-dependent (the
//  AStringAssignRange call).
static void VecConstruct28A(void *dst, int count, void *src)
{
    char *d = (char *)dst;
    for (int i = count; i != 0; --i)
    {
        if (d != 0)
        {
            F3AString *rec = (F3AString *)d;
            rec->cap = 15;
            rec->len = 0;
            rec->u.buf[0] = 0;
            AStringAssignRange(rec, (F3AString *)src, 0, 0xFFFFFFFFu);
        }
        d += 28;
    }
}

//  VecAssignLoop28A  (sub_17E0960) -- assign the whole source range into
//  each 28-byte record of [begin, end).  [NOT byte-identical]
//  placement-dependent (the AStringAssignRange call).
static void VecAssignLoop28A(void *begin, void *end, void *src)
{
    char *r = (char *)begin;
    while (r != (char *)end)
    {
        AStringAssignRange((F3AString *)r, (F3AString *)src, 0, 0xFFFFFFFFu);
        r += 28;
    }
}

//  VecInsert28A  (sub_17E1910) -- the 28-byte insert core: thiscall +
//  `retn 10h` (the vector block in ECX, 4 stack args), declared
//  object-first; the original's first stack arg (the tag) is dead.  Inserts
//  `count` copies of *src at the element position `pos`.  The in-place
//  paths work on a reset+assign temp copy of the source record (sub_401660)
//  and free-reset it at the end (sub_401690); the grow path allocates 1.5x
//  and rebuilds via VecConstruct28A / VecMove28A / VecFree28A.
//  [NOT byte-identical] placement-dependent (the helper calls).
static void VecInsert28A(DWORD *vec, DWORD *tag, DWORD pos,
                         unsigned int count, F3AString *src)
{
    (void)tag;                      // the original's dead first stack arg
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) / 28) : 0;
    if (count == 0)
        return;
    DWORD end = vec[4];
    unsigned int usedBefore = (end - begin) / 28;
    if (0x9249249u - usedBefore < count)
        VecTooLongThrow();
    unsigned int total = usedBefore + count;
    if (capUsed >= total)
    {
        F3AString tmp;
        AStringResetAssign(&tmp, src);      // sub_401660
        if ((end - pos) / 28 >= count)
        {
            vec[4] = (DWORD)VecMove28A((char *)end - 28 * count, (void *)end, (void *)end);
            VecMove28ARev((void *)pos, (char *)end - 28 * count, (void *)end);
            VecAssignLoop28A((void *)pos, (char *)pos + 28 * count, &tmp);
        }
        else
        {
            VecMove28A((void *)pos, (void *)end, (char *)pos + 28 * count);
            VecConstruct28A((void *)vec[4], (int)(count - (vec[4] - pos) / 28), &tmp);
            vec[4] += 28 * count;
            VecAssignLoop28A((void *)pos, (char *)vec[4] - 28 * count, &tmp);
        }
        AStringFreeReset(&tmp);             // sub_401690
    }
    else
    {
        unsigned int newCap = (capUsed >> 1) + capUsed;
        if (0x9249249u - (capUsed >> 1) < capUsed)
            newCap = 0;
        if (newCap < total)
            newCap = total;
        DWORD *nb = (DWORD *)VecAlloc28(newCap);
        unsigned int posIdx = (pos - begin) / 28;
        VecConstruct28A((char *)nb + 28 * posIdx, (int)count, src);
        VecMove28A((void *)vec[3], (void *)pos, nb);
        VecMove28A((void *)pos, (void *)vec[4], (char *)nb + 28 * (count + posIdx));
        DWORD oldBegin = vec[3];
        unsigned int newUsed = (vec[4] - oldBegin) / 28 + count;
        if (oldBegin != 0)
        {
            VecFree28A((void *)oldBegin, (void *)vec[4]);
            LHFree((void *)oldBegin);
        }
        vec[3] = (DWORD)nb;
        vec[5] = (DWORD)nb + 28 * newCap;
        vec[4] = (DWORD)nb + 28 * newUsed;
    }
}

//  CursorAdvance28  (sub_1806640 == sub_17DDD80 -- the two identical
//  cursor advances) -- advance the {descriptor, cursor} pair's cursor by
//  7 dwords (28 bytes) per count, bounds-checked against the descriptor's
//  inner begin / capacity-end words.
//  [NOT byte-identical] placement-dependent (the F3InvalidParam guards).
static void CursorAdvance28(DWORD **pair, int count)
{
    DWORD *desc = pair[0];
    if (desc == 0)
        F3InvalidParam();
    DWORD *hdr = (DWORD *)desc[0];
    DWORD *newCur = pair[1] + 7 * count;
    if (newCur > (DWORD *)hdr[4] || newCur < (DWORD *)hdr[3])
        F3InvalidParam();
    pair[1] = newCur;
}

//  VecGrow28A  (sub_17E1D80) -- the 28-byte _Grow wrapper: the existing-
//  count computation + the guards, the single-record insert at `pos`, and
//  the {descriptor, advanced cursor} out pair.  The out pair is unused.
//  [NOT byte-identical] placement-dependent (the VecInsert28A /
//  CursorAdvance28 calls).
static void *VecGrow28A(DWORD *vec, DWORD **a2, DWORD *tag,
                        DWORD pos, F3AString *src)
{
    DWORD begin = vec[3];
    int v7;
    if ((vec[4] - begin) / 28 != 0)
    {
        if (begin > vec[4])
            F3InvalidParam();
        if (tag == 0 || tag != (DWORD *)vec[0])
            F3InvalidParam();
        v7 = ((int)pos - (int)begin) / 28;
    }
    else
        v7 = 0;
    VecInsert28A(vec, tag, pos, 1, src);
    DWORD newBegin = vec[3];
    if (newBegin > vec[4])
        F3InvalidParam();
    DWORD *pair[2];
    pair[0] = (DWORD *)vec[0];
    pair[1] = (DWORD *)newBegin;
    CursorAdvance28(pair, v7);
    a2[0] = pair[0];
    a2[1] = pair[1];
    return a2;
}

//  VecPush28A  (sub_17E2110) -- push_back the 28-byte name record: the
//  in-place SSO reset + the whole-range assign + the end advance when the
//  capacity suffices, the VecGrow28A insert otherwise.  Non-static: the XML
//  module's XmlManagerPushElement (engine/gamemain_xml.cpp) pushes the parser's
//  fresh empty element record through it, so it is declared extern there (its
//  VecGrow28A / AStringAssignRange deps stay file-local in this TU).
//  [NOT byte-identical] placement-dependent (the AStringAssignRange /
//  VecGrow28A calls).
unsigned int VecPush28A(DWORD *vec, F3AString *rec)
{
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) / 28) : 0;
    DWORD end = vec[4];
    unsigned int used = (end - begin) / 28;
    if (used >= capUsed)
    {
        if (begin > end)
            F3InvalidParam();
        DWORD *pair[2];
        VecGrow28A(vec, pair, (DWORD *)vec[0], end, rec);
        return used;
    }
    if (end != 0)
    {
        F3AString *dst = (F3AString *)end;
        dst->cap = 15;
        dst->len = 0;
        dst->u.buf[0] = 0;
        AStringAssignRange(dst, rec, 0, 0xFFFFFFFFu);
    }
    vec[4] = end + 28;
    return used;
}

//  VecReserve28A  (sub_1809740) -- reserve `count` 28-byte name records:
//  the 0x9249249 guard, the capacity check, the fresh allocation + the
//  VecMove28A record move + the VecFree28A / LHFree old-buffer teardown.
//  Returns the new buffer (unused).  [NOT byte-identical]
//  placement-dependent (the helper calls).
static unsigned int VecReserve28A(DWORD *vec, unsigned int count)
{
    if (count > 0x9249249u)
        VecTooLongThrow();
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) / 28) : 0;
    if (capUsed >= count)
        return capUsed;
    DWORD *nb = (DWORD *)VecAlloc28(count);
    DWORD end = vec[4];
    if (begin > end)
        F3InvalidParam();
    if (begin > end)
        F3InvalidParam();                   // the original repeats the guard
    VecMove28A((void *)begin, (void *)end, nb);
    unsigned int oldUsed = (vec[4] - vec[3]) / 28;
    if (vec[3] != 0)
    {
        VecFree28A((void *)vec[3], (void *)vec[4]);
        LHFree((void *)vec[3]);
    }
    vec[5] = (DWORD)nb + 28 * count;
    vec[4] = (DWORD)nb + 28 * oldUsed;
    vec[3] = (DWORD)nb;
    return (unsigned int)nb;
}

//  VecMove28B  (sub_18093D0) -- the payload-record move: per record copy
//  word0 and SubNodeVectorCopy the payload vector over [src, srcEnd) to
//  dst.  [NOT byte-identical] placement-dependent (the SubNodeVectorCopy
//  call).
static void *VecMove28B(void *src, void *srcEnd, void *dst)
{
    char *s = (char *)src;
    char *d = (char *)dst;
    if (s == (char *)srcEnd)
        return d;
    do
    {
        if (d != 0)
        {
            *(DWORD *)d = *(DWORD *)s;
            SubNodeVectorCopy(d + 4, s + 4);
        }
        s += 28;
        d += 28;
    } while (s != (char *)srcEnd);
    return d;
}

void *SubNodeVectorAppend(void *dest, void *src);   // fwd (defined below; exported -- see gamemain_internal.h)

//  VecMove28BRev  (sub_1809360 -> sub_1809170) -- the reverse-order
//  payload-record move: walk the source down from `cut`, SubNodeVectorAppend
//  each payload over the (unreset) destination.  Returns the advanced dst.
//  [NOT byte-identical] placement-dependent (the SubNodeVectorAppend call).
static void *VecMove28BRev(void *pos, void *cut, void *end)
{
    char *s = (char *)cut;
    char *d = (char *)end;
    if (pos == cut)
        return d;
    do
    {
        s -= 28;
        d -= 28;
        *(DWORD *)d = *(DWORD *)s;
        SubNodeVectorAppend((DWORD *)(d + 4), (DWORD *)(s + 4));
    } while (s != (char *)pos);
    return d;
}

//  VecClearRecord28C  (sub_1807E80) -- the 28-byte payload record's vector
//  teardown: free the payload buffer (+0x10), zero the +0x10 / +0x14 / +0x18
//  slots and free the self-ref cell (+0x04).  thiscall in the original
//  (the record in ECX); declared object-first.
//  [NOT byte-identical] placement-dependent (the LHFree calls).
static void VecClearRecord28C(void *rec)
{
    DWORD *slots = (DWORD *)((char *)rec + 0x10);
    DWORD cell = *(DWORD *)((char *)rec + 4);
    if (slots[0] != 0)
        LHFree((void *)slots[0]);
    slots[0] = 0;
    slots[1] = 0;
    slots[2] = 0;
    LHFree((void *)cell);
}

//  VecFree28B  (sub_18090E0) -- the payload-record vector teardown over
//  [begin, end): the per-record VecClearRecord28C body.
//  [NOT byte-identical] placement-dependent (the VecClearRecord28C loop).
static void VecFree28B(void *begin, void *end)
{
    char *r = (char *)begin;
    while (r != (char *)end)
    {
        VecClearRecord28C(r);
        r += 28;
    }
}

//  VecFill28B  (sub_1809650) -- fill `count` payload records at dst from
//  the source record (word0 copy + SubNodeVectorCopy).  [NOT byte-identical]
//  placement-dependent (the SubNodeVectorCopy call).
static void *VecFill28B(void *dst, int count, const void *src)
{
    char *d = (char *)dst;
    for (int i = count; i != 0; --i)
    {
        if (d != 0)
        {
            *(DWORD *)d = *(const DWORD *)src;
            SubNodeVectorCopy(d + 4, (char *)src + 4);
        }
        d += 28;
    }
    return d;
}

//  VecCopyDwordsRange  (sub_474650 == sub_725970 -- the two identical
//  4-byte-element range copies) -- memmove_s (end - src) / 4 dwords from
//  src to dst; returns dst + 4 * n.  [NOT byte-identical]
//  placement-dependent (the _memmove_s call).
static void *VecCopyDwordsRange(void *src, void *end, void *dst)
{
    unsigned int n = ((char *)end - (char *)src) >> 2;
    char *d = (char *)dst;
    if (n != 0)
        memmove_s(d, 4 * n, src, 4 * n);
    return d + 4 * n;
}

//  SubNodeVectorAppend  (sub_72A800) -- append the source 4-byte-element
//  vector's range onto the destination vector: the empty-source clear (the
//  sub_4EE110 guards + VecFrontCompact), the in-capacity memmove, the
//  partial-growth copy or the SubNodeVectorReserve + copy path.  Returns
//  the destination.  [NOT byte-identical] placement-dependent (the
//  SubNodeVectorReserve / VecFrontCompact / memmove_s calls).
//  Non-static: the SyncSubNodeCollection +0x74 replay (sub_720250, engine/
//  gamemain_gui.cpp) appends the container node's payload vector into the
//  impl node's vector block through it (see gamemain_internal.h).
void *SubNodeVectorAppend(void *dest, void *src)
{
    if (dest == src)
        return dest;
    DWORD *d = (DWORD *)dest;
    DWORD *s = (DWORD *)src;
    unsigned int srcCount = (s[4] - s[3]) >> 2;
    if (srcCount == 0)
    {
        // the sub_4EE110 empty-source clear: the guards + VecFrontCompact
        if (d[3] > d[4])
            F3InvalidParam();
        if (d[3] > d[4])
            F3InvalidParam();
        DWORD local;
        VecFrontCompact(d, &local, (int)d[0], (int)d[3], (int)d[0], (char *)d[4]);
        return dest;
    }
    unsigned int myCount = (d[4] - d[3]) >> 2;
    if (srcCount <= myCount)
    {
        VecCopyDwordsRange((void *)s[3], (void *)s[4], (void *)d[3]);
        d[4] = d[3] + 4 * srcCount;
        return dest;
    }
    unsigned int myCap = d[3] ? ((d[5] - d[3]) >> 2) : 0;
    if (srcCount <= myCap)
    {
        char *partial = (char *)s[3] + 4 * myCount;
        VecCopyDwordsRange((void *)s[3], partial, (void *)d[3]);
        d[4] = (DWORD)VecCopyDwordsRange(partial, (void *)s[4], (void *)d[4]);
        return dest;
    }
    if (d[3] != 0)
        LHFree((void *)d[3]);
    if (SubNodeVectorReserve((char *)dest, srcCount))
        d[4] = (DWORD)VecCopyDwordsRange((void *)s[3], (void *)s[4], (void *)d[3]);
    return dest;
}

//  VecReserve28B  (sub_1809A60) -- reserve `count` 28-byte payload records:
//  the 0x9249249 guard, the capacity check, the fresh allocation + the
//  VecMove28B record move + the VecFree28B / LHFree old-buffer teardown.
//  Returns the new buffer (unused).  [NOT byte-identical]
//  placement-dependent (the helper calls).
static unsigned int VecReserve28B(DWORD *vec, unsigned int count)
{
    if (count > 0x9249249u)
        VecTooLongThrow();
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) / 28) : 0;
    if (capUsed >= count)
        return capUsed;
    DWORD *nb = (DWORD *)VecAlloc28(count);
    DWORD end = vec[4];
    if (begin > end)
        F3InvalidParam();
    if (begin > end)
        F3InvalidParam();                   // the original repeats the guard
    VecMove28B((void *)begin, (void *)end, nb);
    unsigned int oldUsed = (vec[4] - vec[3]) / 28;
    if (vec[3] != 0)
    {
        VecFree28B((void *)vec[3], (void *)vec[4]);
        LHFree((void *)vec[3]);
    }
    vec[5] = (DWORD)nb + 28 * count;
    vec[4] = (DWORD)nb + 28 * oldUsed;
    vec[3] = (DWORD)nb;
    return (unsigned int)nb;
}

//  VecInsert28C  (sub_1809B70) -- the payload-record insert core: thiscall
//  + `retn 10h` (the vector block in ECX, 4 stack args), declared
//  object-first; the original's first stack arg (the tag) is dead.  Inserts
//  `count` copies of *src (the 28-byte {word0, payload vector} record) at
//  the element position `pos`; the in-place paths work on the tmp record
//  {word0, SubNodeVectorCopy'd payload} and VecClearRecord28C it at the
//  end, the grow path allocates 1.5x and rebuilds.  [NOT byte-identical]
//  placement-dependent (the helper calls).
static void VecInsert28C(DWORD *vec, DWORD *tag, DWORD pos,
                         unsigned int count, const DWORD *src)
{
    (void)tag;                      // the original's dead first stack arg
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) / 28) : 0;
    if (count == 0)
        return;
    DWORD end = vec[4];
    unsigned int usedBefore = (end - begin) / 28;
    if (0x9249249u - usedBefore < count)
        VecTooLongThrow();
    unsigned int total = usedBefore + count;
    if (capUsed >= total)
    {
        DWORD tmp[7];
        tmp[0] = src[0];
        if ((end - pos) / 28 >= count)
        {
            SubNodeVectorCopy(tmp + 1, (char *)src + 4);
            vec[4] = (DWORD)VecMove28B((char *)end - 28 * count, (void *)end, (void *)end);
            VecMove28BRev((void *)pos, (char *)end - 28 * count, (void *)end);
            for (char *r = (char *)pos; r != (char *)pos + 28 * count; r += 28)
            {
                *(DWORD *)r = tmp[0];
                SubNodeVectorAppend((DWORD *)(r + 4), tmp + 1);
            }
        }
        else
        {
            SubNodeVectorCopy(tmp + 1, (char *)src + 4);
            VecMove28B((void *)pos, (void *)end, (char *)pos + 28 * count);
            VecFill28B((void *)vec[4], (int)(count - (vec[4] - pos) / 28), tmp);
            vec[4] += 28 * count;
            char *stop = (char *)vec[4] - 28 * count;
            for (char *r = (char *)pos; r != stop; r += 28)
            {
                *(DWORD *)r = tmp[0];
                SubNodeVectorAppend((DWORD *)(r + 4), tmp + 1);
            }
        }
        VecClearRecord28C(tmp);
    }
    else
    {
        unsigned int newCap = (capUsed >> 1) + capUsed;
        if (0x9249249u - (capUsed >> 1) < capUsed)
            newCap = 0;
        if (newCap < total)
            newCap = total;
        DWORD *nb = (DWORD *)VecAlloc28(newCap);
        unsigned int posIdx = (pos - begin) / 28;
        VecFill28B((char *)nb + 28 * posIdx, (int)count, src);
        VecMove28B((void *)vec[3], (void *)pos, nb);
        VecMove28B((void *)pos, (void *)vec[4], (char *)nb + 28 * (count + posIdx));
        DWORD oldBegin = vec[3];
        unsigned int newUsed = (vec[4] - oldBegin) / 28 + count;
        if (oldBegin != 0)
        {
            VecFree28B((void *)oldBegin, (void *)vec[4]);
            LHFree((void *)oldBegin);
        }
        vec[3] = (DWORD)nb;
        vec[5] = (DWORD)nb + 28 * newCap;
        vec[4] = (DWORD)nb + 28 * newUsed;
    }
}

//  VecGrow28C  (sub_1809E50) -- the payload-record _Grow wrapper: the
//  existing-count computation + the guards, the single-record insert at
//  `pos`, and the {descriptor, advanced cursor} out pair (CursorAdvance28).
//  The out pair is unused.  [NOT byte-identical] placement-dependent.
static void *VecGrow28C(DWORD *vec, DWORD **a2, DWORD *tag,
                        DWORD pos, const DWORD *src)
{
    DWORD begin = vec[3];
    int v7;
    if ((vec[4] - begin) / 28 != 0)
    {
        if (begin > vec[4])
            F3InvalidParam();
        if (tag == 0 || tag != (DWORD *)vec[0])
            F3InvalidParam();
        v7 = ((int)pos - (int)begin) / 28;
    }
    else
        v7 = 0;
    VecInsert28C(vec, tag, pos, 1, src);
    DWORD newBegin = vec[3];
    if (newBegin > vec[4])
        F3InvalidParam();
    DWORD *pair[2];
    pair[0] = (DWORD *)vec[0];
    pair[1] = (DWORD *)newBegin;
    CursorAdvance28(pair, v7);
    a2[0] = pair[0];
    a2[1] = pair[1];
    return a2;
}

//  VecPush28C  (sub_1809F10) -- push_back the 28-byte payload record:
//  the in-place word0 copy + SubNodeVectorCopy + the end advance when the
//  capacity suffices, the VecGrow28C insert otherwise.
//  [NOT byte-identical] placement-dependent (the SubNodeVectorCopy /
//  VecGrow28C calls).
static unsigned int VecPush28C(DWORD *vec, const DWORD *rec)
{
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) / 28) : 0;
    DWORD end = vec[4];
    unsigned int used = (end - begin) / 28;
    if (used >= capUsed)
    {
        if (begin > end)
            F3InvalidParam();
        DWORD *pair[2];
        VecGrow28C(vec, pair, (DWORD *)vec[0], end, rec);
        return used;
    }
    if (end != 0)
    {
        *(DWORD *)end = rec[0];
        SubNodeVectorCopy((char *)end + 4, (char *)rec + 4);
    }
    vec[4] = end + 28;
    return used;
}

// ---- the 32-byte record vector (the +0xA8 vector) ----

//  VecAlloc32  (sub_1806840) -- the bad_alloc-guarded 32*n allocation.
//  [NOT byte-identical] placement-dependent (the std::bad_alloc throw).
static void *VecAlloc32(unsigned int n)
{
    if (n != 0 && 0xFFFFFFFFu / n < 32u)
        throw std::bad_alloc();             // the original throws stdext::bad_alloc
    return LHAlloc(32u * n);
}

//  RecordCopy32  (sub_18061C0) -- copy 7 of the record's 8 dwords
//  (+0x00 .. +0x18; the +0x1C word is not copied).
static void RecordCopy32(void *dst, const void *src)
{
    const DWORD *s = (const DWORD *)src;
    DWORD *d = (DWORD *)dst;
    int i;
    for (i = 0; i < 7; ++i)
        d[i] = s[i];
}

//  VecCopy32  (sub_18071D0) -- copy the 32-byte records of [src, end) to
//  dst (7 of the 8 dwords per record); returns the advanced dst.
//  [NOT byte-identical] placement-dependent (the copy loop).
static void *VecCopy32(void *src, void *end, void *dst)
{
    char *s = (char *)src;
    char *d = (char *)dst;
    while (s != (char *)end)
    {
        if (d != 0)
            RecordCopy32(d, s);
        s += 32;
        d += 32;
    }
    return d;
}

//  VecCopy32Rev  (sub_18070F0) -- reverse-order 32-byte record copy: walk
//  the source down from `end`, writing each record to dst - 32*k.  Returns
//  dst - 32 * n.  [NOT byte-identical] placement-dependent.
static int VecCopy32Rev(void *src, void *end, void *dst)
{
    char *s = (char *)end;
    int result = (int)dst - 32 * (((int)end - (int)src) >> 5);
    while (s != (char *)src)
    {
        s -= 32;
        memcpy((char *)dst + (s - (char *)end), s, 32);
    }
    return result;
}

//  VecFill32  (sub_18076E0) -- fill `count` records at dst with the 32-byte
//  record (the full 8-dword copy); returns the advanced dst.
//  [NOT byte-identical] placement-dependent.
static void *VecFill32(void *dst, int count, const void *rec)
{
    char *d = (char *)dst;
    for (int i = count; i != 0; --i)
    {
        if (d != 0)
            memcpy(d, rec, 32);
        d += 32;
    }
    return d;
}

//  VecFill32Range  (sub_1807660) -- fill [dst, end) with the 32-byte
//  record (the full 8-dword copy).  [NOT byte-identical] placement-dependent.
static void VecFill32Range(void *dst, void *end, const void *rec)
{
    char *d = (char *)dst;
    while (d != (char *)end)
    {
        memcpy(d, rec, 32);
        d += 32;
    }
}

//  VecReserve32  (sub_1808990) -- reserve `count` 32-byte slots: the
//  0x7FFFFFF guard, the capacity check, the fresh allocation + record copy
//  + the old-buffer free.  Returns the old used count (unused).
//  [NOT byte-identical] placement-dependent (the helper calls).
static unsigned int VecReserve32(DWORD *vec, unsigned int count)
{
    if (count > 0x7FFFFFFu)
        VecTooLongThrow();
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) >> 5) : 0;
    if (capUsed >= count)
        return capUsed;
    DWORD *nb = (DWORD *)VecAlloc32(count);
    DWORD end = vec[4];
    if (begin > end)
        F3InvalidParam();
    if (begin > end)
        F3InvalidParam();                   // the original repeats the guard
    VecCopy32((void *)begin, (void *)end, nb);
    unsigned int oldUsed = (vec[4] - vec[3]) >> 5;
    if (vec[3] != 0)
        LHFree((void *)vec[3]);
    vec[4] = (DWORD)nb + 32 * oldUsed;
    vec[3] = (DWORD)nb;
    vec[5] = (DWORD)nb + 32 * count;
    return oldUsed;
}

//  VecInsert32  (sub_18085A0) -- the 32-byte insert core: thiscall +
//  `retn 10h` (the vector block in ECX, 4 stack args), declared
//  object-first; the original's first stack arg (the tag) is dead.  Inserts
//  `count` copies of *src at the element position `pos`.  [NOT byte-identical]
//  placement-dependent (the helper calls).
static void VecInsert32(DWORD *vec, DWORD *tag, DWORD pos,
                        unsigned int count, const void *src)
{
    (void)tag;                      // the original's dead first stack arg
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) >> 5) : 0;
    if (count == 0)
        return;
    DWORD end = vec[4];
    unsigned int usedBefore = (end - begin) >> 5;
    if (0x7FFFFFFu - usedBefore < count)
        VecTooLongThrow();
    unsigned int total = usedBefore + count;
    if (capUsed >= total)
    {
        DWORD tmp[8];
        RecordCopy32(tmp, src);
        if ((end - pos) >> 5 >= count)
        {
            vec[4] = (DWORD)VecCopy32((char *)end - 32 * count, (void *)end, (void *)end);
            VecCopy32Rev((void *)pos, (char *)end - 32 * count, (void *)end);
            VecFill32Range((void *)pos, (char *)pos + 32 * count, tmp);
        }
        else
        {
            VecCopy32((void *)pos, (void *)end, (char *)pos + 32 * count);
            VecFill32((void *)vec[4], (int)(count - ((vec[4] - pos) >> 5)), tmp);
            vec[4] += 32 * count;
            VecFill32Range((void *)pos, (char *)vec[4] - 32 * count, tmp);
        }
    }
    else
    {
        unsigned int newCap = (capUsed >> 1) + capUsed;
        if (0x7FFFFFFu - (capUsed >> 1) < capUsed)
            newCap = 0;
        if (newCap < total)
            newCap = total;
        DWORD *nb = (DWORD *)VecAlloc32(newCap);
        unsigned int posIdx = (pos - begin) >> 5;
        VecFill32((char *)nb + 32 * posIdx, (int)count, src);
        VecCopy32((void *)vec[3], (void *)pos, nb);
        VecCopy32((void *)pos, (void *)vec[4], (char *)nb + 32 * (count + posIdx));
        DWORD oldBegin = vec[3];
        unsigned int newUsed = ((vec[4] - oldBegin) >> 5) + count;
        if (oldBegin != 0)
            LHFree((void *)oldBegin);
        vec[3] = (DWORD)nb;
        vec[4] = (DWORD)nb + 32 * newUsed;
        vec[5] = (DWORD)nb + 32 * newCap;
    }
}

//  VecGrow32  (sub_1808BE0) -- the 32-byte _Grow wrapper: the existing-
//  count computation + the guards, the single-record insert at `pos`, and
//  the {descriptor, new cursor} out pair.  The out pair is unused.
//  [NOT byte-identical] placement-dependent (the VecInsert32 call).
static void *VecGrow32(DWORD *vec, DWORD **a2, DWORD *tag,
                       DWORD pos, const void *src)
{
    DWORD begin = vec[3];
    int v7;
    if (((vec[4] - begin) >> 5) != 0)
    {
        if (begin > vec[4])
            F3InvalidParam();
        if (tag == 0 || tag != (DWORD *)vec[0])
            F3InvalidParam();
        v7 = ((int)pos - (int)begin) >> 5;
    }
    else
        v7 = 0;
    VecInsert32(vec, tag, pos, 1, src);
    DWORD newBegin = vec[3];
    if (newBegin > vec[4])
        F3InvalidParam();
    DWORD *desc = (DWORD *)vec[0];
    if (desc == 0)
        F3InvalidParam();
    DWORD *hdr = (DWORD *)desc[0];
    DWORD newCur = newBegin + 32 * v7;
    if (newCur > hdr[4] || newCur < hdr[3])
        F3InvalidParam();
    a2[1] = (DWORD *)newCur;
    a2[0] = desc;
    return a2;
}

//  VecPush32  (sub_1808F30) -- push_back the 32-byte record: the in-place
//  VecFill32(1) copy + the end advance when the capacity suffices, the
//  VecGrow32 insert otherwise.  [NOT byte-identical] placement-dependent.
static unsigned int VecPush32(DWORD *vec, const DWORD *rec)
{
    DWORD begin = vec[3];
    unsigned int capUsed = begin ? ((vec[5] - begin) >> 5) : 0;
    DWORD end = vec[4];
    unsigned int used = (end - begin) >> 5;
    if (used >= capUsed)
    {
        if (begin > end)
            F3InvalidParam();
        DWORD *pair[2];
        VecGrow32(vec, pair, (DWORD *)vec[0], end, rec);
        return used;
    }
    VecFill32((void *)end, 1, rec);
    vec[4] = end + 32;
    return used;
}

// ---- the stream-read helpers (sub_4C5DA0 / sub_17DFFE0 / sub_18A6D40) ----

//  Swap8Bytes  (sub_4C67F0) -- the 8-byte rearrange of the decoded record:
//  [0..3] = old [7,6,5,4], [4..7] = old [3,1,2,0] (the original's exact
//  byte mapping -- not a plain reversal).  Returns the block.
static void *Swap8Bytes(void *p)
{
    BYTE *b = (BYTE *)p;
    BYTE b0 = b[0], b1 = b[1], b2 = b[2], b3 = b[3];
    BYTE b4 = b[4], b5 = b[5], b6 = b[6], b7 = b[7];
    b[0] = b7; b[1] = b6; b[2] = b5; b[3] = b4;
    b[4] = b3; b[5] = b1; b[6] = b2; b[7] = b0;
    return p;
}

//  StreamReadWord8  (sub_4C5DA0, 0x4C5DA0 - 0x4C5E01, 97 B) -- the 8-byte
//  stream decode over the {stream, flagA, flagB} header block (the same block
//  StreamReadByteFlag / StreamReadUnits / ObjectFlagCodec read): the +0x00 word
//  is the wrapped stream object and that stream's vtable slot 3 (offset 0x0C)
//  is the `{void *data; unsigned int copyKind}` read, dispatched thiscall with
//  the {buffer, 0} descriptor and the 8-byte count.  The +0x05 flag byte then
//  picks the post-read byte order: set -> the Swap8Bytes rearrange of the
//  8-byte block (the big-endian decode), clear -> the block is left as read.
//  Both paths return (result == 0), i.e. the read succeeded; the callers store
//  that back into the +0x04 gate byte, which is what makes the read
//  read-once (see sub_1_4C2E00 / sub_1_4C3EA0 and the BankEntry decode at
//  sub_1_1804D50 -- each decode step is `if (hdr->flagA) hdr->flagA =
//  StreamReadWord8(hdr, &slot);`).
//  [NOT byte-identical] placement-dependent: the E8 call to Swap8Bytes
//  (0x4C67F0) is placement-dependent, and the original builds the descriptor
//  inside its own `sub esp, 8` scratch (pushing the 8-byte count before the
//  flag branch) while the flag test is a `jz` over a duplicated dispatch --
//  the same read/swap behaviour is expressed here with one dispatch.
static int StreamReadWord8(DWORD *obj, int *buffer)
{
    void  *desc[2];
    BYTE  *o = (BYTE *)obj;
    void  *stream = *(void **)o;            // +0x00 the wrapped stream (the thiscall `this`)
    bool   swap = (o[5] != 0);              // +0x05 -- the Swap8Bytes byte-order flag
    desc[0] = buffer;
    desc[1] = 0;                            // the byte memcpy_s copy thunk
    int result = ((int (WINAPI *)(void *, void **, unsigned int))
                  F3_VT(stream)[3])(stream, desc, 8);
    if (swap)
        Swap8Bytes((void *)buffer);
    return result == 0;
}

//  StreamReadUnits  (sub_17DE990, 0x17DE990 - 0x17DEA0E, 126 B) -- the stream
//  unit read over the {stream, flagA, flagB} header block (the same block
//  StreamReadByteFlag / ObjectFlagCodec read): the +0x00 word is the wrapped
//  stream object (the LHVFS::CBasicUncachedStream BankStreamCtor builds over
//  the memory file, or the CCompressingStream BankFsStreamExpand wraps it in)
//  and that stream's vtable slot 3 (offset 0x0C) is the
//  `{void *data; unsigned int copyKind}` read.  When the +0x05 flag byte is
//  set the units are read one at a time -- `count` single-unit dispatches,
//  each into the destination advanced by one byte -- and 1 is reported
//  unconditionally (the per-unit result is discarded); otherwise a single
//  dispatch of the whole `count` and (result == 0) is returned.
//  [BYTE-IDENTICAL] -- no E8 calls / no E9 jumps / no 0F 8x long conditionals
//  / no high-VA globals (both vt[3] dispatches are the indirect `call eax` /
//  `call edx` through the stream's own vtable), so the body is the original's
//  exact instruction sequence: the prologue (sub esp,8 / push ebp /
//  mov ebp,ecx / cmp byte ptr [ebp+5],0 / jz), the per-unit loop (push esi /
//  mov esi,[esp+0x18] / push edi / mov edi,[esp+0x18] / test esi,esi / jz /
//  lea ebx,[ebx+0] -- the original's 6-byte no-op -- then per unit mov
//  ecx,[ebp+0] / mov [esp+0Ch],edi / mov dword ptr [esp+10h],0 / mov
//  eax,[ecx] / mov eax,[eax+0Ch] / push 1 / lea edx,[esp+10h] / push edx /
//  dec esi / call eax / inc edi / test esi,esi / jnz) and its epilogue
//  (pop edi / pop esi / mov al,1 / pop ebp / add esp,8 / retn 8), plus the
//  single-dispatch tail (mov ecx,[esp+10h] / mov eax,[esp+14h] /
//  mov [esp+4],ecx / mov ecx,[ebp+0] / push eax / mov dword ptr [esp+0Ch],0 /
//  mov edx,[ecx] / mov edx,[edx+0Ch] / lea eax,[esp+8] / push eax / call edx /
//  neg eax / sbb eax,eax / inc eax / pop ebp / add esp,8 / retn 8), emitted as
//  naked asm so it matches the original 126 bytes exactly.
//
//  int StreamReadUnits(void *obj, void *buf, int count)   -- thiscall +
//  `retn 8`: the header block in ECX, the destination buffer and the unit
//  count on the stack, the callee cleaning both.  Call it through the
//  F3StreamReadUnitsFn thiscall typedef (the BankEntryRecordRead call site
//  does exactly that: it pushes the header pointer itself as the unit count).
typedef int (__thiscall *F3StreamReadUnitsFn)(void *obj, void *buf, int count);

static __declspec(naked) int StreamReadUnits(void *obj)
{
    __asm
    {
        sub     esp, 8
        push    ebp
        mov     ebp, ecx                      // ebp = obj (the {stream, flagA, flagB} block)
        cmp     byte ptr [ebp+5], 0           // the +0x05 per-unit flag byte
        jz      short f3_sru_single           // clear -> the whole-count dispatch
        push    esi
        mov     esi, [esp+0x18]               // arg1 -- the unit count
        push    edi
        mov     edi, [esp+0x18]               // arg0 -- the destination buffer
        test    esi, esi
        jz      short f3_sru_done             // no units -> the success tail
    f3_sru_head:
        //  the original's 6-byte `lea ebx,[ebx+0]` (8D 9B 00000000) no-op --
        //  emitted raw through _emit so MASM cannot fold it to the 2-byte
        //  8D 1B form (`lea ebx,[ebx]`), which would shift both short jumps.
        _emit   8Dh
        _emit   9Bh
        _emit   0
        _emit   0
        _emit   0
        _emit   0
    f3_sru_body:                              // the loop-back target
        mov     ecx, [ebp+0]                  // ecx = the +0x00 stream object
        mov     dword ptr [esp+0xc], edi      // desc[0] = the destination
        mov     dword ptr [esp+0x10], 0       // desc[1] = 0 (the byte copy thunk)
        mov     eax, [ecx]
        mov     eax, [eax+0ch]                // the stream's vt[3] read
        push    1                             // one unit
        lea     edx, [esp+0x10]               // &desc
        push    edx
        dec     esi
        call    eax                           // the stream's vt[3] (thiscall)
        inc     edi                           // the buffer advances one byte per unit
        test    esi, esi
        jnz     short f3_sru_body
    f3_sru_done:
        pop     edi
        pop     esi
        mov     al, 1                         // the per-unit path always reports success
        pop     ebp
        add     esp, 8
        retn    8
    f3_sru_single:
        mov     ecx, [esp+0x10]               // arg0 -- the destination buffer
        mov     eax, [esp+0x14]               // arg1 -- the unit count
        mov     dword ptr [esp+4], ecx        // desc[0] = the buffer
        mov     ecx, [ebp+0]                  // ecx = the +0x00 stream object
        push    eax                           // the count
        mov     dword ptr [esp+0xc], 0        // desc[1] = 0 (the byte copy thunk)
        mov     edx, [ecx]
        mov     edx, [edx+0ch]                // the stream's vt[3] read
        lea     eax, [esp+8]                  // &desc
        push    eax
        call    edx                           // the stream's vt[3] (thiscall)
        neg     eax
        sbb     eax, eax
        inc     eax                           // (result == 0)
        pop     ebp
        add     esp, 8
        retn    8
    }
}

//  BankEntryRecordRead  (sub_17DFFE0) -- decode one bank-entry name record
//  over the clone header block: the flagA re-check through ObjectFlagCodec
//  (the buffer = the caller's a1 slot), then the append-fill (n > len) /
//  erase (n <= len) pair over the F3AString record with n = (block - 1),
//  then the StreamReadUnits pass over the record's buffer.  Returns the
//  flagA byte.  stdcall + `retn 8` in the original; declared two-arg.
//  [NOT byte-identical] placement-dependent (the helper calls).
static int BankEntryRecordRead(void **hdr, F3AString *rec)
{
    BYTE *h = (BYTE *)hdr;
    if (h[4] != 0)
        h[4] = (BYTE)ObjectFlagCodec((DWORD *)hdr, (int *)&hdr);
    unsigned int n = (unsigned int)hdr - 1;
    unsigned int len = rec->len;
    if (n > len)
        AStringAppendFill(rec, n - len, 0);
    else
        AStringErase(rec, n, 0xFFFFFFFFu);
    const char *src = (rec->cap < 16) ? (const char *)rec->u.buf
                                      : (const char *)rec->u.ptr;
    //  the thiscall dispatch (the header block in ECX, the buffer and the
    //  unit count on the stack) -- exactly the original's call site, which
    //  pushes the header pointer itself as the unit count.
    ((F3StreamReadUnitsFn)StreamReadUnits)(hdr, (void *)src, (int)hdr);
    return h[4];
}

//  StreamReadByteFlag  (sub_4C7220, 0x4C7220 - 0x4C7283) -- the 1-byte
//  stream read over the {stream, flagA, flagB} header block: when the +0x04
//  flag byte is set, dispatch the +0x00 stream's vt[3] read with the
//  {&out, 0} descriptor and the 1-byte count, store (result == 0) back into
//  the +0x04 byte and return the read byte (0 when the flag is clear or the
//  read wrote nothing).  The +0x05 flag byte only picks which stack slot the
//  original builds the descriptor in (var_1C against var_14), so it carries
//  no behaviour.  The stream is the LHVFS::CBasicUncachedStream BankStreamCtor
//  builds over the memory file, so vt[3] forwards into MemoryFileRead.
//  [NOT byte-identical] placement-dependent (the `__security_cookie`
//  prologue / epilogue + the indirect vt[3] dispatch).
static char StreamReadByteFlag(void *obj)
{
    char  BankReadDesc[2];                  // the {void *data; unsigned kind} pair
    char  out = 0;
    BYTE *o = (BYTE *)obj;
    if (o[4] != 0)
    {
        void **desc = (void **)BankReadDesc;
        void  *stream = *(void **)o;        // +0x00 the wrapped stream (the thiscall `this`)
        desc[0] = &out;
        desc[1] = 0;                        // the byte memcpy_s copy thunk
        int result = ((int (WINAPI *)(void *, void **, unsigned int))
                      F3_VT(stream)[3])(stream, desc, 1);
        o[4] = (BYTE)(result == 0);
    }
    return out;
}

//  CompressingStreamCtor  (sub_18A6720) -- construct the 120-byte
//  LHVFS::CCompressingStream over an already-allocated block: the
//  CAddRelQueryImp<IFileStream,...> vftable then the CCompressingStream
//  vftable, hold + AddRef the source stream, the mode / buffer-size words,
//  the embedded CZlibCompressor vftable + the ZlibAllocCb / ZlibFreeCb
//  callbacks, the closed-state byte and the LHAlloc'd buffer (a second
//  buffer for the mode == 1 inflate path).  Returns the block.
//  [NOT byte-identical] placement-dependent (the vftable addresses + the
//  AddRef / LHAlloc calls).
static void *CompressingStreamCtor(void *src, unsigned int bufSize,
                                   void *block, int mode)
{
    DWORD *o = (DWORD *)block;
    o[0] = 0x01AF5B9C;    // CAddRelQueryImp<IFileStream,CNULLCompose,CNULLCompose,CNULLCompose>::`vftable'
    o[1] = 0;
    o[0] = 0x01BF7970;    // LHVFS::CCompressingStream::`vftable'
    o[2] = (DWORD)src;
    if (src != 0)
        BankEntryAddRef(src);
    o[3] = (DWORD)mode;
    o[5] = bufSize;
    o[6] = 0;
    o[7] = 0;
    o[8] = bufSize;
    o[9] = 0;
    o[10] = 0;
    o[11] = 0;
    o[12] = 0x01BF7A40;   // LHCompression::CZlibCompressor::`vftable'
    o[13] = 0;
    o[22] = (DWORD)ZlibAllocCb;
    o[23] = (DWORD)ZlibFreeCb;
    o[24] = 0;
    ((BYTE *)block)[112] = 0;
    o[4] = (DWORD)LHAlloc(bufSize);
    if (mode == 1)
        o[7] = (DWORD)LHAlloc(bufSize);
    return block;
}

//  BankFsStreamExpand  (sub_18A6D40) -- the stream expand: over the source
//  stream and the buffer size / mode, null the out slot for a null stream;
//  the mode == 1 path queries the 64-bit size (the vt[6] slot), AddRefs the
//  stream, builds the self-ref block + the header block, reads the two
//  magic bytes (StreamReadByteFlag) and seeks to the end (the vt[5] slot):
//  the gzip magic (0x1F 0x8B) falls through to the compressing-stream build,
//  anything else stores the stream itself (AddRef'd) and releases the
//  self-ref block.  The mode != 1 path (the clone ctor's 0-mode call) goes
//  straight to the build: LHAlloc(120) + CompressingStreamCtor, stored into
//  the out slot with an AddRef.  Returns the out slot.
//  [NOT byte-identical] placement-dependent (the E8 calls + the vtable
//  dispatches + the __security_cookie prologue).
static void *BankFsStreamExpand(void **out, void *stream,
                                unsigned int bufSize, int mode)
{
    if (stream == 0)
    {
        *out = 0;
        return out;
    }
    if (mode == 1)
    {
        // the size query (the vt[6] slot -- thiscall, the stream in ECX)
        DWORD *p = *(DWORD **)stream;
        int sizeLo = ((int (WINAPI *)(void *))p[6])(stream);
        int sizeHi = 0;                     // the high word (the original's edx -- not captured)
        BankEntryAddRef(stream);
        // the header block {stream, flagA, flagB} with the 32-byte self-ref
        // block embedded at +0x08 (the original's var_2C / var_24 pair)
        struct BankExpandHeader
        {
            void  *stream;     // +0x00 (var_2C)
            BYTE   flagA;      // +0x04 (var_28)
            BYTE   flagB;      // +0x05 (var_29)
            BYTE   pad;
            DWORD  selfref[8]; // +0x08 (var_24) -- the self-ref block
        } hdr;
        memset(&hdr, 0, sizeof(hdr));
        hdr.stream = stream;
        hdr.flagA = 1;
        hdr.flagB = 1;                      // set before the first read, as in the original (var_29)
        void *cell = LHAlloc(4);
        if (cell != 0)
            *(void **)cell = &hdr.selfref[0];
        else
            cell = 0;
        hdr.selfref[0] = (DWORD)cell;
        SelfRefBlockInit(hdr.selfref);      // sub_4C74F0
        char b1 = StreamReadByteFlag(&hdr);
        char b2 = StreamReadByteFlag(&hdr);
        // the seek-to-end (the vt[5] slot -- thiscall, the stream in ECX)
        ((void (WINAPI *)(void *, int, int, int))p[5])(stream, sizeLo, sizeHi, 0);
        if (b1 == 0x1F && (BYTE)b2 == 0x8B)
        {
            BankHeaderBlockFree(&hdr);      // the gzip path: tear the header down, then build
        }
        else
        {
            *out = stream;
            BankEntryAddRef(stream);
            SelfRefCollectionIterate(hdr.selfref);
            if (hdr.stream != 0)
                BankEntryRelease(hdr.stream);
            return out;
        }
    }
    // the compressing-stream build (mode != 1, or the gzip magic)
    {
        void *block = LHAlloc(120);
        void *result = 0;
        if (block != 0)
            result = CompressingStreamCtor(stream, bufSize, block, mode);
        *out = result;
        if (result != 0)
            BankEntryAddRef(result);
    }
    return out;
}

//  the clone header block: the +0x00 stream object (v39) + the +0x04 /
//  +0x05 flag bytes (v40 / v41) the ObjectFlagCodec / SubNodePayloadSync /
//  BankEntryRecordRead family reads and rewrites through fixed offsets.
typedef struct BankCloneHeader
{
    void  *stream;     // +0x00 (v39)
    BYTE   flagA;      // +0x04 (v40) -- the running decode-flag byte
    BYTE   flagB;      // +0x05 (v41) -- the byte-swap flag (always 1 here)
} BankCloneHeader;

//  the 24-byte self-ref / record-vector block init (the ctor's five +0x60 /
//  +0x78 / +0x90 / +0xA8 / +0xC0 blocks): LHAlloc(4) the 4-byte wrapper
//  cell, the cell's +0x00 word points back at the block (0 on allocation
//  failure), the block's +0x00 word holds the cell and the +0x0C / +0x10 /
//  +0x14 words (the vector's begin / end / capacity-end slots) zero.  The
//  +0x04 / +0x08 words are left untouched, exactly as the original.
//  [NOT byte-identical] placement-dependent (the LHAlloc call).
static void BankSelfRefBlockInit(void *block)
{
    DWORD *b = (DWORD *)block;
    void *cell = LHAlloc(4);
    if (cell != 0)
        *(void **)cell = block;
    else
        cell = 0;
    b[0] = (DWORD)cell;
    b[3] = 0;
    b[4] = 0;
    b[5] = 0;
}

//  VecBlockFree28A  (sub_17E1250, 0x17E1260 - 0x17E12AD) -- the 28-byte
//  F3AString name-vector block teardown: VecFree28A the [begin, end) record
//  range, free the record buffer, zero the +0x0C / +0x10 / +0x14 begin /
//  end / capacity-end slots and free the self-ref cell (+0x00).  thiscall in
//  the original (the vector block in ECX); declared object-first.  The two
//  dead stack args at the VecFree28A call site are dropped.  [NOT
//  byte-identical] placement-dependent (the VecFree28A / LHFree calls).
static void VecBlockFree28A(DWORD *vec)
{
    if (vec[3] != 0)
    {
        VecFree28A((void *)vec[3], (void *)vec[4]);
        LHFree((void *)vec[3]);
    }
    void *cell = (void *)vec[0];
    vec[3] = 0;
    vec[4] = 0;
    vec[5] = 0;
    LHFree(cell);
}

//  VecBlockFree28B  (sub_18096E0, 0x18096F0 - 0x180973D) -- the 28-byte
//  payload-record vector block teardown: the VecBlockFree28A twin over
//  VecFree28B.  thiscall in the original (the vector block in ECX);
//  declared object-first; the two dead stack args at the VecFree28B call
//  site are dropped.  [NOT byte-identical] placement-dependent (the
//  VecFree28B / LHFree calls).
static void VecBlockFree28B(DWORD *vec)
{
    if (vec[3] != 0)
    {
        VecFree28B((void *)vec[3], (void *)vec[4]);
        LHFree((void *)vec[3]);
    }
    void *cell = (void *)vec[0];
    vec[3] = 0;
    vec[4] = 0;
    vec[5] = 0;
    LHFree(cell);
}

//  BankFileSystemDtor  (sub_1804C30, 0x1804C40 - 0x1804D4C, 268 B) -- the
//  LHVFS::CBankFileSystem destructor over the 220-byte block (the only
//  caller is the sub_18099E0 scalar-deleting-dtor wrapper, which follows it
//  with the flag-gated LHFree): store the CBankFileSystem (0x1BC8228) vftable,
//  tear down the five self-ref / record-vector blocks in address order -- the
//  +0xC0 / +0xA8 / +0x60 plain blocks (free the +0x0C begin buffer, zero the
//  +0x0C / +0x10 / +0x14 slots, free the +0x00 self-ref cell) and the +0x90 /
//  +0x78 heap-record blocks through VecBlockFree28A / VecBlockFree28B --
//  DeleteCriticalSection the +0x48 section, Release the +0x40 / +0x3C / +0x38
//  references (the vt[2] dispatches; +0x38 / +0x3C are the ctor's AddRef'd
//  memory file / sub-file), reset the +0x08 name string to the empty SSO
//  layout (the cap >= 8 heap-buffer free, len 0 / cap 7 / buf[0] = 0) and
//  finish on the composed CAddRelQueryImp<IFileSystem,...> (0x1BC814C) base
//  vftable.  [NOT byte-identical] placement-dependent (the E8 calls + the
//  vtable refs).
static void BankFileSystemDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;

    o[0] = 0x01BC8228;    // LHVFS::CBankFileSystem::`vftable'

    //  the +0xC0 block: the +0xCC record buffer, the cell, the cursor reset
    if (o[0x33] != 0)
        LHFree((void *)o[0x33]);
    o[0x33] = 0;
    o[0x34] = 0;
    o[0x35] = 0;
    LHFree((void *)o[0x30]);

    //  the +0xA8 block (the same shape)
    if (o[0x2D] != 0)
        LHFree((void *)o[0x2D]);
    o[0x2D] = 0;
    o[0x2E] = 0;
    o[0x2F] = 0;
    LHFree((void *)o[0x2A]);

    //  the +0x90 name-vector block + the +0x78 payload-vector block
    VecBlockFree28A(o + 0x24);
    VecBlockFree28B(o + 0x1E);

    //  the +0x60 index-vector block
    if (o[0x1B] != 0)
        LHFree((void *)o[0x1B]);
    o[0x1B] = 0;
    o[0x1C] = 0;
    o[0x1D] = 0;
    LHFree((void *)o[0x18]);

    //  the +0x48 critical section + the three held references
    DeleteCriticalSection((CRITICAL_SECTION *)((char *)obj + 0x48));
    BankEntryRelease((void *)o[0x10]);    // +0x40
    BankEntryRelease((void *)o[0x0F]);    // +0x3C (the ctor's sub-file)
    BankEntryRelease((void *)o[0x0E]);    // +0x38 (the ctor's memory file)

    //  the +0x08 name string: the SSO reset
    F3WString *name = (F3WString *)((char *)obj + 8);
    if (name->cap >= 8)
        LHFree((void *)name->u.ptr);
    name->len = 0;
    name->cap = 7;
    ((WORD *)&name->u)[0] = 0;

    o[0] = 0x01BC814C;    // CAddRelQueryImp<IFileSystem,CNULLCompose,CNULLCompose,CNULLCompose>::`vftable'
}

//  BankFileSystemClone  (sub_1804D40, 0x1804D50 - 0x18053CB, 1,655 B) --
//  the LHVFS::CBankFileSystem constructor over the caller's LHAlloc(220)
//  block: install the CAddRelQueryImp<IFileSystem,...> + CBankFileSystem
//  vftables, wide-assign the +0x08 name string from the path (copying the
//  source's e1 / e2 cache words), copy the three header words (+0x2C ..
//  +0x34) and hold + AddRef the memory file (+0x38) and the sub-file
//  (+0x3C), InitializeCriticalSection the +0x48 section, build the five
//  24-byte self-ref / record-vector blocks (+0x60 / 0x78 / 0x90 / 0xA8 /
//  0xC0) and null +0xD8.  Then -- over the stream (BankStreamCtor over the
//  memory file, wrapped in the BankFsStreamExpand compressing stream when
//  the +0x30 mode word is not 1) -- the SelfWrapperInit self-ref block, the
//  flag-word decodes (ObjectFlagCodec over the +0xD8 slot when the mode is
//  4, then the entry count), the four vector reserves (the 12-byte index,
//  the +0x34-gated 28-byte payload vector, the mode-2 28-byte name vector
//  and the mode-4 32-byte vector), the per-entry decode loop (the offset /
//  count words, the SubNodePayloadSync payload block + the 28-byte payload
//  push, the 12-byte index push) and -- in mode 2 -- the per-entry name
//  record decode (BankEntryRecordRead + the VecPush28A name push, the
//  F3WStringFromAnsi wide-name build + hash, and the mode-4 8-word
//  StreamReadWord8 / ObjectFlagCodec decode + the VecPush32 push).  The
//  teardown releases the self-ref block and the three stream references.
//  Returns the (already-allocated) block, exactly as the real ctor returns
//  `this`.  [NOT byte-identical] placement-dependent (the E8 calls + the
//  vtable dispatches + the __security_cookie prologue).
static void *BankFileSystemClone(void *obj, DWORD *words, void *memFile,
                                 void *subFile, int mode, F3WString *path)
{
    DWORD *o = (DWORD *)obj;

    //  the vftable pair + the +0x04 zero (the original's two-step install)
    o[0] = 0x1BC814C;     // CAddRelQueryImp<IFileSystem,CNULLCompose,CNULLCompose,CNULLCompose>::`vftable'
    o[1] = 0;
    o[0] = 0x01BC8228;    // LHVFS::CBankFileSystem::`vftable'

    //  the +0x08 wide-name string: the SSO reset, the whole-range assign
    //  from the path, then the source's e1 / e2 cache words.
    F3WString *name = (F3WString *)((char *)obj + 8);
    name->len = 0;
    name->cap = 7;
    ((WORD *)&name->u)[0] = 0;
    SpeechBankWideAssign(name, path, 0, 0xFFFFFFFFu);
    name->e1 = path->e1;
    name->e2 = path->e2;

    //  the header words (+0x2C .. +0x34) + the held references
    o[11] = words[0];                     // +0x2C (a2[0])
    o[12] = words[1];                     // +0x30 (a2[1]) -- the mode word
    o[13] = words[2];                     // +0x34 (a2[2]) -- the payload gate
    o[14] = (DWORD)memFile;               // +0x38 (a3)
    if (memFile != 0)
        BankEntryAddRef(memFile);
    o[15] = (DWORD)subFile;               // +0x3C (a4)
    if (subFile != 0)
        BankEntryAddRef(subFile);
    o[16] = 0;                            // +0x40

    //  the +0x48 critical section (the unknown_libname_2585 init)
    InitializeCriticalSection((CRITICAL_SECTION *)((char *)obj + 0x48));

    //  the five 24-byte self-ref / record-vector blocks + the +0xD8 zero
    BankSelfRefBlockInit((char *)obj + 0x60);
    BankSelfRefBlockInit((char *)obj + 0x78);
    BankSelfRefBlockInit((char *)obj + 0x90);
    BankSelfRefBlockInit((char *)obj + 0xA8);
    BankSelfRefBlockInit((char *)obj + 0xC0);
    o[54] = 0;                            // +0xD8

    //  the stream block: BankStreamCtor over the memory file; the null
    //  memory file / the allocation failure tear down through the bare
    //  var_A4 release (the original's early-exit tail).
    void *streamBlock = 0;                // v43 (var_A4)
    void *streamObj = 0;                  // v37 (var_D4)
    if (memFile != 0)
    {
        void *blk = LHAlloc(0x20);
        if (blk != 0)
            streamObj = BankStreamCtor(blk, memFile);
        else
            streamObj = 0;
        streamBlock = streamObj;
        if (streamObj == 0)
            streamBlock = 0;
    }
    if (streamBlock == 0)
    {
        BankEntryRelease(streamBlock);
        return obj;
    }
    BankEntryAddRef(streamBlock);

    //  the slot resolution: the mode-1 path keeps the stream block; every
    //  other mode wraps it in the BankFsStreamExpand compressing stream.
    int slotFlag = 0;
    int expandOut = 0;                    // v49 (var_88)
    void **slot;
    if (o[12] == 1)
        slot = &streamObj;
    else
    {
        slotFlag = 1;
        slot = (void **)BankFsStreamExpand((void **)&expandOut, streamBlock, 0x10000, 0);
    }
    void *v21 = *slot;
    streamObj = v21;                      // v37 = v21
    if (v21 != 0)
        BankEntryAddRef(v21);
    if (slotFlag && expandOut != 0)
        BankEntryRelease((void *)expandOut);
    void *v39 = v21;
    if (v21 != 0)
        BankEntryAddRef(v21);

    //  the self-ref block (v42) + the flag bytes + the header decodes
    DWORD selfref[8];
    BankCloneHeader hdr;
    hdr.stream = v39;
    hdr.flagA = 1;
    SelfWrapperInit(selfref);
    hdr.flagB = 1;
    int word48 = 0;
    if (o[12] == 4)
    {
        if (hdr.flagA)
            hdr.flagA = (BYTE)ObjectFlagCodec((DWORD *)&hdr, &word48);
        o[54] = (DWORD)word48;            // +0xD8
    }
    int word50 = 0;
    if (hdr.flagA)
        hdr.flagA = (BYTE)ObjectFlagCodec((DWORD *)&hdr, &word50);
    unsigned int count = (unsigned int)word50;

    //  the four vector reserves
    VecReserve12((DWORD *)((char *)obj + 0x60), count);
    if (words[2] != 0)
        VecReserve28B((DWORD *)((char *)obj + 0x78), count);

    //  the per-entry decode loop
    if (count > 0)
    {
        for (unsigned int i = count;; )
        {
            int v44 = 0, v45 = 0, v46 = 0, v47 = 0;
            if (hdr.flagA)
                hdr.flagA = (BYTE)ObjectFlagCodec((DWORD *)&hdr, &v44);
            BYTE keep = 1;                        // the v34 high byte
            if (mode != 2)
                keep = (v44 != 0) ? 1 : 0;
            v45 = v44;
            v46 = 0;
            v47 = 0;
            if (hdr.flagA)
            {
                hdr.flagA = (BYTE)ObjectFlagCodec((DWORD *)&hdr, &v46);
                if (hdr.flagA)
                    hdr.flagA = (BYTE)ObjectFlagCodec((DWORD *)&hdr, &v47);
            }
            if (o[13] != 0)
            {
                // the 28-byte payload record {v51, the 24-byte payload block}
                struct PayloadRecord
                {
                    DWORD word;         // v51 (var_80)
                    DWORD cell;         // the self-ref cell (var_7C)
                    DWORD pad0, pad1;   // the untouched +0x04 / +0x08 words
                    DWORD begin, end, cap;   // v53 / v54 / v55
                } prec;
                prec.word = (DWORD)v47;
                void *cell = LHAlloc(4);
                if (cell != 0)
                    *(void **)cell = &prec.cell;
                else
                    cell = 0;
                prec.cell = (DWORD)cell;
                prec.begin = 0;
                prec.end = 0;
                prec.cap = 0;
                if (hdr.flagA)
                {
                    hdr.flagA = (BYTE)ObjectFlagCodec((DWORD *)&hdr, &v47);
                    if (hdr.flagA)
                        hdr.flagA = (BYTE)SubNodePayloadSync((DWORD *)&hdr,
                                                             (DWORD *)&prec.cell);
                }
                if (keep)
                    VecPush28C((DWORD *)((char *)obj + 0x78), (DWORD *)&prec);
                if (prec.begin != 0)
                    LHFree((void *)prec.begin);
                prec.begin = 0;
                prec.end = 0;
                prec.cap = 0;
                LHFree((void *)prec.cell);
            }
            if (keep)
                VecPush12((DWORD *)((char *)obj + 0x60), (DWORD *)&v45);
            if (--i == 0)
                break;
        }
    }

    //  the mode-2 name-record section
    if (mode == 2)
    {
        VecReserve28A((DWORD *)((char *)obj + 0x90), count);
        if (o[12] == 4)
            VecReserve32((DWORD *)((char *)obj + 0xA8), count);
        // the name record: the F3AString SSO reset (the original leaves the
        // d0 word uninitialized -- zeroed here)
        F3AString rec;
        rec.d0 = 0;
        rec.len = 0;
        rec.cap = 15;
        rec.u.buf[0] = 0;
        if (count > 0)
        {
            for (unsigned int i = count;; )
            {
                rec.u.buf[0] = 0;        // the loop-head reset
                if (hdr.flagA)
                    hdr.flagA = (BYTE)BankEntryRecordRead((void **)&hdr, &rec);
                VecPush28A((DWORD *)((char *)obj + 0x90), &rec);
                // the wide-name build + the cached hash + the buffer free
                F3WString wide;
                const char *srcA = (rec.cap < 16) ? (const char *)rec.u.buf
                                                  : (const char *)rec.u.ptr;
                F3WStringFromAnsi(&wide, srcA);
                GetWideStringHash(&wide);
                if (wide.cap >= 8)
                    LHFree((void *)wide.u.ptr);
                if (words[1] == 4)
                {
                    // the 32-byte decode record: two 8-byte StreamReadWord8
                    // slots + three ObjectFlagCodec words (+ the original's
                    // uninitialized +0x1C gap word -- zeroed here)
                    DWORD rec32[8];
                    rec32[0] = rec32[1] = rec32[2] = rec32[3] = 0;
                    rec32[4] = rec32[5] = rec32[6] = 0;
                    rec32[7] = 0;
                    if (hdr.flagA)
                    {
                        hdr.flagA = (BYTE)StreamReadWord8((DWORD *)&hdr, (int *)&rec32[0]);
                        if (hdr.flagA)
                        {
                            hdr.flagA = (BYTE)StreamReadWord8((DWORD *)&hdr, (int *)&rec32[2]);
                            if (hdr.flagA)
                            {
                                hdr.flagA = (BYTE)ObjectFlagCodec((DWORD *)&hdr, (int *)&rec32[4]);
                                if (hdr.flagA)
                                {
                                    hdr.flagA = (BYTE)ObjectFlagCodec((DWORD *)&hdr, (int *)&rec32[5]);
                                    if (hdr.flagA)
                                        hdr.flagA = (BYTE)ObjectFlagCodec((DWORD *)&hdr, (int *)&rec32[6]);
                                }
                            }
                        }
                    }
                    VecPush32((DWORD *)((char *)obj + 0xA8), rec32);
                }
                if (--i == 0)
                    break;
            }
            if (rec.cap >= 16)
                LHFree((void *)rec.u.ptr);
        }
    }

    //  the teardown: the self-ref block release + the three stream
    //  references (the v39 / v37 pair through vt[2], the stream block
    //  unconditionally -- the original's tail).
    SelfRefCollectionIterate(selfref);
    if (v39 != 0)
        BankEntryRelease(v39);
    if (streamObj != 0)
        BankEntryRelease(streamObj);
    BankEntryRelease(streamBlock);
    return obj;
}

//  the 40-byte bank-header block BankFileSystemOpen decodes over: the
//  +0x00 CBasicUncachedStream header object (v59), the +0x04 / +0x05 flag
//  bytes (v60 / v61) that ObjectFlagCodec (the +0x05 gate) and BankFlagRecheck
//  (the +0x04 byte) read/write, and the +0x08 32-byte self-ref block (v62)
//  that SelfWrapperInit builds and BankHeaderBlockFree / SelfRefCollectionIterate
//  release.  The three sub_4C3E60 / ObjectFlagCodec / sub_4B88E0 calls take the
//  block's address and reach these fields through fixed byte offsets.
typedef struct BankOpenHeader
{
    void  *header;        // +0x00 (v59)
    BYTE   flagA;         // +0x04 (v60)
    BYTE   flagB;         // +0x05 (v61)
    BYTE   pad[2];        // +0x06
    DWORD  selfref[8];    // +0x08 (v62) -- the 32-byte self-ref block
} BankOpenHeader;         // 40 bytes


//  BankFileSystemOpen  (sub_1805950, 0x1805950 - 0x1806058)  -- the bank open
//  chain LookupBnk drives: over the file-system object and the entry handle
//  its vt[4] dispatch produced, it guards the entry's vt[7] size (the offset
//  0x1C accessor must report >= 0xC bytes), then -- when the key string's wide
//  hash (GetWideStringHash) is 0 -- builds the "<path>.dat" name (the
//  F3WStringCopyRaw / WideStringConcat pair + FileManifestRecordInit /
//  WideRecordReset) and registers the entry through the file system's vt[4],
//  otherwise re-dispatches the key string itself through vt[4]; opens the
//  memory file (OpenMemoryFile), builds the 32-byte header object over it
//  (BankStreamAlloc), decodes the bank header flag words (ObjectFlagCodec +
//  BankFlagRecheck) against the vt[7] size (the 2 / 3 / 4 range cases), builds
//  the sub-range descriptors (BankRangeAlloc) and clones the CBankFileSystem
//  (BankFileSystemClone) into the caller's out slot through the shared-slot
//  assign (VfsEntrySet).  Returns the out slot.
//  [NOT byte-identical] placement-dependent (the E8 calls + the vtable
//  dispatches + the high-VA heap-table slots).  The clone ctor (sub_1804D50)
//  is implemented (with its full leaf family), so the success path stores the
//  constructed CBankFileSystem block; every other path writes 0, exactly as
//  the original does.
typedef void *(WINAPI *BankFsOpenFn)(void *self, void **out, F3WString *name, int mode);

static void *BankFileSystemOpen(void **out, void *fileSystem, void *entry,
                                F3WString *path, F3WString *key, int flags)
{
    void  *v48 = 0;                 // the open-chain "found" object
    void  *v52 = 0;                 // the vt[4] open out slot / memory-file temp
    void  *v16 = 0;                 // the memory file
    void  *v15 = 0;                 // the merge-released temp
    int    v55 = 0, v56 = 0;        // the decoded bank-header words (offset / count)
    int    v57 = 0;                 // the BankFlagRecheck buffer
    void  *v53 = 0, *v51 = 0;       // the two sub-range descriptors
    void  *v47 = 0;                 // the clone out slot (also a running temp)
    BankOpenHeader hdr;
    memset(&hdr, 0, sizeof(hdr));

    //  guard: the entry's vt[7] size accessor must report >= 0xC bytes.
    if (entry == 0)
    {
        *out = 0;
        return out;
    }
    if (BankEntrySize(entry) < 0xC)
    {
        *out = 0;
        return out;
    }

    //  the open chain: resolve the bank entry through the file system's vt[4]
    //  (the "open" method).  A non-zero key hash re-dispatches the key string
    //  itself; the empty-key case builds the "<path>.dat" manifest record.
    if (GetWideStringHash(key) != 0)
    {
        void *openRet = ((BankFsOpenFn)F3_VT(fileSystem)[4])(fileSystem, &v52, key, 1);
        VfsEntryAssign(&v48, (void **)openRet);
        if (v52 != 0)
            BankEntryRelease(v52);
    }
    else
    {
        const wchar_t *pathData = (path->cap < 8) ? (const wchar_t *)&path->u
                                                  : (const wchar_t *)path->u.ptr;
        F3WString dat, pathStr, concat, recStr, manifest;
        F3WStringCopyRaw(&dat, L".dat");
        F3WStringCopyRaw(&pathStr, pathData);
        WideStringConcat(&concat, &pathStr, &dat);
        WideStringInitCopy(&recStr, &concat);                 // sub_5B2040
        FileManifestRecordInit(&manifest, &recStr, path->e2);
        WideRecordReset(&recStr);
        F3WStringClear(&concat);
        F3WStringClear(&pathStr);
        F3WStringClear(&dat);
        void *openRet = ((BankFsOpenFn)F3_VT(fileSystem)[4])(fileSystem, &v52, &manifest, 1);
        VfsEntryAssign(&v48, (void **)openRet);
        if (v52 != 0)
            BankEntryRelease(v52);
        WideRecordReset(&manifest);
    }

    //  open the memory file: over the found entry directly (v48 != 0), else
    //  over a [0,9) sub-range of the entry.
    if (v48 != 0)
    {
        void *v66 = 0;
        OpenMemoryFile(&v66, entry, 3);
        v15 = v66;
        v16 = v66;
        v52 = v66;
        BankEntryAddRef(v66);
    }
    else
    {
        void *v64 = 0, *v63 = 0;
        BankRangeAlloc(&v64, entry, 0, 9);
        OpenMemoryFile(&v63, v64, 3);
        v16 = v63;
        v52 = v63;
        BankEntryAddRef(v63);
        BankEntryRelease(v63);
        v15 = v64;
    }
    BankEntryRelease(v15);

    //  build the 32-byte CBasicUncachedStream header over the memory file and
    //  wrap it in the self-ref block; decode the bank-header flag words.
    BankStreamAlloc(&v47, v16);
    hdr.header = v47;                       // v59 = v19 = v47
    BankEntryAddRef(hdr.header);
    hdr.flagA = 1;                          // v60 = true
    SelfWrapperInit((DWORD *)&hdr.selfref); // v62
    hdr.flagB = 1;                          // v61 = 1
    BankEntryRelease(v47);
    if (hdr.flagA != 0)
    {
        hdr.flagA = (BYTE)ObjectFlagCodec((DWORD *)&hdr, &v55);
        if (hdr.flagA != 0)
            hdr.flagA = (BYTE)ObjectFlagCodec((DWORD *)&hdr, &v56);
    }
    BankFlagRecheck(&hdr, &v57);            // sub_4C3E60(&v59, v57)

    //  validate the decoded count (v56) and the offset (v55) against the
    //  entry size (the 2 / 3 / 4 range cases).  Every rejected path writes 0
    //  into the out slot and runs the shared header / memory-file teardown.
    if (hdr.flagA == 0 || v56 == 0 || v56 > 4)
        goto fail;
    if (v56 == 2)
    {
        if ((unsigned)v55 >= BankEntrySize(entry))
            goto fail;
        goto success;
    }
    if (v56 == 3)
    {
        if ((unsigned)v55 <= BankEntrySize(entry))
        {
            if ((unsigned)v55 == BankEntrySize(entry))
                goto fail;
            goto success;
        }
        goto fail;
    }
    if (v56 != 4)
        goto fail;                          // v56 == 1
    if (v48 == 0)
        goto fail;

    // ---- success (LABEL_49): build the two sub-range descriptors, then the
    //      CBankFileSystem clone, and store it into the out slot. ----
success:
    {
        void *v54 = 0;
        if (v56 == 3)
        {
            unsigned sz = BankEntrySize(entry);
            void *v27 = BankRangeAlloc(&v47, entry, (unsigned __int64)v55, sz);
            VfsEntryAssign(&v53, (void **)v27);
            BankEntryRelease(v47);
            void *v28 = BankRangeAlloc(&v47, entry, 9, (unsigned __int64)v55);
            VfsEntryAssign(&v51, (void **)v28);
            BankEntryRelease(v47);
        }
        else if (v56 == 4)
        {
            VfsEntryAssign(&v53, &v48);
            void *v28 = BankRangeAlloc(&v47, entry, 9, (unsigned __int64)BankEntrySize(v16));
            VfsEntryAssign(&v51, (void **)v28);
            BankEntryRelease(v47);
        }
        else
        {
            void *v30 = BankRangeAlloc(&v47, entry, 0, (unsigned __int64)v55);
            VfsEntryAssign(&v53, (void **)v30);
            BankEntryRelease(v47);
            unsigned sz = BankEntrySize(entry);
            void *v28 = BankRangeAlloc(&v47, entry, (unsigned __int64)v55, sz);
            VfsEntryAssign(&v51, (void **)v28);
            BankEntryRelease(v47);
        }
        v47 = 0;   // the original nulls the temp slot (v32 = v51) before the third-descriptor reuse

        //  the third descriptor (v56 == 4: a sub-range of the memory file;
        //  otherwise the memory file over v51).
        void *v36 = v53;
        void *v37;
        if (v56 == 4)
        {
            BankRangeAlloc(&v54, v16, 9, (unsigned __int64)BankEntrySize(v16));
            VfsEntrySet(&v47, v54);
            BankEntryRelease(v54);
        }
        else
        {
            OpenMemoryFile(&v54, v51, 3);
            VfsEntrySet(&v47, v54);
            BankEntryRelease(v54);
        }
        v37 = v47;

        if (v53 != 0 && v47 != 0)
        {
            void *v38 = 0;
            v47 = 0;
            if (flags != 0)
            {
                if (flags == 1)
                {
                    void *v65 = 0;
                    OpenMemoryFile(&v54, v53, 3);
                    VfsEntryTake(&v65, v54);
                    BankEntryRelease(v54);
                    void *v42 = LHAlloc(220);
                    void *v43 = v65;
                    void *v44 = 0;
                    if (v42 != 0)
                        v44 = BankFileSystemClone(v42, (DWORD *)&v55, v37, v65, 1, path);
                    VfsEntrySet(&v47, v44);
                    BankEntryRelease(v43);
                    goto label85;
                }
                if (flags != 2)
                    goto label87;
                {
                    void *v39 = LHAlloc(220);
                    void *v40 = 0;
                    if (v39 != 0)
                        v40 = BankFileSystemClone(v39, (DWORD *)&v55, v37, v36, flags, path);
                    VfsEntrySet(&v47, v40);
                }
            }
            else
            {
                void *v39 = LHAlloc(220);
                void *v40 = 0;
                if (v39 != 0)
                    v40 = BankFileSystemClone(v39, (DWORD *)&v55, v37, v36, flags, path);
                VfsEntrySet(&v47, v40);
            }
label85:
            v38 = v47;
            if (v47 != 0)
            {
                VfsEntryAssign((void **)((char *)v47 + 56), &v51);
                *(int *)((char *)v47 + 68) = flags;
                VfsEntryAssign((void **)((char *)v47 + 64), &v53);
            }
label87:
            {
                void *v45 = out;
                VfsEntryMove(out, &v47);          // *out = clone + AddRef
                BankEntryRelease(v38);
                BankEntryRelease(v37);
                BankEntryRelease(v51);
                BankEntryRelease(v36);
                BankHeaderBlockFree(&hdr);
                BankEntryRelease(v52);
                BankEntryRelease(v48);
                return v45;
            }
        }

        //  v53 == 0 || v47 == 0: no clone -- write 0 and tear down.
        *out = 0;
        BankEntryRelease(v37);
        BankEntryRelease(v51);
        BankEntryRelease(v36);
        BankHeaderBlockFree(&hdr);
        BankEntryRelease(v16);
        BankEntryRelease(v48);
        return out;
    }

fail:
    *out = 0;
    BankHeaderBlockFree(&hdr);
    BankEntryRelease(v16);
    BankEntryRelease(v48);
    return out;
}


//  LookupBnk  (sub_1806060, 0x1806060 - 0x180610B)  -- the bank lookup: open
//  `nameBuf` through the query object's vt[4] (the file-system "open" method,
//  thiscall + retn 0Ch -- the same slot the CWin32FileSystem wrapper's
//  Win32FileSystemOpen implements), then drive the bank open chain
//  (BankFileSystemOpen / sub_1805950) over the resulting entry handle with the
//  EMPTY wide string (word_1BDFD50, 0x01BDFD50) as its key, free the key
//  block's heap buffer when its cap >= 8 (the OutBlockDtor idiom), reset the
//  key block to the empty SSO layout, Release the entry handle (its vt[2]) and
//  return the caller's OUT SLOT (never the handle itself -- every call site
//  reads the value back through the slot).  A null query object, or a vt[4]
//  open that yields no entry, writes 0 into the out slot.
//  Note the original passes the address of its OWN a2 argument slot as the
//  vt[4] out slot, so the handle comes back over the query object's parameter
//  (the Win32FileSystemOpen idiom); the query object itself is what reaches
//  BankFileSystemOpen, while the slot afterwards holds the entry.
//  The BankFileSystemOpen chain (sub_1805950 + its ~12 leaf helpers) and the
//  1,655 B CBankFileSystem clone ctor (sub_1804D40, BankFileSystemClone, with
//  its full leaf family) are now implemented, so the success path stores the
//  constructed CBankFileSystem block.
//  [NOT byte-identical] placement-dependent (the E8 calls to sub_5AF180's
//  reset/assign/normalize triple, BankFileSystemOpen and LHFree, the two
//  vtable dispatches, and the high-VA word_1BDFD50 empty wide-string literal).
//  IDA renamed sub_1806060 -> LookupBnk.
extern void *LookupBnk(void *out, void *queryObj, void *nameBuf, int flags)
{
    void **outSlot = (void **)out;

    //  a2 == 0 -> nothing to open through: the out slot is null.
    if (queryObj == 0)
    {
        *outSlot = 0;
        return outSlot;
    }

    //  sub_5AF180 over the empty wide string (word_1BDFD50): build the local
    //  36-byte key block (reset the SSO layout, the wide assign, zero the
    //  +28 / +32 words, the '/' -> '\\' separator pass).  The original leaves
    //  the block's +0 word untouched.
    //  [DEVIATION] built BEFORE the vt[4] dispatch below (the original builds
    //  it after): MSVC 2008 /O2 materialises the &queryObj out slot as a
    //  LOCAL copy placed immediately below this block, and the device's vt[4]
    //  (Win32DeviceHandlerDetach -> ReqBucketMergeAll) re-reads that slot as a
    //  28-byte request bucket -- its gate words (+0x14 head / +0x18 count)
    //  land exactly on key.u.ptr / key.len.  With the block uninitialised at
    //  dispatch time the gate read stale stack words (crash #41: a stale heap
    //  pointer passed the count >= 2 gate and the merge body faulted writing
    //  through the VFS vtable as a list node); initialised here the gate sees
    //  len == 0 < 2 and the detach is the no-op the original takes at this
    //  call site (FoundCrashes.md crash #18's note).
    F3WString key;
    key.cap = 7;
    key.len = 0;
    key.u.buf[0] = 0;
    F3WStringAssign(&key, L"", 0);                    // wcslen(word_1BDFD50) == 0
    key.e1 = 0;
    key.e2 = 0;
    F3WStringNormalizeSeparators(&key);

    //  the vt[4] ("open") dispatch: thiscall + retn 0Ch over
    //  (out slot, name, mode 1 = read).  The out slot is the caller's own a2
    //  argument slot (0x1806085: `lea ecx,[esp+40h]` -- the address of the
    //  a2 PARAMETER), so the handle replaces the query object there.  The
    //  original saves the pre-dispatch a2 (v4) for the BankFileSystemOpen
    //  call and re-reads the slot after it (v7 = the entry).
    void *queryObjSaved = queryObj;
    ((void (WINAPI *)(void *, void **, F3WString *, int))F3_VT(queryObj)[4])(
        queryObj, &queryObj, (F3WString *)nameBuf, 1);
    void *entry = queryObj;
    if (entry == 0)
    {
        *outSlot = 0;
        return outSlot;
    }

    //  the bank open chain over the opened entry (writes the out slot).
    //  arg2 = the SAVED pre-dispatch query object (the original's v4), not
    //  the possibly-replaced slot.
    BankFileSystemOpen(outSlot, queryObjSaved, entry, (F3WString *)nameBuf,
                       &key, flags);

    //  the key block teardown: free the heap buffer when cap >= 8, then reset
    //  the block to the empty SSO layout (the OutBlockDtor idiom).
    if (key.cap >= 8)
        LHFree((void *)key.u.ptr);
    key.cap = 7;
    key.len = 0;
    key.u.buf[0] = 0;

    //  Release the entry handle (its vt[2]).
    if (entry != 0)
        ((void (WINAPI *)(void *))F3_VT(entry)[2])(entry);

    return outSlot;
}


//  LookupBnkKeyed  (sub_1806110, 0x1806110 - 0x180617A)  -- the keyed sibling
//  of LookupBnk: the SAME vt[4] ("open") dispatch over the query object and the
//  SAME BankFileSystemOpen chain, but the wide KEY arrives as the caller's own
//  argument (the 4th parameter) instead of being built here from the empty wide
//  literal (so there is no key block, no sub_5AF170 build and no key teardown).
//  A null query object, or a vt[4] open that yields no entry, writes 0 into the
//  out slot; otherwise the entry handle is Released (its vt[2] -- the original
//  re-reads the a2 slot after the chain, the same tail-release idiom as
//  LookupBnk) and the caller's OUT SLOT is returned (never the handle itself).
//  As in LookupBnk the vt[4] out slot is the address of the function's own a2
//  argument slot, so the entry handle comes back over the query object's
//  parameter while the pre-dispatch query object is what reaches
//  BankFileSystemOpen as its `fileSystem` argument.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  BankFileSystemOpen and the two vtable dispatches).
//  IDA renamed sub_1_1806100 -> LookupBnkKeyed.
extern void *LookupBnkKeyed(void *out, void *queryObj, void *nameBuf,
                            F3WString *key, int flags)
{
    void **outSlot = (void **)out;
    void  *entrySlot = queryObj;             // the vt[4] out slot (the a2 slot)

    //  a2 == 0 -> nothing to open through: the out slot is null.
    if (queryObj == 0)
    {
        *outSlot = 0;
        return outSlot;
    }

    void *queryObjSaved = queryObj;          // the pre-dispatch query object

    //  the vt[4] ("open") dispatch: thiscall + retn 0Ch over
    //  (out slot, name, mode 1 = read).
    ((void (WINAPI *)(void *, void **, F3WString *, int))F3_VT(queryObj)[4])(
        queryObj, &entrySlot, (F3WString *)nameBuf, 1);

    void *entry = entrySlot;
    if (entry == 0)
    {
        *outSlot = 0;
        return outSlot;
    }

    //  the bank open chain over the opened entry (writes the out slot); the key
    //  is the CALLER's block, not a locally built one.
    BankFileSystemOpen(outSlot, queryObjSaved, entry, (F3WString *)nameBuf,
                       key, flags);

    //  Release the entry handle (its vt[2]); the original re-reads the a2 slot
    //  after the chain (0x1806163) rather than keeping the register copy.
    entry = entrySlot;
    if (entry != 0)
        ((void (WINAPI *)(void *))F3_VT(entry)[2])(entry);

    return outSlot;
}


// the data-file object's "register entry" method (vtable slot 10):
// (this, resolvedHandle, nameBuf, flags1, flags2)
static void DataFileRegisterEntry(void *file, void *handle, void *nameBuf,
                                  int flags1, int flags2)
{
    (void)file; (void)handle; (void)nameBuf;
    (void)flags1; (void)flags2;
}


// the archive manager's "add path" method (vtable slot 4):
// (this, deviceSlot, bookPath, flags) -- the original's 0x61B4D0-0x61B4E5
// dispatch: archive->vt[4](archive, deviceSlot, bookPath, flags), the
// streaming manager's VirtualFileSystemOpen (sub_18AA930) resolving the
// wide book path and writing the resolved entry into the out slot (the
// caller's device slot).  The original dereferences the archive handle
// unguarded (it is always live there -- the CRT static-initialiser thunk
// sub_1AA64E0 publishes the manager into dword_1E2D864); here the handle
// slot g_dword_1E2D864 is still 0 (the archive framework is stubbed), so
// the dispatch is guarded and the null-archive path takes the deviation
// fallback below.
static void ArchiveMgrAddPath(void *archive, void **deviceSlot,
                              F3WString *bookPath, int flags)
{
    if (archive != 0 && F3_VT(archive) != 0)
    {
        ((void (WINAPI *)(void *, void **, F3WString *, int))
            F3_VT(archive)[4])(archive, deviceSlot, bookPath, flags);
        return;
    }
    //  [DEVIATION FIX -- crash #45] the original's archive vt[4] dispatch
    //  (0x61B4E5: archive->vt[4](&var_1C, &var_48, 1), the streaming
    //  manager's VirtualFileSystemOpen) writes its out slot -- the device
    //  slot -- with the resolved archive entry (VfsEntryAssign: AddRef the
    //  new entry, Release the old slot object, store).  Step 10's tail
    //  release then acts on the ARCHIVE ENTRY, not on the device, so the
    //  device's accessor reference survives InitFrontendData.  The stub
    //  (before this fallback landed) never wrote deviceSlot, so step 10
    //  released the device instead:
    //  together with the two LookupBnk tail releases (which release the
    //  device itself, the vt[4] detach being a no-op that never replaces
    //  the a2 slot) that ate the singleton's creation reference, and the
    //  device hit 0 inside ReleaseLegacyFileSystem's atexit release --
    //  freeing the block, which was then reused for string data before
    //  ReleaseWin32DeviceSingleton dispatched through the garbage vtable.
    //  The archive framework is stubbed in this build (the handle global
    //  g_dword_1E2D864 is 0), so the out slot takes the null entry the
    //  stub resolves; step 10's release then acts on 0 and the device
    //  survives to ReleaseWin32DeviceSingleton, which frees it itself
    //  (the singleton's own reference) exactly like a healthy original run.
    if (deviceSlot != 0)
        *deviceSlot = 0;
}


// ============================================================
//  The file subsystem (LHSFS) -- the embedded 0x8C-byte global object at
//  0x1E2D7C8, its lazy ctor, the atexit destructor, and the provider
//  registration cluster.
// ============================================================

// sub_1819600 (0x1819600 - 0x18196A2) -- init a 64-byte VFS config node as a
// "group" node: the LHVFS::VFSConfigNodes::CConfigNode vtable (0x1BC840C),
// the 28-byte embedded name string at +4 (empty, SSO cap 15), the handle at
// +0x20, then the CGroupNode vtable (0x1BC8420) re-stored, a 4-byte heap
// wrapper at +0x24 (pointing at the member slot), three zeroed words at
// +0x30, the flag byte at +0x3C, and -- when the handle is non-null and the
// name non-empty -- the node registered under its name (sub_181D270). The
// node vtables are unimplemented in this build, so a placeholder no-release
// vtable is stored instead.  (Defined up here: the Bank-provider config-node
// inits below share the same placeholder CConfigNode vtable.)
static void *g_VfsCfgNodeVtable[2] = { (void *)F3StubRelease, 0 };


// sub_1812C10 / sub_18120A0 / sub_1812410 / sub_1812C30 / sub_1812350 /
// sub_1813030 -- the six registered file-provider ctors ("Group" / "Bank" /
// "Win32" / "Composite" / "Ref" / "Switch"). The LHSFS provider framework is
// otherwise unimplemented in this build, so none of the six is left a
// null-returning no-op any more: "Group" (sub_1812C10) is a real
// thunk, "Bank" (sub_18120A0) builds the CBankFileSystemNode, "Win32"
// (sub_1812410) builds the CWin32FileSystemNode, "Composite" (sub_1812C30)
// builds the CCompositeFileSystemNode, "Ref" (sub_1812350) builds the
// CFileSystemReferenceNode and "Switch" (sub_1813030) walks the switch/case
// flag table (all below).

// BuildVfsConfigGroup (sub_1812980) is defined further below in this file;
// forward-declare it so FileProviderGroupCtor can forward to it.
static void *BuildVfsConfigGroup(void *fs, void *pair, int flag1, int flag2);

//  FileProviderGroupCtor  (0x1812C10 - 0x1812C21)  -- the "Group" file-provider
//  ctor: re-invokes the VFS config-group builder over the same {entry, stream}
//  pair with both flags set.  The original is a thiscall + `retn 4` thunk (the
//  file subsystem forwarded in ECX, the pair on the stack): it reads its stack
//  argument into a register, pushes the two 1 flags and that argument, then
//  tail-calls BuildVfsConfigGroup(this, pair, 1, 1) and pops the one argument.
//  Declared cdecl here to match BuildVfsConfigGroup (the file subsystem `fs`
//  as the first argument, this file's convention); the ctor is only ever stored
//  as a function pointer in the provider table (FileSubsysCtorBody), so no
//  call site depends on the convention.  [NOT byte-identical] -- the original
//  forwards `this` in ECX to a thiscall BuildVfsConfigGroup, whereas this
//  forwards `fs` as a cdecl argument to the cdecl BuildVfsConfigGroup.
static void *FileProviderGroupCtor(void *fs, void *pair)
{
    return BuildVfsConfigGroup(fs, pair, 1, 1);   // sub_1812980
}

//  AStringCompareChars  (sub_6F9AE0, 0x6F9AE0 - 0x6F9B54) -- the string-family
//  buffer compare: 0 when the first `count` bytes are equal (or count == 0),
//  otherwise the sign of the first differing pair compared as unsigned chars.
//  The original walks the buffers four bytes at a time through the dword
//  compares and finishes with the byte compares; the result is identical.
//  cdecl.  [NOT byte-identical] placement-dependent (the byte loop).
static int AStringCompareChars(const char *a, const char *b, unsigned int count)
{
    unsigned int i = 0;
    while (i < count)
    {
        int d = (int)(unsigned char)a[i] - (int)(unsigned char)b[i];
        if (d != 0)
            return (d >> 31) | 1;
        ++i;
    }
    return 0;
}


//  AStringSliceCompare  (sub_724E10, 0x724E10 - 0x724E7E) -- the F3AString
//  counterpart of WideSliceCompare (sub_5B0160): compare the
//  [offset, offset + count) slice of `s` against `str` (at most maxLen chars).
//  The offset guard is the original's sub_1519722 (StringOutOfRangeThrow), the
//  compared length clamps to min(count, s->len - offset, maxLen) and the
//  slices go through AStringCompareChars; when they are equal up to the clamp
//  the shorter side wins (-1), a tie is 0 and a longer slice is +1.
//  thiscall + retn 10h in the original.  [NOT byte-identical]
//  placement-dependent (the AStringCompareChars call).
static int AStringSliceCompare(F3AString *s, unsigned int offset,
                               unsigned int count, const char *str,
                               unsigned int maxLen)
{
    if (s->len < offset)
        StringOutOfRangeThrow();
    unsigned int n = count;
    if (s->len - offset < count)
        n = s->len - offset;
    unsigned int m = (n < maxLen) ? n : maxLen;
    const char *data = (s->cap < 16) ? (const char *)s->u.buf
                                     : (const char *)s->u.ptr;
    int result = AStringCompareChars(data + offset, str, m);
    if (result != 0)
        return result;
    if (n < maxLen)
        return -1;
    return (n != maxLen) ? 1 : 0;
}


//  VfsCfgNodeGetAttribute  (sub_1812030, 0x1812030 - 0x1812096) -- read one
//  attribute of a VFS config node into an F3AString: intern the empty string
//  (byte_1BCE523) into a handle slot, dispatch the node's vtable slot 11 with
//  the attribute name and that handle slot (the slot comes back holding the
//  attribute value's interned string), resolve the handle through
//  ResolveXmlString, reset the out string's SSO layout and assign the C
//  string.  usercall in the original (the node in EAX, the out string in ESI,
//  the attribute name on the stack); a plain three-arg function here.
//  [NOT byte-identical] placement-dependent (the vt[11] indirect call and the
//  InternXmlString / ResolveXmlString / F3AStringAssign relative calls).
static F3AString *VfsCfgNodeGetAttribute(void *node, F3AString *out,
                                         const F3AString *name)
{
    DWORD handle;
    InternXmlString(&handle, "");                   // byte_1BCE523, len 0
    const char *attrName = (name->cap < 16) ? (const char *)name->u.buf
                                            : (const char *)name->u.ptr;
    ((void (WINAPI *)(void *, const char *, DWORD *))
        F3_VT(node)[11])(node, attrName, &handle);
    const char *value = ResolveXmlString(&handle);
    out->cap = 15;
    out->len = 0;
    out->u.buf[0] = 0;
    return F3AStringAssign(out, value, (unsigned int)strlen(value));
}


//  WideAssignChars  (sub_1814F00, 0x1814F00 - 0x1815025) -- assign `count`
//  single-byte source characters into the wide string, widening each byte one
//  at a time (the original's reserve-check sub_436840 + the per-character
//  WideStringInsert loop, which is a documented no-op stub leaf here): grow
//  the destination to count + 1 wchars past the SSO limit, copy the widened
//  characters and NUL-terminate.  Returns dst.
//  [NOT byte-identical] placement-dependent (the sub_436840 /
//  WideStringInsert leaf family is folded into the copy loop).
static F3WString *WideAssignChars(F3WString *dst, const char *src,
                                  unsigned int count)
{
    if (count > 7)
    {
        dst->u.ptr = (DWORD)LHAlloc(2 * (count + 1));
        dst->cap = count + 1;
    }
    else
        dst->cap = 7;
    wchar_t *d = F3WStringData(dst);
    for (unsigned int i = 0; i < count; i++)
        d[i] = (wchar_t)(unsigned char)src[i];
    d[count] = 0;
    dst->len = count;
    return dst;
}


//  WideFromAString  (sub_18153A0, 0x18153A0 - 0x181545E) -- build the wide
//  path string from an F3AString: reset the SSO layout (cap 7, len 0, the
//  first wchar 0), widen the whole source through WideAssignChars, zero the
//  +28 / +32 words and run the sub_4357C0 separator pass ('/' -> '\\').
//  thiscall + retn 4 in the original.  [NOT byte-identical] placement-
//  dependent (the WideAssignChars / F3WStringNormalizeSeparators calls).
static F3WString *WideFromAString(F3WString *dst, const F3AString *src)
{
    dst->cap = 7;
    dst->len = 0;
    dst->u.buf[0] = 0;
    WideAssignChars(dst, (src->cap < 16) ? (const char *)src->u.buf
                                         : (const char *)src->u.ptr,
                    src->len);
    dst->e1 = 0;
    dst->e2 = 0;
    F3WStringNormalizeSeparators(dst);
    return dst;
}


//  The 120-byte LHVFS::VFSConfigNodes::CBankFileSystemNode built by
//  BankFileSystemNodeCtor (sub_1819710) over the caller's LHAlloc(0x78) block:
//    +0x00  vtable        (CConfigNode -> CFileSystemNode -> CBankFileSystemNode)
//    +0x04  F3AString     name    (the "ID" attribute)
//    +0x20  void *        resource (the file subsystem's config-node resource)
//    +0x24  BYTE / DWORD  zeroed by the CFileSystemNode init
//    +0x2C  F3AString     mount   (the "Mount" attribute)
//    +0x48  DWORD         nodeFlag (always 2 from the Bank provider)
//    +0x4C  void *        fileHandle (AddRef'd through vtable slot 1)
//    +0x50  F3WString     path    (the "Path" attribute, widened + normalised)
//    +0x74  DWORD         memoryMode (Mode == "memory")
typedef struct F3BankFsNode
{
    void      *vtable;          // +0x00
    F3AString  name;            // +0x04 (28 bytes)
    void      *resource;        // +0x20
    DWORD      pad24;           // +0x24 (zeroed)
    DWORD      pad28;           // +0x28 (zeroed)
    F3AString  mount;           // +0x2C (28 bytes)
    DWORD      nodeFlag;        // +0x48
    void      *fileHandle;      // +0x4C
    F3WString  path;            // +0x50 (36 bytes)
    DWORD      memoryMode;      // +0x74
} F3BankFsNode;                 // 0x78 bytes


// the placeholder vtables the config-node init steps store (the original's
// LHVFS::VFSConfigNodes::CFileSystemNode 0x1BC844C, CBankFileSystemNode
// 0x1BC8464, CCompositeFileSystemNode 0x1BC8434 and CWin32FileSystemNode
// 0x1BC847C / CFileSystemReferenceNode 0x1BC8494 vtables are unimplemented
// in this build, so the no-release placeholder of VfsCfgGroupNodeInit is
// re-used).
static void *g_VfsCfgFileSystemNodeVtable[2] = { (void *)F3StubRelease, 0 };
static void *g_VfsCfgBankFileSystemNodeVtable[2] = { (void *)F3StubRelease, 0 };
static void *g_VfsCfgWin32FileSystemNodeVtable[2] = { (void *)F3StubRelease, 0 };
static void *g_VfsCfgCompositeFileSystemNodeVtable[2] = { (void *)F3StubRelease, 0 };
static void *g_VfsCfgFileSystemReferenceNodeVtable[2] = { (void *)F3StubRelease, 0 };


//  VfsCfgNodeRegisterSlot  (sub_181D160, 0x181D160 - 0x181D248) -- find-or-create
//  the config-node list slot keyed by a node's name and return it (the caller
//  stores the node pointer into it): the name-keyed sorted-map lower-bound
//  walk (sub_181AEF0) + the find-or-create insert (sub_181CCD0) are
//  unimplemented in this build, so the lookup degrades to one fixed slot --
//  the same shape as VfsCfgNodeNameSlot (sub_181D270) below.
static DWORD *g_VfsCfgNodeListSlot = 0;

static DWORD *VfsCfgNodeRegisterSlot(void *resource, F3AString *name)
{
    (void)resource; (void)name;
    return (DWORD *)&g_VfsCfgNodeListSlot;
}


//  VfsCfgFileSystemNodeInit  (sub_1819690, 0x1819690 - 0x1819707) -- init a
//  config node as a "file system" node: the CConfigNode vtable (0x1BC840C),
//  the 28-byte name string at +0x04 assigned from `name`, the resource handle
//  at +0x20, then the CFileSystemNode vtable (0x1BC844C) re-stored, the
//  +0x24 / +0x28 words zeroed, the 28-byte mount string at +0x2C assigned
//  from `mount`, the node flag at +0x48, and -- when the name is non-empty --
//  the node registered under its name (VfsCfgNodeRegisterSlot).  thiscall +
//  retn 10h in the original.  [NOT byte-identical] placement-dependent.
static void *VfsCfgFileSystemNodeInit(void *obj, F3AString *name, void *resource,
                                      F3AString *mount, int nodeFlag)
{
    DWORD *o = (DWORD *)obj;
    o[0] = (DWORD)g_VfsCfgNodeVtable;                   // CConfigNode (0x1BC840C)
    F3AStringReset((F3AString *)(o + 1));
    AStringAssignRange((F3AString *)(o + 1), name, 0, 0xFFFFFFFFu);
    o[0x20 / 4] = (DWORD)resource;
    o[0] = (DWORD)g_VfsCfgFileSystemNodeVtable;         // CFileSystemNode (0x1BC844C)
    o[0x24 / 4] = 0;                                    // +0x24 byte
    o[0x28 / 4] = 0;                                    // +0x28 word
    F3AStringReset((F3AString *)(o + 0x2C / 4));
    AStringAssignRange((F3AString *)(o + 0x2C / 4), mount, 0, 0xFFFFFFFFu);
    o[0x48 / 4] = (DWORD)nodeFlag;
    if (name->len != 0)
        *VfsCfgNodeRegisterSlot(resource, name) = (DWORD)obj;
    return obj;
}


//  BankFileSystemNodeCtor  (sub_1819710, 0x1819710 - 0x181979B) -- the 120-byte
//  CBankFileSystemNode ctor over the caller's LHAlloc(0x78) block: the
//  VfsCfgFileSystemNodeInit base (ID / resource / Mount / node flag), the
//  CBankFileSystemNode vtable re-stored, the AddRef'd file handle at +0x4C
//  (vtable slot 1), the 36-byte wide path at +0x50 assigned from `path`
//  (SpeechBankWideAssign, plus the +0x6C / +0x70 e1 / e2 copy), the
//  memory-mode flag at +0x74, and the node re-registered under its name.
//  thiscall + retn 1Ch in the original.  [NOT byte-identical]
//  placement-dependent (the VfsCfgFileSystemNodeInit / SpeechBankWideAssign /
//  VfsCfgNodeRegisterSlot calls).
static void *BankFileSystemNodeCtor(void *obj, F3AString *id, void *resource,
                                    void *file, F3WString *path, int memoryMode,
                                    F3AString *mount, int nodeFlag)
{
    F3BankFsNode *n = (F3BankFsNode *)obj;
    VfsCfgFileSystemNodeInit(obj, id, resource, mount, nodeFlag);
    n->vtable = g_VfsCfgBankFileSystemNodeVtable;       // 0x1BC8464
    n->fileHandle = file;
    if (file != 0)
        F3CallVtable(file, 1);                          // vtable slot 1 (AddRef)
    F3WStringReset(&n->path);
    SpeechBankWideAssign(&n->path, path, 0, 0xFFFFFFFFu);
    n->path.e1 = path->e1;
    n->path.e2 = path->e2;
    n->memoryMode = (DWORD)memoryMode;
    if (id->len != 0)
        *VfsCfgNodeRegisterSlot(resource, id) = (DWORD)obj;
    return obj;
}


//  FileProviderBankCtor  (0x18120A0 - 0x1812348)  -- the "Bank" file-provider
//  ctor: read the four XML attributes (ID / Path / Mount / Mode) of the
//  provider's config node, AddRef the provider's file handle, build the
//  120-byte LHVFS::VFSConfigNodes::CBankFileSystemNode over LHAlloc(0x78)
//  (BankFileSystemNodeCtor) with the widened + separator-normalised Path and
//  the Mode == "memory" flag, then release the handle and free the four
//  attribute strings; returns the node, or 0 when the block allocation fails
//  (the wide-path teardown is then skipped, exactly as the original does).
//  thiscall + retn 4 in the original (the file subsystem in ECX -- its +0x20
//  config-node resource is handed to the node -- and the
//  {file handle, config node} pair on the stack); declared cdecl here per the
//  project convention, the ctor only ever being stored as a function pointer
//  in the provider table (FileSubsysCtorBody).
//  [NOT byte-identical] placement-dependent (the E8 calls to F3AStringAssign /
//  LHFree / LHAlloc / the helper chain, the high-VA "ID" / "Path" / "Mount" /
//  "Mode" / "memory" rdata refs and the security cookie).
static void *FileProviderBankCtor(void *fs, void **pair)
{
    void *file = pair[0];
    void *node = pair[1];
    F3AString attrName, id, path, mount, mode;
    F3WString widePath;
    int haveWidePath = 0;
    void *result = 0;

    // the per-attribute frees after each GetAttribute release the attrName
    // scratch's buffer (the original's var_88 / var_9C check); attrName only
    // ever holds the short SSO literals here, so they never fire -- the
    // attribute strings themselves are freed in the teardown below.
    F3AStringAssign(&attrName, "ID", 2);
    VfsCfgNodeGetAttribute(node, &id, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    F3AStringAssign(&attrName, "Path", 4);
    VfsCfgNodeGetAttribute(node, &path, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    F3AStringAssign(&attrName, "Mount", 5);
    VfsCfgNodeGetAttribute(node, &mount, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    F3AStringAssign(&attrName, "Mode", 4);
    VfsCfgNodeGetAttribute(node, &mode, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    int memoryMode = (AStringSliceCompare(&mode, 0, mode.len, "memory", 6) == 0);

    if (file != 0)
        F3CallVtable(file, 1);                          // vtable slot 1 (AddRef)

    void *block = LHAlloc(0x78);
    if (block != 0)
    {
        WideFromAString(&widePath, &path);
        haveWidePath = 1;
        result = BankFileSystemNodeCtor(block, &id, (void *)((DWORD *)fs)[0x20 / 4],
                                        file, &widePath, memoryMode,
                                        &mount, 2);
    }

    if (haveWidePath)
    {
        F3WStringFree(&widePath);
        widePath.cap = 7;
        widePath.len = 0;
        widePath.u.buf[0] = 0;
    }

    if (file != 0)
        ((void (WINAPI *)(void *))F3_VT(file)[2])(file);   // vtable slot 2 (Release)

    if (mode.cap >= 16)
        LHFree((void *)mode.u.ptr);
    mode.cap = 15;
    mode.len = 0;
    mode.u.buf[0] = 0;

    if (mount.cap >= 16)
        LHFree((void *)mount.u.ptr);
    mount.cap = 15;
    mount.len = 0;
    mount.u.buf[0] = 0;

    if (path.cap >= 16)
        LHFree((void *)path.u.ptr);
    path.cap = 15;
    path.len = 0;
    path.u.buf[0] = 0;

    if (id.cap >= 16)
        LHFree((void *)id.u.ptr);
    id.cap = 15;
    id.len = 0;
    id.u.buf[0] = 0;

    return result;
}

// the 108-byte LHVFS::VFSConfigNodes::CWin32FileSystemNode built by
// Win32FileSystemNodeCtor (sub_18197A0) over the caller's LHAlloc(0x6C)
// block: the CFileSystemNode base (name / resource / mount / node flag),
// then the +0x4C word zeroed and the 28-byte wide path at +0x50 assigned
// from the caller's pre-built normalized wide path.  Unlike the Bank node
// there is no file handle (the +0x4C word is zeroed, not AddRef'd), no
// e1 / e2 copy and no memory-mode flag -- the block ends at +0x6C, so the
// path string only has room for the d0 / SSO-buffer / len / cap words.
typedef struct F3Win32FsNode
{
    void      *vtable;          // +0x00
    F3AString  name;            // +0x04 (28 bytes)
    void      *resource;        // +0x20
    DWORD      pad24;           // +0x24 (zeroed)
    DWORD      pad28;           // +0x28 (zeroed)
    F3AString  mount;           // +0x2C (28 bytes)
    DWORD      nodeFlag;        // +0x48
    DWORD      pad4C;           // +0x4C (zeroed by the Win32 node ctor)
    F3WString  path;            // +0x50 -- only the first 28 bytes exist in
                               // the 0x6C block (d0 / SSO buffer / len /
                               // cap); e1 / e2 live past the block and are
                               // never touched by the ctor
} F3Win32FsNode;


//  WideFromAStringNormalized  (sub_1816100, 0x1816100 - 0x18161BC) -- build
//  the normalized wide path string from an F3AString: reset the SSO layout
//  (cap 7, len 0, the first wchar 0), widen the whole source through
//  WideAssignChars and run the F3WStringNormalize pass ('/' -> '\\' plus the
//  trailing separator).  The Bank-provider WideFromAString (sub_18153A0) is
//  the same shape except it zeroes the e1 / e2 words and runs the
//  separators-only F3WStringNormalizeSeparators pass instead; this variant
//  leaves e1 / e2 alone.  The original's inlined __invalid_parameter_noinfo
//  range asserts (the begin / end iterator re-checks over the source) never
//  fire on a valid source and are omitted.  thiscall + retn 4 in the
//  original.  [NOT byte-identical] placement-dependent (the WideAssignChars /
//  F3WStringNormalize relative calls).
static F3WString *WideFromAStringNormalized(F3WString *dst, const F3AString *src)
{
    dst->cap = 7;
    dst->len = 0;
    dst->u.buf[0] = 0;
    WideAssignChars(dst, (src->cap < 16) ? (const char *)src->u.buf
                                         : (const char *)src->u.ptr,
                    src->len);
    F3WStringNormalize(dst);
    return dst;
}


//  Win32FileSystemNodeCtor  (sub_18197A0, 0x18197A0 - 0x1819809) -- the
//  108-byte CWin32FileSystemNode ctor over the caller's LHAlloc(0x6C) block:
//  the VfsCfgFileSystemNodeInit base (ID / resource / Mount / node flag), the
//  CWin32FileSystemNode vtable re-stored (0x1BC847C, placeholder here), the
//  +0x4C word zeroed, the 28-byte wide path at +0x50 reset (cap 7, len 0, the
//  first wchar 0 -- the e1 / e2 words are past the block, so this is the
//  reset without them) and assigned from the caller's pre-built normalized
//  wide path (SpeechBankWideAssign, no e1 / e2 copy), and the node
//  re-registered under its name.  thiscall + retn 14h in the original.
//  [NOT byte-identical] placement-dependent (the VfsCfgFileSystemNodeInit /
//  SpeechBankWideAssign / VfsCfgNodeRegisterSlot calls and the high-VA
//  vftable ref).
static void *Win32FileSystemNodeCtor(void *obj, F3AString *id, void *resource,
                                     F3WString *path, F3AString *mount,
                                     int nodeFlag)
{
    F3Win32FsNode *n = (F3Win32FsNode *)obj;
    VfsCfgFileSystemNodeInit(obj, id, resource, mount, nodeFlag);
    n->vtable = g_VfsCfgWin32FileSystemNodeVtable;         // 0x1BC847C
    n->pad4C = 0;
    n->path.cap = 7;
    n->path.len = 0;
    n->path.u.buf[0] = 0;
    SpeechBankWideAssign(&n->path, path, 0, 0xFFFFFFFFu);
    if (id->len != 0)
        *VfsCfgNodeRegisterSlot(resource, id) = (DWORD)obj;
    return obj;
}


//  FileProviderWin32Ctor  (0x1812410 - 0x18125F3)  -- the "Win32" file-provider
//  ctor: read the three XML attributes (ID / Path / Mount) of the provider's
//  config node, build the normalized wide path from Path (WideFromAString-
//  Normalized), allocate the 108-byte LHVFS::VFSConfigNodes::CWin32FileSystem-
//  Node over LHAlloc(0x6C) (Win32FileSystemNodeCtor) with the file subsystem's
//  +0x20 config-node resource and the node flag 2, then free the wide path and
//  the three attribute strings; returns the node, or 0 when the block
//  allocation fails (the wide-path teardown is then skipped, exactly as the
//  original does).  Unlike the Bank provider the {file handle, config node}
//  pair's file handle is never read and there is no Mode attribute.  The
//  original recycles the attrName F3AString slot as the wide-path F3WString
//  (separate locals here; the overlap is an optimization only) and frees the
//  ID string without resetting it afterwards (kept).
//  thiscall + retn 4 in the original (the file subsystem in ECX -- its +0x20
//  config-node resource is handed to the node -- and the pair on the stack);
//  declared cdecl here per the project convention, the ctor only ever being
//  stored as a function pointer in the provider table (FileSubsysCtorBody).
//  [NOT byte-identical] placement-dependent (the E8 calls to F3AStringAssign /
//  VfsCfgNodeGetAttribute / LHFree / LHAlloc / the helper chain, the high-VA
//  "ID" / "Path" / "Mount" rdata refs and the security cookie).
static void *FileProviderWin32Ctor(void *fs, void **pair)
{
    void *node = pair[1];
    F3AString attrName, id, path, mount;
    F3WString widePath;
    int haveWidePath = 0;
    void *result = 0;

    // the per-attribute frees after each GetAttribute release the attrName
    // scratch's buffer (the original's var_60 / var_74 check); attrName only
    // ever holds the short SSO literals here, so they never fire -- the
    // attribute strings themselves are freed in the teardown below.
    F3AStringAssign(&attrName, "ID", 2);
    VfsCfgNodeGetAttribute(node, &id, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    F3AStringAssign(&attrName, "Path", 4);
    VfsCfgNodeGetAttribute(node, &path, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    F3AStringAssign(&attrName, "Mount", 5);
    VfsCfgNodeGetAttribute(node, &mount, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    void *block = LHAlloc(0x6C);
    if (block != 0)
    {
        WideFromAStringNormalized(&widePath, &path);
        haveWidePath = 1;
        result = Win32FileSystemNodeCtor(block, &id,
                                         (void *)((DWORD *)fs)[0x20 / 4],
                                         &widePath, &mount, 2);
    }

    if (haveWidePath)
    {
        F3WStringFree(&widePath);
        widePath.cap = 7;
        widePath.len = 0;
        widePath.u.buf[0] = 0;
    }

    if (mount.cap >= 16)
        LHFree((void *)mount.u.ptr);
    mount.cap = 15;
    mount.len = 0;
    mount.u.buf[0] = 0;

    if (path.cap >= 16)
        LHFree((void *)path.u.ptr);
    path.cap = 15;
    path.len = 0;
    path.u.buf[0] = 0;

    if (id.cap >= 16)
        LHFree((void *)id.u.ptr);

    return result;
}

//  VfsCfgNodeGetAttributeInt  (sub_1811F90, 0x1811F90 - 0x1811FEB) -- read one
//  attribute of a VFS config node as an integer: the same vt[11] interned-name
//  lookup as VfsCfgNodeGetAttribute, except the resolved value is measured (the
//  inlined strlen walk) and handed to _atoi when it is non-empty, 0 when the
//  attribute is absent or empty (the original re-resolves the handle for the
//  atoi call, kept below).  usercall in the original (the attribute-name
//  F3AString in EDI, the node in ESI); a plain two-argument function here.
//  [NOT byte-identical] placement-dependent (the vt[11] indirect call, the
//  inlined strlen loop and the InternXmlString / ResolveXmlString / _atoi
//  relative calls).
static int VfsCfgNodeGetAttributeInt(void *node, const F3AString *name)
{
    DWORD handle;
    InternXmlString(&handle, "");                   // byte_1BCE523, len 0
    const char *attrName = (name->cap < 16) ? (const char *)name->u.buf
                                            : (const char *)name->u.ptr;
    ((void (WINAPI *)(void *, const char *, DWORD *))
        F3_VT(node)[11])(node, attrName, &handle);
    const char *value = ResolveXmlString(&handle);
    return (strlen(value) != 0) ? atoi(ResolveXmlString(&handle)) : 0;
}


//  XmlCurrentNodeName  (sub_17DC140, 0x17DC140 - 0x17DC151) -- resolve the
//  current node's name string: the object's +0x0C member is the current node
//  record (the F3XmlStream `section` slot) whose +0x08 word is the name's
//  interned handle, resolved through ResolveXmlString; 0 when the record is
//  null.  The original tail-jumps ResolveXmlString (a plain call here).
//  [NOT byte-identical] placement-dependent (the tail jump).
//  (gamemain_package.cpp mirrors the same address over its F3XmlStream view.)
static const char *XmlCurrentNodeName(void *obj)
{
    void *record = ((void **)obj)[0x0C / 4];
    return (record != 0) ? ResolveXmlString((DWORD *)((char *)record + 8)) : 0;
}


// the config-node child cursor's two vtable dispatches -- the original inlines
// `mov ecx, cursor; call [vt+N]` for both (a plain thiscall, the cursor in ECX
// and no stack argument, unlike the retn-4 AddRef / Release slots): slot 20
// tests whether the cursor still has a child to read, slot 3 advances it onto
// the next one.  The cursor class is unimplemented in this build (the provider
// framework never runs here, so the pair's +0x04 slot is only ever read on the
// dead path), so both are unguarded exactly like the original.
static int VfsCfgCursorHasChild(void *cursor)
{
    return ((int (__thiscall *)(void *))F3_VT(cursor)[20])(cursor);
}

static void VfsCfgCursorAdvance(void *cursor)
{
    ((void (__thiscall *)(void *))F3_VT(cursor)[3])(cursor);
}


//  VfsCfgNodeListGrow  (sub_181C230, 0x181C230 - 0x181C2DE) -- the child-list
//  grow leaf (its sole caller is the push below).  Unimplemented in this build:
//  the record is dropped when the container has to grow.
static void VfsCfgNodeListGrow(void *container, const DWORD *record)
{
    (void)container;
    (void)record;
}


//  VfsCfgNodeListPush  (sub_181C8D0, 0x181C8D0 - 0x181C93B) -- append one
//  8-byte record to a config-node child-list container -- the same
//  {begin +0x00, free-cursor +0x0C, end +0x10, capacity-end +0x14} layout the
//  VFS config nodes and the file subsystem's directory handles share: while the
//  free run [cursor, capacity-end) is at least as long as the used run
//  [cursor, end) the record is written at `end` and the end pointer advances by
//  8; otherwise the grow leaf rebuilds the container.  The original's
//  _invalid_parameter_noinfo range asserts never fire on a valid container and
//  are omitted.  thiscall + retn 4 in the original.
//  [NOT byte-identical] placement-dependent (the grow leaf call).
static void VfsCfgNodeListPush(void *container, const DWORD *record)
{
    DWORD *c = (DWORD *)container;
    DWORD cursor = c[0x0C / 4];
    DWORD end = c[0x10 / 4];
    unsigned int freeRun = (cursor != 0) ? ((c[0x14 / 4] - cursor) >> 3) : 0;
    if (((end - cursor) >> 3) >= freeRun)
    {
        if (end != 0)
        {
            *(DWORD *)end = record[0];
            *(DWORD *)(end + 4) = record[1];
        }
        c[0x10 / 4] = end + 8;
        return;
    }
    VfsCfgNodeListGrow(container, record);          // sub_181C230 -- [STUB]
}


//  CompositeNodeAddChild  (sub_1819320, 0x1819320 - 0x1819343) -- append one
//  child to a composite node's child list: the {child, optional-flag} pair is
//  staged as an 8-byte stack record and pushed onto the +0x4C container
//  (VfsCfgNodeListPush).  thiscall + retn 8 in the original.
//  [NOT byte-identical] placement-dependent (the record staging + the
//  VfsCfgNodeListPush call).
static void CompositeNodeAddChild(void *node, void *child, int optional)
{
    DWORD record[2];
    record[0] = (DWORD)child;
    record[1] = (DWORD)optional;
    VfsCfgNodeListPush((char *)node + 0x4C, record);
}


// the 104-byte LHVFS::VFSConfigNodes::CCompositeFileSystemNode built by
// CompositeFileSystemNodeCtor (sub_1819810) over the caller's LHAlloc(0x68)
// block: the CFileSystemNode base (name / resource / mount / node flag) plus
// the child-list container that starts at +0x4C -- the 4-byte heap wrapper at
// +0x4C points back at that same word, which is the container's own (zeroed)
// begin pointer, and the container's free-cursor / end / capacity-end words at
// +0x58 / +0x5C / +0x60 are zeroed too (+0x50 / +0x54 are never touched) --
// then the "MinOptional" attribute value at +0x64.
typedef struct F3CompositeFsNode
{
    void      *vtable;          // +0x00
    F3AString  name;            // +0x04 (28 bytes)
    void      *resource;        // +0x20
    DWORD      pad24;           // +0x24 (zeroed)
    DWORD      pad28;           // +0x28 (zeroed)
    F3AString  mount;           // +0x2C (28 bytes)
    DWORD      nodeFlag;        // +0x48
    void      *childListBegin;  // +0x4C -- the container's begin word (0) and,
                               // through the 4-byte LHAlloc wrapper stored at
                               // the same offset, the container head itself
    DWORD      pad50;           // +0x50 (untouched by the ctor)
    DWORD      pad54;           // +0x54 (untouched by the ctor)
    DWORD      childListCursor; // +0x58 (zeroed)
    DWORD      childListEnd;    // +0x5C (zeroed)
    DWORD      childListCapEnd; // +0x60 (zeroed)
    int        minOptional;     // +0x64 -- the "MinOptional" attribute
} F3CompositeFsNode;            // 0x68 bytes


//  CompositeFileSystemNodeCtor  (sub_1819810, 0x1819810 - 0x1819879) -- the
//  104-byte CCompositeFileSystemNode ctor over the caller's LHAlloc(0x68)
//  block: the VfsCfgFileSystemNodeInit base (ID / resource / Mount / node
//  flag), the CCompositeFileSystemNode vtable re-stored (0x1BC8434, placeholder
//  here), the 4-byte child-list wrapper at +0x4C pointing at the +0x4C member,
//  the four zeroed container words (+0x4C / +0x58 / +0x5C / +0x60), the
//  min-optional value at +0x64, and -- when the name is non-empty -- the node
//  re-registered under its name.  thiscall + retn 14h in the original.
//  [NOT byte-identical] placement-dependent (the VfsCfgFileSystemNodeInit /
//  LHAlloc / VfsCfgNodeRegisterSlot calls and the high-VA vftable ref).
static void *CompositeFileSystemNodeCtor(void *obj, F3AString *id, void *resource,
                                         int minOptional, F3AString *mount,
                                         int nodeFlag)
{
    F3CompositeFsNode *n = (F3CompositeFsNode *)obj;
    VfsCfgFileSystemNodeInit(obj, id, resource, mount, nodeFlag);
    n->vtable = g_VfsCfgCompositeFileSystemNodeVtable;   // 0x1BC8434
    void *w = LHAlloc(4);
    if (w != 0)
        *(void **)w = (void *)&n->childListBegin;
    n->childListBegin = 0;
    n->childListCursor = 0;
    n->childListEnd = 0;
    n->childListCapEnd = 0;
    n->minOptional = minOptional;
    if (id->len != 0)
        *VfsCfgNodeRegisterSlot(resource, id) = (DWORD)obj;
    return obj;
}


// the 108-byte LHVFS::VFSConfigNodes::CFileSystemReferenceNode built by
// FileSystemReferenceNodeCtor over the caller's LHAlloc(0x6C) block: the
// CFileSystemNode base (empty name / resource / empty mount / node flag 2),
// then the +0x4C 28-byte id string (the "ID" attribute) and the resource
// re-stored at +0x68.  Unlike the Bank / Win32 / Composite nodes the Ref node
// is never re-registered under its name.
typedef struct F3RefFsNode
{
    void      *vtable;          // +0x00
    F3AString  name;            // +0x04 (28 bytes -- empty)
    void      *resource;        // +0x20
    DWORD      pad24;           // +0x24 (zeroed)
    DWORD      pad28;           // +0x28 (zeroed)
    F3AString  mount;           // +0x2C (28 bytes -- empty)
    DWORD      nodeFlag;        // +0x48 (2)
    F3AString  id;              // +0x4C (28 bytes -- the "ID" attribute)
    void      *resource2;       // +0x68 (the resource, re-stored)
} F3RefFsNode;                  // 0x6C bytes


//  FileSystemReferenceNodeCtor  (sub_1_1819870, 0x1819880 - 0x1819940) -- the
//  108-byte CFileSystemReferenceNode ctor over the caller's LHAlloc(0x6C)
//  block: the VfsCfgFileSystemNodeInit base over two empty name / mount
//  scratch strings (the original assigns the empty string byte_1BCE523 into
//  both first) and the node flag 2, then -- after freeing the two scratch
//  strings (the SSO cap >= 16 idiom; the name scratch is re-initialised in
//  between, as in the original) -- the CFileSystemReferenceNode vtable
//  re-stored (0x1BC8494, placeholder here), the +0x4C id string reset and
//  assigned from `id` (AStringAssignRange over the whole tail) and the
//  resource re-stored at +0x68.  The node is never registered under its name
//  (the only config-node ctor without the re-registration step).  thiscall +
//  retn 8 in the original.  [NOT byte-identical] placement-dependent (the
//  F3AStringAssign / VfsCfgFileSystemNodeInit / LHFree / AStringAssignRange
//  calls and the high-VA vftable ref).
static void *FileSystemReferenceNodeCtor(void *obj, F3AString *id,
                                         void *resource)
{
    F3RefFsNode *n = (F3RefFsNode *)obj;
    F3AString nameScratch, mountScratch;

    F3AStringReset(&nameScratch);
    F3AStringAssign(&nameScratch, "", 0);           // byte_1BCE523, len 0
    F3AStringReset(&mountScratch);
    F3AStringAssign(&mountScratch, "", 0);

    VfsCfgFileSystemNodeInit(obj, &nameScratch, resource, &mountScratch, 2);
    if (nameScratch.cap >= 16)
        LHFree((void *)nameScratch.u.ptr);
    F3AStringReset(&nameScratch);                   // the original's re-init
    if (mountScratch.cap >= 16)
        LHFree((void *)mountScratch.u.ptr);

    n->vtable = g_VfsCfgFileSystemReferenceNodeVtable;   // 0x1BC8494
    F3AStringReset((F3AString *)&n->id);
    AStringAssignRange((F3AString *)&n->id, id, 0, 0xFFFFFFFFu);
    n->resource2 = resource;
    return obj;
}


//  FileProviderCompositeCtor  (0x1812C30 - 0x181302A)  -- the "Composite"
//  file-provider ctor: read the provider config node's ID / Mount / MinOptional
//  attributes, allocate the 104-byte LHVFS::VFSConfigNodes::
//  CCompositeFileSystemNode over LHAlloc(0x68) (CompositeFileSystemNodeCtor)
//  with the file subsystem's +0x20 config-node resource and the node flag 2,
//  then walk the config node's child groups: each child whose name is
//  "Optional" / "Required" (AStringCompareChars over the 8-byte prefix / the
//  AStringSliceCompare "Required" match -- anything else fails the whole ctor)
//  selects that group's min-optional flag, the group is built through
//  BuildVfsConfigGroup(this, pair, 0, 0) and every element of the group's
//  +0x24 child list is appended to the composite node's own child list with
//  that flag.  The cursor is tested through vtable slot 20 and advanced through
//  vtable slot 3 between children; the walk ends when the cursor runs out (the
//  node is returned) or on a null element / an unknown group name / a null
//  group build (0 is returned).  Returns the node, or 0 when the block
//  allocation or the node ctor fails.
//  thiscall + retn 4 in the original (the file subsystem in ECX -- its +0x20
//  config-node resource is handed to the node -- and the {handle, config node}
//  pair on the stack; the pair's handle slot is never read here); declared
//  cdecl here per the project convention, the ctor only ever being stored as a
//  function pointer in the provider table (FileSubsysCtorBody).
//  [NOT byte-identical] placement-dependent (the E8 calls to F3AStringAssign /
//  VfsCfgNodeGetAttribute / LHFree / LHAlloc / the helper chain and the
//  BuildVfsConfigGroup forwarder, the high-VA "ID" / "Mount" / "MinOptional" /
//  "Optional" / "Required" rdata refs, the four vtable dispatches and the
//  security cookie).
static void *FileProviderCompositeCtor(void *fs, void **pair)
{
    void *cursor = pair[1];
    F3AString attrName, id, mount;
    int minOptional = 0;
    void *node = 0;
    void *result = 0;

    // the per-attribute frees after each GetAttribute release the attrName
    // scratch's buffer (the original's var_40 check); attrName only ever holds
    // the short SSO literals here, so they never fire -- the attribute strings
    // themselves are freed in the teardown below.
    F3AStringAssign(&attrName, "ID", 2);
    VfsCfgNodeGetAttribute(cursor, &id, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    F3AStringAssign(&attrName, "Mount", 5);
    VfsCfgNodeGetAttribute(cursor, &mount, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    F3AStringAssign(&attrName, "MinOptional", 11);
    minOptional = VfsCfgNodeGetAttributeInt(cursor, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    void *block = LHAlloc(0x68);
    if (block != 0)
    {
        node = CompositeFileSystemNodeCtor(block, &id,
                                           (void *)((DWORD *)fs)[0x20 / 4],
                                           minOptional, &mount, 2);
        int walkFailed = 0;
        if (node != 0 && VfsCfgCursorHasChild(cursor) != 0)
        {
            for (;;)                        // the child-group walk
            {
                //  [NOTE] XmlCurrentNodeName can hand back null when the cursor
                //  carries no record; the original strlen-walks that null too
                //  (no guard), so none is added here.
                const char *childName = XmlCurrentNodeName(cursor);
                unsigned int childLen;
                int optional = -1;
                void *group;

                F3AStringAssign(&attrName, childName, (unsigned int)strlen(childName));
                childLen = attrName.len;
                if (childLen == 8)
                {
                    const char *data = (attrName.cap < 16)
                                            ? (const char *)attrName.u.buf
                                            : (const char *)attrName.u.ptr;
                    if (AStringCompareChars(data, "Optional", 8) == 0)
                        optional = 1;
                }
                else if (AStringSliceCompare(&attrName, 0, childLen,
                                             "Required", 8) == 0)
                    optional = 0;

                group = (optional < 0) ? 0 : BuildVfsConfigGroup(fs, pair, 0, 0);
                if (optional < 0 || group == 0)
                {
                    walkFailed = 1;
                    break;
                }

                {
                    // the group's child list (sub_1818B30 -- the group node's
                    // +0x24 container), walked over [cursor, end)
                    DWORD *list = (DWORD *)((char *)group + 0x24);
                    DWORD *p = list + 0x0C / 4;
                    DWORD *end = (DWORD *)list[0x10 / 4];
                    while (p != end)
                    {
                        void *child = (void *)*p;
                        if (child == 0)              // a null element fails
                        {
                            walkFailed = 1;
                            break;
                        }
                        CompositeNodeAddChild(node, child, optional);
                        ++p;
                    }
                }

                VfsCfgCursorAdvance(cursor);
                if (attrName.cap >= 16)
                    LHFree((void *)attrName.u.ptr);
                attrName.cap = 15;
                attrName.len = 0;
                attrName.u.buf[0] = 0;
                if (walkFailed || VfsCfgCursorHasChild(cursor) == 0)
                    break;
            }
        }
        if (!walkFailed)
            result = node;
    }

    if (mount.cap >= 16)
        LHFree((void *)mount.u.ptr);
    mount.cap = 15;
    mount.len = 0;
    mount.u.buf[0] = 0;

    //  the ID string is freed without an SSO reset afterwards (kept)
    if (id.cap >= 16)
        LHFree((void *)id.u.ptr);

    return result;
}

//  FileProviderRefCtor  (0x1812350 - 0x1812402)  -- the "Ref" file-provider
//  ctor: read the provider config node's "ID" attribute, allocate the
//  108-byte LHVFS::VFSConfigNodes::CFileSystemReferenceNode over
//  LHAlloc(0x6C) (FileSystemReferenceNodeCtor) with the id string and the
//  file subsystem's +0x20 config-node resource, free the scratch strings
//  (the SSO cap >= 16 idiom) and return the node -- 0 when the block
//  allocation fails.
//  thiscall + retn 4 in the original (the file subsystem in ECX -- its +0x20
//  config-node resource is handed to the node -- and the {handle, config
//  node} pair on the stack; the pair's handle slot is never read here);
//  declared cdecl here per the project convention, the ctor only ever being
//  stored as a function pointer in the provider table (FileSubsysCtorBody).
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  F3AStringAssign / VfsCfgNodeGetAttribute / LHFree / LHAlloc /
//  FileSystemReferenceNodeCtor and the __security_cookie prologue).
static void *FileProviderRefCtor(void *fs, void **pair)
{
    void *cursor = pair[1];
    F3AString attrName, id;
    void *block, *result;

    F3AStringReset(&attrName);
    F3AStringAssign(&attrName, "ID", 2);
    VfsCfgNodeGetAttribute(cursor, &id, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    block = LHAlloc(0x6C);
    if (block != 0)
        result = FileSystemReferenceNodeCtor(block, &id,
                                             (void *)((DWORD *)fs)[0x20 / 4]);
    else
        result = 0;

    if (id.cap >= 16)
        LHFree((void *)id.u.ptr);
    return result;
}

// the switch-flag map's tree node -- the {key, value} string container the
// file subsystem keeps at +0x24 (and the config-group object at 0x18128F0
// keeps at the same +0x24 offset), walked by sub_18147E0 / sub_1817060 and
// inserted through sub_1817710:
//    +0x00  void *        left child
//    +0x04  void *        unused by the node walks -- the tree's *root* lives
//                         here on the header node (sub_18147E0 reads it
//                         through *(header + 4))
//    +0x08  void *        right child
//    +0x0C  F3AString     key   (d0 @ +0x0C, the SSO buffer / heap pointer
//                                @ +0x10, len @ +0x20, cap @ +0x24)
//    +0x28  F3AString     value (the same layout shifted by 0x28 -- the
//                                sub_1817710 map value, and what the Switch
//                                provider and 0x18128F0 hand back)
//    +0x45  BYTE          the null / leaf sentinel flag
//  (sub_1817710 returns the node's +0x28 -- `v4 + 10` over an int*.)
typedef struct F3SwitchFlagNode
{
    void      *left;            // +0x00
    void      *rootOrPad;       // +0x04
    void      *right;           // +0x08
    F3AString  key;             // +0x0C (28 bytes)
    F3AString  value;           // +0x28 (28 bytes)
    BYTE       pad44;           // +0x44
    BYTE       sentinel;        // +0x45 -- the null / leaf sentinel flag
} F3SwitchFlagNode;             // 0x46 bytes

// the node's key data pointer (the SSO buffer when cap < 16, the heap pointer
// otherwise) -- the idiom sub_18147E0 / sub_1815020 / sub_1817C90 inline.
static const char *SwitchFlagNodeKey(const F3SwitchFlagNode *n)
{
    return (n->key.cap < 16) ? (const char *)n->key.u.buf
                             : (const char *)n->key.u.ptr;
}

// an F3AString's data pointer (the same SSO / heap idiom the provider ctors
// and the map walks inline).
static const char *F3AStringDataOf(const F3AString *s)
{
    return (s->cap < 16) ? (const char *)s->u.buf : (const char *)s->u.ptr;
}


//  SwitchFlagMapFind  (sub_1_18147E0, 0x18147F0 - 0x181487C) -- walk the
//  switch-flag map's key tree for `key` and return the best node: the tree is
//  ordered so a key sorting *before* the node's key goes right (the
//  original's reversed compare), every step the key sorts at-or-after records
//  that node, and the walk stops on the null / leaf sentinel (node + 0x45),
//  returning the last recorded node -- the map's header sentinel (map + 0x18)
//  when the tree is empty.  The key compare is AStringCompareChars over
//  min(node len, key len) bytes, and an equal prefix only breaks right when
//  the node's key is the shorter one.  thiscall + retn 4 in the original.
//  [NOT byte-identical] placement-dependent (the reversed-compare walk and the
//  AStringCompareChars call).
static void *SwitchFlagMapFind(void *map, const F3AString *key)
{
    F3SwitchFlagNode *header =
        (F3SwitchFlagNode *)*(DWORD *)((char *)map + 0x18);
    F3SwitchFlagNode *node =
        (F3SwitchFlagNode *)*(DWORD *)((char *)header + 4);
    F3SwitchFlagNode *best = header;
    const char *keyData = F3AStringDataOf(key);

    while (node->sentinel == 0)
    {
        unsigned int nodeLen = node->key.len;
        unsigned int n = (nodeLen < key->len) ? nodeLen : key->len;
        int cmp = AStringCompareChars(SwitchFlagNodeKey(node), keyData, n);
        int goRight = (cmp == 0) ? (nodeLen < key->len) : (cmp < 0);
        if (goRight)
            node = (F3SwitchFlagNode *)node->right;
        else
        {
            best = node;
            node = (F3SwitchFlagNode *)node->left;
        }
    }
    return best;
}


//  SwitchFlagMapLookup  (sub_1_1815020, 0x1815030 - 0x18150BF) -- the
//  switch-flag map's find: write the {owner, hit} pair into `out` and return
//  it.  out[0] is always the map's first word (the owner slot both callers
//  range-assert non-null), out[1] is the node SwitchFlagMapFind returned, or
//  the map's header sentinel (map + 0x18) when the key is absent or sorts
//  before the node's key (the AStringSliceCompare < 0 test) -- which is how
//  the Switch provider and 0x18128F0 tell "not in the map" from "in the map".
//  thiscall + retn 8 in the original; the _invalid_parameter_noinfo range
//  asserts (a null map / a null owner word) never fire on a live map and are
//  omitted.  [NOT byte-identical] placement-dependent (the
//  SwitchFlagMapFind / AStringSliceCompare calls).
static void *SwitchFlagMapLookup(void *map, DWORD *out, const F3AString *key)
{
    void *header = *(void **)((char *)map + 0x18);
    void *node = SwitchFlagMapFind(map, key);
    if (node != header)
    {
        F3SwitchFlagNode *n = (F3SwitchFlagNode *)node;
        if (AStringSliceCompare((F3AString *)key, 0, key->len,
                                SwitchFlagNodeKey(n), n->key.len) < 0)
            out[1] = (DWORD)header;
        else
            out[1] = (DWORD)node;
    }
    else
        out[1] = (DWORD)header;
    out[0] = *(DWORD *)map;
    return out;
}


//  SwitchFlagMapInsert  (sub_1_1817710, 0x1817720 - 0x181794F) -- the
//  switch-flag map's insert leaf: link a new {keyCopy, value} node into the
//  tree and hand back the {owner, node} pair.  Unimplemented in this build
//  (the map is never populated -- the provider framework is a dead path): on
//  this build's map the original's +0x1C word is 0, so its empty-tree branch
//  (sub_1_18165D0 over the header sentinel) does the whole insert; that
//  degrades here to the pair {the map's owner word, the map's header
//  sentinel}, which keeps the caller's `node != *(*(owner) + 0x18)` range
//  assert satisfied.  thiscall + retn 10h in the original.
static void *SwitchFlagMapInsert(void *map, DWORD *out, void *owner,
                                 void *node, F3AString *key)
{
    (void)owner; (void)node; (void)key;
    out[0] = *(DWORD *)map;
    out[1] = (DWORD)*(void **)((char *)map + 0x18);
    return out;
}


//  SwitchFlagMapValue  (sub_1_1817C90, 0x1817CA0 - 0x1817DFF) -- the
//  switch-flag map's operator[]: return the pointer to the matched node's +0x28
//  value string (node + 0x28), creating the entry first when the key is absent
//  or sorts before it -- a copy of the key plus an empty value scratch go
//  through SwitchFlagMapInsert and the two scratch strings are then freed (the
//  third, empty-source scratch, is reset-only).  The original recycles its
//  empty-source scratch's tail as the insert's out pair (a separate local here;
//  the overlap is an optimization only) and its two range asserts (a null owner
//  word, a node equal to the owner's header) never fire and are omitted.
//  thiscall + retn 4 in the original.
//  [NOT byte-identical] placement-dependent (the SwitchFlagMapFind /
//  AStringAssignRange / AStringSliceCompare / LHFree / SwitchFlagMapInsert
//  calls).
static void *SwitchFlagMapValue(void *map, const F3AString *key)
{
    void *header = *(void **)((char *)map + 0x18);
    F3SwitchFlagNode *node = (F3SwitchFlagNode *)SwitchFlagMapFind(map, key);

    if (node != header)
    {
        if (AStringSliceCompare((F3AString *)key, 0, key->len,
                                SwitchFlagNodeKey(node), node->key.len) >= 0)
            return (char *)node + 0x28;      // hit -- no create
    }
    {
        F3AString emptySource, keyCopy, emptyValue;
        DWORD insertPair[2];

        F3AStringReset(&emptySource);
        F3AStringReset(&keyCopy);
        AStringAssignRange(&keyCopy, (F3AString *)key, 0, 0xFFFFFFFFu);
        F3AStringReset(&emptyValue);
        AStringAssignRange(&emptyValue, &emptySource, 0, 0xFFFFFFFFu);
        SwitchFlagMapInsert(map, insertPair, *(void **)map, node, &keyCopy);
        node = (F3SwitchFlagNode *)insertPair[1];

        if (emptyValue.cap >= 16)
            LHFree((void *)emptyValue.u.ptr);
        emptyValue.cap = 15;
        emptyValue.len = 0;
        emptyValue.u.buf[0] = 0;

        if (keyCopy.cap >= 16)
            LHFree((void *)keyCopy.u.ptr);
        keyCopy.cap = 15;
        keyCopy.len = 0;
        keyCopy.u.buf[0] = 0;

        if (emptySource.cap >= 16)
            LHFree((void *)emptySource.u.ptr);
        emptySource.cap = 15;
        emptySource.len = 0;
        emptySource.u.buf[0] = 0;
    }
    return (char *)node + 0x28;
}


//  FileProviderSwitchCtor  (0x1813030 - 0x18134E4)  -- the "Switch"
//  file-provider ctor: read the provider config node's "Flag" and "Default"
//  attributes, resolve the active switch-flag string through the file
//  subsystem's +0x24 switch-flag map (SwitchFlagMapLookup -- a map hit takes
//  that entry's value string through SwitchFlagMapValue, a miss falls back to
//  the "Default" attribute and fails the whole ctor when that is empty too),
//  then walk the config node's child groups: every child must be named
//  "Case" (AStringCompareChars over the 4-byte prefix plus the length test --
//  anything else fails the whole ctor), its "Value" attribute is compared
//  against the active flag string (AStringCompareChars over min(len, len)
//  bytes plus the length tie-break, i.e. plain string equality), and the first
//  matching child's group is built through BuildVfsConfigGroup(this, pair, 1,
//  1) and returned.  The cursor is tested through vtable slot 20 and advanced
//  through vtable slot 3 between children; the walk ends when the cursor runs
//  out (0 is returned).  Each exit path frees the attribute strings exactly as
//  the original's teardown blocks do -- the SSO reset idiom included where the
//  original resets and left out where it does not (the child name on the
//  no-match path, the case value on the mismatch path).
//  thiscall + retn 4 in the original (the file subsystem in ECX -- its +0x24
//  switch-flag map is the lookup target -- and the {handle, config node} pair
//  on the stack; the pair's handle slot is never read here); declared cdecl
//  here per the project convention, the ctor only ever being stored as a
//  function pointer in the provider table (FileSubsysCtorBody).
//  [NOT byte-identical] placement-dependent (the E8 calls to F3AStringAssign /
//  VfsCfgNodeGetAttribute / LHFree / the helper chain and the
//  BuildVfsConfigGroup forwarder, the high-VA "Flag" / "Default" / "Case" /
//  "Value" rdata refs, the vtable dispatches and the security cookie).
static void *FileProviderSwitchCtor(void *fs, void **pair)
{
    void *node = pair[1];
    F3AString attrName;        // var_A0 -- the "Flag" / "Default" / "Value" scratch
    F3AString flag;            // var_20 -- the "Flag" attribute value
    F3AString deflt;           // var_74 -- the "Default" attribute value
    F3AString childName;       // var_58 -- the current child's name
    F3AString caseValue;       // var_3C -- the current "Case" child's "Value"
    F3AString *activeFlag;     // var_84 -- the resolved switch-flag string
    void *result = 0;

    F3AStringAssign(&attrName, "Flag", 4);
    VfsCfgNodeGetAttribute(node, &flag, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    F3AStringAssign(&attrName, "Default", 7);
    VfsCfgNodeGetAttribute(node, &deflt, &attrName);
    if (attrName.cap >= 16)
        LHFree((void *)attrName.u.ptr);

    //  the switch-flag map lookup.  The original writes the {owner, hit} pair
    //  over var_84 / var_80 and then reuses var_84 for the resolved flag
    //  string; the pair's owner word is only ever range-asserted.
    activeFlag = 0;
    {
        DWORD lookup[2];
        SwitchFlagMapLookup((char *)fs + 0x24, lookup, &flag);
        if (lookup[1] != *(DWORD *)((char *)fs + 0x3C))
            activeFlag = (F3AString *)SwitchFlagMapValue((char *)fs + 0x24, &flag);
        else if (deflt.len != 0)
            activeFlag = &deflt;
    }

    if (activeFlag != 0 && VfsCfgCursorHasChild(node) != 0)
    {
        for (;;)                            // the child-group walk
        {
            //  [NOTE] XmlCurrentNodeName can hand back null when the cursor
            //  carries no record; the original strlen-walks that null too (no
            //  guard), so none is added here.
            const char *childText = XmlCurrentNodeName(node);
            unsigned int childLen;
            int matched = 0;

            F3AStringReset(&childName);
            F3AStringAssign(&childName, childText, (unsigned int)strlen(childText));
            childLen = childName.len;

            if (AStringCompareChars(F3AStringDataOf(&childName), "Case",
                                    (childLen < 4) ? childLen : 4) != 0
                || childLen != 4)
            {
                //  a child that is not a "Case" fails the whole ctor: the
                //  cursor is advanced, then the child name / default / flag
                //  strings are torn down and 0 is returned.
                VfsCfgCursorAdvance(node);
                if (childName.cap >= 16)
                    LHFree((void *)childName.u.ptr);
                childName.cap = 15;
                childName.len = 0;
                childName.u.buf[0] = 0;
                if (deflt.cap >= 16)
                    LHFree((void *)deflt.u.ptr);
                deflt.cap = 15;
                deflt.len = 0;
                deflt.u.buf[0] = 0;
                if (flag.cap >= 16)
                    LHFree((void *)flag.u.ptr);
                return 0;
            }

            F3AStringAssign(&attrName, "Value", 5);
            VfsCfgNodeGetAttribute(node, &caseValue, &attrName);
            if (attrName.cap >= 16)
                LHFree((void *)attrName.u.ptr);

            {
                unsigned int flagLen = activeFlag->len;
                unsigned int valueLen = caseValue.len;
                unsigned int n = (flagLen < valueLen) ? flagLen : valueLen;
                matched = (AStringCompareChars(F3AStringDataOf(activeFlag),
                                               F3AStringDataOf(&caseValue), n) == 0
                           && flagLen == valueLen);
            }

            if (matched)
            {
                result = BuildVfsConfigGroup(fs, pair, 1, 1);
                VfsCfgCursorAdvance(node);
                if (caseValue.cap >= 16)
                    LHFree((void *)caseValue.u.ptr);
                caseValue.cap = 15;
                caseValue.len = 0;
                caseValue.u.buf[0] = 0;
                if (childName.cap >= 16)
                    LHFree((void *)childName.u.ptr);
                childName.cap = 15;
                childName.len = 0;
                childName.u.buf[0] = 0;
                if (deflt.cap >= 16)
                    LHFree((void *)deflt.u.ptr);
                deflt.cap = 15;
                deflt.len = 0;
                deflt.u.buf[0] = 0;
                if (flag.cap >= 16)
                    LHFree((void *)flag.u.ptr);
                return result;
            }

            //  no match -- drop the case value and the child name (the original
            //  frees both without an SSO reset here) and read the next child.
            if (caseValue.cap >= 16)
                LHFree((void *)caseValue.u.ptr);
            VfsCfgCursorAdvance(node);
            if (childName.cap >= 16)
                LHFree((void *)childName.u.ptr);
            if (VfsCfgCursorHasChild(node) == 0)
                break;                      // the cursor ran out
        }
    }

    //  the shared teardown (the flag absent from the map with no default, the
    //  cursor empty on entry, or the walk running out): the two attribute
    //  values are the only strings left alive on these paths.
    if (deflt.cap >= 16)
        LHFree((void *)deflt.u.ptr);
    deflt.cap = 15;
    deflt.len = 0;
    deflt.u.buf[0] = 0;
    if (flag.cap >= 16)
        LHFree((void *)flag.u.ptr);
    return 0;
}


// sub_1817B50 (0x1817B50 - 0x1817D14) -- look up (creating when absent) the
// file-provider registration node for a name and return a pointer to its
// ctor function slot. The provider table is unimplemented in this build, so
// the lookup degrades to a fixed slot the ctor pointer is written into
// (invisible in this build otherwise).
static DWORD g_fileProviderCtorSlot = 0;

static DWORD *FileProviderCtorSlot(F3AString *name)
{
    (void)name;
    return &g_fileProviderCtorSlot;
}


// sub_181D270 (0x181D270) -- register the config node under its name; returns
// a pointer to the stored-node slot. Unimplemented: a fixed slot.
static DWORD g_vfsCfgNodeSlot = 0;

static DWORD *VfsCfgNodeNameSlot(F3AString *name)
{
    (void)name;
    return &g_vfsCfgNodeSlot;
}


// sub_18194C0 (0x18194C0 - 0x18194EC) -- the 64-byte VFS config-node object
// ctor (the sub_181BA00 / sub_181BA80 node-slot inits). Unimplemented in
// this build: the block stays zeroed.
static void *VfsCfgNodeResCtor(void *obj)
{
    memset(obj, 0, 0x40);
    return obj;
}


static void *VfsCfgGroupNodeInit(void *obj, F3AString *name, void *handle, int flag)
{
    BYTE *b = (BYTE *)obj;
    DWORD *o = (DWORD *)obj;
    o[0] = (DWORD)g_VfsCfgNodeVtable;       // the CConfigNode vtable (0x1BC840C)
    b[8] = 0;                               // the embedded name string's SSO buffer[0]
    o[0x18 / 4] = 0;                        // name len
    o[0x1C / 4] = 15;                       // name cap (SSO)
    o[0x20 / 4] = (DWORD)handle;
    o[0] = (DWORD)g_VfsCfgNodeVtable;       // re-stored as the CGroupNode vtable
    void *w = LHAlloc(4);
    if (w != 0)
        *(void **)w = (void *)(b + 0x24);
    o[0x24 / 4] = (DWORD)w;
    o[0x30 / 4] = 0;
    o[0x34 / 4] = 0;
    o[0x38 / 4] = 0;
    b[60] = (BYTE)flag;
    if (handle != 0 && name->len != 0)
        *VfsCfgNodeNameSlot(name) = (DWORD)obj;   // sub_181D270
    return obj;
}


// sub_1803190 / sub_1815470 / sub_18154F0 (0x1803190 - 0x1803202, 0x1815470
// - 0x1815518, 0x18154F0 - 0x1815598) -- the shared member-slot initializer
// (usercall thiscall + retn 8; the two stack args are a spilled handle copy
// and go unused). Allocates a 4-byte heap wrapper holding the member-slot
// pointer (slot[0]) and a 48- or 72-byte sub-object (slot[6]) whose header
// words all point at itself, byte 44 = 1, byte 45 = 1 (the 72-byte variant
// uses bytes 68/69); slot[7] = 0.
static void FileSubsysSubObjInit(void *slot, unsigned int size)
{
    void *w = LHAlloc(4);
    if (w != 0)
        *(void **)w = slot;
    *(void **)slot = w;
    void *o = LHAlloc(size);
    if (o != 0)
        memset(o, 0, 12);
    BYTE *b = (BYTE *)o;
    b[size - 3] = 0;
    b[size - 4] = 1;
    *(void **)((char *)slot + 24) = o;
    if (o != 0)
    {
        b[size - 3] = 1;
        *(void **)o = o;
        *(void **)((char *)o + 4) = o;
        *(void **)((char *)o + 8) = o;
    }
    *(void **)((char *)slot + 28) = 0;
}


// sub_18134F0 (0x18134F0 - 0x1813754) -- the file-subsystem object ctor
// (thiscall + retn 4; the archive handle is the spilled stack arg): the
// 4-byte wrapper + 48-byte sub-object init (sub_1815470) over the +0x00
// member, the 64-byte config-node resource (sub_18194C0) at +0x20, the
// wrapper + 72-byte sub-object init (sub_18154F0) over the +0x24 member,
// +0x44 = 0, the archive handle at +0x48 (AddRef'd through vtable slot 1),
// the empty-name "group" node registration (sub_1819600, result into +0x44),
// then the six named file-provider registrations (sub_1817B50): Group /
// Bank / Win32 / Composite / Ref / Switch.
static void *FileSubsysCtorBody(void *obj, void *handle)
{
    DWORD *o = (DWORD *)obj;
    FileSubsysSubObjInit(obj, 48);                      // sub_1815470
    void *res = 0;
    void *resMem = LHAlloc(0x40);
    if (resMem != 0)
        res = VfsCfgNodeResCtor(resMem);                // sub_18194C0
    o[0x20 / 4] = (DWORD)res;
    FileSubsysSubObjInit((char *)obj + 0x24, 72);       // sub_18154F0
    o[0x44 / 4] = 0;
    o[0x48 / 4] = (DWORD)handle;
    if (handle != 0)
        F3CallVtable(handle, 1);                        // vtable slot 1 (AddRef)
    void *node = 0;
    void *nodeMem = LHAlloc(0x40);
    if (nodeMem != 0)
    {
        F3AString s;
        F3AStringReset(&s);
        F3AStringAssign(&s, "", 0);                     // byte_1BCE523, len 0
        node = VfsCfgGroupNodeInit(nodeMem, &s, res, 1);    // sub_1819600
    }
    o[0x44 / 4] = (DWORD)node;
    struct { const char *name; unsigned int len; void *ctor; } providers[] =
    {
        { "Group",     5, (void *)FileProviderGroupCtor },
        { "Bank",      4, (void *)FileProviderBankCtor },
        { "Win32",     5, (void *)FileProviderWin32Ctor },
        { "Composite", 9, (void *)FileProviderCompositeCtor },
        { "Ref",       3, (void *)FileProviderRefCtor },
        { "Switch",    6, (void *)FileProviderSwitchCtor },
    };
    for (int i = 0; i < 6; i++)
    {
        F3AString n;
        F3AStringReset(&n);
        F3AStringAssign(&n, providers[i].name, providers[i].len);
        *FileProviderCtorSlot(&n) = (DWORD)providers[i].ctor;    // sub_1817B50
        F3AStringFree(&n);
    }
    return obj;
}


// sub_1801A30 (0x1801A30 - 0x1801A95) -- the file-subsystem object ctor
// (thiscall + retn 4; the archive handle is the spilled stack arg): builds
// the object (FileSubsysCtorBody, sub_18134F0), the 4-byte heap wrapper at
// +0x4C (pointing at the member slot), three zeroed words at +0x58, the
// wrapper + 48-byte sub-object init (sub_1803190) over the +0x64 member,
// +0x84 = 0, and holds the archive handle at +0x88 (AddRef'd through vtable
// slot 1).
static void *FileSubsysCtor(void *obj, void *handle)
{
    DWORD *o = (DWORD *)obj;
    FileSubsysCtorBody(obj, handle);                    // sub_18134F0
    void *w = LHAlloc(4);
    if (w != 0)
        *(void **)w = (void *)((char *)obj + 0x4C);
    o[0x4C / 4] = (DWORD)w;
    o[0x58 / 4] = 0;
    o[0x5C / 4] = 0;
    o[0x60 / 4] = 0;
    FileSubsysSubObjInit((char *)obj + 0x64, 48);       // sub_1803190
    o[0x84 / 4] = 0;
    o[0x88 / 4] = (DWORD)handle;
    if (handle != 0)
        F3CallVtable(handle, 1);                        // vtable slot 1 (AddRef)
    return obj;
}


// sub_18030E0 (0x18030E0 - 0x18030F1) -- release every object pointer in
// the range [begin, end): each non-null entry through its vtable slot 2.
static void FileSubsysReleaseRange(void *begin, void *end)
{
    for (void **p = (void **)begin; p != (void **)end; p++)
        if (*p != 0)
            F3CallVtable(*p, 2);
}


// sub_1817FE0 (0x1817FE0) -- the 64-byte VFS config-node dtor. Unimplemented
// in this build: no-op.
static void VfsCfgNodeDtor(void *node) { (void)node; }

// sub_1803BE0 (0x1804620's +0x64-member reset, 0x1803BE0 - 0x1804058) --
// re-link the sub-object list to empty and release the dropped entries.
// Unimplemented in this build: no-op.
static void FileSubsysSubObjReset64(void *local, void *w, void *o, void *w2, void *o2)
{ (void)local; (void)w; (void)o; (void)w2; (void)o2; }

// sub_1816500 (0x1816500) -- the 72-byte sub-object list reset (+0x24
// member). Unimplemented in this build: no-op.
static void FileSubsysSubObjReset72(void *local, void *w, void *o, void *w2, void *o2)
{ (void)local; (void)w; (void)o; (void)w2; (void)o2; }

// sub_18171D0 (0x18171D0) -- the 48-byte sub-object list reset (+0x00
// member). Unimplemented in this build: no-op.
static void FileSubsysSubObjReset48(void *local, void *w, void *o, void *w2, void *o2)
{ (void)local; (void)w; (void)o; (void)w2; (void)o2; }


// sub_1813900 (0x1813900 - 0x18139AC) -- the file-subsystem dtor body:
// release the +0x44 group node through its vtable slot 0 (one arg, freeIt =
// 1), the +0x20 64-byte config-node resource (sub_1817FE0 + LHFree), and
// the +0x48 archive handle (vtable slot 2), then tear down the +0x24
// (sub_1816500) and +0x00 (sub_18171D0) sub-object pairs (list reset, LHFree
// the sub-object, zero the slot words, LHFree the wrapper).
static int FileSubsysDtorBody(void *obj)
{
    DWORD *o = (DWORD *)obj;
    void *group = (void *)o[0x44 / 4];
    if (group != 0)
        ((void (*)(void *, int))F3_VT(group)[0])(group, 1);
    void *res = (void *)o[0x20 / 4];
    if (res != 0)
    {
        VfsCfgNodeDtor(res);                            // sub_1817FE0
        LHFree(res);
    }
    void *handle = (void *)o[0x48 / 4];
    if (handle != 0)
        F3CallVtable(handle, 2);                        // vtable slot 2 (Release)
    char tmp[8];
    FileSubsysSubObjReset72(tmp,
        (void *)o[0x24 / 4], *(void **)o[0x3C / 4],
        (void *)o[0x24 / 4], (void *)o[0x3C / 4]);      // sub_1816500
    LHFree((void *)o[0x3C / 4]);                        // the 72-byte sub-object
    o[0x3C / 4] = 0;
    o[0x40 / 4] = 0;
    LHFree((void *)o[0x24 / 4]);                        // the 4-byte wrapper
    FileSubsysSubObjReset48(tmp,
        (void *)o[0x00 / 4], *(void **)o[0x00 / 4],
        (void *)o[0x00 / 4], (void *)o[0x18 / 4]);      // sub_18171D0
    LHFree((void *)o[0x18 / 4]);                        // the 48-byte sub-object
    o[0x18 / 4] = 0;
    o[0x1C / 4] = 0;
    LHFree((void *)o[0x00 / 4]);                        // the 4-byte wrapper
    return 0;                                           // the LHFree result
}


// sub_1804620 (0x1804620 - 0x18046C5) -- the file-subsystem object dtor:
// release the +0x88 and +0x84 held handles (vtable slot 2), tear down the
// +0x64 member (sub_1803BE0 list reset, LHFree the 48-byte sub-object at
// +0x7C, zero +0x7C / +0x80, LHFree the wrapper at +0x64), tear down the
// +0x4C member (the +0x58 object range released through sub_18030E0, LHFree
// +0x58, zero +0x58 .. +0x60, LHFree the wrapper at +0x4C), then tail-call
// the dtor body (sub_1813900).
static int FileSubsysDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    void *h1 = (void *)o[0x88 / 4];
    if (h1 != 0)
        F3CallVtable(h1, 2);                            // vtable slot 2 (Release)
    void *h2 = (void *)o[0x84 / 4];
    if (h2 != 0)
        F3CallVtable(h2, 2);
    char tmp[8];
    FileSubsysSubObjReset64(tmp,
        (void *)o[0x64 / 4], *(void **)o[0x7C / 4],
        (void *)o[0x64 / 4], (void *)o[0x7C / 4]);      // sub_1803BE0
    LHFree((void *)o[0x7C / 4]);                        // the 48-byte sub-object
    o[0x7C / 4] = 0;
    o[0x80 / 4] = 0;
    LHFree((void *)o[0x64 / 4]);                        // the 4-byte wrapper
    void *m58 = (void *)o[0x58 / 4];
    if (m58 != 0)
    {
        FileSubsysReleaseRange(m58, (void *)o[0x5C / 4]);   // sub_18030E0
        LHFree(m58);
    }
    o[0x58 / 4] = 0;
    o[0x5C / 4] = 0;
    o[0x60 / 4] = 0;
    LHFree((void *)o[0x4C / 4]);                        // the 4-byte wrapper
    return FileSubsysDtorBody(obj);                     // sub_1813900 (tail call)
}


// sub_1AD3940 (0x1AD3940 - 0x1AD394A) -- the atexit handler: destruct the
// global file-subsystem object (sub_1804620).
static void FileSubsysAtExit(void)
{
    FileSubsysDtor(g_fileSubsys);
}


//  GetFileSubsystem  (0x1801C20 - 0x1801C70)  -- the global file-subsystem
//  singleton getter (thiscall; the handle in ECX is spilled to the stack and
//  never read): on the first call it sets the 0x1E2D854 init flag, takes the
//  archive manager out of its slot (GetArchiveSlot, sub_180AC90 -- AddRef'd),
//  constructs the 0x8C-byte global object around it (FileSubsysCtor,
//  sub_1801A30), drops the temporary reference (vtable slot 2), and
//  registers the atexit destructor (sub_1AD3940 -> FileSubsysDtor). Always
//  returns the address of the global object (&unk_1E2D7C8).
//  [NOT byte-identical] placement-dependent (relative calls to
//  GetArchiveSlot / FileSubsysCtor / the atexit IAT thunk / the vtable
//  release) and refs the high-VA globals g_dword_1E2D854 / g_dword_1E2D864
//  and the embedded g_fileSubsys object at their original addresses.
void *GetFileSubsystem(void *obj)
{
    (void)obj;                     // the original spills it but never reads it
    if ((g_dword_1E2D854 & 1) == 0)
    {
        g_dword_1E2D854 |= 1;
        void *handle = 0;
        GetArchiveSlot((F3SharedBuffer **)&handle);     // sub_180AC90
        FileSubsysCtor(g_fileSubsys, handle);           // sub_1801A30
        if (handle != 0)
            F3CallVtable(handle, 2);                    // vtable slot 2 (Release)
        atexit(FileSubsysAtExit);
    }
    return g_fileSubsys;
}


// sub_180F350 (0x180F350 - 0x180F3C4) -- initialize the 0x20-byte
// VFS archive-collection object's 44-byte red-black-tree sentinel
// (thiscall + `retn 8`: the collection record in ECX, two stack arguments the
// callers push but this body never reads, and the record itself returned in
// EAX -- `mov eax, esi; pop esi; retn 8`).
//
//  void *VfsCollectionTreeInit(void *obj)   -- thiscall in ECX, returns obj
//
// Lays out the three-word collection header the rest of the VFS archive
// framework walks:
//   [0]       = the 4-byte heap wrapper, whose single word points back at the
//               object (the {base} half of every collection iterator; a null
//               or mismatched base is __invalid_parameter_noinfo in the
//               range-erase / search paths)
//   [6] (+0x18) = the 44-byte sentinel node, its three child links (+0x00 /
//               +0x04 / +0x08) self-linked and its two flag bytes set
//               (+0x28 = 1, +0x29 = 1 -- +0x29 is the end-of-tree marker every
//               node walk and the tree search test against)
//   [7] (+0x1C) = 0 (the live element count)
// The original stores zeros into only the three child words before
// self-linking them and leaves +0x0C .. +0x27 untouched, so this mirrors
// exactly those stores (the +0x1C / +0x20 record-range words belong to
// inserted nodes -- VfsCollectionTreeNodeDtor -- and are never read on a
// sentinel).  The archive framework is stubbed, so the tree stays empty
// (a single self-linked sentinel).
// [NOT byte-identical] placement-dependent (two relative E8 calls to LHAlloc,
// so the body cannot match the original's displacement-free form) and the two
// ignored stack arguments are not pushed by our callers.
static void *VfsCollectionTreeInit(void *obj)
{
    DWORD *o = (DWORD *)obj;
    void *w = LHAlloc(4);
    if (w != 0)
        *(void **)w = obj;
    o[0] = (DWORD)w;                            // [0] = the wrapper block
    BYTE *n = (BYTE *)LHAlloc(44);              // the 44-byte sentinel node
    o[6] = (DWORD)n;                            // [6] (+0x18) = the node
    if (n != 0)
    {
        ((DWORD *)n)[0] = 0;                    // +0x00 child link
        ((DWORD *)n)[1] = 0;                    // +0x04 child link
        ((DWORD *)n)[2] = 0;                    // +0x08 child link
        n[40] = 1;                              // +0x28 flag
        n[41] = 1;                              // +0x29 end-of-tree flag
        ((DWORD *)n)[0] = (DWORD)n;             // self-linked
        ((DWORD *)n)[1] = (DWORD)n;
        ((DWORD *)n)[2] = (DWORD)n;
    }
    o[7] = 0;                                   // [7] (+0x1C) = count 0
    return obj;
}


// sub_180F3D0 (0x180F3D0 - 0x180F444) -- the vector sibling of the above:
// the byte-for-byte same shape (thiscall + `retn 8`, returning the record) but
// with a 24-byte sentinel node whose flag bytes are +0x14 / +0x15 instead of
// +0x28 / +0x29.  The archive framework is stubbed, so the vector stays empty.
// [NOT byte-identical] placement-dependent (two relative E8 calls to LHAlloc).
static void *VfsCollectionVecInit(void *obj)
{
    DWORD *o = (DWORD *)obj;
    void *w = LHAlloc(4);
    if (w != 0)
        *(void **)w = obj;
    o[0] = (DWORD)w;                            // [0] = the wrapper block
    BYTE *n = (BYTE *)LHAlloc(24);              // the 24-byte sentinel node
    o[6] = (DWORD)n;                            // [6] (+0x18) = the node
    if (n != 0)
    {
        ((DWORD *)n)[0] = 0;                    // +0x00 link
        ((DWORD *)n)[1] = 0;                    // +0x04 link
        ((DWORD *)n)[2] = 0;                    // +0x08 link
        n[20] = 1;                              // +0x14 flag
        n[21] = 1;                              // +0x15 end-of-list flag
        ((DWORD *)n)[0] = (DWORD)n;             // self-linked
        ((DWORD *)n)[1] = (DWORD)n;
        ((DWORD *)n)[2] = (DWORD)n;
    }
    o[7] = 0;                                   // [7] (+0x1C) = count 0
    return obj;
}


// sub_180D970 (0x180D970 - 0x180DAF) -- the standalone pair-init helper of the
// global VFS archive collection: initialise *both* collection sub-objects of a
// 0x44-byte record -- the 44-byte-node red-black tree at +0x00 and the
// 24-byte-node vector at +0x20 -- then adopt the archive handle passed in the
// one stack argument (thiscall + `retn 4`: the record in ECX, the handle on the
// stack, the record returned in EAX).
//
//  void *VfsArchiveCollectionInitHandle(void *obj, void *handle)  -- thiscall + retn 4
//
// The body pushes the address of its own argument slot twice per init (the
// same idiom the live caller GetVfsArchiveCollection uses with its dead `char`
// local): VfsCollectionTreeInit / VfsCollectionVecInit never read those two out
// slots, so the slot only ever holds the handle argument.  The handle is then
// written to the record's +0x40 slot and AddRef'd through vtable slot 1 (the
// slot the record's own dtor, VfsArchiveCollectionDtor, later releases through
// vtable slot 1); a previously held handle is *not* released first, so this is
// an adopt-the-handle helper rather than a setter.  Identical work to the
// inlined sequence in GetVfsArchiveCollection (sub_180D9B0) minus the archive
// lookup and the atexit registration.
// [remaining orphan] no reference anywhere in the binary (no code xref, no
// vtable slot) -- an unreferenced instantiation kept for completeness.
// [NOT byte-identical] placement-dependent (the relative E8 calls to the two
// collection inits and to the handle's vtable AddRef).
static void *VfsArchiveCollectionInitHandle(void *obj, void *handle)
{
    DWORD *o = (DWORD *)obj;
    VfsCollectionTreeInit(obj);                 // the tree sub-object at +0x00
    VfsCollectionVecInit((void *)(o + 8));      // the vector sub-object at +0x20
    o[16] = (DWORD)handle;                      // +0x40 = the adopted handle
    if (handle != 0)
        F3CallVtable(handle, 1);                // vtable slot 1 (AddRef)
    return obj;
}


// sub_1810F30 (0x1810F30 - 0x1810F4A) -- the tree-only sibling orphan of the
// above (thiscall, `retn` with no stack argument): re-initialise just the
// 44-byte-node tree sub-object at +0x00 of the record in ECX and return the
// record.  The two out-slot arguments are the address of a dead stack
// temporary the original computes as `esp+7` / `esp+0Bh` after its two pushes
// (an odd, unaligned pointer into the caller's frame); neither
// VfsCollectionTreeInit nor anything else reads them, so they carry no state.
// [remaining orphan] no reference anywhere in the binary -- kept for
// completeness next to VfsCollectionTreeInit, whose entire body this forwards
// to.
// [NOT byte-identical] placement-dependent (the relative E8 call to
// VfsCollectionTreeInit).
static void *VfsArchiveCollectionTreeReinit(void *obj)
{
    VfsCollectionTreeInit(obj);                 // the tree sub-object at +0x00
    return obj;
}


// sub_180FFC0 (0x180FFC0 - 0x180FFD9) -- the vector twin of the orphan above,
// a second (byte-for-byte identical apart from the callee) dead-code
// instantiation sitting between the per-record vector reset (sub_180FF80) and
// sub_180FFE0: same thiscall / `push ecx; push esi` / dead `esp+7` /
// `esp+0Bh` out-slot prologue, but forwarding to VfsCollectionVecInit instead
// of VfsCollectionTreeInit, so it re-initialises just the 24-byte-node vector
// sub-object at +0x20 of the 0x44-byte collection record in ECX and returns the
// record.  IDA does not even make a function over the block (it lies in the gap
// between sub_180FF80 and sub_180FFE0), so it surfaces only as a code reference
// from the unanalyzed bytes into VfsCollectionVecInit; it is reconstructed here
// for completeness next to VfsArchiveCollectionTreeReinit.
// [remaining orphan] no function header, no code xref and no vtable slot
// anywhere in the binary -- kept for completeness next to
// VfsCollectionVecInit, whose entire body this forwards to.
// [NOT byte-identical] placement-dependent (the relative E8 call to
// VfsCollectionVecInit).
static void *VfsArchiveCollectionVecReinit(void *obj)
{
    VfsCollectionVecInit(obj);                  // the vector sub-object at +0x20
    return obj;
}


// sub_5B17B0 (0x5B17B0 - 0x5B17F5) -- clear a range of 36-byte (9-DWORD)
// records from first to last (exclusive): for each record, free the +0x04
// payload when the +0x18 type is >= 8 (through the heap-table free slot =
// LHFree), then set the type to 7, zero the +0x14 word, and zero the payload
// pointer's low word.  Shared by the VFS archive-collection tree nodes
// (VfsCollectionTreeNodeDtor) and the general record-table teardown
// (RecordVectorReserve / sub_5B0330 / sub_5B0350 / sub_5B1460).
// [NOT byte-identical] placement-dependent (relative call) and refs the
// high-VA heap table (0x02075B24) via LHFree.
static void ReleaseRecordRange(void *first, void *last)
{
    for (DWORD *r = (DWORD *)first; r != (DWORD *)last; r += 9)
    {
        if (r[6] >= 8)
            LHFree((void *)r[1]);
        r[6] = 7;
        r[5] = 0;
        *(WORD *)(r + 1) = 0;
    }
}


// sub_180F060 (0x180F060 - 0x180F0A4) -- the recursive vector-node dtor of
// the VFS archive-collection vector (cdecl): walks the 24-byte element nodes
// backward through the +0x00 links, stopping at the sentinel (byte +0x15 = 1).
// For each live node: recurse into the +0x08 link, release the +0x10 payload
// handle through vtable slot 1 when non-null, and LHFree the node.
// [NOT byte-identical] placement-dependent (relative recursive call + LHFree +
// the payload's vtable release).
static void VfsCollectionVecNodeDtor(void *node)
{
    for (DWORD *i = (DWORD *)node; ((BYTE *)i)[21] == 0; )
    {
        VfsCollectionVecNodeDtor((void *)i[2]);
        if (i[4] != 0)
            F3CallVtable((void *)i[4], 1);     // vtable slot 1 (Release)
        DWORD *next = (DWORD *)i[0];
        LHFree(i);
        i = next;
    }
}


// sub_18109B0 (0x18109B0 - 0x1810A1C) -- the recursive tree-node dtor of the
// VFS archive-collection tree (cdecl): walks the 44-byte red-black element
// nodes backward through the +0x00 links, stopping at the sentinel (byte
// +0x29 = 1).  For each live node: recurse into the +0x08 link, clear the
// [+0x1C, +0x20) 36-byte record range (ReleaseRecordRange) and LHFree the
// record block when present, zero the +0x1C / +0x20 / +0x24 fields, and
// LHFree the +0x10 block and the node.
// [NOT byte-identical] placement-dependent (relative recursive call +
// ReleaseRecordRange + LHFree).
static void VfsCollectionTreeNodeDtor(void *node)
{
    for (DWORD *i = (DWORD *)node; ((BYTE *)i)[41] == 0; )
    {
        VfsCollectionTreeNodeDtor((void *)i[2]);
        if (i[7] != 0)
        {
            ReleaseRecordRange((void *)i[7], (void *)i[8]);
            LHFree((void *)i[7]);
        }
        i[7] = 0;
        i[8] = 0;
        i[9] = 0;
        LHFree((void *)i[4]);
        DWORD *next = (DWORD *)i[0];
        LHFree(i);
        i = next;
    }
}


// sub_180DF70 (0x180DF70 - 0x180DFD3) -- advance a VFS archive-collection
// vector iterator by one element (thiscall; the 2-DWORD {base, node} iterator
// in ECX): a sentinel base or node is __invalid_parameter_noinfo; when the
// node's +0x08 link is the sentinel, walk the +0x00 links from the sentinel
// back to its predecessor (the last live node); otherwise follow the +0x04
// links while the iterator's node equals the candidate's +0x08 link, stopping
// at the sentinel, and the +0x04 value is stored.  Pure pointer logic.
// [NOT byte-identical] placement-dependent (relative call to
// __invalid_parameter_noinfo).
static void VfsCollectionVecIterAdvance(DWORD *it)
{
    if (it[0] == 0)
    {
        F3InvalidParam();
        return;                    // original: jmp __invalid_parameter_noinfo (no return)
    }
    DWORD *n = (DWORD *)it[1];
    if (((BYTE *)n)[21] != 0)
    {
        F3InvalidParam();
        return;                    // original: jmp __invalid_parameter_noinfo (no return)
    }
    DWORD *m = (DWORD *)n[2];
    if (((BYTE *)m)[21] != 0)
    {
        DWORD *x = m;
        while (((BYTE *)(*x))[21] == 0)
            x = (DWORD *)(*x);
        it[1] = (DWORD)x;
    }
    else
    {
        DWORD *x = (DWORD *)n[1];
        while (((BYTE *)x)[21] == 0 && it[1] == x[2])
        {
            it[1] = (DWORD)x;
            x = (DWORD *)x[1];
        }
        it[1] = (DWORD)x;
    }
}


// sub_180E070 (0x180E070 - 0x180E0D3) -- the tree sibling of the above, over
// the 44-byte nodes (the sentinel flag is byte +0x29 instead of +0x15).
// [NOT byte-identical] placement-dependent (relative call to
// __invalid_parameter_noinfo).
static void VfsCollectionTreeIterAdvance(DWORD *it)
{
    if (it[0] == 0)
    {
        F3InvalidParam();
        return;                    // original: jmp __invalid_parameter_noinfo (no return)
    }
    DWORD *n = (DWORD *)it[1];
    if (((BYTE *)n)[41] != 0)
    {
        F3InvalidParam();
        return;                    // original: jmp __invalid_parameter_noinfo (no return)
    }
    DWORD *m = (DWORD *)n[2];
    if (((BYTE *)m)[41] != 0)
    {
        DWORD *x = m;
        while (((BYTE *)(*x))[41] == 0)
            x = (DWORD *)(*x);
        it[1] = (DWORD)x;
    }
    else
    {
        DWORD *x = (DWORD *)n[1];
        while (((BYTE *)x)[41] == 0 && it[1] == x[2])
        {
            it[1] = (DWORD)x;
            x = (DWORD *)x[1];
        }
        it[1] = (DWORD)x;
    }
}


// ---- the 24-byte-node vector cluster's own MSVC _Rb_tree helpers ----
// The VFS archive-collection vector is a second, independent compilation of
// the same MSVC _Rb_tree template the tree cluster below uses, over 24-byte
// nodes whose colour byte sits at +0x14 and whose end-of-tree sentinel flag
// is +0x15 (the tree cluster's +0x28 / +0x29).  The four helpers below are
// that cluster's private copies; each has exactly one caller here.

// Forward declaration -- the vector element erase's invalid-iterator guard
// throws through the shared throw helper defined in the tree-cluster section
// below (its full definition stays there, next to the tree helpers).
static __declspec(noreturn) void VfsTreeThrowOutOfRange(void);


// sub_180DE30 (0x180DE30 - 0x180DE4B) -- rightmost node of the subtree rooted
// at `node` (cdecl, one argument): follow the +0x08 right links while the
// target is not the end-of-tree sentinel (byte +0x15 = 0) and return the last
// real node.  The single reference is the sentinel +0x08 rightmost refresh in
// VfsCollectionVecEraseElement.
// [NOT byte-identical] placement-dependent (the relative self-branch of the
// walk loop).
static void *VfsVecRightmost(void *node)
{
    DWORD *x = (DWORD *)node;
    while (((BYTE *)x[2])[21] == 0)
        x = (DWORD *)x[2];
    return x;
}


// sub_180DE50 (0x180DE50 - 0x180DE6A) -- leftmost node of the subtree rooted
// at `node` (cdecl, one argument): the mirror of VfsVecRightmost over the
// +0x00 left links.  The single reference is the sentinel +0x00 leftmost
// refresh in VfsCollectionVecEraseElement.
// [NOT byte-identical] placement-dependent (the relative self-branch).
static void *VfsVecLeftmost(void *node)
{
    DWORD *x = (DWORD *)node;
    while (((BYTE *)x[0])[21] == 0)
        x = (DWORD *)x[0];
    return x;
}


// sub_180E600 (0x180E600 - 0x180E64B) -- red-black rotate-left of node `x`
// (thiscall + `retn 4`: the collection record in ECX, `x` on the stack).
// The vector cluster's private copy of the tree cluster's VfsTreeRotateLeft:
// y = x->right takes x's place, x becomes y's left child, and the record's
// sentinel header (+0x18) root word (+0x04) is re-pointed when x was the
// root; the sentinel flag here is +0x15, not +0x29.
// [NOT byte-identical] placement-dependent (refs the high-VA sentinel through
// obj+0x18 and carries the relative call / retn shape).
static void VfsVecRotateLeft(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = (char *)*(void **)(X + 8);          // y = x->right
    char *yl = (char *)*(void **)Y;               // y->left

    *(void **)(X + 8) = yl;                       // x->right = y->left
    if (*(BYTE *)(yl + 0x15) == 0)
        *(void **)(yl + 4) = X;                   // y->left->parent = x

    char *xp = (char *)*(void **)(X + 4);         // x->parent
    *(void **)(Y + 4) = xp;                       // y->parent = x->parent

    char *sent = (char *)*(void **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4)) {              // x was the root
        *(void **)(sent + 4) = Y;
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    } else if (X == *(void **)(xp)) {             // x was the left child
        *(void **)(xp) = Y;
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    } else {                                      // x was the right child
        *(void **)(xp + 8) = Y;
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    }
}


// sub_180DE80 (0x180DE80 - 0x180DECF) -- red-black rotate-right of node `x`
// (thiscall + `retn 4`).  Mirror of VfsVecRotateLeft (y = x->left), over the
// +0x15 sentinel flag.
// [NOT byte-identical] placement-dependent (as above).
static void VfsVecRotateRight(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = (char *)*(void **)X;                // y = x->left
    char *yr = (char *)*(void **)(Y + 8);         // y->right

    *(void **)X = yr;                             // x->left = y->right
    if (*(BYTE *)(yr + 0x15) == 0)
        *(void **)(yr + 4) = X;                   // y->right->parent = x

    char *xp = (char *)*(void **)(X + 4);         // x->parent
    *(void **)(Y + 4) = xp;                       // y->parent = x->parent

    char *sent = (char *)*(void **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4)) {              // x was the root
        *(void **)(sent + 4) = Y;
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    } else if (X == *(void **)(xp + 8)) {         // x was the right child
        *(void **)(xp + 8) = Y;
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    } else {                                      // x was the left child
        *(void **)(xp) = Y;
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    }
}


// sub_180F450 (0x180F450 - 0x180F77F) -- erase one element from the VFS
// archive-collection vector (thiscall + `retn 0Ch`; the 0x20-byte collection
// record in ECX, the 2-DWORD out-iterator scratch and the {base, node}
// iterator pair on the stack).  The vector twin of
// VfsCollectionTreeEraseElement over the 24-byte nodes (+0x14 colour /
// +0x15 sentinel flag): `node` must not be the end-of-tree sentinel
// (std::out_of_range otherwise).  It advances the {base, node} iterator to
// the in-order successor (VfsCollectionVecIterAdvance), unlinks the erased
// node -- splicing the successor into its place and relinking the successor's
// own right subtree when it had two children -- refreshes the sentinel
// header's root / leftmost / rightmost words (VfsVecLeftmost /
// VfsVecRightmost), rebalances the red-black invariants when the erased node
// was black (VfsVecRotateLeft / VfsVecRotateRight), releases the node's +0x10
// payload block through its vtable slot 2, frees the node, decrements the
// element count (+0x1C) and writes {wrapper, successor} to the out pair
// (returned).
// Only reachable from the slow path of VfsCollectionVecEraseRange, which
// requires a non-empty collection -- never the case in this build.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// VfsCollectionVecIterAdvance / the four cluster rotations /
// VfsVecLeftmost / VfsVecRightmost / F3CallVtable / LHFree, the high-VA
// exception machinery, and the __security_cookie prologue the original's
// frame does not carry here).
static DWORD *VfsCollectionVecEraseElement(DWORD *obj, DWORD *out, DWORD base, DWORD node)
{
    DWORD *m    = obj;
    DWORD *sent = (DWORD *)obj[6];                // the 24-byte sentinel header

    if (((BYTE *)node)[21] != 0)
        VfsTreeThrowOutOfRange();                 // throws; does not return

    DWORD *N = (DWORD *)node;                     // the erased node (ebp)

    // Advance the {base, node} iterator to the in-order successor.  The
    // original advances the caller's own arg_4 / arg_8 stack slots in place
    // (they are adjacent); here the pair is staged in an adjacent 2-DWORD
    // local so the successor lands in `node` (used for out[1]).
    {
        DWORD it[2];
        it[0] = base;
        it[1] = node;
        VfsCollectionVecIterAdvance(it);
        node = it[1];                             // node <- successor
    }

    // Register-style locals mirroring the original's working registers.
    DWORD *eax = 0, *ecx = 0, *edx = 0, *esi = 0, *edi = 0;
    BYTE dl = 0;
    DWORD *left = 0, *right = 0;

    // ---- pick the node `edi` to splice in / relink, and relink the tree ----
    ecx = (DWORD *)N[0];                          // N->left
    if (((BYTE *)ecx)[21] != 0) {                 // N->left is the sentinel
        edi = (DWORD *)N[2];                      // edi = N->right
        goto splice;
    }
    edx = (DWORD *)N[2];                          // N->right
    if (((BYTE *)edx)[21] != 0) {                 // N->right is the sentinel
        edi = ecx;                                // edi = N->left
        goto splice;
    }
    // N has both children: the successor `S` moves into N's position.
    eax = (DWORD *)node;                          // S
    edi = (DWORD *)eax[2];                        // S->right
    if (eax == N)                                 // degenerate (S == N)
        goto splice;
    goto relink_s;

splice:
    esi = (DWORD *)N[1];                          // esi = N->parent
    if (((BYTE *)edi)[21] == 0)                   // splice in a real child
        edi[1] = (DWORD)esi;                      // (edi)->parent = N->parent

    if (sent[1] == (DWORD)N)                      // N was the root
        sent[1] = (DWORD)edi;
    else if (esi[0] == (DWORD)N)                  // N was the left child
        esi[0] = (DWORD)edi;
    else                                          // N was the right child
        esi[2] = (DWORD)edi;

    if (sent[0] == (DWORD)N) {                    // refresh the leftmost
        if (((BYTE *)edi)[21] != 0)
            sent[0] = (DWORD)esi;
        else
            sent[0] = (DWORD)VfsVecLeftmost((void *)edi);
    }
    if (sent[2] == (DWORD)N) {                    // refresh the rightmost
        if (((BYTE *)edi)[21] != 0)
            sent[2] = (DWORD)esi;
        else
            sent[2] = (DWORD)VfsVecRightmost((void *)edi);
    }
    goto rebalance;

relink_s:
    // S (=eax) takes N's spot; S's old position is spliced in S->right.
    ecx[1] = (DWORD)eax;                          // (N->left)->parent = S
    ecx = (DWORD *)N[0];                          // N->left
    eax[0] = (DWORD)ecx;                          // S->left = N->left
    if (eax != (DWORD *)N[2]) {                   // S is not directly N->right
        esi = (DWORD *)eax[1];                    // esi = S->parent
        if (((BYTE *)edi)[21] == 0)
            edi[1] = (DWORD)esi;                  // (S->right)->parent
        esi[0] = (DWORD)edi;                      // (S->parent)->left = S->right
        eax[2] = N[2];                            // S->right = N->right
        ((DWORD *)N[2])[1] = (DWORD)eax;          // (N->right)->parent = S
    } else {
        esi = eax;                                // esi = S (S is N->right)
    }

    // relink S (in N's spot) against N's parent
    {
        DWORD *Nparent = (DWORD *)N[1];
        if (sent[1] == (DWORD)N)
            sent[1] = (DWORD)eax;
        else if (Nparent[0] == (DWORD)N)
            Nparent[0] = (DWORD)eax;
        else
            Nparent[2] = (DWORD)eax;
        eax[1] = (DWORD)Nparent;                  // S->parent = N->parent
    }

    // S takes N's colour (N is freed below); the original guards the swap
    // with a "S->colour == N->colour" address comparison.
    if ((char *)eax + 20 != (char *)N + 20)
    {
        BYTE c = *(BYTE *)((char *)N + 20);
        *(BYTE *)((char *)N + 20) = *(BYTE *)((char *)eax + 20);
        *(BYTE *)((char *)eax + 20) = c;
    }
    goto rebalance;

rebalance:
    if (*(BYTE *)((char *)N + 20) != 1)           // N was red -> no fix-up
        goto free_node;
    if (edi == (DWORD *)sent[1])                  // edi is the root
        goto rebalance_done;
    for (;;) {
        if (*(BYTE *)((char *)edi + 20) != 1)     // edi is red
            goto rebalance_done;

        // ---- the sibling is `eax` (left or right of `esi` = N->parent) ----
        eax = (DWORD *)esi[0];                    // esi->left
        if (edi != eax)
            goto edi_right;

        // edi == esi->left: the sibling is esi->right
        eax = (DWORD *)esi[2];
        if (*(BYTE *)((char *)eax + 20) == 0) {   // sibling is red
            *(BYTE *)((char *)eax + 20) = 1;
            *(BYTE *)((char *)esi + 20) = 0;
            VfsVecRotateLeft((void *)m, (void *)esi);
            eax = (DWORD *)esi[2];
        }
        if (((BYTE *)eax)[21] != 0)               // sibling is the sentinel
            goto advance;
        left = (DWORD *)eax[0];
        right = (DWORD *)eax[2];
        if (*(BYTE *)((char *)left + 20) == 1 && *(BYTE *)((char *)right + 20) == 1) {
            *(BYTE *)((char *)eax + 20) = 0;      // both children black
            goto advance;
        }
        if (*(BYTE *)((char *)right + 20) == 1) { // far nephew black: swap
            *(BYTE *)((char *)left + 20) = 1;
            *(BYTE *)((char *)eax + 20) = 0;
            VfsVecRotateRight((void *)m, (void *)eax);
            eax = (DWORD *)esi[2];
        }
        // right is red: recolor, then rotate-left and finish
        dl = *(BYTE *)((char *)esi + 20);
        *(BYTE *)((char *)eax + 20) = dl;
        *(BYTE *)((char *)esi + 20) = 1;
        eax = (DWORD *)eax[2];
        *(BYTE *)((char *)eax + 20) = 1;
        VfsVecRotateLeft((void *)m, (void *)esi);
        goto rebalance_done;

edi_right:
        // edi == esi->right: the sibling is esi->left
        eax = (DWORD *)esi[0];
        if (*(BYTE *)((char *)eax + 20) == 0) {   // sibling is red
            *(BYTE *)((char *)eax + 20) = 1;
            *(BYTE *)((char *)esi + 20) = 0;
            VfsVecRotateRight((void *)m, (void *)esi);
            eax = (DWORD *)esi[0];
        }
        if (((BYTE *)eax)[21] != 0)               // sibling is the sentinel
            goto advance;
        left = (DWORD *)eax[0];
        right = (DWORD *)eax[2];
        if (*(BYTE *)((char *)left + 20) == 1 && *(BYTE *)((char *)right + 20) == 1) {
            *(BYTE *)((char *)eax + 20) = 0;      // both children black
            goto advance;
        }
        if (*(BYTE *)((char *)left + 20) == 1) {  // left black (right red)
            *(BYTE *)((char *)right + 20) = 1;
            *(BYTE *)((char *)eax + 20) = 0;
            VfsVecRotateLeft((void *)m, (void *)eax);
            eax = (DWORD *)esi[0];
        }
        // left is red: recolor, then rotate-right and finish
        dl = *(BYTE *)((char *)esi + 20);
        *(BYTE *)((char *)eax + 20) = dl;
        *(BYTE *)((char *)esi + 20) = 1;
        eax = (DWORD *)eax[0];
        *(BYTE *)((char *)eax + 20) = 1;
        VfsVecRotateRight((void *)m, (void *)esi);
        goto rebalance_done;

advance:
        edi = esi;                                // climb to the parent
        esi = (DWORD *)esi[1];
        if (edi == (DWORD *)sent[1])              // reached the root
            goto rebalance_done;
        continue;                                 // re-test at the new level

rebalance_done:
        *(BYTE *)((char *)edi + 20) = 1;          // mark the node black
    }

free_node:
    // Release the erased node's +0x10 payload block through its vtable slot 2
    // when non-null (the original never LHFree-s it directly), then free the
    // node itself.
    if (N[4] != 0)                                // +0x10 payload block
        F3CallVtable((void *)N[4], 2);            // vtable slot 2 (Release)
    LHFree((void *)N);
    {
        DWORD count = m[7];
        if (count > 0)
            m[7] = count - 1;
    }
    out[0] = m[0];                                // the 4-byte wrapper
    out[1] = node;                                // the successor
    return out;
}


// ---- the 44-byte-node red-black cluster's own MSVC _Rb_tree helpers ----
// The VFS archive-collection tree is a second, independent compilation of the
// same MSVC _Rb_tree template the bank tree (engine/banktree.cpp) uses, over
// 44-byte nodes whose colour byte sits at +0x28 and whose end-of-tree sentinel
// flag is +0x29 (the bank tree's +0x14 / +0x15).  The four helpers below are
// that cluster's private copies; each has exactly one caller cluster here.


// sub_180DD60 (0x180DD60 - 0x180DD7C) -- rightmost node of the subtree rooted
// at `node` (cdecl, one argument): follow the +0x08 right links while the
// target is not the end-of-tree sentinel (byte +0x29 = 0) and return the last
// real node.  The single reference is the sentinel +0x08 rightmost refresh in
// VfsCollectionTreeEraseElement.
// [NOT byte-identical] placement-dependent (the relative self-branch of the
// walk loop).
static void *VfsTreeRightmost(void *node)
{
    DWORD *x = (DWORD *)node;
    DWORD *r = (DWORD *)x[2];
    while (((BYTE *)r)[41] == 0)
    {
        x = r;
        r = (DWORD *)x[2];
    }
    return x;
}


// sub_180DD80 (0x180DD80 - 0x180DD9B) -- leftmost node of the subtree rooted
// at `node` (cdecl, one argument): the mirror of VfsTreeRightmost over the
// +0x00 left links.  The single reference is the sentinel +0x00 leftmost
// refresh in VfsCollectionTreeEraseElement.
// [NOT byte-identical] placement-dependent (the relative self-branch).
static void *VfsTreeLeftmost(void *node)
{
    DWORD *x = (DWORD *)node;
    DWORD *l = (DWORD *)x[0];
    while (((BYTE *)l)[41] == 0)
    {
        x = l;
        l = (DWORD *)x[0];
    }
    return x;
}


// sub_180E5A0 (0x180E5A0 - 0x180E5EB) -- red-black rotate-left of node `x`
// (thiscall + `retn 4`: the collection record in ECX, `x` on the stack).
// Standard MSVC _RotateLeft: y = x->right takes x's place, x becomes y's left
// child, and the record's sentinel header (+0x18) root word (+0x04) is
// re-pointed when x was the root.  The header's leftmost / rightmost words are
// not touched.
// [NOT byte-identical] placement-dependent (refs the high-VA sentinel through
// obj+0x18 and carries the relative call / retn shape).
static void VfsTreeRotateLeft(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = (char *)*(void **)(X + 8);          // y = x->right
    char *yl = (char *)*(void **)Y;               // y->left

    *(void **)(X + 8) = yl;                       // x->right = y->left
    if (*(BYTE *)(yl + 0x29) == 0)
        *(void **)(yl + 4) = X;                   // y->left->parent = x

    char *xp = (char *)*(void **)(X + 4);         // x->parent
    *(void **)(Y + 4) = xp;                       // y->parent = x->parent

    char *sent = (char *)*(void **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4)) {              // x was the root
        *(void **)(sent + 4) = Y;
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    } else if (X == *(void **)(xp)) {             // x was the left child
        *(void **)(xp) = Y;
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    } else {                                      // x was the right child
        *(void **)(xp + 8) = Y;
        *(void **)Y = X;
        *(void **)(X + 4) = Y;
    }
}


// sub_180DDB0 (0x180DDB0 - 0x180DE00) -- red-black rotate-right of node `x`
// (thiscall + `retn 4`).  Mirror of VfsTreeRotateLeft (y = x->left).  Also
// referenced from sub_1810270 (0x1810270), the cluster's insert fix-up.
// [NOT byte-identical] placement-dependent (as above).
static void VfsTreeRotateRight(void *obj, void *x)
{
    char *X = (char *)x;
    char *Y = (char *)*(void **)X;                // y = x->left
    char *yr = (char *)*(void **)(Y + 8);         // y->right

    *(void **)X = yr;                             // x->left = y->right
    if (*(BYTE *)(yr + 0x29) == 0)
        *(void **)(yr + 4) = X;                   // y->right->parent = x

    char *xp = (char *)*(void **)(X + 4);         // x->parent
    *(void **)(Y + 4) = xp;                       // y->parent = x->parent

    char *sent = (char *)*(void **)((char *)obj + 0x18);
    if (X == *(void **)(sent + 4)) {              // x was the root
        *(void **)(sent + 4) = Y;
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    } else if (X == *(void **)(xp + 8)) {         // x was the right child
        *(void **)(xp + 8) = Y;
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    } else {                                      // x was the left child
        *(void **)(xp) = Y;
        *(void **)(Y + 8) = X;
        *(void **)(X + 4) = Y;
    }
}


// The original's invalid-iterator guard routes through the CRT source-string
// builder (F3AStringAssign / AStringAssignRange), the std::logic_error
// intermediate object and the dword_4_1DDCF88 report handler before throwing
// std::out_of_range("invalid map/set<T> iterator"); the sentinel node the
// guard rejects never reaches it in this build, so a plain throw stands in
// (the BankTreeThrowOutOfRange precedent in engine/banktree.cpp).
static __declspec(noreturn) void VfsTreeThrowOutOfRange(void)
{
    throw std::out_of_range("invalid map/set<T> iterator");
}


// sub_1810650 (0x1810650 - 0x18109AA) -- erase one element from the VFS
// archive-collection tree (thiscall + `retn 0Ch`; the 0x20-byte collection
// record in ECX, the 2-DWORD out-iterator scratch and the {base, node}
// iterator pair on the stack):
//
//  DWORD *VfsCollectionTreeEraseElement(DWORD *obj, DWORD *out, DWORD base, DWORD node)
//
// `node` must not be the end-of-tree sentinel (std::out_of_range otherwise).
// It advances the {base, node} iterator to the in-order successor
// (VfsCollectionTreeIterAdvance), unlinks the erased node -- splicing the
// successor into its place and relinking the successor's own right subtree
// when it had two children -- refreshes the sentinel header's root /
// leftmost / rightmost words, rebalances the red-black invariants when the
// erased node was black, releases the node's 36-byte record range
// (ReleaseRecordRange over [+0x1C, +0x20) plus the +0x10 block), frees the
// node, decrements the element count (+0x1C) and writes {wrapper, successor}
// to the out pair (returned).
// Only reachable from the slow path of VfsCollectionTreeEraseRange, which
// requires a non-empty collection -- never the case in this build.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// VfsCollectionTreeIterAdvance / the four cluster rotations /
// VfsTreeLeftmost / VfsTreeRightmost / ReleaseRecordRange / LHFree, the
// high-VA exception machinery, and the __security_cookie prologue the
// original's frame does not carry here).
static DWORD *VfsCollectionTreeEraseElement(DWORD *obj, DWORD *out, DWORD base, DWORD node)
{
    DWORD *m    = obj;
    DWORD *sent = (DWORD *)obj[6];                // the 44-byte sentinel header

    if (((BYTE *)node)[41] != 0)
        VfsTreeThrowOutOfRange();                 // throws; does not return

    DWORD *N = (DWORD *)node;                     // the erased node (ebp)

    // Advance the {base, node} iterator to the in-order successor.  The
    // original advances the caller's own arg_4 / arg_8 stack slots in place
    // (they are adjacent); here the pair is staged in an adjacent 2-DWORD
    // local so the successor lands in `node` (used for out[1]).
    {
        DWORD it[2];
        it[0] = base;
        it[1] = node;
        VfsCollectionTreeIterAdvance(it);
        node = it[1];                             // node <- successor
    }

    // Register-style locals mirroring the original's working registers.
    DWORD *eax = 0, *ecx = 0, *edx = 0, *esi = 0, *edi = 0;
    BYTE dl = 0;
    DWORD *left = 0, *right = 0;

    // ---- pick the node `edi` to splice in / relink, and relink the tree ----
    ecx = (DWORD *)N[0];                          // N->left
    if (((BYTE *)ecx)[41] != 0) {                 // N->left is the sentinel
        edi = (DWORD *)N[2];                      // edi = N->right
        goto splice;
    }
    edx = (DWORD *)N[2];                          // N->right
    if (((BYTE *)edx)[41] != 0) {                 // N->right is the sentinel
        edi = ecx;                                // edi = N->left
        goto splice;
    }
    // N has both children: the successor `S` moves into N's position.
    eax = (DWORD *)node;                          // S
    edi = (DWORD *)eax[2];                        // S->right
    if (eax == N)                                 // degenerate (S == N)
        goto splice;
    goto relink_s;

splice:
    esi = (DWORD *)N[1];                          // esi = N->parent
    if (((BYTE *)edi)[41] == 0)                   // splice in a real child
        edi[1] = (DWORD)esi;                      // (edi)->parent = N->parent

    if (sent[1] == (DWORD)N)                      // N was the root
        sent[1] = (DWORD)edi;
    else if (esi[0] == (DWORD)N)                  // N was the left child
        esi[0] = (DWORD)edi;
    else                                          // N was the right child
        esi[2] = (DWORD)edi;

    if (sent[0] == (DWORD)N) {                    // refresh the leftmost
        if (((BYTE *)edi)[41] != 0)
            sent[0] = (DWORD)esi;
        else
            sent[0] = (DWORD)VfsTreeLeftmost((void *)edi);
    }
    if (sent[2] == (DWORD)N) {                    // refresh the rightmost
        if (((BYTE *)edi)[41] != 0)
            sent[2] = (DWORD)esi;
        else
            sent[2] = (DWORD)VfsTreeRightmost((void *)edi);
    }
    goto rebalance;

relink_s:
    // S (=eax) takes N's spot; S's old position is spliced in S->right.
    ecx[1] = (DWORD)eax;                          // (N->left)->parent = S
    ecx = (DWORD *)N[0];                          // N->left
    eax[0] = (DWORD)ecx;                          // S->left = N->left
    if (eax != (DWORD *)N[2]) {                   // S is not directly N->right
        esi = (DWORD *)eax[1];                    // esi = S->parent
        if (((BYTE *)edi)[41] == 0)
            edi[1] = (DWORD)esi;                  // (S->right)->parent
        esi[0] = (DWORD)edi;                      // (S->parent)->left = S->right
        eax[2] = N[2];                            // S->right = N->right
        ((DWORD *)N[2])[1] = (DWORD)eax;          // (N->right)->parent = S
    } else {
        esi = eax;                                // esi = S (S is N->right)
    }

    // relink S (in N's spot) against N's parent
    {
        DWORD *Nparent = (DWORD *)N[1];
        if (sent[1] == (DWORD)N)
            sent[1] = (DWORD)eax;
        else if (Nparent[0] == (DWORD)N)
            Nparent[0] = (DWORD)eax;
        else
            Nparent[2] = (DWORD)eax;
        eax[1] = (DWORD)Nparent;                  // S->parent = N->parent
    }

    // S takes N's colour (N is freed below); the original guards the swap
    // with a "S->colour == N->colour" address comparison.
    if ((char *)eax + 40 != (char *)N + 40)
    {
        BYTE c = *(BYTE *)((char *)N + 40);
        *(BYTE *)((char *)N + 40) = *(BYTE *)((char *)eax + 40);
        *(BYTE *)((char *)eax + 40) = c;
    }
    goto rebalance;

rebalance:
    if (*(BYTE *)((char *)N + 40) != 1)           // N was red -> no fix-up
        goto free_node;
    if (edi == (DWORD *)sent[1])                  // edi is the root
        goto rebalance_done;
    for (;;) {
        if (*(BYTE *)((char *)edi + 40) != 1)     // edi is red
            goto rebalance_done;

        // ---- the sibling is `eax` (left or right of `esi` = N->parent) ----
        eax = (DWORD *)esi[0];                    // esi->left
        if (edi != eax)
            goto edi_right;

        // edi == esi->left: the sibling is esi->right
        eax = (DWORD *)esi[2];
        if (*(BYTE *)((char *)eax + 40) == 0) {   // sibling is red
            *(BYTE *)((char *)eax + 40) = 1;
            *(BYTE *)((char *)esi + 40) = 0;
            VfsTreeRotateLeft((void *)m, (void *)esi);
            eax = (DWORD *)esi[2];
        }
        if (((BYTE *)eax)[41] != 0)               // sibling is the sentinel
            goto advance;
        left = (DWORD *)eax[0];
        right = (DWORD *)eax[2];
        if (*(BYTE *)((char *)left + 40) == 1 && *(BYTE *)((char *)right + 40) == 1) {
            *(BYTE *)((char *)eax + 40) = 0;      // both children black
            goto advance;
        }
        if (*(BYTE *)((char *)right + 40) == 1) { // far nephew black: swap
            *(BYTE *)((char *)left + 40) = 1;
            *(BYTE *)((char *)eax + 40) = 0;
            VfsTreeRotateRight((void *)m, (void *)eax);
            eax = (DWORD *)esi[2];
        }
        // right is red: recolor, then rotate-left and finish
        dl = *(BYTE *)((char *)esi + 40);
        *(BYTE *)((char *)eax + 40) = dl;
        *(BYTE *)((char *)esi + 40) = 1;
        eax = (DWORD *)eax[2];
        *(BYTE *)((char *)eax + 40) = 1;
        VfsTreeRotateLeft((void *)m, (void *)esi);
        goto rebalance_done;

edi_right:
        // edi == esi->right: the sibling is esi->left
        eax = (DWORD *)esi[0];
        if (*(BYTE *)((char *)eax + 40) == 0) {   // sibling is red
            *(BYTE *)((char *)eax + 40) = 1;
            *(BYTE *)((char *)esi + 40) = 0;
            VfsTreeRotateRight((void *)m, (void *)esi);
            eax = (DWORD *)esi[0];
        }
        if (((BYTE *)eax)[41] != 0)               // sibling is the sentinel
            goto advance;
        left = (DWORD *)eax[0];
        right = (DWORD *)eax[2];
        if (*(BYTE *)((char *)left + 40) == 1 && *(BYTE *)((char *)right + 40) == 1) {
            *(BYTE *)((char *)eax + 40) = 0;      // both children black
            goto advance;
        }
        if (*(BYTE *)((char *)left + 40) == 1) {  // left black (right red)
            *(BYTE *)((char *)right + 40) = 1;
            *(BYTE *)((char *)eax + 40) = 0;
            VfsTreeRotateLeft((void *)m, (void *)eax);
            eax = (DWORD *)esi[0];
        }
        // left is red: recolor, then rotate-right and finish
        dl = *(BYTE *)((char *)esi + 40);
        *(BYTE *)((char *)eax + 40) = dl;
        *(BYTE *)((char *)esi + 40) = 1;
        eax = (DWORD *)eax[0];
        *(BYTE *)((char *)eax + 40) = 1;
        VfsTreeRotateRight((void *)m, (void *)esi);
        goto rebalance_done;

advance:
        edi = esi;                                // climb to the parent
        esi = (DWORD *)esi[1];
        if (edi == (DWORD *)sent[1])              // reached the root
            goto rebalance_done;
        continue;                                 // re-test at the new level

rebalance_done:
        *(BYTE *)((char *)edi + 40) = 1;          // mark the node black
    }

free_node:
    // Release the erased node's payload: the 36-byte record range in
    // [+0x1C, +0x20) and the +0x10 block, then the node itself.  The original
    // pushes four values before ReleaseRecordRange (the caller's out slot and
    // &node->+0x18 ride along as dead arguments) and cleans them together with
    // the LHFree argument in one `add esp, 14h`.
    if (N[7] != 0)                                // +0x1C record begin
    {
        ReleaseRecordRange((void *)N[7], (void *)N[8]);   // [+0x1C, +0x20)
        LHFree((void *)N[7]);
    }
    N[7] = 0;
    N[8] = 0;
    N[9] = 0;
    LHFree((void *)N[4]);                         // +0x10 payload block
    LHFree((void *)N);
    {
        DWORD count = m[7];
        if (count > 0)
            m[7] = count - 1;
    }
    out[0] = m[0];                                // the 4-byte wrapper
    out[1] = node;                                // the successor
    return out;
}


// sub_180FA60 (0x180FA60 - 0x180FB3E) -- erase a range of elements from the
// VFS archive-collection vector (thiscall + `retn 14h` hybrid; declared as a
// free function here): the 0x20-byte collection record in ECX, the 2-DWORD
// out iterator pair, and the begin / end iterator pairs (each {base, node};
// the begin pair is advanced in place).  A base that is null or != the
// collection's 4-byte wrapper is __invalid_parameter_noinfo.  The fast path
// (begin node == the sentinel's +0x00 value and end node == the sentinel
// itself, i.e. the whole collection in its empty state) destroys the first
// node (VfsCollectionVecNodeDtor),
// resets the list to a single self-linked sentinel with the count zeroed,
// and returns {wrapper, sentinel}.  The slow path advances the begin
// iterator (VfsCollectionVecIterAdvance) and erases the current element
// (VfsCollectionVecEraseElement) until the end node is reached.
// [NOT byte-identical] placement-dependent (relative calls to the node dtor
// / iterator advance / element erase / __invalid_parameter_noinfo).
static DWORD *VfsCollectionVecEraseRange(DWORD *obj, DWORD *out,
    DWORD beginBase, DWORD beginNode, DWORD endBase, DWORD endNode)
{
    DWORD *node = (DWORD *)obj[6];
    if (beginBase == 0 || beginBase != obj[0])
        F3InvalidParam();
    if (beginNode == node[0])
    {
        if (endBase == 0 || endBase != obj[0])
            F3InvalidParam();
        if (endNode == (DWORD)node)
        {
            VfsCollectionVecNodeDtor((void *)node[1]);   // destroy the list
            node[1] = (DWORD)node;
            obj[7] = 0;                                  // count
            node[0] = (DWORD)node;
            node[2] = (DWORD)node;
            out[1] = node[0];
            out[0] = obj[0];                             // wrapper
            return out;
        }
    }
    DWORD it[2] = { beginBase, beginNode };
    DWORD cur = beginBase;
    DWORD last = beginNode;
    for (;;)
    {
        if (cur == 0 || cur != endBase)
            F3InvalidParam();
        last = it[1];
        if (it[1] == endNode)
            break;
        VfsCollectionVecIterAdvance(it);
        DWORD tmp[2];
        VfsCollectionVecEraseElement(obj, tmp, cur, last);
        cur = it[0];
    }
    out[0] = obj[0];                                     // wrapper
    out[1] = last;
    return out;
}


// sub_1810D20 (0x1810D20 - 0x1810DFB) -- the tree sibling of the above, over
// the 44-byte red-black nodes (VfsCollectionTreeNodeDtor /
// VfsCollectionTreeIterAdvance / VfsCollectionTreeEraseElement).
// [NOT byte-identical] placement-dependent (relative calls to the node dtor
// / iterator advance / element erase / __invalid_parameter_noinfo).
static DWORD *VfsCollectionTreeEraseRange(DWORD *obj, DWORD *out,
    DWORD beginBase, DWORD beginNode, DWORD endBase, DWORD endNode)
{
    DWORD *node = (DWORD *)obj[6];
    if (beginBase == 0 || beginBase != obj[0])
        F3InvalidParam();
    if (beginNode == node[0])
    {
        if (endBase == 0 || endBase != obj[0])
            F3InvalidParam();
        if (endNode == (DWORD)node)
        {
            VfsCollectionTreeNodeDtor((void *)node[1]);  // destroy the tree
            node[1] = (DWORD)node;
            obj[7] = 0;                                  // count
            node[0] = (DWORD)node;
            node[2] = (DWORD)node;
            out[1] = node[0];
            out[0] = obj[0];                             // wrapper
            return out;
        }
    }
    DWORD it[2] = { beginBase, beginNode };
    DWORD cur = beginBase;
    DWORD last = beginNode;
    for (;;)
    {
        if (cur == 0 || cur != endBase)
            F3InvalidParam();
        last = it[1];
        if (it[1] == endNode)
            break;
        VfsCollectionTreeIterAdvance(it);
        DWORD tmp[2];
        VfsCollectionTreeEraseElement(obj, tmp, cur, last);
        cur = it[0];
    }
    out[0] = obj[0];                                     // wrapper
    out[1] = last;
    return out;
}


// sub_1810F50 (0x1810F50 - 0x1810FD6) -- the global VFS archive-collection
// dtor (thiscall; the 0x1E2D870 collection record in ECX): release the held
// archive handle (+0x40 = 0x1E2D8B0) through vtable slot 1 when non-null,
// erase + free the 24-byte-node vector sub-object at +0x20 (0x1E2D890) --
// the whole-range erase, then LHFree the sentinel node and the 4-byte
// wrapper, the node / count fields zeroed -- and do the same for the
// 44-byte-node tree sub-object at +0x00.
// [NOT byte-identical] placement-dependent (relative calls to the two range
// erases / LHFree / the handle's vtable release).
//  [DEVIATION FIX, crash #44] the original indexes ONE contiguous 0x44-byte
//  record (1E2D870: tree sub-object, +0x20 vector sub-object, +0x38/+0x40 the
//  sentinel/handle words) via the thiscall `obj` in ECX.  The rebuild models
//  the record as SEPARATE statics (g_unk_1E2D870 / g_unk_1E2D890 /
//  g_dword_1E2D8B0) and the linker does not keep them contiguous: with the
//  single AtExit call site, MSVC 2008 constant-propagated obj =
//  &g_unk_1E2D870 and compiled obj[16] as a direct read of the global at
//  record+0x40 -- which the linker filled with an unrelated static
//  (g_stru_2122E08, first word 0xFFFFFFFF), not the handle.  The handle
//  field read 0xFFFFFFFF (non-null) and the vt[1] release dispatched off -1
//  (c0000005 in the atexit path).  Read the real globals instead of indexing
//  the record; the +0x18/+0x20 sub-object fields happened to land contiguously
//  in this build, but the globals name them without an adjacency assumption.
static void VfsArchiveCollectionDtor(void)
{
    DWORD out[2];
    if (g_dword_1E2D8B0 != 0)                            // +0x40 = 0x1E2D8B0
        F3CallVtable(g_dword_1E2D8B0, 1);                // vtable slot 1 (Release)
    DWORD *vnode = (DWORD *)g_unk_1E2D890[6];            // +0x38 = 0x1E2D8A8
    VfsCollectionVecEraseRange(g_unk_1E2D890, out, g_unk_1E2D890[0],
                               vnode[0], g_unk_1E2D890[0], (DWORD)vnode);
    LHFree((void *)vnode);
    g_unk_1E2D890[6] = 0;
    g_unk_1E2D890[7] = 0;
    LHFree((void *)g_unk_1E2D890[0]);
    DWORD *tnode = (DWORD *)g_unk_1E2D870[6];            // +0x18 = 0x1E2D888
    VfsCollectionTreeEraseRange(g_unk_1E2D870, out, g_unk_1E2D870[0],
                                tnode[0], g_unk_1E2D870[0], (DWORD)tnode);
    LHFree((void *)tnode);
    g_unk_1E2D870[6] = 0;
    g_unk_1E2D870[7] = 0;
    LHFree((void *)g_unk_1E2D870[0]);
}


// sub_1AD39E0 (0x1AD39E0 - 0x1AD39EA) -- the atexit destructor for the
// global VFS archive collection: destruct the 0x1E2D870 collection record
// (VfsArchiveCollectionDtor).  Registered by GetVfsArchiveCollection; in this
// build the handle is null and both collections hold only their sentinels, so
// it frees the two 4-byte wrappers + two sentinel nodes and zeroes the fields.
// [NOT byte-identical] placement-dependent (the original is
// `mov ecx, offset dword_1E2D870; jmp sub_1810F50`).
static void VfsArchiveCollectionAtExit(void)
{
    VfsArchiveCollectionDtor();
}


// sub_180D9B0 (0x180D9B0 - 0x180DA37) -- the lazy one-time init of the global
// VFS archive collection (guarded by the g_dword_1E2D8B4 flag): the archive
// handle (GetArchiveSlot, AddRef'd) is taken, the two collection sub-objects
// are initialized (the 44-byte tree sentinel at g_unk_1E2D870 and the 24-byte
// vector sentinel at g_unk_1E2D890), the handle is stored at g_dword_1E2D8B0
// (its reference bumped and the temporary dropped), and the atexit destructor
// (VfsArchiveCollectionAtExit, sub_1AD39E0) is registered.  Always returns
// &g_unk_1E2D870.
//  [NOT byte-identical] placement-dependent (relative calls to GetArchiveSlot /
//  the two collection sub-object inits / the vtable AddRef + Release /
//  _atexit) and refs the high-VA globals at their original addresses.
extern void *GetVfsArchiveCollection(void)
{
    if ((g_dword_1E2D8B4 & 1) == 0)
    {
        g_dword_1E2D8B4 |= 1;
        F3SharedBuffer *slot = 0;
        F3SharedBuffer *handle = *GetArchiveSlot(&slot);    // sub_180AC90
        VfsCollectionTreeInit(g_unk_1E2D870);               // sub_180F350
        VfsCollectionVecInit(g_unk_1E2D890);                // sub_180F3D0
        g_dword_1E2D8B0 = handle;
        if (handle != 0)
            F3CallVtable(handle, 1);                        // vtable slot 1 (AddRef)
        if (slot != 0)
            F3CallVtable(slot, 2);                          // vtable slot 2 (Release)
        atexit(VfsArchiveCollectionAtExit);
    }
    return g_unk_1E2D870;
}



// sub_180F0E0 (0x180F0E0 - 0x180F167) -- the VFS archive-collection tree search
// (thiscall + retn 8; the archive collection in ECX, the 2-DWORD out slot and
// the hash on the stack).  Walks the 44-byte red-black sentinel node at
// [collection+0x18] (the sentinel's [1] word names the search root; the walk
// descends the left/right child links keyed by the node's [3] sort key until a
// node whose byte at +0x29 is set -- a leaf/end marker -- is reached, keeping
// the last candidate in v6) and then writes the out slot as (root wrapper,
// found node or sentinel): the root wrapper (the 4-byte heap block at
// [collection+0]) in slot 0 and the found node (the search's v6) or the
// sentinel itself in slot 1.  The failure case (the walk never matched, or the
// hash is strictly below the node's sort key) writes the sentinel into slot 1.
// Pure pointer logic over the 44-byte tree node layout (VfsCollectionTreeInit's
// sentinel; live nodes inserted by the archive framework, out of scope here).
// [NOT byte-identical] placement-dependent (relative calls to
// __invalid_parameter_noinfo).
extern void *VfsCollectionTreeSearch(void *collection, DWORD *out, int *hash)
{
    DWORD *sentinel = (DWORD *)((DWORD *)collection)[6];
    DWORD *v5 = (DWORD *)sentinel[1];
    DWORD *v6 = sentinel;
    while (((BYTE *)v5)[0x29] == 0)
    {
        if ((unsigned int)v5[3] >= (unsigned int)*hash)
        {
            v6 = v5;
            v5 = (DWORD *)v5[0];
        }
        else
        {
            v5 = (DWORD *)v5[2];
        }
    }
    DWORD *wrapper = (DWORD *)((DWORD *)collection)[0];
    if (wrapper == 0)
        F3InvalidParam();
    if (v6 == sentinel || (unsigned int)*hash < (unsigned int)v6[3])
    {
        out[0] = (DWORD)wrapper;
        out[1] = (DWORD)sentinel;
    }
    else
    {
        out[0] = (DWORD)wrapper;
        out[1] = (DWORD)v6;
    }
    return out;
}


// FileSubsysEntryAdvance (sub_1801EE0, 0x1801EE0 - 0x1801F43) -- the
// file-subsystem entry-list iterator walker.  Takes the 8-byte frame [the
// iterator, the current search target] (the caller is FileSubsysEntrySearch,
// which keeps the 2-DWORD slot at the iterator position): the caller expects
// [this] == the iterator (must be non-null, else __invalid_parameter_noinfo)
// and [this+1] == the current search target (the 48-byte sub-object whose
// byte at +0x2D must be zero).  On a "leaf" target (byte +0x2D == 0), walks
// the sub-object at [target+8]: when that node's own +0x2D byte is non-zero,
// walks the +4 chain (the [1] word of the root walk target, then +1 each
// step), keeping the last node whose byte +0x2D was zero and writing it back
// into [this+1]; when that sub-object's +0x2D byte is zero, walks the root
// sub-object's chain ([root+0]) the same way, leaving the last node
// ([this+1] updated each step) until a byte +0x2D is non-zero.  On any
// "invalid parameter" (the iterator is null, or the target's byte +0x2D is
// non-zero) the original __invalid_parameter_noinfo fires (noreturn); here
// F3InvalidParam is a no-op and we return gracefully.
// [NOT byte-identical] placement-dependent (relative calls to
// __invalid_parameter_noinfo).
static void FileSubsysEntryAdvance(DWORD *frame)
{
    if (frame[0] == 0)
    {
        // the iterator is null -- the original jumps to the noreturn
        // __invalid_parameter_noinfo; here we return gracefully.
        F3InvalidParam();
        return;
    }
    DWORD target = frame[1];
    if (((BYTE *)target)[45] != 0)
    {
        // the target is not a leaf/sentinel node -- the original jumps to the
        // noreturn __invalid_parameter_noinfo; here we return gracefully.
        F3InvalidParam();
        return;
    }
    {
        DWORD v3 = ((DWORD *)target)[2];   // [target+8]
        if (((BYTE *)v3)[45] != 0)
        {
            // the +0x2D byte of v3 is set: the [1]-chain walk
            DWORD i = ((DWORD *)target)[1];   // [target+4]
            while (((BYTE *)i)[45] == 0)
            {
                if (frame[1] != ((DWORD *)i)[2])
                    break;
                frame[1] = i;
                i = ((DWORD *)i)[1];   // [i+4]
            }
            frame[1] = i;
        }
        else
        {
            // the +0x2D byte of v3 is clear: the root chain walk
            DWORD j = ((DWORD *)v3)[0];
            while (((BYTE *)j)[45] == 0)
            {
                v3 = j;
                j = ((DWORD *)j)[0];
            }
            frame[1] = v3;
        }
    }
}


// FileSubsysEntrySearch (sub_18014F0, 0x18014F0 - 0x180156F) -- the file
// subsystem's 48-byte entry-list red-black tree search (thiscall: the
// file-subsystem and the entry on the stack).  Walks the sentinel node at
// [fs+0x7C] looking for the node whose [10] word (byte offset 0x28, the entry
// hash slot) matches the entry, advancing the iterator (FileSubsysEntryAdvance,
// sub_1801EE0) on each miss.
// [NOT byte-identical] placement-dependent (relative calls to
// __invalid_parameter_noinfo / FileSubsysEntryAdvance).
extern int FileSubsysEntrySearch(void *fileSubsystem, void *entry)
{
    DWORD *fs = (DWORD *)fileSubsystem;
    DWORD frame[2];   // [0] = the iterator (the wrapper), [1] = the search target
    frame[0] = *(DWORD *)(fs + 25);            // *(fs+100)
    frame[1] = ((DWORD *)(*(DWORD *)(fs + 31)))[0];   // **(fs+124)

    for (;;)
    {
        DWORD v5 = *(DWORD *)(fs + 31);      // *(fs+124)
        DWORD iter = frame[0];
        DWORD target = frame[1];
        if (iter == 0 || iter != *(DWORD *)(fs + 25))
            F3InvalidParam();   // __invalid_parameter_noinfo (no return)
        if (target == v5)
            break;               // target == the sentinel -> stop, return 0
        DWORD node = 0;
        if (iter == 0)
            F3InvalidParam();
        else
            node = *(DWORD *)iter;          // *v4
        if (target == ((DWORD *)node)[6])
            F3InvalidParam();
        if (*(DWORD *)(target + 40) == (DWORD)entry)
            return 1;                        // [target+0x28] == the entry
        FileSubsysEntryAdvance(frame);
    }
    return 0;
}


// sub_180D220 (0x180D220 - 0x180D3E1) -- the file subsystem's per-entry VFS
// reload (thiscall + retn 0Ch; the archive collection in ECX, the out entry
// slot, the entry, and the .vfsconfig path F3WString on the stack).  Hashes the
// path (GetWideStringHash / sub_56DFD0), looks the entry up in the archive
// collection (sub_180F0E0 tree search), and dispatches the matched provider's
// reload (the entry vtable[4] with the path / provider index).
//
// Fast path (empty tree): the search writes the sentinel into slot 1, so the
// entry's vtable[4] is dispatched directly with the original path and flag 1:
// (this = entry, out = the caller's out slot, path = the F3WString, flag = 1);
// the out pointer is returned.
//
// Slow path (a node was found): the archive handle is taken (GetFileSubsystem,
// whose this is the found node used as a 4-byte scratch out-slot), the file
// subsystem's entry list is searched (sub_18014F0 -- the 48-byte entry-list
// red-black tree search (FileSubsysEntrySearch / FileSubsysEntryAdvance,
// sub_1801EE0); in this build the list is always empty so the search breaks
// on the first iteration and returns 0), and the entry's
// vtable[4] is dispatched with the node's [7] word as the provider index: a
// "matching data entry" (v13 != 0) takes the reload dispatch and writes the
// reloaded entry into the out slot (releasing the new wide string through
// vtable slots 1 + 2); otherwise the 36-byte per-index walk re-dispatches
// vtable[4] with the out slot pointed at the node's [4] word's guarded bounds
// and, on success, returns the out slot (releasing the new wide string through
// vtable slots 1 + 2).  A v14 == max index in the walk clears the out slot and
// returns the out pointer.
//
// [NOT byte-identical] placement-dependent (relative calls to
// GetWideStringHash / VfsCollectionTreeSearch / GetFileSubsystem /
// FileSubsysEntrySearch / the entry vtable[4] dispatch + the vtable[1] / [2]
// stdcall releases + the __security_cookie prologue of the callees).
extern void *VfsReloadFileEntry(void *collection, void **out, void *entry, void *path)
{
    void *v4 = path;               // the original path (the F3WString address)

    int hash = GetWideStringHash((F3WString *)path);   // sub_56DFD0 (the cached FNV hash)

    // the tree search (sub_180F0E0): the root wrapper in slot 0, the found
    // node (or the sentinel) in slot 1
    DWORD search[2] = { 0, 0 };
    VfsCollectionTreeSearch(collection, search, &hash);   // sub_180F0E0

    DWORD *wrapper = (DWORD *)((DWORD *)collection)[0];
    if (search[0] == 0 || search[0] != (DWORD)wrapper)
        F3InvalidParam();   // __invalid_parameter_noinfo (no return)

    DWORD *sentinel = (DWORD *)((DWORD *)collection)[6];

    if (search[1] == (DWORD)sentinel)
    {
        // Fast path -- the tree search found nothing (the empty tree).
        // The entry's vtable[4] on the original path.  The original dispatches
        // it thiscall (the entry in ECX, three stack arguments); here the
        // object goes in as the first STACK argument instead, because every
        // vtable slot in this build is a plain stdcall free function and slot 4
        // of a CWin32FileSystem entry is Win32FileSystemOpen, whose project
        // form already takes the object as its first parameter -- the same form
        // Win32FileSystemHashResolve / CLegacyMemoryFileOpen / CLegacyFileOpen /
        // ResolveDirManifest / DataStreamingBnkExists use for the same slot.
        // A __thiscall cast here would hand Win32FileSystemOpen the out slot as
        // its object and shift every later argument by one.
        typedef void (WINAPI *EntryReloadFn)(void *self, void **arg0, void *arg1, int flag);
        void **vt = F3_VT(entry);
        ((EntryReloadFn)vt[4])(entry, out, v4, 1);
        return out;
    }

    // Slow path -- the tree search found a node.
    DWORD *found = (DWORD *)search[1];
    void *v7 = (void *)search[0];          // the root wrapper
    if (v7 != 0)
        v7 = *(void **)v7;                 // the root wrapper's content = the collection pointer
    else
        F3InvalidParam();
    if ((DWORD)found == (DWORD)((DWORD *)v7)[6])
        F3InvalidParam();                  // the found node must not be the sentinel (unreachable)

    void *FileSubsystem = GetFileSubsystem(found);   // sub_1801C20

    int v13 = FileSubsysEntrySearch(FileSubsystem, entry);   // sub_18014F0
    DWORD v14 = ((DWORD *)found)[7];        // the node's [7] word

    if (v13 != 0)
    {
        // the entry matched a data entry: bound check, then the reload dispatch
        if (v14 > ((DWORD *)found)[8])
            F3InvalidParam();
        DWORD *v15 = (DWORD *)((DWORD *)found)[4];
        if (v15 == 0)
            F3InvalidParam();
        DWORD v16 = *v15;
        if (v14 >= *(DWORD *)(v16 + 16))
            F3InvalidParam();
        typedef void (WINAPI *EntryReloadFn)(void *self, void **arg0, void *arg1, int flag);
        ((EntryReloadFn)F3_VT(entry)[4])(entry, &entry, (void *)(DWORD)v14, 1);
        if (entry != 0)
        {
            void *v18 = out;
            *out = entry;
            ((void (__stdcall *)(void *))F3_VT(entry)[1])(entry);   // vtable slot 1 (stdcall)
            if (entry != 0)
            {
                ((void (__stdcall *)(void *))F3_VT(entry)[2])(entry);   // vtable slot 2 (stdcall)
                return v18;
            }
            return v18;
        }
        else
        {
            *out = 0;
            return out;
        }
    }
    else
    {
        // the not-found path: the 36-byte per-index walk
        if (v14 > ((DWORD *)found)[8])
            F3InvalidParam();
        DWORD *v21 = (DWORD *)((DWORD *)found)[4];
        for (;;)
        {
            DWORD v23 = ((DWORD *)found)[8];
            if (((DWORD *)found)[7] > v23)
                F3InvalidParam();
            if (v21 == 0 || v21 != (DWORD *)((DWORD *)found)[4])
                F3InvalidParam();
            if (v14 == v23)
            {
                *out = 0;
                return out;
            }
            if (v21 == 0)
                F3InvalidParam();
            DWORD v24 = *v21;
            if (v14 >= *(DWORD *)(v24 + 16))
                F3InvalidParam();
            typedef void (WINAPI *EntryReloadFn)(void *self, void **arg0, void *arg1, int flag);
            ((EntryReloadFn)F3_VT(entry)[4])(entry, (void **)&hash, (void *)(DWORD)v14, 1);
            if (hash != 0)
            {
                void *v18 = out;
                *out = (void *)(DWORD)hash;
                ((void (__stdcall *)(void *))F3_VT((void *)(DWORD)hash)[1])((void *)(DWORD)hash);   // vtable slot 1 (stdcall)
                if (hash != 0)
                {
                    ((void (__stdcall *)(void *))F3_VT((void *)(DWORD)hash)[2])((void *)(DWORD)hash);   // vtable slot 2 (stdcall)
                    return v18;
                }
                return v18;
            }
            else
            {
                if (v21 != 0)
                {
                    v24 = *v21;
                    if (v14 >= *(DWORD *)(v24 + 16))
                        F3InvalidParam();
                }
                else
                    F3InvalidParam();
                v14 += 36;
            }
        }
    }
}



//  ReopenXmlFileBlock  (0x17DBD50 - 0x17DBD9C)  -- re-open the stream's 8-byte
//  file block (close + free the old one, allocate + init a fresh one) and
//  (re)read the given VFS entry into it.  In the original this is the
//  entry-flavoured twin of OpenXmlFile (sub_17DBD00): thiscall (the stream in
//  ECX, the entry on the stack, `retn 4`); it tears the previous block down
//  (CloseXmlFileBlock sub_17E68F0 + XmlHeapFree sub_17E65B0), allocates a new
//  8-byte block (XmlHeapAlloc(8) + InitXmlFileBlock), publishes it into
//  stream->fileBuf, and tails into the entry parse
//  XmlParseEntryBlock(block, entry, stream->flags) -- sub_17E69D0, the
//  CXMLDocumentParser path -- returning its result (0 / 1) unchanged.
//  [NOT byte-identical] placement-dependent (relative E8 calls to
//  CloseXmlFileBlock / XmlHeapFree / XmlHeapAlloc / InitXmlFileBlock /
//  XmlParseEntryBlock).  The LHXML parse engine is a remaining stub, so the
//  parse is reported to have succeeded (the block is freshly allocated) but the
//  tree is never populated -- no section is ever found, matching OpenXmlFile.
//  Eight original call sites (the offer / package loaders, sub_7218E0 /
//  sub_AB2810 / sub_E43D40 / sub_EEC530 / sub_EED350 / sub_11C4C20 and
//  FileSubsysLoadVfsConfigFile at 0x1813899); only the last is implemented here.
extern char ReopenXmlFileBlock(F3XmlStream *stream, void *entry)
{
    DWORD *old = (DWORD *)stream->fileBuf;
    if (old != 0)
    {
        CloseXmlFileBlock(old);           // sub_17E68F0
        XmlHeapFree(old);                 // sub_17E65B0
    }
    DWORD *block = (DWORD *)XmlHeapAlloc(8);
    stream->fileBuf = (block != 0) ? InitXmlFileBlock(block) : 0;
    return XmlParseEntryBlock(stream->fileBuf, entry, stream->flags);
}


// sub_1812980 (0x1812980 - 0x1812C0A) -- the VFS config-group builder: builds
// a 64-byte group node from the "ID" / "Mountable" attributes + the child
// provider elements (VfsCfgGroupNodeInit + the per-child FileProviderCtorSlot
// dispatch + sub_18192A0 registration).  The original is a thiscall + `retn 0Ch`
// hybrid (the file subsystem in ECX, the {entry, stream} pair + the two flags on
// the stack); it is declared as a plain cdecl free function here, all callers are
// project code.  Never reached in this build (the VFSConfig root is never
// found), so it degrades to a no-op returning 0.
static void *BuildVfsConfigGroup(void *fs, void *pair, int flag1, int flag2)
{
    (void)fs; (void)pair; (void)flag1; (void)flag2;
    return 0;
}


// sub_18192A0 (0x18192A0 - 0x181931B) -- register (or erase) a VFS config node
// in the global node collection (a vector-erase by node handle).  The original
// is a thiscall (`mov ecx,[fs+0x44]`, the +0x24 node vector is the collection
// member it erases from, with the _invalid_parameter_noinfo bounds asserts);
// declared cdecl here, all callers are project code.  Never reached in this
// build (the VFSConfig root is never found); no-op.
static void RegisterVfsConfig(void *collection, void *node)
{
    (void)collection; (void)node;
}


// sub_1813760 (0x1813760 - 0x1813850) -- the file subsystem's VFS-config root
// reader (thiscall + `retn 8`; the file subsystem in ECX, the entry + the
// stream on the stack): when the current root element is "VFSConfig" (stream
// vtable[2]), it reads the "AutoMount" attribute (stream vtable[10], defaulting
// to true when absent), builds the config group from {entry, stream}
// (BuildVfsConfigGroup), binds it to the file subsystem's mount slot
// (group vtable[1], fs+0x48), registers it (RegisterVfsConfig, collection =
// fs+0x44) and advances the stream (vtable[3]); returns 0 on success or E_FAIL
// (0x80004005) when the group build is null or the bind returns negative (the
// bind is skipped entirely when AutoMount reads false -- a false AutoMount with
// a built group is a success, matching the original's `v8 == 0 || (v7 && vt1 <
// 0)` test).  The "AutoMount" name is a 28-byte F3AString built through
// F3AStringReset / F3AStringAssign and handed to vtable[10] as its c_str (the
// SSO buffer at +0x04, or the heap pointer stored there when cap >= 16), then
// freed through the `if (cap >= 16) LHFree` dtor idiom.  [NOT byte-identical]
// placement-dependent (the relative E8 calls to F3AStringAssign / LHFree /
// BuildVfsConfigGroup / RegisterVfsConfig, the high-VA "VFSConfig" rdata ref at
// 0x1BC8388 + the IAT thunk, and the four vtable dispatches, which go through
// the casts below rather than the original's inline thiscalls).
// The "VFSConfig" root is never found in this build (the LHXML parse is a
// remaining stub), so the body is unreachable and it returns 0.
static int VfsLoadConfigRoot(void *fs, void *entry, F3XmlStream *stream)
{
    void **vt = (void **)*(void **)stream;
    //  [convention] vt[2] / vt[10] are the plain-declaration C slots
    //  (XmlCheckRootSection / XmlReadBoolAttr -- the object is the first STACK
    //  argument), so the casts here are plain cdecl pointers, not __thiscall:
    //  a thiscall cast hands the object in ECX and the callee reads the NAME
    //  slot as its object -- the "VFSConfig" string then gets dereferenced as
    //  the stream and ["VFSConfig"+0x10] (the adjacent "AutoMount" .rdata
    //  bytes, 0x6E756F4D = "Moun") flows on as sectionInfo (crash #37).
    //  vt[3] (XmlAdvance) / vt[5] (XmlReadBool) are the naked thiscall slots
    //  and keep their __thiscall casts below / at their own call sites.
    if (((char (*)(void *, const char *))vt[2])(stream, "VFSConfig") != 0)
    {
        F3AString autoMount;
        F3AStringReset(&autoMount);
        F3AStringAssign(&autoMount, "AutoMount", 9);      // sub_402F00
        BYTE autoMountVal = 1;
        //  vt[10] takes the attribute NAME's c_str, not the string object: the
        //  original loads [str+4] (the SSO buffer / heap pointer) and passes
        //  that.  Both F3AString cases resolve to the same +0x04 slot.
        if (((char (*)(void *, void *, BYTE *))vt[10])
                    (stream, autoMount.u.buf, &autoMountVal) == 0)
            autoMountVal = 1;
        if (autoMount.cap >= 16)                          // the dtor idiom
            F3AStringFree(&autoMount);
        DWORD pair[2] = { (DWORD)entry, (DWORD)stream };
        void *config = BuildVfsConfigGroup(fs, pair, 1, 1);   // sub_1812980 (stub -> 0)
        int bindFailed = 0;
        if (config != 0 && autoMountVal != 0)
        {
            void **configVt = (void **)*(void **)config;  // the group-node vtable
            bindFailed = ((int(__thiscall *)(void *, DWORD))configVt[1])
                               (config, ((DWORD *)fs)[18]) < 0;
        }
        if (config == 0 || bindFailed)
            return 0x80004005;                            // E_FAIL
        RegisterVfsConfig((void *)((DWORD *)fs)[0x44 / 4], config);   // sub_18192A0
        ((void(__thiscall *)(void *))vt[3])(stream);      // vtable[3] (advance)
    }
    return 0;
}


// sub_1813850 (0x1813850 - 0x18138FA) -- the file subsystem's per-entry
// VFS-config file load: thiscall + `retn 8` (the file subsystem in ECX, the
// file entry + the .vfsconfig path F3WString on the stack; declared as a plain
// cdecl free function here, all callers are project code).  Lazily inits the
// global archive collection (GetVfsArchiveCollection -> &g_unk_1E2D870),
// re-loads the named file entry from its provider (VfsReloadFileEntry: the
// provider-name lookup + the entry vtable[4] reload dispatch), then builds a
// 24-byte CXMLReadStream, re-opens the file block (ReopenXmlFileBlock), and
// when the root element is "VFSConfig" (VfsLoadConfigRoot) builds + registers
// the config object (sub_1812980 / sub_18192A0), returning 0 or E_FAIL
// (0x80004005).  [NOT byte-identical] placement-dependent (relative calls to
// GetVfsArchiveCollection / VfsReloadFileEntry / ReopenXmlFileBlock /
// VfsLoadConfigRoot / the entry vtable[2] release dispatch).
static int FileSubsysLoadVfsConfigFile(void *fs, void *entry, void *path)
{
    (void)fs;
    if (entry == 0)
        return 0x80004005;                            // E_FAIL
    void *collection = GetVfsArchiveCollection();     // sub_180D9B0
    VfsReloadFileEntry(collection, &entry, entry, path);   // sub_180D220
    if (entry == 0)
        return 0;
    F3XmlStream stream;
    CXMLReadStreamCtor(&stream);
    if (ReopenXmlFileBlock(&stream, entry) == 0)      // sub_17DBD50
    {
        CXMLReadStreamDtor(&stream);
        if (entry != 0)
            F3CallVtable(entry, 2);                   // vtable slot 2 (Release)
        return 0x80004005;                            // E_FAIL
    }
    int result = VfsLoadConfigRoot(fs, entry, &stream);   // sub_1813760
    CXMLReadStreamDtor(&stream);
    if (entry != 0)
        F3CallVtable(entry, 2);                       // vtable slot 2 (Release)
    return result;
}


// sub_1801350 (0x1801350 - 0x1801372) -- the file subsystem's per-entry
// VFS-config load + unlock: thiscall + `retn 8` (the file subsystem passes
// through in ECX -- the original never loads it -- with the locked file entry
// + the .vfsconfig path F3WString on the stack); declared as a plain cdecl
// free function here, all callers are project code.  Runs
// FileSubsysLoadVfsConfigFile (sub_1813850) on the entry -- the result is
// discarded -- then unlocks the entry through vtable slot 2 and returns the
// slot's result (0 when the entry is null).  This is the FileSubsysLoadVfsConfig
// (sub_1801580) loop body minus the lock: its single original call site
// CPackageDataWriteConfig (sub_766740, the call at 0x766A67) locks the entry
// itself through vtable slot 1 before calling.  [NOT byte-identical]
// placement-dependent (the relative E8 call to FileSubsysLoadVfsConfigFile
// and the entry vtable slot 2 dispatch, which goes through F3CallVtableRet
// rather than the original's inline thiscall).
extern int FileSubsysLoadVfsConfigFileAndUnlock(void *fs, void *entry, void *path)
{
    FileSubsysLoadVfsConfigFile(fs, entry, path);   // sub_1813850 -- result discarded
    if (entry != 0)
        return F3CallVtableRet(entry, 2);           // vtable slot 2 (unlock)
    return 0;
}


//  FileSubsysLoadVfsConfig  (sub_1801580, 0x1801580 - 0x180161F)  -- the
//  file subsystem's VFS-config load: thiscall + `retn 4` (the 0x8C-byte
//  file-subsystem object in ECX, the .vfsconfig path F3WString on the stack;
//  declared as a plain cdecl free function here, all callers are project
//  code).  Iterates the file-entry collection [begin = +0x58, end = +0x5C),
//  and for each entry locks it (vtable slot 1), (re)loads its VFS config
//  from the path (sub_1813850 -> FileSubsysLoadVfsConfigFile), and unlocks
//  it (vtable slot 2).  The original's _invalid_parameter_noinfo bounds
//  asserts are dropped (the collection is zero-initialized and never
//  inconsistent in this build).  Runs once per registered dir handle: the
//  collection starts empty (FileSubsysCtor zeroes +0x58 / +0x5C / +0x60) and
//  FileSubsysRegisterDir -- reached from InitFrontendData with the resolved
//  "data" handle -- appends exactly one entry through the dir-handle vector
//  (FileSubsysAppendDirNode -> FileSubsysVecGrow, sub_1803F80), so the loop
//  body executes a single time with the data handle as the entry.  Six call sites
//  in the original: RunFrontEnd ("startup.vfsconfig") and the speech / lipsync /
//  cutscene config loaders (MountPermanentBanks 0x61C320 / sub_719DA0 /
//  sub_9F4B50 / sub_11C4C30, the latter three still stubs).  [NOT byte-identical] placement-dependent
//  (relative calls to __invalid_parameter_noinfo / sub_1813850 / the entry
//  vtable dispatches, which go through F3CallVtable -- the stdcall slot
//  dispatcher -- rather than the original's thiscall).
extern void FileSubsysLoadVfsConfig(void *fs, void *path)
{
    DWORD *o = (DWORD *)fs;
    void **begin = (void **)o[0x58 / 4];
    void **end = (void **)o[0x5C / 4];
    for (void **i = begin; i != end; i++)
    {
        void *entry = *i;
        if (entry != 0)
            F3CallVtable(entry, 1);                     // vtable slot 1 (lock)
        FileSubsysLoadVfsConfigFile(fs, entry, path);   // sub_1813850
        if (entry != 0)
            F3CallVtable(entry, 2);                     // vtable slot 2 (unlock)
    }
}


// sub_18A9970 (0x18A9970 - 0x18A99A0) -- the streaming-manager factory: allocate
// (LHAlloc 0x54) and construct the 84-byte streaming manager (the
// LHVFS::CVirtualFileSystem, VirtualFileSystemCtor, 0x18A98F0), store it in
// *out, take a reference on it through vtable slot 1 (AddRef, sub_5B23D0) and
// return *out (the out pointer, as the original returns the slot it wrote).
// cdecl, one pointer argument; the ctor's return value is discarded and the
// allocation itself is the object.
//
//   push esi / mov esi,[esp+4+arg_0] / push 54h / call LHAlloc / add esp,4
//   test eax,eax / jz short null / mov ecx,eax / call VirtualFileSystemCtor
//   jmp short have / null: xor eax,eax / have: mov [esi],eax
//   test eax,eax / jz short done / mov ecx,[eax] / mov edx,[ecx+4]
//   push eax / call edx / done: mov eax,esi / pop esi / retn
//
// Two call sites: FileSubsysBuildDirNode (sub_18013D0, 0x18013FB -- dead in
// this build, a2 is always 0) and the CRT static-initialiser thunk sub_1AA64F0
// (which publishes the result into dword_1E2D864 next to an atexit hook).
// InitFrontendData (0x61B2A6) reaches the same original function but takes the
// page-sized CreateStreamingManager above instead, so the original's
// manager+0x161 flag write stays in the allocation.
// [NOT byte-identical] placement-dependent (the two relative E8 calls to
// LHAlloc / VirtualFileSystemCtor and the stdcall vtable-slot-1 dispatch, which
// goes through F3CallVtable rather than the original's inline thiscall).
static void *CreateStreamingManager84(void **out)
{
    void *m = LHAlloc(0x54);
    if (m != 0)
        m = VirtualFileSystemCtor(m);                       // 0x18A98F0
    *out = m;
    if (m != 0)
        F3CallVtable(m, 1);                                 // vtable slot 1 (AddRef)
    return out;
}


// sub_5AF290 (0x5AF290 - 0x5AF2D7) -- re-initialise the 28-byte path
// descriptor to the source wide string (cap = 7, len = 0, buf[0] = 0, then
// the wide-string assign (sub_435C10, F3WStringAssign) + the normalize
// finalize (sub_436BA0, F3WStringNormalize)).  The original is thiscall +
// retn 4 (the descriptor in ECX, the source on the stack); declared as a
// plain two-arg free function per the project convention.  Two call sites:
// Win32FileSystemBuildRootPath (sub_5AF470, the CWD + "\\" descriptor) and
// the a3 != 0 branch of FileSubsysRegisterDir (dead in this build; the
// original passes the empty wide string at word_1BDFD50).
// [NOT byte-identical] placement-dependent (the relative E8 calls + the
// high-VA string globals).
void F3DescInitSource(void *desc, const wchar_t *source)
{
    F3WString28 *s = (F3WString28 *)desc;
    s->cap = 7;
    s->pad0 = 0;
    s->sso[0] = 0;
    F3WStringAssign((F3WString *)s, source, (unsigned int)wcslen(source));
    F3WStringNormalize((F3WString *)s);
}


// sub_18013D0 (0x18013D0 - 0x18014EA) -- build the combined dir node for the
// file subsystem's current directory (thiscall + retn 8; *out is the result
// slot, a2 / a3 the two handles).  a2 == 0 -> *out = 0; a3 == 0 -> AddRef a2
// and *out = a2; otherwise build a fresh 84-byte streaming manager (sub_18A9970)
// and register both handles into it through vtable slot 10 (re-initialising the
// 28-byte descriptor between the two), then AddRef / store / Release.  Only
// reached when the archive framework lands (a2 is 0 in this build).
static void *FileSubsysBuildDirNode(void **out, void *a2, void *a3)
{
    *out = 0;
    if (a2 == 0)
        return out;
    if (a3 == 0)
    {
        ((void (WINAPI *)(void *))F3_VT(a2)[1])(a2);               // vtable slot 1 (AddRef)
        if (*out != 0)
            ((void (WINAPI *)(void *))F3_VT(*out)[2])(*out);       // release old (dead)
        *out = a2;
        return out;
    }
    void *mgr = a2;
    CreateStreamingManager84(&mgr);                         // sub_18A9970
    F3AString desc;
    desc.d0 = 0; desc.u.buf[0] = 0; desc.len = 0; desc.cap = 7;
    ((void (__thiscall *)(void *, void *, F3AString *, int, int))
        F3_VT(mgr)[10])(mgr, a2, &desc, 2, 1);
    if (desc.cap >= 8)
        LHFree((void *)desc.u.ptr);
    desc.d0 = 0; desc.u.buf[0] = 0; desc.len = 0; desc.cap = 7;
    ((void (__thiscall *)(void *, void *, F3AString *, int, int))
        F3_VT(mgr)[10])(mgr, a3, &desc, 2, 1);
    if (desc.cap >= 8)
        LHFree((void *)desc.u.ptr);
    ((void (WINAPI *)(void *))F3_VT(mgr)[1])(mgr);                 // vtable slot 1 (AddRef)
    if (*out != 0)
        ((void (WINAPI *)(void *))F3_VT(*out)[2])(*out);           // release old (dead)
    *out = mgr;
    ((void (WINAPI *)(void *))F3_VT(mgr)[2])(mgr);                 // vtable slot 2 (Release)
    return out;
}


// ---- the 4-byte-element dir-handle vector at obj+0x4C.  Its three live words
//  are at +0x58 / +0x5C / +0x60 of the file-subsystem object (begin / end /
//  capacity end, all zeroed by FileSubsysCtor, sub_1801A30) and the +0x4C word
//  is a 4-byte LHAlloc'd cell pointing back at +0x4C itself (the allocator side
//  of the growth path).  The original is a std::vector family over refcounted
//  handles (AddRef = vtable slot 1, Release = vtable slot 2); the pieces the
//  append path needs are modelled here -- sub_18020E0 = LHAlloc(4 * n) with the
//  0xFFFFFFFF / n < 4 bad_alloc guard, sub_1802C20 = copy-construct a range
//  with an AddRef per element, sub_1802860 = assign a range (AddRef the new
//  element, Release the old one), sub_1803150 (over sub_1802E50) = fill n slots
//  with one value, sub_1802D80 (over sub_1802600) = the backwards half of an
//  overlapping shift, sub_1803940 = a `retn 0Ch` forwarder to sub_1802C20 and
//  sub_1803250 = the "vector<T> too long" length_error throw.  The rest of the
//  family (sub_18023D7 / sub_1802B60 / sub_1802EB2 / sub_1803061 / sub_1803432
//  / sub_18038B4 / sub_1803BB9 ...) stays out of scope.

// sub_18020E0 (0x18020E0 - 0x180214D) -- allocate `count` 4-byte vector slots:
// LHAlloc(4 * count).  A zero count allocates nothing; a count over 0x3FFFFFFF
// (0xFFFFFFFF / count < 4) throws the stdext::bad_alloc record through the
// exception hook (dword_1DDCFC8) and std::_Throw.  The second stack argument
// (always 0 at both call sites) is unused.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to LHAlloc /
//  the bad_alloc record writer / std::_Throw) and refs the high-VA exception
//  hook dword_1DDCFC8.
static void *FileSubsysVecAlloc(unsigned int count)
{
    if (count != 0 && (0xFFFFFFFFu / count) < 4u)
        throw std::bad_alloc();                 // the original's stdext::bad_alloc + std::_Throw
    return LHAlloc(4u * count);
}

// sub_1802C20 (0x1802C20 - 0x1802C5D) -- copy-construct [src, srcEnd) into dst:
// shallow-copy every element and AddRef it through vtable slot 1.  Returns the
// advanced destination (dst + 4 * element count); an empty range returns dst.
static void *FileSubsysVecCopyRange(void *dst, void *src, void *srcEnd)
{
    void **d = (void **)dst;
    void *const *s = (void *const *)src;
    void *const *e = (void *const *)srcEnd;
    while (s != e)
    {
        void *h = *s;
        *d = h;
        if (h != 0)
            ((void (WINAPI *)(void *))F3_VT(h)[1])(h);        // vtable slot 1 (AddRef)
        s++;
        d++;
    }
    return d;
}

// sub_1802860 (0x1802860 - 0x180289D) -- assign every slot in [dst, dstEnd) the
// element behind `value`: AddRef the new element (vtable slot 1), Release the
// element the slot holds (vtable slot 2), then store.  The source is re-read
// per slot, exactly as the original does.  An empty range does nothing.
static void FileSubsysVecAssignRange(void *dst, void *dstEnd, void **value)
{
    void **d = (void **)dst;
    void *const *e = (void *const *)dstEnd;
    while (d != e)
    {
        void *h = *value;
        if (h != 0)
            ((void (WINAPI *)(void *))F3_VT(h)[1])(h);        // vtable slot 1 (AddRef)
        void *old = *d;
        if (old != 0)
            ((void (WINAPI *)(void *))F3_VT(old)[2])(old);    // vtable slot 2 (Release)
        *d = h;
        d++;
    }
}

// sub_1803150 (0x1803150 - 0x1803185, thiscall + `retn 0Ch`) -- fill `count`
// slots at dst with the element behind `value` (the sub_1802E50 core: store it
// and AddRef it, once per slot) and return dst + 4 * count.
static void *FileSubsysVecFill(void *dst, unsigned int count, void **value)
{
    void **p = (void **)dst;
    unsigned int i = count;
    while (i != 0)
    {
        void *h = *value;
        *p = h;
        if (h != 0)
            ((void (WINAPI *)(void *))F3_VT(h)[1])(h);        // vtable slot 1 (AddRef)
        p++;
        i--;
    }
    return p;
}

// sub_1802D80 (0x1802D80 - 0x1802DC9, `retn`) -- the backwards half of an
// overlapping shift (the sub_1802600 core): copy [src, srcEnd) into the region
// ENDING at dst, walking backwards, so a right-shifting move does not clobber
// itself -- AddRef the source element, Release the destination entry, store.
// Returns the start of the destination region (dst - 4 * element count); the
// original's only caller (FileSubsysVecInsert) discards it.  An empty range is
// a no-op (the original tests src == srcEnd before the do / while).
static void *FileSubsysVecMoveRangeBack(void *dst, void *src, void *srcEnd)
{
    void *const *s = (void *const *)srcEnd;
    void *const *e = (void *const *)src;
    void **d = (void **)dst;
    if (s == e)
        return d;
    do
    {
        s--;
        d--;
        void *h = *s;
        if (h != 0)
            ((void (WINAPI *)(void *))F3_VT(h)[1])(h);        // vtable slot 1 (AddRef)
        void *old = *d;
        if (old != 0)
            ((void (WINAPI *)(void *))F3_VT(old)[2])(old);    // vtable slot 2 (Release)
        *d = h;
    } while (s != e);
    return d;
}

// sub_1803250 (0x1803250 - 0x18032D8) -- the vector's "too long" trap: build the
// stdext::logic_error / length_error record ("vector<T> too long" over the
// "unknown" source name) through the exception hook (dword_1DDCFC8) and
// std::_Throw.  Never returns in practice.
static void FileSubsysVecTooLong(void)
{
    throw std::length_error("vector<T> too long");
}

// FileSubsysVecInsert (sub_18039B0, 0x18039B0 - 0x1803BD6) -- the dir-handle
// vector's insert: place `count` copies of the element behind `value` at element
// position `pos`, growing the buffer when the capacity is short.  thiscall +
// `retn 10h` (the vector base in ECX, the allocator cell / position / count /
// value slot on the stack); the allocator cell argument is unused by the body.
// A zero count is a no-op, and size + count over 0x3FFFFFFF traps through
// FileSubsysVecTooLong.
//  Fits branch (capacity >= size + count -- no reallocation).  When the tail
//  from `pos` is at least `count` elements long the shift runs right through
//  both halves (forward-copy [end - 4*count, end) past the end, then reverse-
//  copy [pos, end - 4*count) over it); otherwise the whole tail is copied
//  forward to pos + 4*count and the gap between the old end and there is filled
//  with the value.  Either way the new slots are then assigned the value and
//  the extra AddRef the insert took on it is dropped.
//  Grow branch: the new capacity is cap + cap / 2 (floored at size + count, and
//  0 -- hence size + count -- when cap + cap / 2 overflows), allocated through
//  FileSubsysVecAlloc; the insertion slots are filled first, both halves of the
//  live range are copied around them, the old elements are released through
//  FileSubsysReleaseRange (sub_18030E0) and the old buffer LHFree'd, and
//  begin / end / capacity end are re-pointed at the new block.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  FileSubsysVecTooLong / FileSubsysVecAlloc / FileSubsysVecFill /
//  FileSubsysVecCopyRange / FileSubsysVecAssignRange / FileSubsysVecMoveRangeBack
//  / FileSubsysReleaseRange / LHFree, plus the indirect vtable dispatches).
static void FileSubsysVecInsert(void *vec, void *alloc, void *pos,
                                unsigned int count, void **value)
{
    (void)alloc;                                        // the allocator cell (unused)
    DWORD *v = (DWORD *)vec;
    if (count == 0)
        return;
    void *first = (void *)v[0x0C / 4];
    void *last  = (void *)v[0x10 / 4];
    unsigned int cap  = (first != 0)
        ? (unsigned int)(((char *)v[0x14 / 4] - (char *)first) >> 2) : 0;
    unsigned int size = (unsigned int)(((char *)last - (char *)first) >> 2);
    if (0x3FFFFFFFu - size < count)
    {
        FileSubsysVecTooLong();                         // sub_1803250 (throws)
        return;
    }
    unsigned int newSize = size + count;
    if (cap >= newSize)
    {
        if ((unsigned int)(((char *)last - (char *)pos) >> 2) >= count)
        {
            // right shift in two halves: the tail first, then the head backwards
            void *h = *value;
            if (h != 0)
                ((void (WINAPI *)(void *))F3_VT(h)[1])(h);    // vtable slot 1 (AddRef)
            char *split = (char *)last - 4 * count;
            v[0x10 / 4] = (DWORD)FileSubsysVecCopyRange(split, last, last);
            FileSubsysVecMoveRangeBack(pos, split, last);     // sub_1802D80
            FileSubsysVecAssignRange(pos, (char *)pos + 4 * count, value);  // sub_1802860
            if (*value != 0)
                ((void (WINAPI *)(void *))F3_VT(*value)[2])(*value);   // vtable slot 2 (Release)
        }
        else
        {
            // the tail cannot overlap itself: copy it forward, fill the gap
            void *h = *value;
            if (h != 0)
                ((void (WINAPI *)(void *))F3_VT(h)[1])(h);    // vtable slot 1 (AddRef)
            FileSubsysVecCopyRange((char *)pos + 4 * count, pos, last);   // sub_1803940
            FileSubsysVecFill(last,                                       // sub_1803150
                count - (unsigned int)(((char *)last - (char *)pos) >> 2), value);
            v[0x10 / 4] += 4 * count;
            FileSubsysVecAssignRange(pos, (char *)v[0x10 / 4] - 4 * count, value);   // sub_1802860
            if (h != 0)
                ((void (WINAPI *)(void *))F3_VT(h)[2])(h);    // vtable slot 2 (Release)
        }
        return;
    }
    unsigned int newCap;
    if (0x3FFFFFFFu - (cap >> 1) >= cap)
        newCap = cap + (cap >> 1);
    else
        newCap = 0;                       // the overflow path floors to 0, then to newSize
    if (newCap < newSize)
        newCap = newSize;
    char *base = (char *)FileSubsysVecAlloc(newCap);           // sub_18020E0
    unsigned int index = (unsigned int)(((char *)pos - (char *)first) >> 2);
    FileSubsysVecFill(base + 4 * index, count, value);         // sub_1803150
    FileSubsysVecCopyRange(base, first, pos);                  // sub_1802C20
    FileSubsysVecCopyRange(base + 4 * (index + count), pos, last);
    if (first != 0)
    {
        FileSubsysReleaseRange(first, last);                 // sub_18030E0
        LHFree(first);
    }
    v[0x0C / 4] = (DWORD)base;
    v[0x14 / 4] = (DWORD)(base + 4 * newCap);
    v[0x10 / 4] = (DWORD)(base + 4 * newSize);
}


// FileSubsysVecGrow (sub_1803F80, 0x1803F80 - 0x180402F) -- append one dir
// handle through the file-subsystem's +0x4C vector and hand the caller the
// {owner cell, cursor} pair.  thiscall + `retn 10h`: ECX = the vector base, and
// on the stack the 8-byte cursor out slot, the +0x4C allocator cell, the
// position and the value slot.  The index is only counted when the vector is
// non-empty (a non-zero (end - begin) & ~3 size): then begin <= end and the
// allocator cell must be the vector's own +0x4C word (both `__invalid_parameter
// _noinfo` traps), and the index is (pos - begin) >> 2; an empty vector takes
// index 0 with no checks at all.
//  The append itself is FileSubsysVecInsert of exactly ONE element at `pos`
//  (the caller always passes the vector's own end pointer).  Afterwards begin
//  is re-read and must not exceed end (a further `__invalid_parameter_noinfo`
//  trap); the cursor is then the re-read begin plus 4 * index and must fall
//  inside the owner cell's [begin, end] range -- read back through the +0x4C
//  cell, whose word points at the vector itself -- or another trap fires (a
//  null owner cell, a cursor outside the owner's range).  The {owner cell,
//  cursor} pair is written to the out slot and returned; its only caller
//  (FileSubsysAppendDirNode) drops it into an 8-byte stack temp it never reads.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  __invalid_parameter_noinfo -- modelled as the F3InvalidParam no-op -- and to
//  FileSubsysVecInsert).
static void **FileSubsysVecGrow(void *vec, void **out, void *alloc,
                               void *pos, void **value)
{
    DWORD *v = (DWORD *)vec;
    void *first = (void *)v[0x0C / 4];
    unsigned int index = 0;
    if (((unsigned int)((char *)v[0x10 / 4] - (char *)first) & 0xFFFFFFFCu) != 0)
    {
        if (first > (void *)v[0x10 / 4])
            F3InvalidParam();
        if (alloc == 0 || alloc != *(void **)vec)
            F3InvalidParam();
        index = (unsigned int)(((char *)pos - (char *)first) >> 2);
    }
    FileSubsysVecInsert(vec, alloc, pos, 1, value);
    void *first2 = (void *)v[0x0C / 4];                // re-read begin after the insert
    if (first2 > (void *)v[0x10 / 4])
        F3InvalidParam();                               // begin past end
    void *owner = *(void **)vec;
    if (owner == 0)
        F3InvalidParam();
    void *bound = (owner != 0) ? *(void **)owner : 0;   // the original's null-path trap read
    char *cursor = (char *)first2 + 4 * index;
    if (bound != 0)
    {
        if (cursor > (char *)((DWORD *)bound)[0x10 / 4] ||
            cursor < (char *)((DWORD *)bound)[0x0C / 4])
            F3InvalidParam();
    }
    out[1] = cursor;
    out[0] = owner;
    return out;
}


// sub_18041D0 (0x18041D0 - 0x1804244) -- append a dir-handle reference to the
// file-subsystem's dir-handle vector at obj+0x4C (thiscall + retn 4).  begin
// (+0x0C) / end (+0x10) / capacity-end (+0x14): when the current element count
// (end - begin) >> 2 is within capacity, copy *value into the next slot and
// AddRef it through vtable slot 1, then advance end; otherwise take the grow
// path (FileSubsysVecGrow, sub_1803F80), whose {owner cell, cursor} pair the
// original writes to an uninitialized 8-byte stack slot it never reads.  Shared
// by four file subsystem registration methods.
static void FileSubsysAppendDirNode(void *vec, void **value)
{
    DWORD *v = (DWORD *)vec;
    DWORD begin = v[0x0C / 4];
    DWORD capacity = (begin != 0) ? ((v[0x14 / 4] - begin) >> 2) : 0;
    DWORD end = v[0x10 / 4];
    if ((int)((end - begin) >> 2) >= (int)capacity)
    {
        void *cursor[2];                      // the original's dead stack temp
        FileSubsysVecGrow(vec, cursor, (void *)v[0], (void *)end, value);
    }
    else
    {
        if (end != 0)
        {
            void *h = *value;
            *(void **)end = h;
            if (h != 0)
                ((void (WINAPI *)(void *))F3_VT(h)[1])(h);        // vtable slot 1 (AddRef)
        }
        end += 4;
        v[0x10 / 4] = end;
    }
}


// sub_1801890 (0x1801890 - 0x1801990) -- register archiveHandle as the file
// subsystem's current directory (thiscall + retn 8; obj in ECX, the two handles
// on the stack).  Faithful body: resolve a2's path through the +0x88 provider
// (vtable slot 10) freeing the descriptor's heap buffer when capacity >= 8,
// unregister the old dir (slot 11 on the provider), and -- when a3 is set --
// re-init the descriptor to the "Source" wide string (sub_5AF290), register
// a3 (slot 10, flag 3), AddRef a3 and Release the old dir handle; store a3 at
// +0x84, build the combined dir node (sub_18013D0), append it to the +0x4C
// dir-handle vector (sub_18041D0), and Release the combined node.  The
// original dispatches the +0x88 provider unguarded (the archive-manager slot
// dword_1E2D864 is always populated once the framework runs); in this build
// the slot is still null (the archive framework is stubbed), so the three
// provider dispatches carry a `provider != 0` guard -- identical behaviour
// once the framework lands, no fault while it does not.
//  [NOT byte-identical] placement-dependent (relative calls to LHFree /
//  sub_5AF290 / sub_18013D0 / sub_18041D0) and refs the high-VA "Source" wide
//  string (word_1BDFD50, 0x01BDFD50).
static void FileSubsysRegisterDir(void *obj, void *a2, void *a3)
{
    if (a2 == 0)
        return;
    void *provider = *(void **)((char *)obj + 0x88);
    F3AString desc;
    desc.d0 = 0; desc.u.buf[0] = 0; desc.len = 0; desc.cap = 7;
    if (provider != 0)
        ((void (__thiscall *)(void *, void *, F3AString *, int, int))
            F3_VT(provider)[10])(provider, a2, &desc, 2, 1);
    if (desc.cap >= 8)
        LHFree((void *)desc.u.ptr);
    void *oldDir = *(void **)((char *)obj + 0x84);
    if (oldDir != 0 && provider != 0)
        ((void (__thiscall *)(void *, void *))F3_VT(provider)[11])(provider, oldDir);
    if (a3 != 0)
    {
        F3DescInitSource(&desc, L"");                       // sub_5AF290 (the empty wide string at word_1BDFD50)
        if (provider != 0)
            ((void (__thiscall *)(void *, void *, F3AString *, int, int))
                F3_VT(provider)[10])(provider, a3, &desc, 3, 1);
        if (desc.cap >= 8)
            LHFree((void *)desc.u.ptr);
        ((void (WINAPI *)(void *))F3_VT(a3)[1])(a3);               // vtable slot 1 (AddRef)
    }
    if (oldDir != 0)
        ((void (WINAPI *)(void *))F3_VT(oldDir)[2])(oldDir);       // vtable slot 2 (Release)
    *(void **)((char *)obj + 0x84) = a3;
    void *node = a2;
    FileSubsysBuildDirNode(&node, a2, a3);                  // sub_18013D0
    FileSubsysAppendDirNode((char *)obj + 0x4C, &node);     // sub_18041D0
    if (node != 0)
        ((void (WINAPI *)(void *))F3_VT(node)[2])(node);           // vtable slot 2 (Release)
}


// FileSubsysRegisterArchive (sub_1801990, 0x1801990 - 0x1801A25) -- register
// `handle` as one more VFS archive of the file subsystem (thiscall + `retn 8`:
// the 0x8C-byte file-subsystem object in ECX, the archive handle and the
// AddArchive flag on the stack; declared object-first per the project
// convention, all callers are project code).  A null handle is a no-op.
//  Otherwise: reset the 28-byte source descriptor to the empty wide string
// (F3DescInitSource, sub_5AF290 -- cap = 7 / len = 0 / sso[0] = 0, then the
// assign of word_1BDFD50 and the sub_436BA0 normalize finalize), register the
// archive through the +0x88 provider's vtable slot 10
// (VirtualFileSystemAddArchive, sub_18AA190 -- the empty descriptor as the
// mount name, the caller's flag, reindex = 1) and free the descriptor's heap
// buffer when capacity >= 8, take a reference on the handle (vtable slot 1),
// append the handle to the +0x4C dir-handle vector (FileSubsysAppendDirNode,
// sub_18041D0 -- which AddRefs it again, so the vector owns its own
// reference), and drop the extra reference through vtable slot 2.
//  The single-archive sibling of FileSubsysRegisterDir (sub_1801890): no path
// resolution, no old-archive un-register (slot 11), no +0x84 store and no
// combined dir node (sub_18013D0) -- the handle itself is what lands in the
// dir-handle vector.  Its sole original call site is CPackageDataWriteConfig
// (sub_766740, the call at 0x766A34), which passes the matched package entry's
// file handle with the flag 2 for each "startup.vfsconfig" package; that call
// site is unreachable on the test path (both of its loops run over an empty
// package list).
//  As for FileSubsysRegisterDir, the original dispatches the +0x88 provider
// unguarded (the archive-manager slot is always populated once the framework
// runs); the slot is still null while the archive framework is stubbed, so
// the dispatch carries a `provider != 0` guard here -- identical behaviour
// once the framework lands, no fault while it does not.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  F3WStringAssign (sub_435C10, `retn 8`) / F3WStringNormalize (sub_436BA0) /
//  LHFree / FileSubsysAppendDirNode and the three indirect dispatches) and
//  refs the high-VA empty wide string (word_1BDFD50, 0x01BDFD50).
extern void FileSubsysRegisterArchive(void *obj, void *handle, int flags)
{
    if (handle == 0)
        return;
    F3WString28 desc;
    F3DescInitSource(&desc, L"");                       // sub_5AF290 (the empty wide string at word_1BDFD50)
    void *provider = *(void **)((char *)obj + 0x88);
    if (provider != 0)
        ((void (__thiscall *)(void *, void *, F3WString28 *, int, int))
            F3_VT(provider)[10])(provider, handle, &desc, flags, 1);
    if (desc.cap >= 8)
        LHFree((void *)desc.ptr);
    ((void (WINAPI *)(void *))F3_VT(handle)[1])(handle);        // vtable slot 1 (AddRef)
    void *node = handle;
    FileSubsysAppendDirNode((char *)obj + 0x4C, &node); // sub_18041D0
    ((void (WINAPI *)(void *))F3_VT(handle)[2])(handle);        // vtable slot 2 (Release)
}


// LegacyFileCtor (0x17FE870 - 0x17FE8A5): the LHSFS::CLegacyFile ctor over a
// 16-byte block (vtable + shared slot + two zeroed words). 'slot' (a2) is
// the caller's path-string shared slot (the address of the F3SharedBuffer
// * field), handed to the CLegacyFileOpen open-setup.
void *LegacyFileCtor(void *obj, F3SharedBuffer **slot, int a3, int a4)
{
    DWORD *b = (DWORD *)obj;
    b[0] = (DWORD)g_CLegacyFileVtable;
    InitSharedSlot((F3SharedBuffer **)&b[1]);
    b[2] = 0;
    b[3] = 0;
    CLegacyFileOpen(obj, slot, a3, a4);
    return obj;
}


// sub_17FDC30 (0x17FDC30 - 0x17FDC39): does the legacy file have data (the
// +8 file slot set, i.e. did the open succeed)?
int LegacyFileHasData(const void *obj)
{
    return *(const DWORD *)((const char *)obj + 8) != 0;
}


// sub_61D800: copy the legacy file's content into the shared slot.
extern void CopyFileToSharedSlot(void *file, F3SharedBuffer **out)
{
    (void)file; (void)out;
}


// sub_17FDE60 / sub_17FDEC0: publish obj into the global slot
// (dword_1E2D7A4 / dword_1E2D7AC; refcounted, one-time atexit registration).
static int PublishDataObject1(void *obj) { (void)obj; return 0; }

static int PublishDataObject2(void *obj) { (void)obj; return 0; }


// sub_17FD600: resolve the slot's path ("data\\") into the global data path
// (dword_1E2D7C4) via DetachToLowerSharedSlot (sub_1A01BE0, implemented
// above in the CLegacyMemoryFile section).
static long ResolveDataPathSlot(F3SharedBuffer **slot) { (void)slot; return 0; }


// sub_17FD6A0: resolve the "data\\" shared slot into the object's wide path
// globals (dword_1E2D7BC).
static void LegacyFileSetDataPath(void *obj) { (void)obj; }


// sub_17FD970 (0x17FD970 - 0x17FD9A7): the LHSFS::CLegacyFile dtor (release
// +12 / +8, release the shared slot, reset the vtable to LHFile::CAFile).
// Returns the slot release's new g_Addend count.
long LegacyFileDtor(void *obj)
{
    DWORD *b = (DWORD *)obj;
    if (b[3] != 0 && F3_VT((void *)b[3]) != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)b[3])[2])((void *)b[3]);
    if (b[2] != 0 && F3_VT((void *)b[2]) != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)b[2])[2])((void *)b[2]);
    long r = ReleaseSharedSlot((F3SharedBuffer **)&b[1]);
    b[0] = (DWORD)g_CAFileVtable;
    return r;
}


// sub_61AFA0: does data/streaming.bnk exist in the "data" archive? (Builds
// the "streaming.bnk" + "data" path strings, builds the wrapper with
// CreateFileSystemFromPath over the "data" root, dispatches the wrapper's
// vt[4] open -- (wrapper, &outSlot, &bnkPath, mode 1), 0x61B003-0x61B015 --
// and exists = (outSlot != 0); the wrapper and the resolved IFile are then
// released through their vt[2].)
static int DataStreamingBnkExists(void)
{
    F3WString bnk, dir;
    F3WStringFromAnsi(&bnk, "streaming.bnk");           // sub_4358A0
    F3WStringReset(&dir);
    F3WStringAssign(&dir, L"data", 4);
    F3WStringNormalize(&dir);
    void *handle = 0;
    CreateFileSystemFromPath(&handle, &dir, 0, 0);
    F3WStringClear(&dir);
    void *result = 0;
    if (handle != 0 && F3_VT(handle) != 0)
        ((void (__stdcall *)(void *, void **, const F3WString *, int))
            F3_VT(handle)[4])(handle, &result, &bnk, 1);
    if (handle != 0 && F3_VT(handle) != 0)
        ((void (WINAPI *)(void *))F3_VT(handle)[2])(handle);
    int r = (result != 0);
    if (result != 0)
        ((void (WINAPI *)(void *))F3_VT(result)[2])(result);
    F3WStringClear(&bnk);
    return r;
}


// ============================================================
//  InitFrontendData  (0x61B090 - 0x61B66E)  -- the front-end data / streaming
//  init (sole caller: RunFrontEnd, 0x61D1BA)
//  [NOT byte-identical] placement-dependent (relative calls into the shared-
//  slot / path / archive / file-subsystem framework and the Win32 imports),
//  a usercall register-parameter hybrid, and it refs the high-VA globals
//  g_byte_1DBD02A (0x01DBD02A) / g_unk_1DBDA78 (0x01DBDA78) and the string
//  literals at their original rdata addresses.
//
//  long InitFrontendData(void *obj, int regB, int regP, int regD, int regS)
//
//  A usercall hybrid in the original: obj in ECX, and the caller's EBX, EBP,
//  EDI, ESI registers thread straight through into the streaming manager's
//  AddArchive dispatch (the four caller registers reach the method
//  unmodified). The sole caller (RunFrontEnd, 0x61D1BA) just lets its live
//  register values flow through: EDI = the sign-in state, ESI = obj, EBX =
//  the caller's Sleep IAT slot, EBP = its frame pointer.
//
//  It brings up the front-end's file + streaming subsystem after XNA sign-in:
//  - sets the process CWD to the exe's directory (when it is one).
//  - g_byte_1DBD02A (the run-from-disk flag) = 1 when data/streaming.bnk
//    exists or the command line has "FakeRunFromDVD".
//  - installs the fatal (no-op) / log error handlers and reserves the
//    128 KB data region.
//  - resolves the "data" directory (re-resolving it through dir.manifest
//    when streaming.bnk is present but not fakeDVD, and skipping the
//    archive registration when streaming.bnk is absent and not fakeDVD),
//    creates the 84-byte streaming manager and registers the resolved data
//    archive with it (LHVFS::CVirtualFileSystem::AddArchive, vtable slot 10).
//  - registers the "language" data set, the two Bink banks (levels.bnk /
//    streaming.bnk) and the "language\\en-uk\\text\\book.babel" text book.
//  - hands the archive handle to the global file subsystem, builds the
//    "build_version.txt" legacy file (its content copied into the
//    g_unk_1DBDA78 slot when the data file has content), and publishes the
//    "data\\" path globals.
//
//  The deep archive / streaming / file-subsystem callees are remaining
//  stubs; the return value is the final ReleaseSharedSlot count (ignored by
//  RunFrontEnd).
// ============================================================
extern long InitFrontendData(void *obj, int regB, int regP, int regD, int regS)
{
    // regB / regP / regD / regS are the caller's live registers at the
    // AddArchive call site (the original stores EDI / EBP into its frame
    // there); they are not arguments of any callee here.
    (void)obj;
    (void)regB; (void)regP; (void)regD; (void)regS;

    // ---- the original's 0x74-byte stack frame (selected slots) ----
    F3SharedBuffer *exeDir   = 0;          // the exe-directory string slot
    void           *device   = 0;          // the global CWin32Device singleton
    F3SharedBuffer *archive  = 0;          // the archive manager slot
    F3WString       dataPath = { 0 };      // the 36-byte "data" path slot
    F3WString       langSet  = { 0 };      // the 36-byte "language" name slot
    F3WString       bookPath = { 0 };      // the 36-byte bnk / book path slot
    F3WString       langPath = { 0 };      // the 36-byte "data\\language" path slot
    F3SharedBuffer *dataHandle = 0;        // the resolved data dir / archive handle
    F3SharedBuffer *tmpHandle  = 0;        // the re-resolve out slot
    void           *streamMgr  = 0;        // the 84-byte streaming manager
    DWORD           fileBlock[4] = { 0 };  // the 16-byte data-file object (the build_version file)
    F3SharedBuffer *fileSlot  = 0;        // the temporary path-string shared slot (v40)

    // 1. SetCurrentDirectoryA to the exe's directory (when it is one).
    SetExeDirSlot(&exeDir);
    if (ExeDirSlotIsDirectory(exeDir) != 0)
    {
        const char *dir = (exeDir != 0 && exeDir->data != 0) ? exeDir->data : "";
        SetCurrentDirectoryA(dir);
    }

    // 2. The run-from-disk flag: data/streaming.bnk present, or
    //    "FakeRunFromDVD" on the command line.
    int bnkExists = DataStreamingBnkExists();
    int fakeDVD   = (strstr(GetCommandLineA(), "FakeRunFromDVD") != 0);
    if (bnkExists != 0 || fakeDVD)
        g_byte_1DBD02A = 1;

    // 3. Error handlers + the data region + the global slots.
    GetWin32DeviceSlot(&device);            // sub_18C4270 (the device singleton)
    RegisterFrontendErrorHandler(device, 1, FrontendFatalErrorNoop);
    RegisterFrontendErrorHandler(device, 0, FrontendLogError);
    ReserveDataRegion(0x20000);
    GetArchiveSlot(&archive);

    // 4. Resolve the "data" directory.
    F3WStringReset(&dataPath);
    F3WStringAssign(&dataPath, L"data", 4);
    F3WStringNormalize(&dataPath);
    // The wrapper lands directly in dataHandle through the out slot (the
    // original's var_2C); the returned out pointer is unused here (0x61B184).
    CreateFileSystemFromPath((void **)&dataHandle, &dataPath, 0, 0);
    F3WStringClear(&dataPath);

    if (bnkExists == 0)
    {
        if (!fakeDVD)
            goto dataSubsys;      // LABEL_63: skip the archive registration
        goto registerData;        // LABEL_15
    }
    if (fakeDVD)
        goto registerData;        // LABEL_15

    // streaming.bnk present, not fakeDVD: resolve through dir.manifest.
    {
        F3WStringClear(&langSet);
        F3WStringFromAnsi(&langSet, "dir.manifest");    // sub_4358A0
        // sub_180A240 writes the resolved handle into the out slot (tmpHandle)
        // and returns the out slot itself (unused, as in the original); the
        // original then AddRefs the result, releases the old data handle, moves
        // the result in, and drops the out slot's own reference -- net: the
        // data handle ends owning a single reference.
        ResolveDirManifest((void **)&tmpHandle, dataHandle, &langSet);
        if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
            ((void (WINAPI *)(void *))F3_VT(tmpHandle)[1])(tmpHandle);
        if (dataHandle != 0 && F3_VT(dataHandle) != 0)
            ((void (WINAPI *)(void *))F3_VT(dataHandle)[2])(dataHandle);
        dataHandle = tmpHandle;
        if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
            ((void (WINAPI *)(void *))F3_VT(tmpHandle)[2])(tmpHandle);
        tmpHandle  = 0;
        F3WStringClear(&langSet);
    }
    goto afterArchive;

registerData:
    // LABEL_15: re-resolve the "data" archive and move the handle in.
    {
        F3WStringReset(&dataPath);
        F3WStringAssign(&dataPath, L"data", 4);
        F3WStringNormalize(&dataPath);
        CreateFileSystemFromPath((void **)&tmpHandle, &dataPath, 0, 0);
        if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
            ((void (WINAPI *)(void *))F3_VT(tmpHandle)[1])(tmpHandle);
        if (dataHandle != 0 && F3_VT(dataHandle) != 0)
            ((void (WINAPI *)(void *))F3_VT(dataHandle)[2])(dataHandle);
        dataHandle = tmpHandle;
        // the original's post-move drop of the out slot's own reference
        // (0x61B1FF - 0x61B20D): the AddRef above is what keeps the handle.
        if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
            ((void (WINAPI *)(void *))F3_VT(tmpHandle)[2])(tmpHandle);
        tmpHandle  = 0;
        F3WStringClear(&dataPath);
    }

afterArchive:
    // 5. The streaming manager + the archive registration.  The original
    //    dispatches LHVFS::CVirtualFileSystem::AddArchive (sub_18AA190)
    //    through the fresh manager's vtable slot 10 (0x61B2CE: `mov eax,
    //    [ecx] / mov eax,[eax+28h] / call eax`) with exactly four stack
    //    arguments (0x61B2B4-0x61B2D4: the data handle, &dataPath, 2, 1);
    //    EDI / EBP are only saved into the frame there, so they are not
    //    arguments.
    CreateStreamingManager(&streamMgr);
    if (streamMgr != 0)
        VirtualFileSystemAddArchive(streamMgr, dataHandle, &dataPath, 2, 1);
    F3WStringClear(&bookPath);

    // 6. The "language" name + the "data\\language" set registration.
    F3WStringAssignAnsi(&langSet, "language");
    F3WStringNormalize(&langSet);
    F3WStringReset(&langPath);
    F3WStringAssign(&langPath, L"data\\language", 13);
    F3WStringNormalize(&langPath);
    CreateFileSystemFromPath((void **)&tmpHandle, &langPath, 0, 0);
    // the original passes the resolved wrapper itself (0x61B347: `push eax`
    // with eax = *out) as the register-entry handle
    DataFileRegisterEntry(fileBlock, (void *)tmpHandle, &langSet.u, 2, 1);
    if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
        ((void (WINAPI *)(void *))F3_VT(tmpHandle)[2])(tmpHandle);
    F3WStringClear(&langSet);

    // 7. The two Bink banks (levels.bnk, then streaming.bnk).  The handle
    //    comes back through the out slot -- the original dereferences the
    //    returned slot (0x61B3C9: `mov eax,[eax]`) and passes the handle
    //    itself to the vt[10] register-entry dispatch and the vt[2] release;
    //    assigning the returned slot address over tmpHandle would leave the
    //    self-pointer (&tmpHandle) and dispatch through stack garbage.
    F3WStringAssign(&bookPath, L"levels.bnk", 10);
    LookupBnk(&tmpHandle, device, &bookPath, 0);
    DataFileRegisterEntry(fileBlock, tmpHandle, &bookPath, 2, 1);
    if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
        ((void (WINAPI *)(void *))F3_VT(tmpHandle)[2])(tmpHandle);
    F3WStringClear(&bookPath);

    F3WStringAssign(&bookPath, L"streaming.bnk", 13);
    LookupBnk(&tmpHandle, device, &bookPath, 0);
    DataFileRegisterEntry(fileBlock, tmpHandle, &bookPath, 2, 0);
    if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
        ((void (WINAPI *)(void *))F3_VT(tmpHandle)[2])(tmpHandle);
    F3WStringClear(&bookPath);

    // 8. The babel text book + the manager flag byte (the original writes
    //    past the 84-byte allocation at manager+0x161, and clears it again
    //    when the book string's ptr field reads 0).
    F3WStringFromAnsi(&bookPath, "language\\en-uk\\text\\book.babel");  // sub_4358A0
    if (streamMgr != 0)
        ((char *)streamMgr)[0x161] = 1;
    ArchiveMgrAddPath(archive, &device, &bookPath, 1);
    int bookPtrWasSet = (bookPath.u.ptr != 0);
    F3WStringClear(&bookPath);
    if (streamMgr != 0 && !bookPtrWasSet)
        ((char *)streamMgr)[0x161] = 0;

    // The manager / handle releases (the original's order, 0x61B509-0x61B559).
    if (streamMgr != 0 && F3_VT(streamMgr) != 0)
        ((void (WINAPI *)(void *))F3_VT(streamMgr)[1])(streamMgr);
    if (dataHandle != 0 && F3_VT(dataHandle) != 0)
        ((void (WINAPI *)(void *))F3_VT(dataHandle)[2])(dataHandle);
    // The original's 0x61B53B reassignment (v38 = v19 = v40): the data-handle
    // slot takes the streaming manager, so the step-10 release below (and the
    // GetFileSubsystem call at dataSubsys) act on the manager, NOT on the
    // already-released data handle.  Without it the freed data-handle block
    // is released a second time, eating one extra CWin32Device reference --
    // the singleton then dies inside ReleaseLegacyFileSystem's atexit step
    // and ReleaseWin32DeviceSingleton dispatches through the reused block.
    dataHandle = (F3SharedBuffer *)streamMgr;
    if (fileBlock[0] != 0 && F3_VT((void *)fileBlock[0]) != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)fileBlock[0])[2])((void *)fileBlock[0]);
    if (streamMgr != 0 && F3_VT(streamMgr) != 0)
        ((void (WINAPI *)(void *))F3_VT(streamMgr)[2])(streamMgr);

dataSubsys:
    // 9. The file subsystem + the build_version.txt legacy file + the
    //    "data\\" path globals.
    {
        void *fs = GetFileSubsystem(dataHandle);          // sub_1801C20
        FileSubsysRegisterDir(fs, dataHandle, 0);         // sub_1801890
    }

    // The build_version.txt file object: the caller's temporary
    // shared slot (fileSlot) holds the path string, the 16-byte
    // CLegacyFile (fileBlock) is constructed separately, and the slot is
    // released afterwards.
    SetSharedSlot(&fileSlot, "build_version.txt", -1);
    LegacyFileCtor(fileBlock, &fileSlot, 1, 2);           // LegacyFileCtor
    ReleaseSharedSlot(&fileSlot);
    if (LegacyFileHasData(fileBlock) != 0)                // sub_17FDC30(v45)
        CopyFileToSharedSlot(fileBlock, &g_unk_1DBDA78);  // sub_61D800(&unk_1DBDA78)
    PublishDataObject1(archive);                          // sub_17FDE60(v44)

    SetSharedSlot(&fileSlot, "data\\", -1);
    ResolveDataPathSlot(&fileSlot);                       // sub_17FD600
    ReleaseSharedSlot(&fileSlot);
    PublishDataObject2(archive);                          // sub_17FDEC0(v44)

    SetSharedSlot(&fileSlot, "data\\", -1);
    LegacyFileSetDataPath(fileSlot);                      // sub_17FD6A0
    ReleaseSharedSlot(&fileSlot);
    LegacyFileDtor(fileBlock);                            // sub_17FD970(v45)

    // 10. Final releases (the original's order).
    if (dataHandle != 0 && F3_VT(dataHandle) != 0)
        ((void (WINAPI *)(void *))F3_VT(dataHandle)[2])(dataHandle);
    if (archive != 0 && F3_VT(archive) != 0)
        ((void (WINAPI *)(void *))F3_VT(archive)[2])(archive);
    if (device != 0 && F3_VT(device) != 0)
        ((void (WINAPI *)(void *))F3_VT(device)[2])(device);   // the device's vt[2] release
    return ReleaseSharedSlot(&exeDir);
}
