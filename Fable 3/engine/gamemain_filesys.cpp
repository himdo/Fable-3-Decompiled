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


// ---- LHVFS::CMemoryFile (76 bytes) -- the in-memory IFile the open-setup
//  builds over an opened file:
//    +0x00 vtable  +0x04 refcount  +0x08 / +0x09 flag bytes
//    +0x0C / +0x14 buffer start/end  +0x1C / +0x20 position words
//    +0x24 IFile / stream member     +0x28 critical section (24 bytes)
//    +0x40 / +0x44 / +0x48 tail words

// [remaining stub] the original CMemoryFile dtor: release the +0x24 member,
// LHFree the buffer, drop the critical section.
static void WINAPI MemoryFileDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    if (o[9] != 0)
    {
        ((void (WINAPI *)(void *))F3_VT((void *)o[9])[2])((void *)o[9]);
        o[9] = 0;
    }
    if (o[5] != 0)
    {
        LHFree((void *)o[5]);
        o[5] = 0;
        o[3] = 0;
    }
    DeleteCriticalSection((CRITICAL_SECTION *)(o + 10));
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


// the CMemoryFile vtable (original 0x19A9xxx `??_7CMemoryFile@LHVFS@@6B@`):
// dtor / AddRef (vt+4) / Release (vt+8); the IFile read/seek method slots
// are remaining stubs.
static void *g_MemoryFileVtable[8] =
{
    (void *)MemoryFileDtor,      // [0]
    (void *)MemoryFileAddRef,    // [1]
    (void *)MemoryFileRelease,   // [2]
    0, 0, 0, 0, 0                // [remaining stub]
};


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


// sub_18A9440 (0x18A9440 - 0x18A96E7) -- read the source IFile into the
// CMemoryFile buffer (the deep IFile read / offset / stream chain).
// [remaining stub]
static void *MemoryFileReadFromSource(void *mem, void *src, int flag)
{ (void)mem; (void)src; (void)flag; return 0; }


// sub_18A9770 (0x18A9770 - 0x18A97BB) -- open a CMemoryFile over a source
// file: when src is null, null the out slot; otherwise LHAlloc(76), build
// the CMemoryFile from the source (sub_18A9440, remaining stub), store the
// object in the out slot and take a reference.  [NOT byte-identical]
// placement-dependent (the LHAlloc / sub_18A9440 relative calls).
static void *OpenMemoryFile(void **out, void *src, int flag)
{
    if (src == 0)
    {
        *out = 0;
        return out;
    }
    void *mem = LHAlloc(76);
    void *r = 0;
    if (mem != 0)
        r = MemoryFileReadFromSource(mem, src, flag);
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

extern void XApiErrorReport(int code, int subCode);


// sub_56DFD0 (0x56DFD0 - 0x56E023) -- the cached FNV wide-string hash
// (GetWideStringHash): now implemented below with the F3WString family,
// declared in gamemain.h (shared with engine/luavm.cpp).

// The VFS verbose-logging pair (the "OPEN: ..." / "CLOSE: ..." printer):
// the flag byte (dword_20B5FA8 & 1) gates the printf-style function at
// dword_20B5FB0 (MSVC printf -- "%S" prints a wide string).
static unsigned char g_VerboseLogFlag = 0;   // 0x20B5FA8

static void (WINAPI *g_VerboseLogFn)(const char *, ...) = 0;  // 0x20B5FB0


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
//  file position, +0x38 wide-path pointer, +0x3C mode selector.
//  Win32FileInit  (0x18A3960 - 0x18A39CE)  -- build the 72-byte CWin32File
//  over the caller's LHAlloc'd block: store the CWin32File vtable (the
//  original first stores the base CAddRelQueryImp<IFile,...> vtable, which
//  is immediately overwritten), zero the refcount, store the handles and
//  AddRef the two ref-counted members.  The original reads its +0x0C and
//  +0x3C slots from its own caller's return-address stack slot (a compiler
//  placement artifact of the single-word push at the one call site), so
//  they end up holding that return address (0x18AB679 in the original
//  binary): the write handle is never a real handle (Write / Seek fail) and
//  the +0x3C mode selector is always >= 2 (Read takes the synchronous
//  path).  Reproduced with the caller return address here.  [NOT
//  byte-identical] placement-dependent (the member AddRef dispatches).
static __declspec(naked) DWORD * Win32FileCallerReturnAddress(void)
{
    __asm
    {
        mov eax, [esp]
        ret
    }
}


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


//  Win32FileDeletingDtor  (0x5C1550)  -- the CWin32File deleting dtor
//  (the wrapper vtable's vt[11], run by Win32FileRelease at refcount 0).
static void WINAPI Win32FileDeletingDtor(void *obj)
{
    Win32FileDtor(obj);
    LHFree(obj);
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
//  vt[10] method: return the +0x38 wide-path pointer (o[14]).  thiscall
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
//  The async path (mode < 2) dispatches the LHVFS request-machinery vt[4]
//  slot (sub_18A39D0 -- a remaining stub): unreachable in this build, the
//  +0x3C mode selector is the caller return address (always >= 2 -- see
//  Win32FileInit), so it is reproduced as a documented E_INVALIDARG here.
static int WINAPI Win32FileRead(void *obj, void **outBuffer, LONG positionLow,
                               LONG positionHigh, DWORD nBytes, int a6)
{
    (void)a6;   // async-request mode flag; unused on the sync path
    DWORD *o = (DWORD *)obj;
    if (*outBuffer == 0)
        return (int)0x80004005;              // E_INVALIDARG
    if ((DWORD)(o[15]) < 2u)
        return (int)0x80004005;              // E_INVALIDARG (dead: vt[4] stub)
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
//  The async path (mode < 2, the overlapped-write loop with CreateEventA) is
//  dead in this build (+0x3C is the caller return address, always >= 2 -- see
//  Win32FileInit) and is reproduced as a documented E_INVALIDARG here.
static int WINAPI Win32FileWrite(void *obj, void **outBuffer, LONG positionLow,
                                 LONG positionHigh, DWORD nBytes)
{
    DWORD *o = (DWORD *)obj;
    HANDLE h = (HANDLE)o[3];                  // +0x0C (write handle)
    if (h == (HANDLE)0xFFFFFFFF)
        return (int)0x80004005;              // E_INVALIDARG
    if ((DWORD)o[15] < 2u)                    // mode
        return (int)0x80004005;              // E_INVALIDARG (dead: async path)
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
// sub_18A3D30 now implemented; sub_18A39D0 / sub_18A3BA0 -- remaining stubs,
// out of scope: they build the LHVFS request machinery), the deleting dtor
// (sub_5C1550), and the IFile base-class descriptor ([12] RTTI stub).
static void *g_Win32FileVtable[13] =
{
    (void *)Win32FileQueryInterface,  // [0] sub_5B57A0
    (void *)Win32FileAddRef,    // [1] sub_5B5700
    (void *)Win32FileRelease,   // [2] sub_5B5740
    (void *)Win32FileRead,      // [3] sub_18A37C0
    0, 0,                       // [4] sub_18A39D0 / [5] sub_18A3BA0 (remaining stubs)
    (void *)Win32FileWrite,      // [6] sub_18A3D30
    (void *)Win32FileGetFileSize,    // [7] sub_18A3730
    (void *)Win32FileSeekAndTruncate,  // [8] sub_18A36C0
    (void *)Win32FileGetSubobject,    // [9] sub_18A37A0
    (void *)Win32FileGetWidePathPointer,  // [10] sub_18A36B0
    (void *)Win32FileDeletingDtor,  // [11] sub_5C1550
    0                           // [12] the IFile base-class descriptor
};


static void *Win32FileInit(void *obj, DWORD h, DWORD h2, DWORD pathDesc,
                           DWORD fsSub, DWORD relPath)
{
    (void)h2;  // the original pushes the write handle, but the ctor reads its
               // own caller's return address into +0x0C instead -- see below
    DWORD *o = (DWORD *)obj;
    // The original's +0x0C and +0x3C slots both end up holding the ctor
    // caller's return address (0x18AB679 in the original binary): a compiler
    // placement artifact of the single-word push at the one call site.  The
    // write handle is therefore never a real handle (Write / Seek fail) and
    // the +0x3C mode selector is always >= 2 (Read takes the synchronous
    // path).  Capture the caller return address once and store it in both.
    DWORD ra = (DWORD)Win32FileCallerReturnAddress();
    o[0]  = (DWORD)g_Win32FileVtable;   // (base-vtable store folded in)
    o[1]  = 0;                          // refcount
    o[2]  = h;                          // +0x08 read handle
    o[3]  = ra;                         // +0x0C (caller retaddr, NOT the handle)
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
    o[14] = relPath;                    // +0x38 wide-path pointer
    o[15] = ra;                         // +0x3C (caller retaddr, NOT the mode)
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
//  / Sleep / LHAlloc IAT + E8 calls) plus the high-VA verbose globals
//  (dword_20B5FA8 / dword_20B5FB0) and the 0x18AB679 return-address
//  artifact the CWin32File ctor bakes in.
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
            file = Win32FileInit(mem, h, h2, o[9], o[10], (DWORD)relPath);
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


// the wrapper vtable (original `??_7CWin32FileSystem@LHVFS@@6B@`, 11
// slots: the base vtable's QueryInterface / AddRef / Release, the vt[3]
// hash resolve (sub_18AACA0, implemented), the vt[4] open, the vt[5..7]
// methods (sub_18AB770 / sub_18AB010 -- remaining stubs, the vt[7]
// out-slot clear (sub_18AAB50, implemented)), the vt[8] root-path copy,
// the vt[9] volume-info query (sub_18AAB60, implemented), and the vt[10]
// deleting dtor).
static void *g_Win32FileSystemVtable[11] =
{
    (void *)Win32FileSystemDtor,     // [0] sub_5AFC10 (base dtor shape)
    (void *)Win32FileSystemAddRef,   // [1] sub_5AFB70 (AddRef)
    (void *)Win32FileSystemRelease,  // [2] sub_5AFBB0 (Release)
    (void *)Win32FileSystemHashResolve,  // [3] sub_18AACA0 (the manifest hash resolve)
    (void *)Win32FileSystemOpen,     // [4] sub_18AB470 (vt+16, the open)
    0, 0,                         // [5..6] remaining stubs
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


// sub_18ABA60 (0x18ABA60 - 0x18ABB45) -- build the 48-byte
// CWin32FileSystem wrapper: LHAlloc(48), reference the two singletons
// (sub_18C4270 -> the dword_212304C path description; sub_18A4670 -> the
// +0x20 sub-object of the 304-byte CFileSystem at dword_20B5FB4), build
// the wrapper around them (sub_18AB850), store it in the out slot, and
// take a reference.  [remaining stub] the singleton getters / path resolve
// / CFileManifest are out of scope, so the stub builds a zero-member
// wrapper (the vtable + refcount only).
static void *CreateFileSystemWrapper(void **out)
{
    void *w = LHAlloc(48);
    void *r = 0;
    if (w != 0)
    {
        DWORD *o = (DWORD *)w;
        o[0] = (DWORD)g_Win32FileSystemVtable;
        o[1] = 0;
        int i = 2;
        for (i = 2; i < 12; i++)
            o[i] = 0;
        r = w;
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
//  0 (thiscall: obj in ECX, no stack args, plain retn, result in EAX as
//  bool).  [NOT byte-identical] placement-dependent (the E8 call to
//  MemoryFileReleaseStreamMember).
int CLegacyMemoryFileReleaseInnerStream(void *obj)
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


// sub_18C4270: the global current-directory string slot (dword_212304C,
// lazy-init) with a reference. 0 until the framework is implemented.
static F3SharedBuffer **GetCurrentDirSlot(F3SharedBuffer **out)
{
    *out = 0;
    return out;
}


// sub_6199B0: the fatal-error handler -- a no-op returning 0.
static int FrontendFatalErrorNoop(void) { return 0; }


// sub_61A840: the log-error handler -- GetLastError + the "%s (%u) #%08x"
// log message. The log framework is a remaining stub.
static int FrontendLogError(void)
{
    (void)GetLastError();
    return 0;
}


// sub_18B15C0: install the front-end error handler for a level (0 = log,
// 1 = fatal) under the CWD object's critical section, into the level's
// global handler slot (sub_5A9FE0).
static int (*g_frontendErrorHandlers[2])(void) = { 0, 0 };

extern void RegisterFrontendErrorHandler(void *cwdObj, int level, int (*handler)(void))
{
    (void)cwdObj;
    if (level >= 0 && level <= 1)
        g_frontendErrorHandlers[level] = handler;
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
// dword_1E2D864 handle) with a reference: *out = the slot handle (AddRef'd
// through vtable slot 1 when non-null); returns the out slot.
extern F3SharedBuffer **GetArchiveSlot(F3SharedBuffer **out)
{
    F3SharedBuffer *h = (F3SharedBuffer *)g_dword_1E2D864;
    *out = h;
    if (h != 0)
        F3CallVtable(h, 1);           // vtable slot 1 (AddRef)
    return out;
}


// sub_18AB910: resolve a wide path against the CWD / archive into a fresh
// 48-byte path handle. 0 until the archive framework is implemented.
static void *ResolveArchivePath(void *out, F3WString *path, int a3, int a4)
{
    (void)path; (void)a3; (void)a4;
    *(void **)out = 0;
    return *(void **)out;   // the resolved handle (0 until the framework lands)
}


// sub_180A240: resolve dirHandle's "dir.manifest" directory listing.
static void *ResolveDirManifest(void *out, void *dirHandle, void *extra)
{
    (void)dirHandle; (void)extra;
    *(void **)out = 0;
    return *(void **)out;   // the resolved handle (0 until the framework lands)
}


// sub_18A9970: the 84-byte streaming manager (LHAlloc + the VirtualFileSystemCtor
// (0x18A98F0) ctor). A full page is allocated so the +0x161 flag byte the
// front-end writes past the 84-byte object stays in the allocation.
static void *CreateStreamingManager(void **out)
{
    void *m = LHAlloc(0x300);
    if (m != 0)
        memset(m, 0, 0x300);
    *out = m;
    return m;
}


// the streaming manager's "add archive" method (vtable slot 10):
// (this, dataHandle, namePath, 2, 1, + the four caller register args)
static void StreamingMgrAddArchive(void *mgr, void *handle, F3WString *name,
                                   int flags1, int flags2,
                                   int rD, int rS, int rB, int rP)
{
    (void)mgr; (void)handle; (void)name;
    (void)flags1; (void)flags2;
    (void)rD; (void)rS; (void)rB; (void)rP;
}


// sub_1806060: look up / register the Bink bank named by nameBuf (the
// "levels.bnk" / "streaming.bnk" rdata wide string) in the archive.
extern void *LookupBnk(void *out, void *cwdSlot, void *nameBuf, int flags)
{
    (void)cwdSlot; (void)nameBuf; (void)flags;
    *(void **)out = 0;
    return *(void **)out;   // the bank handle (0 until the framework lands)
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
// (this, cwdSlot, bookPath, namePtr, flags)
static void ArchiveMgrAddPath(void *archive, F3SharedBuffer **cwdSlot,
                              void *bookPath, void *namePtr, int flags)
{
    (void)archive; (void)cwdSlot; (void)bookPath;
    (void)namePtr; (void)flags;
}


// ============================================================
//  The file subsystem (LHSFS) -- the embedded 0x8C-byte global object at
//  0x1E2D7C8, its lazy ctor, the atexit destructor, and the provider
//  registration cluster.
// ============================================================

// sub_1812C10 / sub_18120A0 / sub_1812410 / sub_1812C30 / sub_1812350 /
// sub_1813030 -- the six registered file-provider ctors ("Group" / "Bank" /
// "Win32" / "Composite" / "Ref" / "Switch"). The LHSFS provider framework is
// unimplemented in this build, so each ctor degrades to a null-returning
// no-op.
static void *FileProviderGroupCtor     (void) { return 0; }   // sub_1812C10

static void *FileProviderBankCtor      (void) { return 0; }   // sub_18120A0

static void *FileProviderWin32Ctor     (void) { return 0; }   // sub_1812410

static void *FileProviderCompositeCtor (void) { return 0; }   // sub_1812C30

static void *FileProviderRefCtor       (void) { return 0; }   // sub_1812350

static void *FileProviderSwitchCtor    (void) { return 0; }   // sub_1813030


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


// sub_1819600 (0x1819600 - 0x18196A2) -- init a 64-byte VFS config node as a
// "group" node: the LHVFS::VFSConfigNodes::CConfigNode vtable (0x1BC840C),
// the 28-byte embedded name string at +4 (empty, SSO cap 15), the handle at
// +0x20, then the CGroupNode vtable (0x1BC8420) re-stored, a 4-byte heap
// wrapper at +0x24 (pointing at the member slot), three zeroed words at
// +0x30, the flag byte at +0x3C, and -- when the handle is non-null and the
// name non-empty -- the node registered under its name (sub_181D270). The
// node vtables are unimplemented in this build, so a placeholder no-release
// vtable is stored instead.
static void *g_VfsCfgNodeVtable[2] = { (void *)F3StubRelease, 0 };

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
// VFS archive-collection object's 44-byte red-black-tree sentinel: the
// 4-byte heap wrapper (pointing back at the object) at [0], the 44-byte
// sentinel node (all three child/self pointers set to itself, the 40/41
// flag bytes set) at [6], and [7] = 0.  The archive framework is stubbed, so
// the tree stays empty (a single sentinel).
static void VfsCollectionTreeInit(void *slot)
{
    void *w = LHAlloc(4);
    if (w != 0)
        *(void **)w = slot;
    *(void **)slot = w;                       // slot[0] = wrapper
    BYTE *n = (BYTE *)LHAlloc(44);            // the 44-byte sentinel node
    DWORD *o = (DWORD *)slot;
    o[6] = (DWORD)n;                          // slot[6] = node (+0x18)
    if (n != 0)
    {
        memset(n, 0, 44);
        n[40] = 1;
        n[41] = 1;
        ((DWORD *)n)[0] = (DWORD)n;           // node[0] = node (self)
        ((DWORD *)n)[1] = (DWORD)n;           // node[1] = node (self)
        ((DWORD *)n)[2] = (DWORD)n;           // node[2] = node (self)
    }
    o[7] = 0;                                 // slot[7] = 0 (+0x1C)
}


// sub_180F3D0 (0x180F3D0 - 0x180F444) -- the vector sibling of the above:
// the same {wrapper, sentinel, count} init but with a 24-byte sentinel node
// (the 20/21 flag bytes set).  The archive framework is stubbed, so the
// vector stays empty.
static void VfsCollectionVecInit(void *slot)
{
    void *w = LHAlloc(4);
    if (w != 0)
        *(void **)w = slot;
    *(void **)slot = w;                       // slot[0] = wrapper
    BYTE *n = (BYTE *)LHAlloc(24);            // the 24-byte sentinel node
    DWORD *o = (DWORD *)slot;
    o[6] = (DWORD)n;                          // slot[6] = node (+0x18)
    if (n != 0)
    {
        memset(n, 0, 24);
        n[20] = 1;
        n[21] = 1;
        ((DWORD *)n)[0] = (DWORD)n;           // node[0] = node (self)
        ((DWORD *)n)[1] = (DWORD)n;           // node[1] = node (self)
        ((DWORD *)n)[2] = (DWORD)n;           // node[2] = node (self)
    }
    o[7] = 0;                                 // slot[7] = 0 (+0x1C)
}


// sub_5B17B0 (0x5B17B0 - 0x5B17F5) -- clear a range of 36-byte (9-DWORD)
// records from first to last (exclusive): for each record, free the +0x04
// payload when the +0x18 type is >= 8 (through the heap-table free slot =
// LHFree), then set the type to 7, zero the +0x14 word, and zero the payload
// pointer's low word.  Shared by the VFS archive-collection tree nodes
// (VfsCollectionTreeNodeDtor) and the general record-table teardown
// (sub_5AF760 / sub_5B0330 / sub_5B0350 / sub_5B1460).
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


// sub_180F450 (0x180F450 - 0x180F77F) -- erase one element from the VFS
// archive-collection vector (the 815-byte red-black rebalance +
// std::out_of_range throw).  Remaining no-op stub: only reachable from the
// slow path of VfsCollectionVecEraseRange, which requires a non-empty
// collection -- never the case in this build.
static DWORD *VfsCollectionVecEraseElement(DWORD *obj, DWORD *out, DWORD base, DWORD node)
{
    (void)base;
    out[0] = obj[0];
    out[1] = node;
    return out;
}


// sub_1810650 (0x1810650 - 0x18109AA) -- erase one element from the VFS
// archive-collection tree (the 858-byte red-black rebalance +
// std::out_of_range throw + the record-range release).  Remaining no-op
// stub: only reachable from the slow path of VfsCollectionTreeEraseRange,
// which requires a non-empty collection -- never the case in this build.
static DWORD *VfsCollectionTreeEraseElement(DWORD *obj, DWORD *out, DWORD base, DWORD node)
{
    (void)base;
    out[0] = obj[0];
    out[1] = node;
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
static void VfsArchiveCollectionDtor(DWORD *obj)
{
    DWORD out[2];
    if (obj[16] != 0)                                    // +0x40 = 0x1E2D8B0
        F3CallVtable((void *)obj[16], 1);                // vtable slot 1 (Release)
    DWORD *vnode = (DWORD *)obj[14];                     // +0x38 = 0x1E2D8A8
    VfsCollectionVecEraseRange(obj + 8, out, obj[8], vnode[0], obj[8], (DWORD)vnode);
    LHFree((void *)vnode);
    obj[14] = 0;
    obj[15] = 0;
    LHFree((void *)obj[8]);
    DWORD *tnode = (DWORD *)obj[6];                      // +0x18 = 0x1E2D888
    VfsCollectionTreeEraseRange(obj, out, obj[0], tnode[0], obj[0], (DWORD)tnode);
    LHFree((void *)tnode);
    obj[6] = 0;
    obj[7] = 0;
    LHFree((void *)obj[0]);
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
    VfsArchiveCollectionDtor(g_unk_1E2D870);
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
        // The entry's vtable[4] (thiscall) on the original path.
        typedef void (__thiscall *EntryReloadFn)(void *self, void **arg0, void *arg1, int flag);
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
        typedef void (__thiscall *EntryReloadFn)(void *self, void **arg0, void *arg1, int flag);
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
            typedef void (__thiscall *EntryReloadFn)(void *self, void **arg0, void *arg1, int flag);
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



// sub_17DBD50 (0x17DBD50 - 0x17DBD9C) -- re-open the stream's 8-byte file
// block (close + free the old, allocate + init a fresh one) and (re)read the
// entry into it through the CXMLDocumentParser (sub_17E69D0).  Returns the
// parse result (0 / 1).  The LHXML parse engine is a remaining stub, so the
// parse is reported to have succeeded (the block is freshly allocated) but the
// tree is never populated -- no section is ever found, matching OpenXmlFile.
extern char ReopenXmlFileBlock(F3XmlStream *stream, void *entry)
{
    (void)entry;
    DWORD *old = (DWORD *)stream->fileBuf;
    if (old != 0)
    {
        CloseXmlFileBlock(old);           // sub_17E68F0
        XmlHeapFree(old);                 // sub_17E65B0
    }
    DWORD *block = (DWORD *)XmlHeapAlloc(8);
    stream->fileBuf = (block != 0) ? InitXmlFileBlock(block) : 0;
    return (stream->fileBuf != 0) ? 1 : 0;
}


// sub_1812980 (0x1812980 - 0x1812C0A) -- the VFS config-group builder: builds
// a 64-byte group node from the "ID" / "Mountable" attributes + the child
// provider elements (VfsCfgGroupNodeInit + the per-child FileProviderCtorSlot
// dispatch + sub_18192A0 registration).  Never reached in this build (the
// VFSConfig root is never found), so it degrades to a no-op returning 0.
static void *BuildVfsConfigGroup(void *pair, int flag1, int flag2)
{
    (void)pair; (void)flag1; (void)flag2;
    return 0;
}


// sub_18192A0 (0x18192A0 - 0x181931B) -- register (or erase) a VFS config node
// in the global node collection (a vector-erase by node handle).  Never reached
// in this build (the VFSConfig root is never found); no-op.
static void RegisterVfsConfig(void *node)
{
    (void)node;
}


// sub_1813760 (0x1813760 - 0x1813850) -- the file subsystem's VFS-config root
// reader (thiscall + `retn 8`; the file subsystem in ECX, the entry + the
// stream on the stack): when the current root element is "VFSConfig" (stream
// vtable[2]), it reads the "AutoMount" attribute (stream vtable[10], defaulting
// to true when absent), builds the config group from {entry, stream}
// (BuildVfsConfigGroup), registers it (RegisterVfsConfig), and advances the
// stream (vtable[3]); returns 0 on success or E_FAIL (0x80004005) when the
// group build (or the AutoMount handle bind) fails.  The "VFSConfig" root is
// never found in this build (the LHXML parse is a remaining stub), so the body
// is unreachable and it returns 0.
static int VfsLoadConfigRoot(void *fs, void *entry, F3XmlStream *stream)
{
    void **vt = (void **)*(void **)stream;
    if (((char(__thiscall *)(void *, const char *))vt[2])(stream, "VFSConfig") != 0)
    {
        F3AString autoMount;
        F3AStringReset(&autoMount);
        F3AStringAssign(&autoMount, "AutoMount", 9);      // sub_402F00
        BYTE autoMountVal = 1;
        if (((char(__thiscall *)(void *, void *, BYTE *))vt[10])
                    (stream, &autoMount, &autoMountVal) == 0)
            autoMountVal = 1;
        DWORD pair[2] = { (DWORD)entry, (DWORD)stream };
        void *config = BuildVfsConfigGroup(pair, 1, 1);   // sub_1812980 (stub -> 0)
        int bindFailed = 0;
        if (config != 0 && autoMountVal != 0)
        {
            void **configVt = (void **)*(void **)config;  // the group-node vtable
            bindFailed = ((int(__thiscall *)(void *, DWORD))configVt[1])
                               (config, ((DWORD *)fs)[18]) < 0;
        }
        if (config == 0 || bindFailed)
            return 0x80004005;                            // E_FAIL
        RegisterVfsConfig(config);                        // sub_18192A0 (stub)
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


//  FileSubsysLoadVfsConfig  (sub_1801580, 0x1801580 - 0x180161F)  -- the
//  file subsystem's VFS-config load: thiscall + `retn 4` (the 0x8C-byte
//  file-subsystem object in ECX, the .vfsconfig path F3WString on the stack;
//  declared as a plain cdecl free function here, all callers are project
//  code).  Iterates the file-entry collection [begin = +0x58, end = +0x5C),
//  and for each entry locks it (vtable slot 1), (re)loads its VFS config
//  from the path (sub_1813850 -> FileSubsysLoadVfsConfigFile), and unlocks
//  it (vtable slot 2).  The original's _invalid_parameter_noinfo bounds
//  asserts are dropped (the collection is zero-initialized and never
//  inconsistent in this build).  Dead in this build: no entries are ever
//  registered in g_fileSubsys, so the loop body never runs.  Six call sites
//  in the original: RunFrontEnd ("startup.vfsconfig") and the speech / lipsync /
//  cutscene config loaders (MountPermanentBanks 0x61C320 / sub_719DA0 /
//  sub_9F4B50 / sub_11C4C30, the latter three still stubs).  [NOT byte-identical] placement-dependent
//  (relative calls to __invalid_parameter_noinfo / sub_1813850 / the entry
//  vtable dispatches).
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


// sub_18A9970 (0x18A9970 - 0x18A99A0) -- allocate (LHAlloc 0x54) and
// construct the 84-byte streaming manager (VirtualFileSystemCtor, 0x18A98F0),
// store it in *out (AddRef'd through vtable slot 1) and return out.  The
// 0x54 size here is the raw ctor's allocation (distinct from the full-page
// CreateStreamingManager the front-end uses so the +0x161 flag stays in the
// allocation).
static void *CreateStreamingManager84(void **out)
{
    void *m = LHAlloc(0x54);
    if (m != 0)
        m = VirtualFileSystemCtor(m);                       // 0x18A98F0
    *out = m;
    if (m != 0)
        ((void (*)(void *))F3_VT(m)[1])(m);                 // vtable slot 1 (AddRef)
    return out;
}


// sub_5AF290 (0x5AF290 - 0x5AF2D7) -- re-initialise the 28-byte path
// descriptor to the "Source" wide string (cap = 7, len = 0, buf[0] = 0, then
// the wide-string assign + finalize, sub_435C10 / sub_436BA0).  Only used on
// the a3 != 0 branch of FileSubsysRegisterDir (dead in this build); the wide
// "Source" assign / finalize are remaining no-op stubs.
static void F3DescInitSource(F3AString *desc)
{
    desc->d0 = 0;
    desc->u.buf[0] = 0;
    desc->len = 0;
    desc->cap = 7;
    // sub_435C10(desc, L"Source", L"Source", wcslen) + sub_436BA0(desc).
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
        ((void (*)(void *))F3_VT(a2)[1])(a2);               // vtable slot 1 (AddRef)
        if (*out != 0)
            ((void (*)(void *))F3_VT(*out)[2])(*out);       // release old (dead)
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
    ((void (*)(void *))F3_VT(mgr)[1])(mgr);                 // vtable slot 1 (AddRef)
    if (*out != 0)
        ((void (*)(void *))F3_VT(*out)[2])(*out);           // release old (dead)
    *out = mgr;
    ((void (*)(void *))F3_VT(mgr)[2])(mgr);                 // vtable slot 2 (Release)
    return out;
}


// sub_1803F80 (0x1803F80 - 0x180402F) -- grow the file-subsystem dir-handle
// vector and append the new handle (the std::vector grow path, the sub_18039B0
// insert underneath).  The vector at obj+0x4C is empty in this build (its begin
// / end / capacity-end words all image-initialize to 0), so the append always
// takes this grow path; it is only ever reached when the archive framework
// lands, so it is left as a safe no-op stub.
static void FileSubsysVecGrow(void *vec, void *out8, void *wrapper,
                              void *end, void **value)
{
    (void)vec; (void)out8; (void)wrapper; (void)end; (void)value;
}


// sub_18041D0 (0x18041D0 - 0x1804244) -- append a dir-handle reference to the
// file-subsystem's dir-handle vector at obj+0x4C (thiscall + retn 4).  begin
// (+0x0C) / end (+0x10) / capacity-end (+0x14): when the current element count
// (end - begin) >> 2 is within capacity, copy *value into the next slot and
// AddRef it through vtable slot 1, then advance end; otherwise take the grow
// path (sub_1803F80, a no-op stub in this build).  Shared by four file
// subsystem registration methods.
static void FileSubsysAppendDirNode(void *vec, void **value)
{
    DWORD *v = (DWORD *)vec;
    DWORD begin = v[0x0C / 4];
    DWORD capacity = (begin != 0) ? ((v[0x14 / 4] - begin) >> 2) : 0;
    DWORD end = v[0x10 / 4];
    if ((int)((end - begin) >> 2) >= (int)capacity)
        FileSubsysVecGrow(vec, 0, (void *)v[0], (void *)end, value);
    else
    {
        if (end != 0)
        {
            void *h = *value;
            *(void **)end = h;
            if (h != 0)
                ((void (*)(void *))F3_VT(h)[1])(h);        // vtable slot 1 (AddRef)
        }
        end += 4;
        v[0x10 / 4] = end;
    }
}


// sub_1801890 (0x1801890 - 0x1801990) -- register archiveHandle as the file
// subsystem's current directory (thiscall + retn 8; obj in ECX, the two handles
// on the stack).  a2 (the "data" archive handle) is 0 in this build, so the
// body is skipped (the original's `test ebx,ebx; jz` straight to the epilogue).
//  Faithful body: resolve a2's path through the +0x88 provider (vtable slot 10)
// freeing the descriptor's heap buffer when capacity >= 8, unregister the old
// dir (slot 11 on the provider), and -- when a3 is set -- re-init the descriptor
// to the "Source" wide string (sub_5AF290), register a3 (slot 10, flag 3),
// AddRef a3 and Release the old dir handle; store a3 at +0x84, build the
// combined dir node (sub_18013D0), append it to the +0x4C dir-handle vector
// (sub_18041D0), and Release the combined node.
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
    ((void (__thiscall *)(void *, void *, F3AString *, int, int))
        F3_VT(provider)[10])(provider, a2, &desc, 2, 1);
    if (desc.cap >= 8)
        LHFree((void *)desc.u.ptr);
    void *oldDir = *(void **)((char *)obj + 0x84);
    if (oldDir != 0)
        ((void (__thiscall *)(void *, void *))F3_VT(provider)[11])(provider, oldDir);
    if (a3 != 0)
    {
        F3DescInitSource(&desc);                            // sub_5AF290
        ((void (__thiscall *)(void *, void *, F3AString *, int, int))
            F3_VT(provider)[10])(provider, a3, &desc, 3, 1);
        if (desc.cap >= 8)
            LHFree((void *)desc.u.ptr);
        ((void (*)(void *))F3_VT(a3)[1])(a3);               // vtable slot 1 (AddRef)
    }
    if (oldDir != 0)
        ((void (*)(void *))F3_VT(oldDir)[2])(oldDir);       // vtable slot 2 (Release)
    *(void **)((char *)obj + 0x84) = a3;
    void *node = a2;
    FileSubsysBuildDirNode(&node, a2, a3);                  // sub_18013D0
    FileSubsysAppendDirNode((char *)obj + 0x4C, &node);     // sub_18041D0
    if (node != 0)
        ((void (*)(void *))F3_VT(node)[2])(node);           // vtable slot 2 (Release)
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
        ((void (*)(void *))F3_VT((void *)b[3])[2])((void *)b[3]);
    if (b[2] != 0 && F3_VT((void *)b[2]) != 0)
        ((void (*)(void *))F3_VT((void *)b[2])[2])((void *)b[2]);
    long r = ReleaseSharedSlot((F3SharedBuffer **)&b[1]);
    b[0] = (DWORD)g_CAFileVtable;
    return r;
}


// sub_61AFA0: does data/streaming.bnk exist in the "data" archive? (Builds
// the "streaming.bnk" + "data" path strings, resolves the path, and queries
// the handle's vtable slot 4.)
static int DataStreamingBnkExists(void)
{
    F3WString bnk, dir;
    F3WStringFromAnsi(&bnk, "streaming.bnk");           // sub_4358A0
    F3WStringReset(&dir);
    F3WStringAssign(&dir, L"data", 4);
    F3WStringNormalize(&dir);
    void *handle = 0;
    ResolveArchivePath(&handle, &dir, 0, 0);
    F3WStringClear(&dir);
    int exists = 0;
    void *result = 0;
    if (handle != 0 && F3_VT(handle) != 0)
        ((void (*)(void *, void *, int *, int))F3_VT(handle)[4])(handle, &result, &exists, 1);
    if (handle != 0 && F3_VT(handle) != 0)
        ((void (*)(void *))F3_VT(handle)[2])(handle);
    int r = (result != 0);
    if (result != 0)
        ((void (*)(void *))F3_VT(result)[2])(result);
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
//    creates the 84-byte streaming manager, and registers the archive with
//    the four caller registers.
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
    (void)obj;

    // ---- the original's 0x74-byte stack frame (selected slots) ----
    F3SharedBuffer *exeDir   = 0;          // the exe-directory string slot
    F3SharedBuffer *cwdSlot  = 0;          // the current-directory slot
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
    GetCurrentDirSlot(&cwdSlot);
    RegisterFrontendErrorHandler(cwdSlot, 1, FrontendFatalErrorNoop);
    RegisterFrontendErrorHandler(cwdSlot, 0, FrontendLogError);
    ReserveDataRegion(0x20000);
    GetArchiveSlot(&archive);

    // 4. Resolve the "data" directory.
    F3WStringReset(&dataPath);
    F3WStringAssign(&dataPath, L"data", 4);
    F3WStringNormalize(&dataPath);
    dataHandle = (F3SharedBuffer *)ResolveArchivePath(&dataHandle, &dataPath, 0, 0);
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
        tmpHandle = (F3SharedBuffer *)ResolveDirManifest(&tmpHandle, dataHandle, &langSet);
        if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
            ((void (*)(void *))F3_VT(tmpHandle)[1])(tmpHandle);
        if (dataHandle != 0 && F3_VT(dataHandle) != 0)
            ((void (*)(void *))F3_VT(dataHandle)[2])(dataHandle);
        dataHandle = tmpHandle;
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
        tmpHandle = (F3SharedBuffer *)ResolveArchivePath(&tmpHandle, &dataPath, 0, 0);
        if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
            ((void (*)(void *))F3_VT(tmpHandle)[1])(tmpHandle);
        if (dataHandle != 0 && F3_VT(dataHandle) != 0)
            ((void (*)(void *))F3_VT(dataHandle)[2])(dataHandle);
        dataHandle = tmpHandle;
        tmpHandle  = 0;
        F3WStringClear(&dataPath);
    }

afterArchive:
    // 5. The streaming manager + the archive registration (the four caller
    //    registers thread through as the method's trailing args).
    CreateStreamingManager(&streamMgr);
    StreamingMgrAddArchive(streamMgr, dataHandle, &dataPath, 2, 1,
                           regD, regS, regB, regP);
    F3WStringClear(&bookPath);

    // 6. The "language" name + the "data\\language" set registration.
    F3WStringAssignAnsi(&langSet, "language");
    F3WStringNormalize(&langSet);
    F3WStringReset(&langPath);
    F3WStringAssign(&langPath, L"data\\language", 13);
    F3WStringNormalize(&langPath);
    tmpHandle = (F3SharedBuffer *)ResolveArchivePath(&tmpHandle, &langPath, 0, 0);
    DataFileRegisterEntry(fileBlock, (tmpHandle != 0) ? (void *)tmpHandle->data : 0,
                          &langSet.u, 2, 1);
    if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
        ((void (*)(void *))F3_VT(tmpHandle)[2])(tmpHandle);
    F3WStringClear(&langSet);

    // 7. The two Bink banks (levels.bnk, then streaming.bnk).
    F3WStringAssign(&bookPath, L"levels.bnk", 10);
    tmpHandle = (F3SharedBuffer *)LookupBnk(&tmpHandle, cwdSlot, &bookPath, 0);
    DataFileRegisterEntry(fileBlock, (tmpHandle != 0) ? (void *)tmpHandle->data : 0,
                          &bookPath, 2, 1);
    if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
        ((void (*)(void *))F3_VT(tmpHandle)[2])(tmpHandle);
    F3WStringClear(&bookPath);

    F3WStringAssign(&bookPath, L"streaming.bnk", 13);
    tmpHandle = (F3SharedBuffer *)LookupBnk(&tmpHandle, cwdSlot, &bookPath, 0);
    DataFileRegisterEntry(fileBlock, (tmpHandle != 0) ? (void *)tmpHandle->data : 0,
                          &bookPath, 2, 0);
    if (tmpHandle != 0 && F3_VT(tmpHandle) != 0)
        ((void (*)(void *))F3_VT(tmpHandle)[2])(tmpHandle);
    F3WStringClear(&bookPath);

    // 8. The babel text book + the manager flag byte (the original writes
    //    past the 84-byte allocation at manager+0x161, and clears it again
    //    when the book string's ptr field reads 0).
    F3WStringFromAnsi(&bookPath, "language\\en-uk\\text\\book.babel");  // sub_4358A0
    if (streamMgr != 0)
        ((char *)streamMgr)[0x161] = 1;
    ArchiveMgrAddPath(archive, &cwdSlot, &bookPath, &langSet.u, 1);
    int bookPtrWasSet = (bookPath.u.ptr != 0);
    F3WStringClear(&bookPath);
    if (streamMgr != 0 && !bookPtrWasSet)
        ((char *)streamMgr)[0x161] = 0;

    // The manager / handle releases (the original's order).
    if (streamMgr != 0 && F3_VT(streamMgr) != 0)
        ((void (*)(void *))F3_VT(streamMgr)[1])(streamMgr);
    if (dataHandle != 0 && F3_VT(dataHandle) != 0)
        ((void (*)(void *))F3_VT(dataHandle)[2])(dataHandle);
    if (fileBlock[0] != 0 && F3_VT((void *)fileBlock[0]) != 0)
        ((void (*)(void *))F3_VT((void *)fileBlock[0])[2])((void *)fileBlock[0]);
    if (streamMgr != 0 && F3_VT(streamMgr) != 0)
        ((void (*)(void *))F3_VT(streamMgr)[2])(streamMgr);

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
        ((void (*)(void *))F3_VT(dataHandle)[2])(dataHandle);
    if (archive != 0 && F3_VT(archive) != 0)
        ((void (*)(void *))F3_VT(archive)[2])(archive);
    if (cwdSlot != 0 && F3_VT(cwdSlot) != 0)
        ((void (*)(void *))F3_VT(cwdSlot)[2])(cwdSlot);
    return ReleaseSharedSlot(&exeDir);
}
