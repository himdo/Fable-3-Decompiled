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
//  VfsDescDefaultCtor  (0x145DC20 - 0x145DC8A)  -- the virtual
//  filesystem descriptor default constructor
//
//  void *VfsDescDefaultCtor(void *obj)   -- thiscall in ECX
//
//  Fills the 72-byte VFS descriptor record (obj) with the default field
//  values, read straight from the original byte stream:
//    +0x00 = 0            +0x14 = offset unk_2000000 (descriptor vtable)
//    +0x04 = 50 (0x32)    +0x18 = 66 (0x42)
//    +0x08 = 0            +0x1C = 6
//    +0x0C = 0x6000       +0x20 = 0x8000
//    +0x10 = 3            +0x24 = 72 (0x48)
//                         +0x28 = 0x40000
//                         +0x2C = 10 (0x0A)
//                         +0x30 = 0
//                         +0x34 = 0
//                         +0x38 = 2
//                         +0x3C = 0 (byte)
//                         +0x40 = 1
//                         +0x44 = 0
//  Three other call sites (0x14835F5 / 0x1516646) use the same defaults.
extern void *VfsDescDefaultCtor(void *obj)
{
    DWORD *d = (DWORD *)obj;
    BYTE  *b = (BYTE *)obj;
    d[0x00 / 4] = 0;
    d[0x04 / 4] = 50;               // 0x32
    d[0x08 / 4] = 0;
    d[0x0C / 4] = 0x6000;
    d[0x10 / 4] = 3;
    d[0x14 / 4] = 0x2000000;        // offset unk_2000000: descriptor vtable
    d[0x18 / 4] = 66;               // 0x42
    d[0x1C / 4] = 6;
    d[0x20 / 4] = 0x8000;
    d[0x24 / 4] = 72;               // 0x48
    d[0x28 / 4] = 0x40000;
    d[0x2C / 4] = 10;               // 0x0A
    d[0x30 / 4] = 0;
    d[0x34 / 4] = 0;
    d[0x38 / 4] = 2;
    b[0x3C] = 0;                    // byte at +0x3C
    d[0x40 / 4] = 1;
    d[0x44 / 4] = 0;
    return obj;
}


// ============================================================
//  CreateVirtualFilesystem  (0x145DD80 - 0x145DECE)  -- bring up the
//  COM-backed virtual filesystem (LHVFS) for the 80-byte VFS descriptor
//
//  int CreateVirtualFilesystem(void *desc)   -- cdecl, one stack pointer.
//  The original also captures ECX on entry into a BYREF slot (seeded with the
//  register, then used only as the out-pointer for the fallback-VFS object --
//  it is overwritten by CreateFallbackVfs before it is ever read, so no
//  caller-supplied register value is needed here).
//
//  1.  One-shot: if the VFS is already initialised (byte_1DDC7E0) return 0.
//  2.  On first use, CoInitializeEx(0, 0) and CoCreateInstance over the
//      system Core Audio MMDeviceEnumerator CLSID / IMMDeviceEnumerator IID;
//      on success drive the two interface methods on the created object
//      (slot 4 = GetDefaultAudioInterface into the 0x1DDC7EC buffer, slot 6
//      = RegisterEndpointNotificationCallback with the 0x1D6A768 client).
//      ppv is kept globally (released elsewhere).
//  3.  If the descriptor's +0x00 object (the archive manager) is null, report
//      "Virtual filesystem can not be null" via SetSaveGamePath and return 0.
//  4.  Otherwise: clamp the descriptor (+0x04 -> 1 if 0, +0x08 -> 31 if >=32),
//      copy-assign it into the global descriptor (VfsDescAssign), build the
//      CFallbackVFS object (CreateFallbackVfs), install it into dword_1DDC7F4
//      (releasing the old one), and run the VFS initialisation
//      (InitVirtualFileSystem).  On success, install the 4-byte refcount
//      wrapper (VfsRefCountCtor) at dword_1DDC7E4, register the VFS provider
//      groups, mark byte_1DDC7E0 = 1 and return 1.
//  [NOT byte-identical] placement-dependent (relative calls to the VFS
//  callees, the LHAlloc / CoInitializeEx / CoCreateInstance IAT thunks) and
//  refs the high-VA globals (the byte_1DDC7E0 cluster, dword_1D6A720, the
//  CLSID/IID, off_1D6A768).
// ============================================================

// The audio-fallback VFS COM + global cluster (original addresses kept in
// comments).  The LHVFS audio virtual filesystem backs onto the *system* Core
// Audio COM server: the CLSID / IID are the Windows MMDeviceEnumerator /
// IMMDeviceEnumerator pair, so CoCreateInstance succeeds on a normal machine.
extern const CLSID g_rclsid_1D6A6F0 = { 0xBCDE0395, 0xE52F, 0x467C,
    { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };   // 0x1D6A6F0: MMDeviceEnumerator CLSID

extern const IID   g_riid_1D6A700  = { 0xA95664D2, 0x9614, 0x4F35,
    { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };    // 0x1D6A700: IMMDeviceEnumerator IID

extern BYTE  g_byte_1DDC7E0 = 0;      // 0x1DDC7E0: VFS initialised flag

extern DWORD g_dword_1DDC7E4 = 0;     // 0x1DDC7E4: 4-byte refcount wrapper

extern void *g_ppv_1DDC7E8 = 0;       // 0x1DDC7E8: the IMMDeviceEnumerator (ppv)

extern BYTE  g_unk_1DDC7EC[16] = { 0xFF,0xFF,0xFF,0xFF, 0xFF,0xFF,0xFF,0xFF,
    0xFF,0xFF,0xFF,0xFF, 0xFF,0xFF,0xFF,0xFF };   // 0x1DDC7EC: GetDefaultAudioInterface out buffer

//  (the g_dword_1DDC7F0 slot definition lives just above SpeechBankRecordMountReload)
extern DWORD g_dword_1DDC7F4 = 0;     // 0x1DDC7F4: installed fallback-VFS object

// An IMMNotificationClient kept in this build (the real client the game
// registers with the enumerator -- vtable 0x01B6F408 -- is not implemented).
// Its first field is a live vtable so RegisterEndpointNotificationCallback
// AddRefs it (any audio-event callback resolves to safe code); the first
// field of the object (the vtable) must be a mapped address, not
// 0x01B6F408.  QueryInterface (F3AudioNotifQI, 0x145DB60), AddRef
// (F3AudioNotifAddRef, 0x145DBC0), Release (F3AudioNotifRelease, 0x145E400)
// and Added (F3AudioNotifAdded, 0x145DB00) are implemented for real; the
// remaining methods are plain __stdcall no-op entries with the exact
// parameter arity so they clean the right number of stack bytes.
struct F3AudioPropKey { int d1; short d2, d3; char d4[8]; int d5; };   // 20-byte PROPERTYKEY (by value)

// The two IIDs the QI accessor accepts, kept at their original addresses
// (0x1BC57FC = IUnknown, 0x1D6A710 = the IMMNotificationClient).
static const IID   g_riid_1BC57FC  = { 0, 0, 0, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };   // 0x1BC57FC: IUnknown IID

static const IID   g_riid_1D6A710  = { 0x7991eec9, 0x7e89, 0x4d85,
    { 0x83, 0x90, 0x6c, 0x70, 0x3c, 0xec, 0x60, 0xc0 } };    // 0x1D6A710: IMMNotificationClient IID

// ===============================================================
// Wide-slot array machinery (the IMMNotificationClient's slot array).
//
// These helpers implement the resize / insert path that
// F3AudioNotifStateChanged (sub_145E560) drives through
// sub_145FD10 (0x145FD10 - 0x145FD77).  The wide-slot array lives at
// self+0x14 (start, void**), self+0x18 (end, void**), self+0x1C (spare,
// void**) inside the sub-struct at self+8; each element is 8 bytes
// ([0] = F3SharedBuffer*, [1] = state DWORD).  All are [NOT
// byte-identical] placement-dependent (the LHAlloc / LHFree IAT slots and the
// CopySharedSlotWide / ReleaseSharedSlotWide family).
//
//   sub_404A40 (0x404A40 - 0x404A65)  -- the wide-string sort comparator.
static int CompareWideStrings(const WCHAR *a1, const WCHAR *a2)
{
    for (;;)
    {
        WCHAR v = *a1;
        if (*a1 == 0 && *a2 == 0)
            return 0;
        if (v < *a2)
            return -1;
        if (v > *a2)
            break;
        ++a1;
        ++a2;
    }
    return 1;
}


//   sub_145E9F0 (0x145E9F0 - 0x145E98E)  -- the wide array allocator.
//   8*count bytes via LHAlloc; throws stdext::bad_alloc on overflow.
static BYTE *WideArrayAlloc(unsigned int count)
{
    if (count != 0 && 0xFFFFFFFFu / count < 8u)
        throw 1;   // the original throws stdext::bad_alloc
    return (BYTE *)LHAlloc(8 * count);
}


//   sub_145F4F0 (0x145F4F0 - 0x145F52A)  -- fill `count` slots at `dest` with
//   the content of the source slot (block pointer + state).
static long WideSlotFill(BYTE *dest, int count, F3SharedBuffer **src)
{
    long result = 0;
    for (int i = count; i != 0; --i)
    {
        if (dest != 0)
        {
            CopySharedSlotWide((F3SharedBuffer **)dest, src);
            result = (long)((DWORD *)src)[1];
            ((DWORD *)dest)[1] = (DWORD)result;
        }
        dest += 8;
    }
    return result;
}


//   sub_145F320 (0x145F320 - 0x145F358)  -- copy [start, end) into `dest`
//   (8 bytes per slot).
static BYTE *WideSlotCopy(BYTE *start, BYTE *end, BYTE *dest)
{
    if (start == end)
        return dest;
    BYTE *p = dest;
    for (BYTE *s = start; s != end; s += 8)
    {
        if (p != 0)
        {
            CopySharedSlotWide((F3SharedBuffer **)p, (F3SharedBuffer **)s);
            ((DWORD *)p)[1] = ((DWORD *)s)[1];
        }
        p += 8;
    }
    return p;
}


//   sub_145F710 (0x145F710 - 0x145F735)  -- release the wide slots in
//   [start, end) (8 bytes per slot).
static long ReleaseWideSlots(F3SharedBuffer **start, F3SharedBuffer **end)
{
    long result = 0;
    for (F3SharedBuffer **p = start; p != end; p += 2)
        result = ReleaseSharedSlotWide(p);
    return result;
}


//   sub_145F940 (0x145F940 - 0x145FBA4)  -- the wide-slot array resize engine.
//   obj = the sub-struct pointer (self+8); newSlot = the 8-byte wide slot to
//   add ([0] = block pointer, [1] = state).  Allocates a new array, copies the
//   old slots, fills the new array at index `used` with the new slot, frees
//   the old array, and re-points the sub-struct at the new array.
//   [NOT byte-identical] placement-dependent E8 calls to sub_145E9F0 /
//   sub_145F4F0 / sub_145F320 / sub_145F710 / LHFree.
static void ResizeWideArray(BYTE *obj, F3SharedBuffer **newSlot)
{
    BYTE *start = *(BYTE **)(obj + 0x0C);
    BYTE *spare = *(BYTE **)(obj + 0x14);
    BYTE *end   = *(BYTE **)(obj + 0x10);
    unsigned int capacity = start != 0 ? ((unsigned int)(spare - start) >> 3) : 0u;
    unsigned int used = (unsigned int)(end - start) >> 3;

    if (0x1FFFFFFFu - used < 1u)
        throw 1;   // the original throws std::length_error

    // new capacity: 1.5x, clamped to used + 1
    unsigned int newCount;
    if (0x1FFFFFFF - (capacity >> 1) >= capacity)
        newCount = capacity + (capacity >> 1);
    else
        newCount = 0;
    if (newCount < used + 1u)
        newCount = used + 1u;

    BYTE *newArray = WideArrayAlloc(newCount);

    // fill the new slot at index `used` (the next empty slot)
    WideSlotFill(newArray + 8 * used, 1, newSlot);

    // copy the old slots into the new array
    WideSlotCopy(start, end, newArray);

    // release and free the old array
    if (start != 0)
    {
        ReleaseWideSlots((F3SharedBuffer **)start, (F3SharedBuffer **)end);
        LHFree(start);
    }

    // repoint the array
    *(BYTE **)(obj + 0x0C) = newArray;                 // start
    *(BYTE **)(obj + 0x14) = newArray + 8 * newCount;  // spare
    *(BYTE **)(obj + 0x10) = newArray + 8 * (used + 1);// end
}


//   sub_145FC60 (0x145FC60 - 0x145FC98)  -- the resize wrapper called from the
//   RESIZE branch of sub_145FD10.  Reproduces the fall-through guard block
//   (boundary checks against the notification-object cluster) and then calls
//   sub_145F940 (ResizeWideArray).  The caller discards the return value
//   (the resize result block) -- the side effects are the resize itself.
static void ResizeWideArrayWrap(BYTE *obj, F3SharedBuffer **newSlot)
{
    BYTE *start = *(BYTE **)(obj + 0x0C);
    BYTE *end   = *(BYTE **)(obj + 0x10);
    const BYTE *notif = *(BYTE **)obj;   // the notification object pointer

    // (end - start) is always a multiple of 8 for a well-formed array; the
    // misalignment guard is never taken on this path.
    if ((end - start) & ~7u)
    {
        if (start > end)
            F3InvalidParam();
        if (notif == 0)
            F3InvalidParam();
    }

    // the notification-object pointer is always valid here (the original
    // warns via the v11/v13 checks below and falls through).
    if (notif == 0)
        F3InvalidParam();

    ResizeWideArray(obj, newSlot);

    // boundary checks on the new start (fall-through warnings)
    BYTE *newStart = *(BYTE **)(obj + 0x0C);
    if (newStart > *(BYTE **)(obj + 0x10))
        F3InvalidParam();

    const BYTE *nObj = *(BYTE **)obj;
    if (nObj != 0)
    {
        // the notification object's first DWORD is a pointer; the original
        // compares the new start against [firstField + 0x10] and [firstField + 0x0C]
        BYTE *firstField = *(BYTE **)nObj;
        unsigned int v12 = (unsigned int)newStart;
        if (v12 > *(DWORD *)(firstField + 0x10))
            F3InvalidParam();
        if (v12 < *(DWORD *)(firstField + 0x0C))
            F3InvalidParam();
    }
}


//   sub_145FD10 (0x145FD10 - 0x145FD77)  -- the wide-slot array insert/resize.
//   obj = the sub-struct pointer (self+8); newSlot = the 8-byte wide slot to
//   add ([0] = block pointer, [1] = state).  Returns the state of the new
//   slot (or 0 on the resize path).
static DWORD WideArrayInsert(BYTE *obj, F3SharedBuffer **newSlot)
{
    BYTE *start = *(BYTE **)(obj + 0x0C);
    BYTE *spare = *(BYTE **)(obj + 0x14);
    BYTE *end   = *(BYTE **)(obj + 0x10);

    unsigned int capacity = start != 0 ? ((unsigned int)(spare - start) >> 3) : 0u;
    unsigned int used = (unsigned int)(end - start) >> 3;

    if (used >= capacity)
    {
        // RESIZE path -- the array is full
        if (start > end)
            F3InvalidParam();
        ResizeWideArrayWrap(obj, newSlot);
        return 0;
    }

    // INSERT path -- the array has room
    DWORD result = 0;
    if (end != 0)
    {
        CopySharedSlotWide((F3SharedBuffer **)end, newSlot);
        result = ((DWORD *)newSlot)[1];
        ((DWORD *)end)[1] = result;
    }
    *(BYTE **)(obj + 0x10) = end + 8;
    return result;
}


// F3AudioNotifQI  (0x145DB60 - 0x145DBC0)  -- QueryInterface for the IMMNotificationClient.
// stdcall, 3 stack args (self / riid / ppv), retn 0x0C.  If ppv is NULL it
// returns 0x80070057; otherwise *ppv is cleared, then if riid matches neither
// accepted IID the call returns 0x80004002 (E_NOINTERFACE).  On a match, *ppv
// is set to the caller and the object's vtable[1] (AddRef) is dispatched, and
// S_OK (0) is returned.  [NOT byte-identical] placement-dependent (relative
// E8 call to the 16-byte IID compare sub_5AE060 + the indirect AddRef dispatch
// through the object's vtable + the high-VA IID globals).
static long __stdcall F3AudioNotifQI(void *self, const void *riid, void **ppv)
{
    if (ppv == NULL)
        return (long)0x80070057;   // 0x80070057: no ppv
    *ppv = 0;
    if (memcmp(riid, &g_riid_1BC57FC, sizeof(IID)) != 0 &&
        memcmp(riid, &g_riid_1D6A710, sizeof(IID)) != 0)
        return (long)0x80004002;   // E_NOINTERFACE
    *ppv = self;
    ((void (WINAPI *)(void *))F3_VT(self)[1])(self);   // AddRef (vtable[1])
    return 0;                                          // S_OK
}

// F3AudioNotifAddRef  (0x145DBC0 - 0x145DBD5)  -- AddRef on the IMMNotificationClient.
// stdcall, 1 stack arg (self), retn 4.  InterlockedIncrement the LONG at self+4
// and return the new value (read back from memory, as the original does).
// [NOT byte-identical] (placement-dependent E8 call to the InterlockedIncrement
// IAT slot -- the original 21-byte body is push esi / mov esi,[esp+4] / add esi,4
// / push esi / call __imp_InterlockedIncrement / mov eax,[esi] / pop esi / retn 4).
static long __stdcall F3AudioNotifAddRef(void *self)
{
    LONG *p = (LONG *)((BYTE *)self + 4);
    InterlockedIncrement(p);
    return (long)(*p);
}

// F3AudioNotifSubStructDtor  (0x145F770 - 0x145F7B6)  -- destroy the wide
// slot-array sub-struct inside the IMMNotificationClient (thiscall in the
// original: this in ecx, plain `retn`; declared as a free function here).
// The sub-struct lives at self+8. Its fields: [+0x0C] = the wide-slot array
// start (void**), [+0x10] = the array end (void**), [+0x14] = a spare pointer.
// When the start is non-null the array is walked (8 bytes per 8-byte element,
// the slot at element offset 0) and each slot is released via
// ReleaseSharedSlotWide, then the array itself is freed with LHFree. The three
// fields are always zeroed. [NOT byte-identical] (placement-dependent E8 calls
// to ReleaseSharedSlotWide / LHFree).
static void F3AudioNotifSubStructDtor(BYTE *obj)
{
    BYTE *start = *(BYTE **)(obj + 0x0C);
    if (start != 0)
    {
        BYTE *end = *(BYTE **)(obj + 0x10);
        for (BYTE *p = start; p != end; p += 8)
            ReleaseSharedSlotWide((F3SharedBuffer **)p);
        LHFree(start);
    }
    *(DWORD *)(obj + 0x0C) = 0;
    *(DWORD *)(obj + 0x10) = 0;
    *(DWORD *)(obj + 0x14) = 0;
}

// F3AudioNotifRelease  (0x145E400 - 0x145E43C)  -- Release on the
// IMMNotificationClient (vtable slot 2, 0x01B6F408).
// stdcall, 1 stack arg (self), retn 4.  InterlockedDecrement the LONG at
// self+4; if the new value is 0 the sub-struct at self+8 is torn down
// (F3AudioNotifSubStructDtor), the inner 4-byte heap block at self+8 is freed
// via LHFree, and the whole object is freed via LHFree. Returns the
// decremented refcount.  [NOT byte-identical] (placement-dependent E8 calls to
// the InterlockedDecrement IAT slot, F3AudioNotifSubStructDtor, and LHFree).
static long __stdcall F3AudioNotifRelease(void *self)
{
    LONG v1 = InterlockedDecrement((LONG *)((BYTE *)self + 4));
    if (*(DWORD *)((BYTE *)self + 4) == 0)
    {
        F3AudioNotifSubStructDtor((BYTE *)self + 8);
        LHFree(*(void **)((BYTE *)self + 8));
        LHFree(self);
    }
    return v1;
}

// F3AudioNotifAdded  (0x145DB00 - 0x145DB1E)  -- IMMNotificationClient "Added" callback (vtable slot 4, 0x01B6F408).
// stdcall, 2 stack args (self / id), retn 8.  The first argument is a wide
// string carried in the notification; the second is the (ignored) notification
// id.  The body is the sub_1A00310 wide-slot ctor followed immediately by the
// ReleaseSharedSlotWide destructor:
//   1. the slot (the address of the first parameter) is nulled, and the wide
//      live-slot counter is bumped (InterlockedIncrement on g_WideSlotCount);
//   2. when the wide string is non-empty (non-NULL and not an empty string),
//      a fresh 16-byte wide block is built from it via SharedBlockFromWide
//      (LHAlloc(16), the block's data buffer, length = wcslen -- the -1 case)
//      and stored in the slot;
//   3. the slot is destroyed on the spot by ReleaseSharedSlotWide -- the
//      block's refcount (1) is dropped, on zero it is freed through the
//      family's SharedBufferFree, and the slot is nulled -- so the build/tear-
//      down nets to a no-op that returns 0 (the wide counter goes +1/-1).
// The sub_1A00310 ctor's old-block-release branch (the `*this != 0` test
// after the null-store) is dead at this point -- the slot is always 0 there --
// so it is not reproduced.  [NOT byte-identical] placement-dependent (relative
// E8 calls to the InterlockedIncrement IAT slot, SharedBlockFromWide and the
// ReleaseSharedSlotWide/SharedBufferFree family -- the original 0x1E-byte body
// is `mov eax,[esp+arg_4]` / `push 0xFFFFFFFFh` / `push eax` / `lea ecx,
// [esp+8+arg_4]` / `call sub_1A00310` / `lea ecx,[esp+arg_4]` / `call
// ReleaseSharedSlotWide` / `xor eax,eax` / `retn 8`).
static long __stdcall F3AudioNotifAdded(void *self, void *id)
{
    WCHAR *wide = (WCHAR *)self;   // the wide string carried in the first arg
    self = 0;                       // ctor: *this = 0
    InterlockedIncrement(&g_WideSlotCount);
    if (wide != 0 && wide[0] != 0)
        self = (void *)SharedBlockFromWide(wide, -1);
    // (the ctor's old-block release branch is dead: the slot is 0 here)
    ReleaseSharedSlotWide((F3SharedBuffer **)&self);
    (void)id;
    return 0;
}

// F3AudioNotifStateChanged (sub_145E560)  -- IMMNotificationClient "StateChanged" callback.
// stdcall, 3 stack args (self / id / st), retn 0x0C.  The first parameter is the
// IMMNotificationClient object (self); the second (id) is the wide-string
// notification payload carried by the event; the third (st) is the state word.
// The body is:
//   1. sub_1A00310 (the wide-slot ctor): the id slot (the address of the second
//      parameter) is nulled, the wide live-slot counter is bumped
//      (InterlockedIncrement on g_WideSlotCount), and when the wide string is
//      non-empty a fresh 16-byte wide block is built from it via
//      SharedBlockFromWide (the -1 auto-count case) and stored in the slot.
//   2. The sub-struct at self+8 is walked: [self+0x14] (start) is validated
//      against [self+0x18] (end); each slot is compared against the fresh id
//      block (by block pointer, or by length + data contents via
//      CompareWideStrings).  On a match the slot's state (second DWORD) is
//      overwritten with the state word; the fresh id block is released and
//      the function returns 0.
//   3. No match (the slot is empty / the scan walked past `end`) -- the ADDED
//      path: a fresh local wide slot is initialised (InitSharedSlotWide), the
//      id's block is assigned into it (AssignSharedSlotWide), the state is
//      stored, the slot-array sub-struct is resized to add the new slot
//      (sub_145FD10 / ResizeWideArray, grow-new-array path), the local new
//      slot and the fresh id block are released, and the function returns 0.
// [NOT byte-identical] placement-dependent (the InterlockedIncrement IAT slot,
// SharedBlockFromWide, the CopySharedSlotWide / ReleaseSharedSlotWide family,
// LHAlloc / LHFree and the wide-slot array resize helpers).
static long __stdcall F3AudioNotifStateChanged(void *self, void *id, unsigned st)
{
    // the wide-slot ctor (sub_1A00310): null the id slot, bump the counter,
    // build a fresh wide block from the id (the -1 auto-count case).
    WCHAR *wide = (WCHAR *)id;
    id = 0;
    InterlockedIncrement(&g_WideSlotCount);
    if (wide != 0 && wide[0] != 0)
        id = (void *)SharedBlockFromWide(wide, -1);

    BYTE *start = *(BYTE **)((BYTE *)self + 0x14);
    BYTE *end   = *(BYTE **)((BYTE *)self + 0x18);
    BYTE *raw   = *(BYTE **)((BYTE *)self + 8);   // the notification object pointer
    F3SharedBuffer *newSlot = (F3SharedBuffer *)id;

    if ((unsigned int)start > (unsigned int)end)
        F3InvalidParam();
    if (*(DWORD *)((BYTE *)self + 0x14) > (unsigned int)end)
        F3InvalidParam();

    for (;;)
    {
        if (raw == 0)
            F3InvalidParam();
        if (start == end)
        {
            // ADDED path -- no matching slot; the array is empty or the scan
            // walked past `end`.  Allocate a fresh local wide slot, seed it
            // with the fresh id block, set the state, and resize the array.
            BYTE localSlot[8];
            InitSharedSlotWide((F3SharedBuffer **)localSlot);
            AssignSharedSlotWide((F3SharedBuffer **)localSlot, (F3SharedBuffer **)&id);
            ((DWORD *)localSlot)[1] = (DWORD)st;
            WideArrayInsert((BYTE *)self + 8, (F3SharedBuffer **)localSlot);
            ReleaseSharedSlotWide((F3SharedBuffer **)localSlot);
            ReleaseSharedSlotWide((F3SharedBuffer **)&id);
            return 0;
        }
        // the boundary check against the notification-object cluster
        // (fall-through warning)
        if (raw != 0 && (unsigned int)start >= *(DWORD *)(*(BYTE **)raw + 0x10))
            F3InvalidParam();
        F3SharedBuffer *slot = *(F3SharedBuffer **)start;
        if (slot == newSlot ||
            (slot != 0 && newSlot != 0 &&
             ((DWORD *)slot)[1] == ((DWORD *)newSlot)[1] &&
             CompareWideStrings((WCHAR *)((F3SharedBuffer *)slot)->data,
                                (WCHAR *)((F3SharedBuffer *)newSlot)->data) == 0))
        {
            // matched -- the state slot is updated in place
            break;
        }
        // the boundary check again (fall-through warning)
        if (raw != 0 && (unsigned int)start >= *(DWORD *)(*(BYTE **)raw + 0x10))
            F3InvalidParam();
        start += 8;
    }

    // the matched slot: write the new state word and release the fresh id block
    if (raw == 0)
        F3InvalidParam();
    if (raw != 0 && (unsigned int)start >= *(DWORD *)(*(BYTE **)raw + 0x10))
        F3InvalidParam();
    *(DWORD *)(start + 4) = (DWORD)st;
    ReleaseSharedSlotWide((F3SharedBuffer **)&id);
    return 0;
}

// F3AudioNotifRemoved  (0x145DB20 - 0x145DB3E)  -- IMMNotificationClient "Removed" callback (vtable slot 5, 0x01B6F408).
// stdcall, 2 stack args (self / id), retn 8.  The first argument (self) is the
// notification object/client side; the original body never touches it (the
// `int a1` in the pseudocode is deliberately ignored).  The second argument
// (id) is the wide string carried in the removal event.  The body is the
// sub_1A00310 wide-slot ctor followed immediately by the ReleaseSharedSlotWide
// destructor -- the same 0x1E-byte body as F3AudioNotifAdded:
//   1. the slot (the address of the second parameter) is nulled, and the wide
//      live-slot counter is bumped (InterlockedIncrement on g_WideSlotCount);
//   2. when the wide string is non-empty (non-NULL and not an empty string),
//      a fresh 16-byte wide block is built from it via SharedBlockFromWide
//      (the -1 auto-count case) and stored in the slot;
//   3. the slot is destroyed on the spot by ReleaseSharedSlotWide -- the
//      block's refcount (1) is dropped, on zero it is freed through the
//      family's SharedBufferFree, and the slot is nulled -- so the build/tear-
//      down nets to a no-op that returns 0 (the wide counter goes +1/-1).
// The sub_1A00310 ctor's old-block-release branch (the `*this != 0` test
// after the null-store) is dead at this point -- the slot is always 0 there --
// so it is not reproduced.  [NOT byte-identical] placement-dependent (relative
// E8 calls to the InterlockedIncrement IAT slot, SharedBlockFromWide and the
// ReleaseSharedSlotWide/SharedBufferFree family -- the original 0x1E-byte body
// is `mov eax,[esp+arg_4]` / `push 0xFFFFFFFFh` / `push eax` / `lea ecx,
// [esp+8+arg_4]` / `call sub_1A00310` / `lea ecx,[esp+arg_4]` / `call
// ReleaseSharedSlotWide` / `xor eax,eax` / `retn 8`).
// NOTE on the arg convention: the IDA pseudocode is
// `int __stdcall sub_145DB20(int a1, _WORD *a2)` -- the wide string is the
// SECOND stack argument (and the client/notification side is the ignored
// FIRST stack argument).  This is the faithful reading of the original body
// (the identical 0x1E-byte shape as F3AudioNotifAdded, but with the same
// _WORD * slot); in this build the callbacks never fire (neither Added nor
// Removed is reachable from the engine test), so the distinction is latent.
static long __stdcall F3AudioNotifRemoved(void *self, void *id)
{
    (void)self;
    WCHAR *wide = (WCHAR *)id;   // the wide string carried in the second arg
    id = 0;                       // ctor: *this = 0
    InterlockedIncrement(&g_WideSlotCount);
    if (wide != 0 && wide[0] != 0)
        id = (void *)SharedBlockFromWide(wide, -1);
    // (the ctor's old-block release branch is dead: the slot is 0 here)
    ReleaseSharedSlotWide((F3SharedBuffer **)&id);
    return 0;
}

// F3AudioNotifDefaultRole  (0x145DB40 - 0x145DB5F)  -- IMMNotificationClient
// "DefaultRole" callback (vtable slot 7, 0x01B6F408).  thiscall, 7 stack args
// (obj / a2 / wide-string / a4..a8), callee cleans the args (retn 0x1C).
// This is the faithful reading of the original body (0x1F bytes: push ecx /
// mov eax,[esp+0x0C] / push 0xFFFFFFFFh / push eax / lea ecx,[esp+8] / call
// sub_1A00310 / lea ecx,[esp] / call ReleaseSharedSlotWide / xor eax,eax /
// pop ecx / retn 0x1C) -- the same wide-slot ctor + destructor pattern as
// F3AudioNotifAdded / F3AudioNotifRemoved (stdcall, 2 stack args), but thiscall
// with 7 stack args instead.  The this pointer (ECX) is never used by the
// body -- it is saved and restored (the saved-this cell is repurposed as the
// 4-byte slot cell).  The wide string is the second stack arg; the other
// stack args are ignored.  The body:
//   1. the slot (the saved-this cell, nulled by the ctor) is built from the
//      wide string passed in the second stack arg -- the slot is nulled, and
//      the wide live-slot counter is bumped (InterlockedIncrement on
//      g_WideSlotCount);
//   2. when the wide string is non-empty (non-NULL and not an empty string),
//      a fresh 16-byte wide block is built from it via SharedBlockFromWide
//      (the -1 auto-count case) and stored in the slot;
//   3. the slot is destroyed on the spot by ReleaseSharedSlotWide -- the
//      block's refcount (1) is dropped, on zero it is freed through the
//      family's SharedBufferFree, and the slot is nulled -- so the build/tear-
//      down nets to a no-op that returns 0 (the wide counter goes +1/-1).
// The sub_1A00310 ctor's old-block-release branch (the `*this != 0` test
// after the null-store) is dead at this point -- the slot is always 0 there --
// so it is not reproduced.  [NOT byte-identical] placement-dependent
// (relative E8 calls to the InterlockedIncrement IAT slot, SharedBlockFromWide
// and the ReleaseSharedSlotWide/SharedBufferFree family -- the original
// 0x1F-byte body is the same wide-slot ctor + destructor sequence as
// F3AudioNotifRemoved).
static long F3AudioNotifDefaultRole(void *obj, unsigned a2, void *wide,
                                   unsigned a4, unsigned a5, unsigned a6,
                                   unsigned a7, unsigned a8)
{
    (void)obj; (void)a2; (void)a4; (void)a5; (void)a6; (void)a7; (void)a8;
    WCHAR *w = (WCHAR *)wide;   // the wide string carried in the second stack arg
    wide = 0;                   // ctor: slot = 0
    InterlockedIncrement(&g_WideSlotCount);
    if (w != 0 && w[0] != 0)
        wide = (void *)SharedBlockFromWide(w, -1);
    // (the ctor's old-block release branch is dead: the slot is 0 here)
    ReleaseSharedSlotWide((F3SharedBuffer **)&wide);
    return 0;
}

// F3AudioNotifPropertyChanged  -- IMMNotificationClient "OnPropertyValueChanged" callback (vtable slot 8, 0x01B6F408).
// DESIGN NOTE -- there is no binary counterpart to decompile: the original
// vtable at 0x01B6F408 has exactly 8 slots (0x145DB60/0x145DBC0/0x145E400/0x145E560/0x145DB00/0x145DB20/0x145E040/0x145DB40),
// the 9th slot (0x1B6F428) is the ASCII string "Could not find specified document" (referenced by sub_145E440's
// SetSaveGamePath, not a function), and the SDK's IMMNotificationClient
// (IID 0x7991EEC9-7E89-4D85-8390-6C703CEC60C0) has exactly 8 slots -- slot 7 is OnPropertyValueChanged, implemented
// in the binary as 0x145DB40 (F3AudioNotifDefaultRole) -- so this slot is a PHANTOM safety filler added by the
// original C++ code, not an interface method.  The faithful behavior is therefore an empty no-op that returns 0
// (S_OK): the caller's arity must clean the right number of stack bytes so any accidental vtable dispatch does
// not corrupt the stack.  The full SDK signature is OnPropertyValueChanged(LPCWSTR pwstrDeviceId,
// const PROPERTYKEY key) -- LPCWSTR (4 bytes) + a 20-byte PROPERTYKEY -- with `this` in ECX; the game passes the
// notification client as the first stack arg (stdcall convention, like F3AudioNotifDefaultFlow / F3AudioNotifQI),
// so the stub carries (self, id, key) with callee-clean args (retn 0x1C).  All three arguments are deliberately
// ignored: the original implementation (slot 7 / 0x145DB40, F3AudioNotifDefaultRole) is itself the wide-slot
// ctor + destructor no-op, and no slot 8 exists in the original binary at all.
static long __stdcall F3AudioNotifPropertyChanged(void *self, void *id, F3AudioPropKey key)
{
    (void)self; (void)id; (void)key;
    return 0;
}

static void F3AudioNotifInitXAudio2System(void);

static void F3AudioNotifShutdownXAudio2System(void);

static long __stdcall F3AudioNotifDefaultFlow(void *self, unsigned a, unsigned b, void *c);

static const void *F3AudioNotifVtable[] = {
    (const void *)F3AudioNotifQI, (const void *)F3AudioNotifAddRef,
    (const void *)F3AudioNotifRelease, (const void *)F3AudioNotifStateChanged,
    (const void *)F3AudioNotifAdded, (const void *)F3AudioNotifRemoved,
    (const void *)F3AudioNotifDefaultFlow, (const void *)F3AudioNotifDefaultRole,
    (const void *)F3AudioNotifPropertyChanged
};

//  0x1D6A768: the IMMNotificationClient.  [0] = the vtable; the remaining
//  words -- the refcount at self+4, the sub-struct notification pointer at
//  self+8, the wide-slot array start/end/spare at self+0x14/0x18/0x1C and the
//  DefaultFlow matched-element word at self+0x20 -- start zeroed, matching
//  the original's empty-array state.  A vtable-only object left that sub-struct
//  as stale garbage, so F3AudioNotifStateChanged's slot walk dereferenced a
//  garbage start pointer (crash #16).  RegisterEndpointNotificationCallback is
//  handed &g_off_1D6A768 (the object address).
extern void *g_off_1D6A768[10] = {
    (void *)F3AudioNotifVtable, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

// The global 80-byte VFS descriptor (0x1D6A720), default-initialised exactly
// like VfsDescDefaultCtor, plus d[18] = 0x01B6F408 and d[19] = 0.
extern DWORD g_dword_1D6A720[20] = { 0, 0x32, 0, 0x6000, 3, 0x2000000, 0x42, 6,
    0x8000, 0x40000, 0x48, 0x0A, 0, 0, 2, 0, 1, 0, 0x01B6F408, 0 };



// VfsDescAssign  (0x145EC90 - 0x145ED25)  -- copy-assign an 80-byte VFS
//  descriptor (thiscall + retn 4: this in ECX, the source on the stack).
//  Releases the source's +0x00 object (vtable slot 1) and the destination's
//  +0x00 object (vtable slot 2), then copies d[0..14], the 0x3C byte, and
//  d[16..17].  Returns this.
extern void *VfsDescAssign(void *obj, void *src)
{
    DWORD *o = (DWORD *)obj;
    DWORD *s = (DWORD *)src;
    int i;
    if (s[0] != 0) F3CallVtable((void *)s[0], 1);
    if (o[0] != 0) F3CallVtable((void *)o[0], 2);
    for (i = 0; i <= 14; ++i) o[i] = s[i];     // dwords 0x00..0x38
    ((BYTE *)obj)[0x3C] = ((BYTE *)src)[0x3C]; // the 0x3C byte
    o[0x40 / 4] = s[0x40 / 4];                  // d[16]
    o[0x44 / 4] = s[0x44 / 4];                  // d[17]
    return obj;
}


// ============================================================
//  LHVFS::CVirtualFileSystem's archive vector -- the 36-byte
//  {archive handle, wide name, flags} entry list the object keeps at
//  +0x20, and the MSVC std::vector<T> instantiation its append path
//  runs through (the sub_5B25F0 .. sub_5B5510 cluster).
//
//  Archive entry (36 bytes).  The name field is the 28-byte MSVC string
//  CORE of an F3WString (data pointer, the 8-wchar SSO buffer, length
//  and capacity), so the F3WString e1 spare dword at string +0x1C is
//  the entry's own flags word and its e2 spare at string +0x20 is the
//  next entry's archive pointer: F3WStringReset / F3WStringAssign (the
//  only writers of e1 / e2) are never applied to an entry, only
//  SpeechBankWideAssign / SpeechBankWideResize (which touch len, cap and
//  the union only).
//
//    +0x00  archive    the AddRef'd archive handle
//    +0x04  nameTag    the F3WString d0 word (unused by the string code)
//    +0x08  name.u     the string data pointer / the 8-wchar SSO buffer
//    +0x18  name.len
//    +0x1C  name.cap   7 while the name lives in the SSO buffer
//    +0x20  flags      the AddArchive caller's flag argument
//
//  Vector head (24 bytes, at VFS +0x20 for the archives and VFS +0x38
//  for the name hash index).  This is the MSVC _Container_base proxy:
//  +0x00 is a 4-byte heap block whose first word points back at the
//  head, and +0x0C / +0x10 / +0x14 are the begin / end / capacity-end
//  pointers.  The +0x04 / +0x08 words are not read by any of these
//  methods.
// ============================================================

typedef struct VfsArchiveEntry
{
    void    *archive;      // +0x00
    DWORD    nameTag;      // +0x04 (F3WString.d0)
    union
    {
        DWORD    ptr;      // +0x08
        wchar_t  buf[8];   // +0x08
    } name;
    DWORD    nameLen;      // +0x18
    DWORD    nameCap;      // +0x1C
    int      flags;        // +0x20
} VfsArchiveEntry;         // 36 bytes

typedef struct VfsEntryVector
{
    void  *node;           // +0x00 the back-pointer proxy block
    DWORD  pad0;           // +0x04
    DWORD  pad1;           // +0x08
    void  *begin;          // +0x0C
    void  *end;            // +0x10
    void  *capEnd;         // +0x14
} VfsEntryVector;          // 24 bytes

#define VFS_ENTRY_BYTES 36


//  VfsDiv36  -- the entry count of a byte delta.  Every one of these
//  routines divides by 36 with the MSVC magic multiply (imul by
//  0x38E38E39, sar edx,3, sign fixup), i.e. a truncating signed divide.
static int VfsDiv36(int delta)
{
    return delta / VFS_ENTRY_BYTES;
}

// The entry's name field as an F3WString view (only ever handed to
// SpeechBankWideAssign / SpeechBankWideResize, which stay inside the
// 28-byte string core).
#define VFS_ENTRY_NAME(e)  ((F3WString *)((char *)(e) + 4))


//  VfsThrowVectorTooLong  (sub_5B3700 - 0x5B3789)  -- throw the
//  std::length_error("vector<T> too long").  The original routes it
//  through the CRT source-string builder, the dword_1DDCFC8 exception
//  hook and std::_Throw; the game never reaches it (the size guard is
//  0x71C71C7 entries).
static __declspec(noreturn) void VfsThrowVectorTooLong(void)
{
    throw std::length_error("vector<T> too long");
}


//  VfsArchiveVectorAlloc  (sub_5B4180 - 0x5B41EB)  -- allocate
//  36 * count bytes for count entries (LHAlloc), throwing the
//  stdext::bad_alloc when the multiply would overflow.  A zero count
//  skips the check (the original's `test esi,esi / ja` guard) and
//  allocates 0 bytes.
static void *VfsArchiveVectorAlloc(unsigned int count)
{
    if (count != 0u && (0xFFFFFFFFu / count) < 36u)
        throw std::bad_alloc();               // the original's stdext::bad_alloc
    return LHAlloc(VFS_ENTRY_BYTES * count);
}


//  VfsArchiveEntryReset  (sub_5B2360 - 0x5B239E)  -- destroy one entry
//  in place: free the name's heap buffer when its capacity is >= 8,
//  reset it to the empty SSO state (cap 7, len 0, buffer word 0) and
//  release the archive handle through its vtable slot 2.  The flags
//  word is left untouched.
static void VfsArchiveEntryReset(VfsArchiveEntry *e)
{
    if (e->nameCap >= 8u)
        LHFree((void *)e->name.ptr);
    e->nameCap = 7u;
    e->nameLen = 0u;
    e->name.buf[0] = 0;
    if (e->archive != 0)
        F3CallVtable(e->archive, 2);          // vt[2] Release
}


//  VfsArchiveEntryInit  (sub_18A9B10 - 0x18A9B4B)  -- build one entry:
//  store the archive handle and AddRef it through its vtable slot 1,
//  reset the name to the empty SSO state, copy the whole source wide
//  string into it (SpeechBankWideAssign with offset 0 / count -1), then
//  store the caller's flag argument.  Returns the entry.
//
//  The original is a __userpurge with the destination in ESI, the
//  archive handle in EAX and two stack arguments (retn 8); the
//  destination is an explicit parameter here.
static void *VfsArchiveEntryInit(VfsArchiveEntry *e, void *archive,
                                 F3WString *name, int flags)
{
    e->archive = archive;
    if (archive != 0)
        F3CallVtable(archive, 1);             // vt[1] AddRef
    e->nameCap = 7u;
    e->nameLen = 0u;
    e->name.buf[0] = 0;
    SpeechBankWideAssign(VFS_ENTRY_NAME(e), name, 0u, 0xFFFFFFFFu);
    e->flags = flags;
    return e;
}


//  VfsArchiveEntryCopy  (sub_5B3C20 - 0x5B3C5B)  -- copy-construct one
//  entry: store the source's archive handle and AddRef it, reset the
//  destination name to the empty SSO state, copy the whole source wide
//  string, copy the flags.  Returns the destination.
static void *VfsArchiveEntryCopy(VfsArchiveEntry *dst, const VfsArchiveEntry *src)
{
    dst->archive = src->archive;
    if (dst->archive != 0)
        F3CallVtable(dst->archive, 1);        // vt[1] AddRef
    dst->nameCap = 7u;
    dst->nameLen = 0u;
    dst->name.buf[0] = 0;
    SpeechBankWideAssign(VFS_ENTRY_NAME(dst), VFS_ENTRY_NAME(src), 0u, 0xFFFFFFFFu);
    dst->flags = src->flags;
    return dst;
}


//  VfsArchiveEntryCopyRange  (sub_5B4680 - 0x5B46DC)  -- copy-assign
//  `count` entries FROM one source element (the MSVC
//  _Uninitialized_fill_n / _Filling_n shape): each destination gets the
//  source's archive AddRef'd, an emptied name assigned from the source
//  name and the source's flags.  A null destination pointer skips the
//  copy for that slot but still advances.
static void VfsArchiveEntryCopyRange(const VfsArchiveEntry *src,
                                     VfsArchiveEntry *dst, unsigned int count)
{
    while (count-- > 0u)
    {
        if (dst != 0)
        {
            dst->archive = src->archive;
            if (dst->archive != 0)
                F3CallVtable(dst->archive, 1);
            dst->nameCap = 7u;
            dst->nameLen = 0u;
            dst->name.buf[0] = 0;
            SpeechBankWideAssign(VFS_ENTRY_NAME(dst), VFS_ENTRY_NAME(src),
                                 0u, 0xFFFFFFFFu);
            dst->flags = src->flags;
        }
        dst = (VfsArchiveEntry *)((char *)dst + VFS_ENTRY_BYTES);
    }
}


//  VfsArchiveVectorFillN  (sub_5B2D20 - 0x5B2D45)  -- fill `count`
//  entries at `dst` from the single source element, returning the slot
//  past the last one.  The original is stdcall (`retn 4`, the count in
//  ESI and the source in EDI) and clears the low byte of the caller's
//  destination argument slot on the way in; that write lands on a dead
//  pushed slot and is not reproduced.
static void *VfsArchiveVectorFillN(const VfsArchiveEntry *src,
                                   unsigned int count, VfsArchiveEntry *dst)
{
    VfsArchiveEntryCopyRange(src, dst, count);
    return (VfsArchiveEntry *)((char *)dst + VFS_ENTRY_BYTES * count);
}


//  VfsArchiveVectorCopyRange  (sub_5B5510 - 0x5B5574)  -- copy the
//  entries in [src, srcEnd) into dst, element by element (the same
//  per-entry copy as VfsArchiveEntryCopy), and return the destination
//  cursor past the last one.
static void *VfsArchiveVectorCopyRange(const void *src, const void *srcEnd, void *dst)
{
    const char *s = (const char *)src;
    const char *e = (const char *)srcEnd;
    VfsArchiveEntry *d = (VfsArchiveEntry *)dst;
    while (s != e)
    {
        if (d != 0)
            VfsArchiveEntryCopy(d, (const VfsArchiveEntry *)s);
        s += VFS_ENTRY_BYTES;
        d = (VfsArchiveEntry *)((char *)d + VFS_ENTRY_BYTES);
    }
    return d;
}


//  VfsArchiveVectorDestroyRange  (sub_5B4620 - 0x5B4675)  -- destroy
//  the entries in [first, last): free each name's heap buffer when its
//  capacity is >= 8, reset the name, release the archive handle.
static void VfsArchiveVectorDestroyRange(VfsArchiveEntry *first,
                                         VfsArchiveEntry *last)
{
    VfsArchiveEntry *e = first;
    while (e != last)
    {
        if (e->nameCap >= 8u)
            LHFree((void *)e->name.ptr);
        e->nameCap = 7u;
        e->nameLen = 0u;
        e->name.buf[0] = 0;
        if (e->archive != 0)
            F3CallVtable(e->archive, 2);      // vt[2] Release
        e = (VfsArchiveEntry *)((char *)e + VFS_ENTRY_BYTES);
    }
}


//  VfsEntryVectorDestroy  (sub_1_5B2500, 0x5B2510 - 0x5B255E)  -- destroy an entry-vector
//  head in place: destroy the live entries in [begin, end) through
//  VfsArchiveVectorDestroyRange, free the begin buffer, clear the
//  begin / end / capEnd triple and free the node's 4-byte proxy block
//  (the head's +0x00 back-pointer).  The original keeps the head in ESI
//  and never reads its incoming ECX (the register is only pushed at entry
//  and cleaned up with the stack argument after the call), so the
//  head pointer is the sole parameter here.
//  [NOT byte-identical] placement-dependent (the two E8 relative calls
//  and the high-VA heap-table free slot via LHFree).
static void VfsEntryVectorDestroy(VfsEntryVector *v)
{
    if (v->begin != 0)
    {
        VfsArchiveVectorDestroyRange((VfsArchiveEntry *)v->begin,
                                     (VfsArchiveEntry *)v->end);
        LHFree(v->begin);
    }
    v->begin = 0;
    v->end = 0;
    v->capEnd = 0;
    LHFree(v->node);
}


//  VfsArchiveVectorMoveFill  (sub_5B4810 - 0x5B485D)  -- move the
//  single source element into every destination slot in [dst, dstEnd):
//  AddRef the source's archive, release the destination's, take the
//  source's archive pointer over, assign the source name and copy the
//  source's flags.  The source element itself is never advanced, so
//  every destination gets the same element.
static void VfsArchiveVectorMoveFill(VfsArchiveEntry *src, void *dst, void *dstEnd)
{
    VfsArchiveEntry *d = (VfsArchiveEntry *)dst;
    VfsArchiveEntry *stop = (VfsArchiveEntry *)dstEnd;
    while (d != stop)
    {
        if (src->archive != 0)
            F3CallVtable(src->archive, 1);    // vt[1] AddRef
        if (d->archive != 0)
            F3CallVtable(d->archive, 2);      // vt[2] Release
        d->archive = src->archive;
        SpeechBankWideAssign(VFS_ENTRY_NAME(d), VFS_ENTRY_NAME(src),
                             0u, 0xFFFFFFFFu);
        d->flags = src->flags;
        d = (VfsArchiveEntry *)((char *)d + VFS_ENTRY_BYTES);
    }
}


//  VfsArchiveVectorShiftUp  (sub_5B5310 - 0x5B5366, reached through
//  sub_5B4140 -> sub_5B4F10)  -- shift the entries in [stop, src) one
//  slot UP, walking backwards from `src` so the tail stays intact:
//  every iteration move-assigns the element one slot below the
//  destination cursor into that cursor.  This is the room-making half
//  of the in-place vector insert.
//
//  The original walks two cursors that trail each other by exactly one
//  entry (dst starts one entry past src) and stops when the source
//  cursor reaches `stop`; sub_5B4140 / sub_5B4F10 are the iterator
//  glue that sets dst = end, src = end - 1 and stop = pos and returns
//  the resulting insert position (pos + 1 entry), which the caller
//  drops.
static void VfsArchiveVectorShiftUp(VfsArchiveEntry *dst,
                                    VfsArchiveEntry *src,
                                    VfsArchiveEntry *stop)
{
    while (src != stop)
    {
        VfsArchiveEntry *s = src - 1;
        VfsArchiveEntry *d = dst - 1;
        if (s->archive != 0)
            F3CallVtable(s->archive, 1);      // vt[1] AddRef
        if (d->archive != 0)
            F3CallVtable(d->archive, 2);      // vt[2] Release
        d->archive = s->archive;
        SpeechBankWideAssign(VFS_ENTRY_NAME(d), VFS_ENTRY_NAME(s),
                             0u, 0xFFFFFFFFu);
        d->flags = s->flags;
        src = s;
        dst = d;
    }
}


//  VfsArchiveVectorIteratorAt  (sub_5B3B40 - 0x5B3B8B)  -- the
//  range-checked vector iterator: build the {node, element} pair for
//  `index` and store it in the 8-byte out.  The head is recovered from
//  the node's back-pointer and the resulting position must lie inside
//  [head->begin, head->end] (the original's two
//  __invalid_parameter_noinfo guards).  Returns the out pointer.
static void *VfsArchiveVectorIteratorAt(void *node, void *begin,
                                        unsigned int index, void *out)
{
    VfsEntryVector *head = (VfsEntryVector *)(node != 0 ? *(void **)node : 0);
    char *pos = (char *)begin + VFS_ENTRY_BYTES * (int)index;
    if (head == 0 || pos < (char *)head->begin || pos > (char *)head->end)
        F3InvalidParam();
    ((void **)out)[0] = node;
    ((void **)out)[1] = pos;
    return out;
}


//  VfsArchiveVectorInsert  (sub_5B3480 - 0x5B36FA)  -- the MSVC
//  vector::insert core for the 36-byte entries: put `value` at `pos`,
//  growing and rebuilding the buffer when there is no spare capacity.
//
//  Both branches copy `value` into a 36-byte stack temporary first
//  (VfsArchiveEntryCopy) and reset it at the end, so the vector only
//  ever holds one reference.
//
//  The original is stdcall with four stack arguments (the vector, the
//  node proxy, the position, the value) and a __security_cookie
//  prologue; the node proxy is never read here.
static void VfsArchiveVectorInsert(VfsEntryVector *v, void *pos,
                                   VfsArchiveEntry *value)
{
    char *begin = (char *)v->begin;
    char *end   = (char *)v->end;
    unsigned int capacity = (begin != 0)
        ? (unsigned int)VfsDiv36((int)((char *)v->capEnd - begin)) : 0u;
    unsigned int size = (unsigned int)VfsDiv36((int)(end - begin));

    if (0x71C71C7u - size < 1u)
        VfsThrowVectorTooLong();

    if (capacity >= size + 1u)
    {
        // ---- in place: there is a spare slot ----
        VfsArchiveEntry tmp;
        VfsArchiveEntryCopy(&tmp, value);

        if (VfsDiv36((int)(end - (char *)pos)) >= 1)
        {
            // pos != end.  The original first duplicates the last entry
            // at the new tail (sub_5B4100 -> sub_5B5510, one entry) and
            // bumps the end -- that duplicate is exactly what the
            // backwards shift below needs for its last slot, so the tail
            // ends up one slot further along without a separate move.
            v->end = VfsArchiveVectorCopyRange(end - VFS_ENTRY_BYTES, end, end);
            VfsArchiveVectorShiftUp((VfsArchiveEntry *)end,
                                    (VfsArchiveEntry *)end - 1,
                                    (VfsArchiveEntry *)pos);
            VfsArchiveVectorMoveFill(&tmp, pos, (char *)pos + VFS_ENTRY_BYTES);
        }
        else
        {
            // pos == end -- a plain append.  The original still runs the
            // empty-range copy (sub_5B4100 over [pos, end), which does
            // nothing) and the single-entry move into the new tail slot
            // (sub_5B4810, whose range is empty because the slot it
            // would fill is `pos` itself).
            (void)VfsArchiveVectorCopyRange(pos, end, (char *)pos + VFS_ENTRY_BYTES);
            VfsArchiveVectorFillN(&tmp, 1u, (VfsArchiveEntry *)end);
            v->end = end + VFS_ENTRY_BYTES;
            VfsArchiveVectorMoveFill(&tmp, pos, (char *)v->end - VFS_ENTRY_BYTES);
        }
        VfsArchiveEntryReset(&tmp);
        return;
    }

    // ---- no spare capacity: rebuild at 1.5x (or size + 1) ----
    {
        unsigned int newCap;
        char *oldBegin = begin;
        char *oldEnd = end;

        newCap = (0x71C71C7u - (capacity >> 1) >= capacity)
               ? (capacity + (capacity >> 1)) : 0u;
        if (newCap < size + 1u)
            newCap = size + 1u;

        {
            char *fresh = (char *)VfsArchiveVectorAlloc(newCap);
            unsigned int index = (unsigned int)VfsDiv36((int)((char *)pos - begin));

            // the value lands at the insert slot, everything before `pos`
            // is copied over, then the tail from `pos` on goes one slot
            // further along.
            VfsArchiveVectorFillN(value, 1u, (VfsArchiveEntry *)(fresh + VFS_ENTRY_BYTES * index));
            VfsArchiveVectorCopyRange(oldBegin, pos, fresh);
            VfsArchiveVectorCopyRange(pos, oldEnd,
                                      fresh + VFS_ENTRY_BYTES * (index + 1u));

            if (oldBegin != 0)
            {
                VfsArchiveVectorDestroyRange((VfsArchiveEntry *)oldBegin,
                                             (VfsArchiveEntry *)oldEnd);
                LHFree(oldBegin);
            }
            v->begin  = fresh;
            v->end    = fresh + VFS_ENTRY_BYTES * (int)(size + 1u);
            v->capEnd = fresh + VFS_ENTRY_BYTES * (int)newCap;
        }
    }
}


//  VfsArchiveVectorInsertAt  (sub_5B2BF0 - 0x5B2C8D)  -- the insert-at
//  wrapper: validate the position against the vector's node proxy, run
//  VfsArchiveVectorInsert, re-check begin <= end and return the
//  {node, element} iterator for the inserted slot.  A vector of size 0
//  skips the validation entirely (index 0).  stdcall, four stack args
//  plus the vector in ECX, `retn 10h`.
static void *VfsArchiveVectorInsertAt(VfsEntryVector *v, void *out,
                                      VfsArchiveEntry *value, void *node,
                                      void *pos)
{
    unsigned int index = 0u;

    if (VfsDiv36((int)((char *)v->end - (char *)v->begin)) != 0)
    {
        if ((char *)v->begin > (char *)v->end)
            F3InvalidParam();
        if (node == 0 || node != v->node)
            F3InvalidParam();
        index = (unsigned int)VfsDiv36((int)((char *)pos - (char *)v->begin));
    }

    VfsArchiveVectorInsert(v, pos, value);

    if ((char *)v->begin > (char *)v->end)
        F3InvalidParam();
    return VfsArchiveVectorIteratorAt(v->node, v->begin, index, out);
}


//  VfsArchiveEntryAppend  (sub_5B25F0 - 0x5B267F)  -- append one entry
//  to the vector: when there is spare capacity, copy-construct it at
//  the end pointer and bump the end; otherwise route through
//  VfsArchiveVectorInsertAt at the end position.  The vector is in ECX
//  and the entry in EAX in the original.
static void VfsArchiveEntryAppend(VfsEntryVector *v, VfsArchiveEntry *entry)
{
    char *begin = (char *)v->begin;
    char *end   = (char *)v->end;
    unsigned int capacity = (begin != 0)
        ? (unsigned int)VfsDiv36((int)((char *)v->capEnd - begin)) : 0u;
    unsigned int size = (unsigned int)VfsDiv36((int)(end - begin));

    if (size < capacity)
    {
        VfsArchiveEntryCopyRange(entry, (VfsArchiveEntry *)end, 1u);
        v->end = end + VFS_ENTRY_BYTES;
        return;
    }
    if (begin > end)
        F3InvalidParam();
    {
        void *out;
        VfsArchiveVectorInsertAt(v, &out, entry, v->node, end);
    }
}


//  VfsArchiveEntryFind  (sub_5B3DE0 - 0x5B3E0A)  -- the archive lookup:
//  a 36-byte-stride linear scan of [begin, end) comparing each entry's
//  archive handle against the key, writing the {node, element} iterator
//  into the 8-byte out.  An empty range leaves the element at `end`, so
//  the caller reads "iterator element == end" as not-found.
//
//  The original takes six stack arguments (the out, the node, begin,
//  the same node again, end, the key); the duplicate node is not
//  modelled.
static void VfsArchiveEntryFind(void *out, void *node, void *begin,
                                void *end, void *key)
{
    VfsArchiveEntry *cur = (VfsArchiveEntry *)begin;
    VfsArchiveEntry *stop = (VfsArchiveEntry *)end;

    if (cur != stop)
    {
        for (;;)
        {
            if (cur->archive == key)
                break;
            cur = (VfsArchiveEntry *)((char *)cur + VFS_ENTRY_BYTES);
            if (cur == stop)
                break;
        }
    }
    ((void **)out)[0] = node;
    ((void **)out)[1] = cur;
}


//  VfsArchiveVectorAssignRange  (sub_5B4D90 - 0x5B4DE5)  -- forward
//  assign-copy of an entry range: for every entry in [src, stop),
//  AddRef the source's archive handle, release the destination's old
//  handle and take the source's over, assign the source name over the
//  destination name (SpeechBankWideAssign) and copy the source's flags.
//  Both cursors advance together -- the forward twin of
//  VfsArchiveVectorShiftUp, and the copy half of the vector erase
//  (VfsArchiveVectorEraseAt) below.
//
//  The original is a __usercall (dst in EAX, src in ECX, stop on the
//  stack); sub_5B4590 reaches it too (not modelled yet).
static void VfsArchiveVectorAssignRange(VfsArchiveEntry *dst,
                                        VfsArchiveEntry *src,
                                        VfsArchiveEntry *stop)
{
    while (src != stop)
    {
        if (src->archive != 0)
            F3CallVtable(src->archive, 1);    // vt[1] AddRef
        if (dst->archive != 0)
            F3CallVtable(dst->archive, 2);    // vt[2] Release
        dst->archive = src->archive;
        SpeechBankWideAssign(VFS_ENTRY_NAME(dst), VFS_ENTRY_NAME(src),
                             0u, 0xFFFFFFFFu);
        dst->flags = src->flags;
        src = (VfsArchiveEntry *)((char *)src + VFS_ENTRY_BYTES);
        dst = (VfsArchiveEntry *)((char *)dst + VFS_ENTRY_BYTES);
    }
}


//  VfsArchiveVectorAssignFill  (sub_5B3EE0 - 0x5B3F2B)  -- run
//  VfsArchiveVectorAssignRange over [src, stop) into `dst`, then return
//  the destination cursor advanced by the (truncating) entry count,
//  dst + VfsDiv36(stop - src) * 36.  The original is a __usercall
//  (stop in EAX, dst in EDI, src on the stack); the only caller
//  (VfsArchiveVectorEraseAt below) drops the return value.
static void *VfsArchiveVectorAssignFill(void *dst, void *src, void *stop)
{
    VfsArchiveVectorAssignRange((VfsArchiveEntry *)dst,
                                (VfsArchiveEntry *)src,
                                (VfsArchiveEntry *)stop);
    return (char *)dst + VFS_ENTRY_BYTES * VfsDiv36((int)((char *)stop - (char *)src));
}


//  VfsArchiveVectorEraseAt  (sub_5B2680 - 0x5B26D8)  -- erase the entry
//  at `pos` from the vector: assign-copy [pos + 36, end) one slot down
//  over it (VfsArchiveVectorAssignFill), destroy the now-dead tail
//  entry (VfsArchiveVectorDestroyRange over [end - 36, end)) and shrink
//  the end.  The resulting {node, pos} iterator goes to the 8-byte out;
//  `pos` must lie inside [begin, newEnd] after the shrink (the
//  original's two __invalid_parameter_noinfo guards -- F3InvalidParam
//  is a no-op, so one carries both).
//
//  The original keeps the vector in ESI and takes three stack arguments
//  (`retn 0Ch`); the middle (node) argument is never read here -- the
//  node comes off the vector head.
static void *VfsArchiveVectorEraseAt(VfsEntryVector *v, void *out, void *pos)
{
    char *begin = (char *)v->begin;
    char *end   = (char *)v->end;

    VfsArchiveVectorAssignFill(pos, (char *)pos + VFS_ENTRY_BYTES, end);
    VfsArchiveVectorDestroyRange((VfsArchiveEntry *)(end - VFS_ENTRY_BYTES),
                                 (VfsArchiveEntry *)end);
    v->end = end - VFS_ENTRY_BYTES;

    ((void **)out)[0] = 0;
    if (begin > (char *)pos || (char *)pos > (char *)v->end)
        F3InvalidParam();
    ((void **)out)[0] = v->node;
    ((void **)out)[1] = pos;
    return out;
}


// ============================================================
//  The LHVFS::CVirtualFileSystem name index -- the 8-byte
//  {hash, key} element vector the object keeps at +0x38 and
//  VirtualFileSystemReindexArchives rebuilds (the sub_5B2750 ..
//  sub_5B4CF0 cluster: the 8-byte twin of the 36-byte archive vector
//  family above, sharing the same 24-byte container proxy head).
//
//  Name-index element (8 bytes):
//    +0x00  hash   GetWideStringHash of the joined archive path
//    +0x04  key    (fileRecordIndex << 12) | archiveIndex
//
//  The elements stay sorted by hash: the reindex lower-bounds them
//  (VfsNameKeyLowerBound, sub_5B42E0) to find a name that is already
//  indexed and folds the archive's own new names in with a
//  sort + merge + swap tail.
// ============================================================

typedef struct VfsNameKey
{
    int hash;   // +0x00
    int key;    // +0x04
} VfsNameKey;

#define VFS_NAMEKEY_BYTES 8

//  VfsDiv8 / VfsNameKeyCount / VfsNameKeyCapacity -- the element count
//  and the capacity of a name-index vector.  Every one of these routines
//  divides an 8-byte-stride byte delta with `sar 3` (a signed shift).
static int VfsDiv8(int delta)
{
    return delta >> 3;
}

static int VfsNameKeyCount(const VfsEntryVector *v)
{
    return VfsDiv8((int)((char *)v->end - (char *)v->begin));
}

static unsigned int VfsNameKeyCapacity(const VfsEntryVector *v)
{
    return (v->begin != 0)
        ? (unsigned int)VfsDiv8((int)((char *)v->capEnd - (char *)v->begin)) : 0u;
}


//  VfsNameKeyTooLong  (sub_5B31C0 - 0x5B3249)  -- throw the
//  std::length_error("vector<T> too long").  The 8-byte twin of
//  VfsThrowVectorTooLong (the size guard is 0x1FFFFFFF elements).
static __declspec(noreturn) void VfsNameKeyTooLong(void)
{
    throw std::length_error("vector<T> too long");
}


//  VfsNameKeyAlloc  (sub_5B4090 - 0x5B40FC)  -- allocate 8 * count
//  bytes for the name-index elements (LHAlloc), throwing the
//  stdext::bad_alloc when the multiply would overflow.
static void *VfsNameKeyAlloc(unsigned int count)
{
    if (count != 0u && (0xFFFFFFFFu / count) < 8u)
        throw std::bad_alloc();               // the original's stdext::bad_alloc
    return LHAlloc(VFS_NAMEKEY_BYTES * count);
}


//  VfsNameKeyCopyRange  (sub_5B3F30 - 0x5B3F5E)  -- copy the elements in
//  [src, srcEnd) into dst (the raw 8-byte move; the elements are PODs).
//  A null destination pointer skips the copy but still advances.
static void VfsNameKeyCopyRange(void *dst, const void *src, const void *srcEnd)
{
    char *d = (char *)dst;
    const char *s = (const char *)src;
    const char *e = (const char *)srcEnd;
    while (s != e)
    {
        if (d != 0)
            memcpy(d, s, VFS_NAMEKEY_BYTES);
        d += VFS_NAMEKEY_BYTES;
        s += VFS_NAMEKEY_BYTES;
    }
}


//  VfsNameKeyReserve  (sub_5B2750 - 0x5B27FB)  -- grow the vector's
//  CAPACITY to at least `count` elements: when it already is, do
//  nothing; otherwise allocate a fresh block, copy the live elements
//  over, free the old buffer and re-bind the begin / end / capEnd triple
//  (the end keeps the same element count).
static void VfsNameKeyReserve(VfsEntryVector *v, unsigned int count)
{
    unsigned int capacity;
    int size;

    if (count > 0x1FFFFFFFu)
        VfsNameKeyTooLong();

    capacity = VfsNameKeyCapacity(v);
    if (capacity >= count)
        return;

    size = VfsNameKeyCount(v);
    {
        char *fresh = (char *)VfsNameKeyAlloc(count);
        char *oldBegin = (char *)v->begin;
        char *oldEnd   = (char *)v->end;

        VfsNameKeyCopyRange(fresh, oldBegin, oldEnd);
        if (oldBegin != 0)
            LHFree(oldBegin);
        v->capEnd = fresh + VFS_NAMEKEY_BYTES * (int)count;
        v->end    = fresh + VFS_NAMEKEY_BYTES * size;
        v->begin  = fresh;
    }
}


//  VfsNameKeyEnsureRoom  (sub_5B2F30 - 0x5B2FCF, whose grow core is
//  sub_5B38B0)  -- make room for `total` elements, i.e. grow the
//  vector's SIZE by (total - size): sub_5B2F30 re-dispatches sub_5B38A0
//  with (head, total - size, node, end) only when total > size, and the
//  insert-at-end core either bumps the end in place (there is spare
//  capacity) or rebuilds at 1.5x -- exactly the archive vector's
//  VfsArchiveVectorInsert shape.  The original's `total < size` branch
//  (the erase tail, sub_5B3080) is unreachable from the reindex.
static void VfsNameKeyEnsureRoom(VfsEntryVector *v, unsigned int total)
{
    unsigned int size     = (unsigned int)VfsNameKeyCount(v);
    unsigned int capacity = VfsNameKeyCapacity(v);
    unsigned int extra, newCap;

    if (total <= size)
        return;
    extra = total - size;

    if (0x1FFFFFFFu - size < extra)
        VfsNameKeyTooLong();

    if (capacity >= size + extra)
    {
        // the in-place path -- the position is the end, so the original
        // just advances it by `extra` elements
        v->end = (char *)v->end + VFS_NAMEKEY_BYTES * (int)extra;
        return;
    }

    {
        char *fresh;
        char *oldBegin = (char *)v->begin;
        char *oldEnd   = (char *)v->end;

        newCap = (0x1FFFFFFFu - (capacity >> 1) >= capacity)
               ? (capacity + (capacity >> 1)) : 0u;
        if (newCap < total)
            newCap = total;

        fresh = (char *)VfsNameKeyAlloc(newCap);
        VfsNameKeyCopyRange(fresh, oldBegin, oldEnd);
        if (oldBegin != 0)
            LHFree(oldBegin);
        v->capEnd = fresh + VFS_NAMEKEY_BYTES * (int)newCap;
        v->end    = fresh + VFS_NAMEKEY_BYTES * (int)(size + extra);
        v->begin  = fresh;
    }
}


//  VfsNameKeyEraseRange  (sub_5B3080 - 0x5B310E, 145 bytes)  -- the erase
//  tail of the VfsNameKeyEnsureRoom dispatcher (sub_5B2F30): re-bound the
//  vector's live range so that the elements in [from, end) start at `pos`
//  instead -- the tail is moved by (pos - from) bytes and the end is
//  re-based to pos + 8 * ((end - from) >> 3).  When pos == from nothing
//  moves and the end is left alone, so (a) the EnsureRoom erase path --
//  where from is the end and pos is an iterator advanced by the erase
//  count -- just shrinks the size, and (b) VirtualFileSystemRebuildNodeMap,
//  which calls it with (pos = begin, from = end), simply clears the index
//  while keeping its capacity and its proxy block.  The out-iterator pair
//  {v->node, pos} the original writes (and the duplicated node arguments)
//  are dead at both call sites.
static void VfsNameKeyEraseRange(VfsEntryVector *v, char *pos, char *from)
{
    if (v->begin > (void *)pos || pos > v->end)
        F3InvalidParam();
    if (v->begin > from || from > v->end)
        F3InvalidParam();

    // the original's cached-proxy identity check (pair.node == v->node),
    // which can only fail when the head carries no proxy block
    if (v->node == 0)
        F3InvalidParam();

    if (pos != from)
    {
        char *last  = (char *)v->end;
        char *moved = pos + VFS_NAMEKEY_BYTES * VfsDiv8((int)(last - from));
        char *s;

        // the original's forward 8-byte element move (PODs, and the
        // destination only ever moves left at these two call sites)
        for (s = from; s != last; s += VFS_NAMEKEY_BYTES)
            memcpy(s + (pos - from), s, VFS_NAMEKEY_BYTES);
        v->end = moved;
    }
}


//  VfsNameKeyAppend  (sub_5B2890 - 0x5B28F8)  -- push one element onto
//  the end of the vector: copy it into the spare slot and bump the end
//  when there is capacity, otherwise grow through sub_5B2FE0 (which
//  re-dispatches the insert-at-end core, so the new element slot is
//  simply the grown end).
static void VfsNameKeyAppend(VfsEntryVector *v, const VfsNameKey *elem)
{
    if ((unsigned int)VfsNameKeyCount(v) >= VfsNameKeyCapacity(v))
    {
        VfsNameKeyEnsureRoom(v, (unsigned int)VfsNameKeyCount(v) + 1u);
        return;
    }

    if ((char *)v->begin > (char *)v->end)
        F3InvalidParam();
    if (v->end != 0)
        memcpy(v->end, elem, VFS_NAMEKEY_BYTES);
    v->end = (char *)v->end + VFS_NAMEKEY_BYTES;
}


//  VfsNameKeyLowerBound  (sub_5B42E0 - 0x5B4315, 53 bytes)  -- the
//  sorted-range binary search: return the first element of
//  [begin, end) whose hash is not less than `hash` (an unsigned compare
//  on the +0 word), or `end` when there is none.  The original halves
//  the remaining count and walks [base, base + count) exactly as below.
static void *VfsNameKeyLowerBound(const void *begin, const void *end,
                                  unsigned int hash)
{
    const char *base  = (const char *)begin;
    const char *stop  = (const char *)end;
    int count = VfsDiv8((int)(stop - base));

    while (count > 0)
    {
        int mid = count / 2;
        const VfsNameKey *e = (const VfsNameKey *)(base + VFS_NAMEKEY_BYTES * mid);

        if ((unsigned int)e->hash >= hash)
            count = mid;
        else
        {
            base = (const char *)(e + 1);
            count -= mid + 1;
        }
    }
    return (void *)base;
}


//  VfsNameKeySlot  (sub_5B29C0 - 0x5B29EB)  -- the range-checked
//  {node, element} iterator accessor: recover the vector head through
//  the node's back-pointer and return the element pointer when it lies
//  inside the head's range.  (The original only checks the upper bound,
//  head +0x10.)
static void *VfsNameKeySlot(void *node, void *elem)
{
    VfsEntryVector *head = (VfsEntryVector *)(node != 0 ? *(void **)node : 0);

    if (head == 0)
        F3InvalidParam();
    if ((char *)elem >= (char *)head->end)
        F3InvalidParam();
    return elem;
}


//  VfsNameKeySort  (sub_5B43B0 - 0x5B4476)  -- sort the [first, last)
//  range ascending by hash.  The original is the MSVC _Sort introsort
//  (sub_5B43B0 -> the sub_5B4AD0 median / three-way partition, the
//  sub_5B51C0 partition loop, the sub_5B5210 top-down pass and the
//  sub_5B5260 insertion sort, with the sub_5B5420 element swap): ranges
//  of 32 elements or fewer go straight to the insertion sort and larger
//  ones are partitioned and recursed.  Modelled here with the insertion
//  pass at every size -- identical to the original's small-range path,
//  stable, and the ranges are one archive's not-yet-indexed names.
static void VfsNameKeySort(VfsNameKey *first, VfsNameKey *last)
{
    VfsNameKey *i;

    for (i = first + 1; i != last; ++i)
    {
        VfsNameKey v = *i;
        VfsNameKey *j = i;

        while (j != first && (unsigned int)j[-1].hash > (unsigned int)v.hash)
        {
            *j = j[-1];
            --j;
        }
        *j = v;
    }
}


//  VfsNameKeyMerge  (sub_5B4490 - 0x5B4522, whose core is sub_5B4CF0)
//  -- merge the two ascending {hash, key} ranges into the output range
//  at `out` (which the caller has just reserved room for) and return the
//  output cursor past the last written element.  sub_5B4490 first
//  rebuilds the two {node, element} iterators and advances them through
//  sub_5B3CD0 (the merge cursor and the merge end); the merge core then
//  walks both ranges taking the lower hash first (the FIRST range wins
//  equal hashes) and copies whichever leftover tail remains after the
//  merged prefix -- here a plain memmove, since the output block is the
//  freshly reserved one and never aliases either input.
static char *VfsNameKeyMerge(char *out, const char *f1, const char *l1,
                             const char *f2, const char *l2)
{
    const char *r1 = f1;
    const char *r2 = f2;
    char *o = out;

    while (r2 != l2)
    {
        if (r1 == l1)
            break;
        if ((unsigned int)*(const int *)r1 >= (unsigned int)*(const int *)r2)
        {
            memcpy(o, r2, VFS_NAMEKEY_BYTES);
            r2 += VFS_NAMEKEY_BYTES;
        }
        else
        {
            memcpy(o, r1, VFS_NAMEKEY_BYTES);
            r1 += VFS_NAMEKEY_BYTES;
        }
        o += VFS_NAMEKEY_BYTES;
    }
    if (r2 != l2)
    {
        size_t n = (size_t)(l2 - r2);
        memmove(o, r2, n);
        o += (char)n;
    }
    if (r1 != l1)
    {
        size_t n = (size_t)(l1 - r1);
        memmove(o, r1, n);
        o += (char)n;
    }
    return o;
}


//  VfsEntryVectorSwap  (sub_5B2940 - 0x5B298B, whose proxy swap is
//  sub_483C70)  -- swap two container heads: the node pointers and, when
//  both are set and distinct, the two 4-byte proxy blocks' back-pointers
//  (sub_483C70), then the begin / end / capEnd triple.  A null node is
//  skipped here (the original dereferences both unconditionally).
static void VfsEntryVectorSwap(VfsEntryVector *a, VfsEntryVector *b)
{
    void *na;
    void *nb;

    if (a == b)
        return;

    na = a->node;
    nb = b->node;
    a->node = nb;
    b->node = na;
    if (na != 0 && nb != 0 && na != nb)
    {
        void *t = *(void **)na;
        *(void **)na = *(void **)nb;
        *(void **)nb = t;
    }

    {
        void *t = a->begin;  a->begin  = b->begin;   b->begin  = t;
        t = a->end;          a->end    = b->end;     b->end    = t;
        t = a->capEnd;       a->capEnd = b->capEnd;  b->capEnd = t;
    }
}


//  VfsEntryHeadInit  -- build an empty 24-byte container head over the
//  LHAlloc(4) self-ref proxy block (the MSVC _Container_base proxy the
//  whole cluster uses: the block's first word points back at the head).
//  The +0x04 / +0x08 words stay uninitialised, as in the original.
static void VfsEntryHeadInit(VfsEntryVector *v)
{
    void *wrap = LHAlloc(4);

    if (wrap != 0)
    {
        *(void **)wrap = v;
        v->node = wrap;
    }
    else
        v->node = 0;
    v->begin  = 0;
    v->end    = 0;
    v->capEnd = 0;
}


//  VfsWideAppendRaw  -- the sub_436A00 append shape used by the name
//  join below: grow through the sub_436730 resize model (a fresh block
//  for the new length, the live content copied over, the outgoing heap
//  buffer released) and copy `count` wchars in after the current end.
static void VfsWideAppendRaw(F3WString *dst, const wchar_t *src,
                             unsigned int count)
{
    unsigned int newLen;

    if (count == 0)
        return;
    newLen = dst->len + count;
    if (dst->cap < newLen)
    {
        unsigned int cap = newLen | 7u;
        wchar_t *fresh = (wchar_t *)LHAlloc(2u * (cap + 1u));

        memcpy(fresh, F3WStringData(dst), 2u * dst->len);
        if (dst->cap >= 8)
            LHFree((void *)dst->u.ptr);
        dst->u.ptr = (DWORD)fresh;
        dst->cap = cap;
    }
    memcpy(F3WStringData(dst) + dst->len, src, 2u * count);
    dst->len = newLen;
    F3WStringData(dst)[newLen] = 0;
}


//  VfsArchiveNameJoin  (sub_5B20E0 - 0x5B217C)  -- build the joined name
//  the index hashes.  With an EMPTY archive name the record's own name is
//  copied straight over (the reset + whole-string assign + the record's
//  e1 / e2 words); otherwise the archive name is wide-assigned into a
//  temp, the record's name is appended in place (the sub_5B1330 join over
//  the sub_436A00 append) and the temp is init-copied into the out with
//  the sub_5B2050 idiom (reset, whole-string assign, e1 / e2 cleared, the
//  '/' -> '\\' separator pass).
//  Made non-static for RegisterAssetLanguages (sub_718250) in engine/
//  gamemain.cpp; declared in gamemain_internal.h.
extern F3WString *VfsArchiveNameJoin(F3WString *out, F3WString *base,
                                     F3WString *record)
{
    if (base != 0 && base->len != 0)
    {
        F3WString tmp;

        tmp.cap = 7;
        tmp.len = 0;
        tmp.u.buf[0] = 0;
        SpeechBankWideAssign(&tmp, base, 0, 0xFFFFFFFFu);
        VfsWideAppendRaw(&tmp, F3WStringData(record), record->len);

        out->cap = 7;
        out->len = 0;
        out->u.buf[0] = 0;
        SpeechBankWideAssign(out, &tmp, 0, 0xFFFFFFFFu);
        out->e1 = 0;
        out->e2 = 0;
        F3WStringNormalizeSeparators(out);

        if (tmp.cap >= 8)
            LHFree((void *)tmp.u.ptr);
        return out;
    }

    out->cap = 7;
    out->len = 0;
    out->u.buf[0] = 0;
    SpeechBankWideAssign(out, record, 0, 0xFFFFFFFFu);
    out->e1 = record->e1;
    out->e2 = record->e2;
    return out;
}


// forward declaration (VirtualFileSystemAddArchive dispatches it)
static long VirtualFileSystemReindexArchives(void *archive, void *vfs,
                                             int entryCount,
                                             F3WString *name, int flags);

// forward declaration (VirtualFileSystemReindexArchives' stale-index path
// and the vt[3] / vt[4] / vt[6] dispatchers below all call it; non-static so
// the test driver can drive it directly)
extern long VirtualFileSystemRebuildNodeMap(void *self);


//  VirtualFileSystemReindexArchives  (sub_18A9C60 - 0x18AA181)  --
//  rebuild the VFS's +0x38 name index for one archive.
//
//  The original is a thiscall with the ARCHIVE handle in ECX and four
//  stack arguments (the VFS object, the entry count, the name string,
//  the flags), `retn 10h`.  It
//
//    - enters the VFS's critical section (+8);
//    - when the VFS's +0x50 "node map built" byte is clear, runs
//      LHVFS::CVirtualFileSystem::RebuildNodeMap
//      (VirtualFileSystemRebuildNodeMap, sub_18AA2D0, 490 bytes -- it sets
//      +0x50 and re-dispatches this routine over every entry of the +0x20
//      archive vector) and returns its result;
//    - asks the archive for its file list through the archive's own vtable
//      slot 6 with (out = &list, 1, name.len != 0 ? -1 : 2); a null list
//      returns 0x80004005;
//    - walks the list's 36-byte manifest records (an F3WString record
//      whose e2 at +0x20 is the record's index inside the archive),
//      joins the archive name onto each record name (VfsArchiveNameJoin)
//      and hashes the result (GetWideStringHash);
//    - lower-bounds the name index for that hash (VfsNameKeyLowerBound):
//      a hash that is already indexed is overwritten in place only when
//      the incoming archive's flags are not below the flags recorded
//      against the archive that owns the name (the +0x20 archive-vector
//      entry at index `key & 0xFFF`), and a new hash is pushed onto a
//      scratch vector with the (recordIndex << 12) | archiveIndex key;
//    - when the scratch vector is not empty, sorts it, builds a second
//      vector reserved for (index size + scratch size), merges the two
//      ascending ranges into it and swaps it into the index
//      (VfsNameKeySort / VfsNameKeyEnsureRoom / VfsNameKeyMerge /
//      VfsEntryVectorSwap), then frees both scratch vectors' buffers and
//      proxy blocks and releases the file list through its vtable slot 2.
//
//  The archive handle installed by this build is the CWin32FileSystem
//  wrapper, whose vtable slot 6 (g_Win32FileSystemVtable[6]) is now
//  Win32FileSystemGetFileList, so the file list is real and the whole
//  routine runs.
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  LHAlloc / LHFree / EnterCriticalSection / LeaveCriticalSection /
//  GetWideStringHash and the name-index cluster, the high-VA free slot
//  dword_2075AE4 + 16 modelled as LHFree, the indirect vtable dispatches)
//  plus the __security_cookie prologue.
static long VirtualFileSystemReindexArchives(void *archive, void *vfs,
                                             int entryCount,
                                             F3WString *name, int flags)
{
    LPCRITICAL_SECTION cs = (LPCRITICAL_SECTION)((char *)vfs + 8);
    VfsEntryVector *index    = (VfsEntryVector *)((char *)vfs + 0x38);
    VfsEntryVector *archives = (VfsEntryVector *)((char *)vfs + 0x20);
    VfsEntryVector  pending;                 // the new {hash, key} pairs
    int pendingEmpty;

    EnterCriticalSection(cs);

    if (((BYTE *)vfs)[0x50] == 0)
    {
        // the "node map not built yet" path -- rebuild the whole index and
        // hand back the rebuild's result.  Live again now that
        // VirtualFileSystemRebuildNodeMap is implemented: a
        // VirtualFileSystemRemoveArchive clears +0x50, and the next
        // re-dispatch (or query) takes this branch.  No recursion: the
        // rebuild sets +0x50 back to 1 before it walks the archive vector.
        long rebuilt = VirtualFileSystemRebuildNodeMap(vfs);
        LeaveCriticalSection(cs);
        return rebuilt;
    }

    {
        void *fileList = 0;
        const void **vt = (const void **)*(void **)archive;
        if (vt != 0 && vt[6] != 0)
            ((void (__stdcall *)(void *, void **, int, int))vt[6])(
                archive, &fileList, 1,
                ((name != 0 && name->len != 0) ? -1 : 2));

        if (fileList == 0)
        {
            LeaveCriticalSection(cs);
            return 0x80004005;      // E_NOTIMPL
        }

        // the file list is a COM-style object whose +0x08 holds the
        // 36-byte record-vector head
        {
            VfsEntryVector *list = (VfsEntryVector *)((char *)fileList + 8);
            unsigned int recordCount = (unsigned int)VfsDiv36(
                (int)((char *)list->end - (char *)list->begin));
            char *cur  = (char *)list->begin;
            char *last = (char *)list->end;

            VfsEntryHeadInit(&pending);
            VfsNameKeyReserve(&pending, recordCount);

            while (cur != last)
            {
                F3WString joined;
                F3WString *record = (F3WString *)cur;
                VfsNameKey pair;
                int hash;
                void *found;

                VfsArchiveNameJoin(&joined, name, record);
                hash = GetWideStringHash(&joined);

                pair.hash = hash;
                pair.key  = (int)((((DWORD)record->e2) << 12) |
                                  ((unsigned int)entryCount & 0xFFFu));

                found = VfsNameKeyLowerBound(index->begin, index->end,
                                             (unsigned int)hash);
                if (found == index->end || *(int *)found != hash)
                {
                    // a name this index has never seen: keep it for the
                    // merge tail below
                    VfsNameKeyAppend(&pending, &pair);
                }
                else
                {
                    // already indexed -- overwrite only when this
                    // archive's flags are not below the owner's
                    int owner = (*(int *)((char *)found + 4)) & 0xFFF;
                    VfsArchiveEntry *entries =
                        (VfsArchiveEntry *)archives->begin;

                    if ((unsigned int)owner >=
                        (unsigned int)VfsDiv36((int)((char *)archives->end -
                                                     (char *)archives->begin)))
                        F3InvalidParam();
                    if (flags >= entries[owner].flags)
                    {
                        VfsNameKey *slot = (VfsNameKey *)
                            VfsNameKeySlot(index->node, found);
                        slot->hash = hash;
                        slot->key  = pair.key;
                    }
                }

                if (joined.cap >= 8)
                    LHFree((void *)joined.u.ptr);
                cur += VFS_ENTRY_BYTES;
            }

            pendingEmpty = ((char *)pending.end == (char *)pending.begin);
            if (!pendingEmpty)
            {
                VfsEntryVector merged;

                VfsNameKeySort((VfsNameKey *)pending.begin,
                               (VfsNameKey *)pending.end);
                VfsEntryHeadInit(&merged);
                VfsNameKeyEnsureRoom(&merged,
                    (unsigned int)VfsNameKeyCount(index) +
                    (unsigned int)VfsNameKeyCount(&pending));
                (void)VfsNameKeyMerge((char *)merged.begin,
                                      (const char *)pending.begin,
                                      (const char *)pending.end,
                                      (const char *)index->begin,
                                      (const char *)index->end);
                VfsEntryVectorSwap(index, &merged);

                if (merged.begin != 0)
                    LHFree(merged.begin);
                if (merged.node != 0)
                    LHFree(merged.node);
            }

            if (pending.begin != 0)
                LHFree(pending.begin);
            if (pending.node != 0)
                LHFree(pending.node);

            F3CallVtable(fileList, 2);          // vt[2] Release
        }

        LeaveCriticalSection(cs);
        return 0;
    }
}


//  VirtualFileSystemAddArchive  (sub_18AA190 - 0x18AA2CB)  -- the
//  LHVFS::CVirtualFileSystem "add archive" method, vtable slot 10
//  (offset 0x28): register an archive handle under a wide-string name in
//  the object's +0x20 archive vector, then rebuild the name index.
//
//  Returns 0x80004005 when the archive is null, when it is the object
//  itself, when the object's +0x51 "already registered" guard byte is
//  set, or when the archive is ALREADY in the vector; 0 after appending
//  it.  The whole body runs inside the object's +8 critical section
//  (the original's SEH guard byte at var_40, released through
//  CsGuardRelease on the success path).
//
//  The original is a thiscall with the object in ECX and four stack
//  arguments (`retn 10h`): (the archive handle, the name F3WString, the
//  flags, the reindex flag).
extern long VirtualFileSystemAddArchive(void *self, void *archive,
                                        F3WString *name, int flags,
                                        int reindex)
{
    VfsEntryVector *v = (VfsEntryVector *)((char *)self + 0x20);
    LPCRITICAL_SECTION cs = (LPCRITICAL_SECTION)((char *)self + 8);
    char *begin;
    char *end;
    void *iter[2];

    EnterCriticalSection(cs);

    if (archive == 0 || archive == self || ((BYTE *)self)[0x51] != 0)
    {
        LeaveCriticalSection(cs);
        return 0x80004005;
    }

    begin = (char *)v->begin;
    end   = (char *)v->end;

    // The original runs the container proxy's MSVC _STL_VERIFY(begin <= end)
    // range check three times over the same pair (0x18AA1E5 against the
    // saved end, 0x18AA1F8 against the re-read end, 0x18AA20B against
    // head->end again).  F3InvalidParam is a no-op, so one carries all three.
    if (begin > end) F3InvalidParam();

    iter[0] = 0;
    iter[1] = 0;
    VfsArchiveEntryFind(iter, v->node, begin, end, archive);
    if (iter[0] == 0 || iter[0] != v->node)
        F3InvalidParam();

    if (iter[1] != end)
    {
        // the archive is already registered -- nothing to do.
        LeaveCriticalSection(cs);
        return 0x80004005;
    }

    {
        // the entry count the reindex is told about (computed BEFORE the
        // append, from the old end - begin).
        int entryCount = VfsDiv36((int)(end - begin));
        VfsArchiveEntry entry;

        VfsArchiveEntryInit(&entry, archive, name, flags);
        VfsArchiveEntryAppend(v, &entry);
        VfsArchiveEntryReset(&entry);

        if (reindex != 0)
            VirtualFileSystemReindexArchives(archive, self, entryCount,
                                             name, flags);
    }
    LeaveCriticalSection(cs);
    return 0;
}


//  VirtualFileSystemRemoveArchive  (sub_1_18A9990, 0x18A99A0 - 0x18A9B04)
//  -- the LHVFS::CVirtualFileSystem "remove archive" method, vtable slot
//  11 (offset 0x2C): unregister an archive handle from the object's
//  +0x20 archive vector and clear the +0x50 "node map built" byte so
//  the next resolve / file-list dispatch rebuilds the name index
//  (VirtualFileSystemRebuildNodeMap -- the removal does NOT reindex;
//  the index is only marked stale).
//
//  Returns 0x80004005 when the archive is not in the vector; 0 after
//  erasing it.  The whole body runs inside the object's +8 critical
//  section.
//
//  The original is a thiscall with the object in ECX and one stack
//  argument (`retn 4`): the archive handle.
//
//  Routing: scan the vector for the entry (VfsArchiveEntryFind -- the
//  original's inlined copy of the same scan plus the container-proxy
//  _STL_VERIFY range / proxy-identity guards); copy the found entry's
//  name into a 28-byte stack F3WString temporary (empty SSO layout,
//  then the full SpeechBankWideAssign) BEFORE the erase, erase the
//  entry through VfsArchiveVectorEraseAt (the shift-down + tail
//  destroy), clear the +0x50 byte and free the temporary's heap buffer
//  when its capacity is >= 8 (the high-VA dword_4_2075AE4 + 16 free
//  slot, modelled as LHFree like the rest of the cluster).  The temp
//  copy itself has no observable consumer -- the original builds it,
//  frees it and re-initialises it (dead stores on the dying frame).
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  EnterCriticalSection / LeaveCriticalSection / SpeechBankWideAssign /
//  LHFree and the erase-helper cluster, the high-VA free slot and the
//  __security_cookie prologue).
extern long VirtualFileSystemRemoveArchive(void *self, void *archive)
{
    VfsEntryVector *v = (VfsEntryVector *)((char *)self + 0x20);
    LPCRITICAL_SECTION cs = (LPCRITICAL_SECTION)((char *)self + 8);
    char *begin;
    char *end;
    void *iter[2];
    F3WString name;                 // the removed entry's name copy

    EnterCriticalSection(cs);

    begin = (char *)v->begin;
    end   = (char *)v->end;

    // The original runs the container proxy's MSVC _STL_VERIFY(begin <= end)
    // range check twice over the same pair and the proxy-identity check
    // after the scan.  F3InvalidParam is a no-op, so one carries all of them.
    if (begin > end) F3InvalidParam();

    iter[0] = 0;
    iter[1] = 0;
    VfsArchiveEntryFind(iter, v->node, begin, end, archive);
    if (iter[0] == 0 || iter[0] != v->node)
        F3InvalidParam();

    if (iter[1] == end)
    {
        // the archive is not registered -- nothing to remove.
        LeaveCriticalSection(cs);
        return 0x80004005;
    }

    {
        char *pos = (char *)iter[1];

        // The original re-derives the vector head from the proxy block's
        // back-pointer (*v->node == v) and bounds-checks the found position
        // against the head's +0x10 end (unsigned).  Always true here: the
        // scan can only land inside [begin, end].
        if ((unsigned int)pos >= (unsigned int)v->end)
            F3InvalidParam();

        // copy the found entry's name out first (the 28-byte string core:
        // cap 7 / len 0 / the SSO buffer's first wchar 0, then the whole
        // source wide string in -- the d0 word is left untouched as in the
        // original).
        name.cap = 7u;
        name.len = 0u;
        name.u.buf[0] = 0;
        SpeechBankWideAssign(&name,
                             VFS_ENTRY_NAME((VfsArchiveEntry *)pos),
                             0u, 0xFFFFFFFFu);

        VfsArchiveVectorEraseAt(v, iter, pos);

        ((BYTE *)self)[0x50] = 0;    // the +0x50 node-map-built byte clears

        if (name.cap >= 8u)
            LHFree((void *)name.u.ptr);
        // (the original re-initialises the temporary -- cap 7 / len 0 /
        // SSO NUL -- after the free; dead stores, not reproduced)

        LeaveCriticalSection(cs);
        return 0;
    }
}


// The LHVFS::CVirtualFileSystem placeholder vtable (the original's rdata
// vftable is at 0x1BF7778).  The reference-counting slots the callers
// dispatch, the QueryInterface slot and the "add archive" slot are modelled:
//
//   vt[0]  = sub_5B2470 -- VirtualFileSystemQueryInterface (below)
//   vt[1]  = sub_5B23D0 -- _InterlockedIncrement(obj + 4)      (AddRef)
//   vt[2]  = sub_5B2410 -- _InterlockedDecrement(obj + 4); at
//                           zero, obj->vt[13](obj, 1)          (Release)
//   vt[10] = sub_18AA190 -- VirtualFileSystemAddArchive, the archive
//                           registration (offset 0x28; the original is a
//                           thiscall + `retn 10h`, the project's vtable
//                           convention passes `self` as the first stdcall
//                           argument)
//
//   vt[3]  = sub_18AA6C0 -- VirtualFileSystemResolveEntry (below), the
//                           name-index entry resolve (offset 0x0C; the
//                           original is a thiscall + `retn 0Ch`, the
//                           project's vtable convention passes `self` as
//                           the first stdcall argument)
//
//   vt[4]  = sub_18AA930 -- VirtualFileSystemOpen (below), the name-index
//                           open (offset 0x10; the original is a thiscall +
//                           `retn 0Ch`, the project's vtable convention
//                           passes `self` as the first stdcall argument)
//
//   vt[5]  = sub_18AA770 -- VirtualFileSystemCreateDirectory (below), the
//                           directory create that always delegates to the
//                           process-wide CWin32FileSystem wrapper (offset
//                           0x14; the original is a thiscall + `retn 0Ch`,
//                           the project's vtable convention passes `self`
//                           as the first stdcall argument)
//   vt[11] = sub_18A99A0 -- VirtualFileSystemRemoveArchive (below), the
//                           archive un-registration (offset 0x2C; the
//                           original is a thiscall + `retn 4`, the project's
//                           vtable convention passes `self` as the first
//                           stdcall argument)
//
//   vt[13] = sub_5B2330 -- VirtualFileSystemDeletingDtor (below), the
//                           scalar deleting destructor (offset 0x34; the
//                           original is a thiscall + `retn 4`, the project's
//                           vtable convention passes `self` as the first
//                           stdcall argument)
//
// The remaining slots keep the raw rdata vftable tags they carry in the
// original; they are documented no-ops here because the VFS query / bank /
// device methods are still stubs.  Installing the
// real vtable (instead of the bare 0x1BF7778 tag) is what lets the fresh
// 84-byte VFS objects built by CreateStreamingManager (sub_18A9970) and by
// VirtualFileSystemCtor be AddRef'd / Released through vt[1] / vt[2] the
// way the original does.
static long __stdcall F3VfsAddRef(void *self)
{
    return InterlockedIncrement((volatile LONG *)((char *)self + 4));
}

static long __stdcall F3VfsRelease(void *self)
{
    LONG n = InterlockedDecrement((volatile LONG *)((char *)self + 4));
    if (n == 0)
    {
        // The original dispatches obj->vt[13](obj, 1) -- the deleting
        // destructor (VirtualFileSystemDeletingDtor, sub_5B2330, below).
        const void **vt = (const void **)self;
        if (vt[13] != 0)
            ((long (__stdcall *)(void *, int))vt[13])(self, 1);
    }
    return n;
}

static long __stdcall F3VfsStub(void)
{
    return 0;
}


//  TickRateCalibrate  (sub_18A2820 - 0x18A28DB, 188 bytes)  -- the TSC
//  tick-rate calibration.  Reads QueryPerformanceFrequency + the QPC
//  counter, samples __rdtsc, sleeps 500 ms, samples __rdtsc again, then
//  reads the frequency / counter pair once more and publishes
//
//    dbl_4_2075500   = (tscEnd - tscStart) /
//                      (counter2 / frequency2 - counter1 / frequency1)
//                      -- the TSC ticks per second (an FPU divide chain:
//                      fild tscDelta / fild counter2 / fild frequency2 /
//                      fdivp / fild counter1 / fild frequency1 / fdivp /
//                      fsubp / fdivp, then fst)
//    unk_4_2075508   = 0.001 * that   -- ticks per millisecond (the
//                      high-VA qword_3_1BF9378 constant)
//    qword_4_2122DE0 = (long long)that -- the original's __ftol2 truncate
//
//  Its only caller in this image is VirtualFileSystemRebuildNodeMap (the
//  un-analysed stub cluster at 0x5B21E0 / 0x5B2230 stores the same debug
//  name onto a profiling object before the same call).  [NOT
//  byte-identical] placement-dependent (the relative E8 calls to
//  QueryPerformanceFrequency / QueryPerformanceCounter / Sleep / __ftol2
//  and the three high-VA globals).
static double  g_dbl_2075500   = 0.0;      // dbl_4_2075500
static double  g_dbl_2075508   = 0.0;      // unk_4_2075508
static __int64 g_qword_2122DE0 = 0;        // qword_4_2122DE0

static void TickRateCalibrate(void)
{
    LARGE_INTEGER frequency1, counter1, counter2, frequency2;
    __int64 tickStart, tickEnd, tickDelta;
    double  rate;

    QueryPerformanceFrequency(&frequency1);
    QueryPerformanceCounter(&counter1);
    tickStart = __rdtsc();
    Sleep(500);
    tickEnd = __rdtsc();
    QueryPerformanceFrequency(&frequency2);
    QueryPerformanceCounter(&counter2);

    tickDelta = tickEnd - tickStart;
    rate = (double)tickDelta /
           ((double)counter2.QuadPart / (double)frequency2.QuadPart -
            (double)counter1.QuadPart / (double)frequency1.QuadPart);

    g_dbl_2075500   = rate;
    g_dbl_2075508   = 0.001 * rate;
    g_qword_2122DE0 = (__int64)rate;       // the original's __ftol2
}


//  VirtualFileSystemRebuildNodeMap  (sub_18AA2D0 - 0x18AA4BA, 490 bytes)
//  -- the LHVFS::CVirtualFileSystem node-map rebuild, run lazily by the
//  vt[3] / vt[4] / vt[6] dispatchers (VirtualFileSystemResolveEntry /
//  VirtualFileSystemOpen / VirtualFileSystemNameExists /
//  VirtualFileSystemGetFileList) and by VirtualFileSystemReindexArchives
//  whenever the +0x50 "node map built" byte is clear (a
//  VirtualFileSystemRemoveArchive clears it; VirtualFileSystemCtor sets
//  it).  It is a thiscall with the object in ECX and no stack arguments
//  (a plain `retn`).  Routing:
//
//    - enters the object's +8 critical section and initialises the result
//      to 0, then runs TickRateCalibrate (sub_18A2820 -- the one live
//      side effect of the frame head; the debug name
//      "LHVFS::CVirtualFileSystem::RebuildNodeMap" at 0x1BF7708 and the
//      two __rdtsc stamps around the body are dead stores, not
//      reproduced);
//    - clears the +0x38 name index through VfsNameKeyEraseRange
//      (sub_5B3080, called with pos = begin / from = end -- the vector is
//      emptied but keeps its capacity and proxy block), running the
//      original's two MSVC container-proxy range guards first;
//    - sets the +0x50 "node map built" byte (so the re-dispatched
//      reindex calls below take the normal path);
//    - walks the +0x20 archive vector one 36-byte VfsArchiveEntry at a
//      time (keeping the original's inline MSVC iterator debug checks --
//      the cached proxy identity and the begin / end bounds guards via
//      F3InvalidParam, and re-reading begin / end every iteration since
//      the callee may append) and re-dispatches
//      VirtualFileSystemReindexArchives for each entry with
//      (the entry's archive handle, the VFS object, the entry's index in
//      the vector, the entry's name, the entry's flags).  A negative
//      result aborts the walk with 0x80004005 (E_NOTIMPL);
//    - leaves the critical section and returns the result.
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  EnterCriticalSection / LeaveCriticalSection / TickRateCalibrate /
//  VfsNameKeyEraseRange / VirtualFileSystemReindexArchives / F3InvalidParam
//  and the high-VA IAT slots) plus the __security_cookie prologue.
//
//  Non-static (declared in engine/gamemain_internal.h) so test_engine.cpp's
//  NameIndexProbe can drive it directly.
extern long VirtualFileSystemRebuildNodeMap(void *self)
{
    LPCRITICAL_SECTION cs = (LPCRITICAL_SECTION)((char *)self + 8);
    VfsEntryVector *nameIndex = (VfsEntryVector *)((char *)self + 0x38);
    VfsEntryVector *archives  = (VfsEntryVector *)((char *)self + 0x20);
    long result;

    EnterCriticalSection(cs);

    result = 0;
    TickRateCalibrate();

    // the original's two iterator range guards over the name index
    if (nameIndex->begin > nameIndex->end)
        F3InvalidParam();
    if (nameIndex->node == 0)
        F3InvalidParam();
    VfsNameKeyEraseRange(nameIndex, (char *)nameIndex->begin,
                                    (char *)nameIndex->end);

    ((BYTE *)self)[0x50] = 1;             // the "node map built" byte

    {
        void *proxy = archives->node;     // cached before the loop (the original's EDI)
        char *cursor = (char *)archives->begin;

        for (;;)
        {
            char *begin, *end;
            VfsArchiveEntry *entry;

            end = (char *)archives->end;
            if ((char *)archives->begin > end)
                F3InvalidParam();
            if (proxy == 0 || proxy != archives->node)
                F3InvalidParam();
            if (cursor == end)
                break;

            begin = (char *)archives->begin;
            if (begin > end)
                F3InvalidParam();
            if (proxy == 0 || proxy != archives->node)
                F3InvalidParam();

            entry = (VfsArchiveEntry *)cursor;

            if (VirtualFileSystemReindexArchives(entry->archive, self,
                                                 VfsDiv36((int)(cursor - begin)),
                                                 VFS_ENTRY_NAME(entry),
                                                 entry->flags) < 0)
            {
                result = 0x80004005;      // E_NOTIMPL
                break;
            }

            if (proxy == 0 || proxy != archives->node)
                F3InvalidParam();
            cursor += VFS_ENTRY_BYTES;
        }
    }

    LeaveCriticalSection(cs);
    return result;
}


//  VirtualFileSystemResolveEntry  (0x18AA6C0 - 0x18AA76C)  -- the
//  LHVFS::CVirtualFileSystem vt[3] "resolve the name-index entry" method:
//  map a +0x38 name-index position onto the owning archive's manifest
//  record and delegate the resolve to the archive's own vt[3] (the
//  CWin32FileSystem hash resolve, Win32FileSystemHashResolve).
//
//  The original is a thiscall with three stack arguments (`retn 0Ch`):
//  (the out slot, the name-index position, the mode).  Under the
//  project's "self is the first stdcall argument" vtable convention it
//  is implemented as a 3-stack-argument stdcall here.  It
//
//    - enters the object's +8 critical section and, when the +0x50
//      "node map built" byte is clear, runs VirtualFileSystemRebuildNodeMap
//      (dead in this build -- VirtualFileSystemCtor always sets +0x50);
//    - bounds-checks the position against the +0x38 name-index count
//      ((end - begin) >> 3) and reads the {hash, key} pair's key word
//      (the F3InvalidParam stand-in for __invalid_parameter_noinfo on
//      an out-of-range position -- a no-op that returns, like the
//      original);
//    - splits the key the way VirtualFileSystemReindexArchives built it:
//      `key & 0xFFF` is the owning archive's index into the +0x20
//      archive vector (bounds-checked with the VfsDiv36 magic divide)
//      and `key >> 12` is that archive's manifest record position;
//    - leaves the critical section and dispatches the archive handle's
//      vt[3] with (the out slot, the record position, the mode), then
//      returns the OUT SLOT pointer (the original's EAX is the first
//      stack argument, not the vt[3] result -- the CFallbackVFS vt[3]
//      wrapper sub_145EBF0 reads *out instead).
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  EnterCriticalSection / LeaveCriticalSection / VirtualFileSystemRebuildNodeMap /
//  F3InvalidParam, the high-VA IAT slots, the indirect vt[3] dispatch).
static long __stdcall VirtualFileSystemResolveEntry(void *self, void **out,
                                                    unsigned int index,
                                                    int mode)
{
    LPCRITICAL_SECTION cs = (LPCRITICAL_SECTION)((char *)self + 8);
    VfsEntryVector *archives  = (VfsEntryVector *)((char *)self + 0x20);
    VfsEntryVector *nameIndex = (VfsEntryVector *)((char *)self + 0x38);
    VfsArchiveEntry *entry;
    unsigned int archiveIndex;
    void *archive;
    int key;

    EnterCriticalSection(cs);

    if (((BYTE *)self)[0x50] == 0)
        (void)VirtualFileSystemRebuildNodeMap(self);

    if (index >= (unsigned int)VfsNameKeyCount(nameIndex))
        F3InvalidParam();
    key = ((const VfsNameKey *)((const char *)nameIndex->begin +
                                VFS_NAMEKEY_BYTES * index))->key;

    archiveIndex = (unsigned int)key & 0xFFFu;
    if (archiveIndex >=
        (unsigned int)VfsDiv36((int)((char *)archives->end -
                                     (char *)archives->begin)))
        F3InvalidParam();
    entry = (VfsArchiveEntry *)((char *)archives->begin +
                                VFS_ENTRY_BYTES * archiveIndex);
    archive = entry->archive;

    LeaveCriticalSection(cs);

    ((long (__stdcall *)(void *, void **, int, int))F3_VT(archive)[3])(
        archive, out, key >> 12, mode);
    return (long)out;
}


// cross-file helpers (defined in engine/gamemain_filesys.cpp):
extern void *CreateFileSystemWrapper(void **out);
extern void VfsEntryAssign(void **dst, void **src);


//  VfsEntryTakeFromSlot  (sub_4A7640, 0x4A7640 - 0x4A765A) -- the
//  slot-to-slot take-assign with NO destination release: store *src into
//  *dst, then AddRef the source object through its vt[1] when non-null.
//  The original is a thiscall with the destination slot in ECX and the
//  source slot on the stack (`retn 4`); its only caller in the build is
//  VirtualFileSystemOpen below.  (The sibling VfsEntryAssign in
//  engine/gamemain_filesys.cpp differs by also releasing the destination's
//  old object.)  [NOT byte-identical] placement-dependent (the relative
//  E8 vtable dispatch).
static void VfsEntryTakeFromSlot(void **dst, void **src)
{
    void *s = *src;
    *dst = s;
    if (s != 0)
        ((void (WINAPI *)(void *))F3_VT(s)[1])(s);
}


//  VirtualFileSystemOpenViaWin32Wrapper  (the two copies at 0x18AA9B0 /
//  0x18AAB07) -- the wrapper-delegation tail of VirtualFileSystemOpen:
//  build (or fetch) the process-wide 48-byte CWin32FileSystem wrapper with
//  CreateFileSystemWrapper (0x18ABA60, which AddRefs it), dispatch the
//  wrapper's vt[4] open (Win32FileSystemOpen, sub_18AB470) with the same
//  (out, name, mode), release the wrapper's extra reference through its
//  vt[2], and return the out slot.
static long VirtualFileSystemOpenViaWin32Wrapper(void **out,
                                                 F3WString *name, int mode)
{
    void *wrapper = 0;
    CreateFileSystemWrapper(&wrapper);
    ((long (__stdcall *)(void *, void **, F3WString *, int))
        F3_VT(wrapper)[4])(wrapper, out, name, mode);
    if (wrapper != 0)
        ((void (WINAPI *)(void *))F3_VT(wrapper)[2])(wrapper);
    return (long)out;
}


//  VirtualFileSystemOpen  (0x18AA930 - 0x18AAB3E, 526 bytes; the original's
//  `retn 0Ch` is the last instruction at 0x18AAB3C and IDA's 527-byte size
//  includes the 10h align pad)  -- the
//  LHVFS::CVirtualFileSystem vt[4] "open" method: resolve a wide file name
//  to a file object through the +0x38 name index (or hand the open to the
//  process-wide CWin32FileSystem wrapper when the VFS cannot serve it) and
//  store the result in the caller's out slot.
//
//  The original is a thiscall with three stack arguments (`retn 0Ch`):
//  (the out slot, the name F3WString, the mode); under the project's
//  "self is the first stdcall argument" vtable convention it is a
//  3-stack-argument stdcall here.  It always returns the OUT SLOT pointer
//  -- the NLHAudio::CFallbackVFS vt[4] wrapper (sub_145EB80) reads *out
//  instead and falls back to the +0x54 fallback archive when it is still
//  null.
//
//  Routing (exactly the original's order):
//    - mode 0 / 2 / 5 -- Win32FileSystemOpen's three read-write modes
//      (OPEN_ALWAYS / read-write / CREATE_ALWAYS) -- bypass the name index
//      and go straight to the wrapper;
//    - a name whose data contains a ':' (a drive-letter / absolute path) or
//      starts with the two-backslash UNC literal at 0x1BF7650 (L"\\\\",
//      i.e. "\\server\share") also goes to the wrapper;
//    - otherwise the +0x38 name index is searched under the +8 critical
//      section: GetWideStringHash(name), then VfsNameKeyLowerBound over the
//      sorted {hash, key} vector (the original builds the two range
//      iterators through the container-proxy helpers sub_5B2800 / sub_5B2820
//      and compares them through sub_5B2A50 / sub_5B29F0 -- modelled here
//      with the plain begin / end pointers, as VirtualFileSystemResolveEntry
//      does).  On a hash match the key is split the way
//      VirtualFileSystemReindexArchives built it (`key & 0xFFF` = the owning
//      archive's index into the +0x20 archive vector, bounds-checked with
//      the VfsDiv36 magic divide; `key >> 12` = that archive's manifest
//      record position) and the archive's vt[3] (Win32FileSystemHashResolve)
//      is dispatched with (the out slot, the record position, the mode).
//
//  Refcounts: the vt[3] result is folded through VfsEntryAssign + an
//  immediate Release (a cancelling pair), then the local is handed to the
//  out slot through VfsEntryTakeFromSlot (store + AddRef) followed by the
//  local Release -- *out ends up owning exactly one reference, and a miss
//  leaves it null.  The critical section is entered at the top and left by
//  the original's first guard-release copy (sub_1A22440, the same body as
//  CsGuardRelease) BEFORE the final out-slot store; the second CsGuardRelease
//  (sub_1A22460) then finds the guard flag clear and is a no-op.
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  _wcscspn / _wcsstr / CreateFileSystemWrapper / GetWideStringHash /
//  VfsNameKeyLowerBound / the container-proxy helpers / VfsEntryAssign,
//  the high-VA IAT slots and the indirect vt[3] / vt[4] dispatches).
static long __stdcall VirtualFileSystemOpen(void *self, void **out,
                                            F3WString *name, int mode)
{
    if (mode == 0 || mode == 2 || mode == 5)
        return VirtualFileSystemOpenViaWin32Wrapper(out, name, mode);

    const wchar_t *str = F3WStringData(name);
    if (str != 0 && str[wcscspn(str, L":")] != 0)
        return VirtualFileSystemOpenViaWin32Wrapper(out, name, mode);
    // The original compares the wcsstr result against the string itself, so
    // the needle is the original's 0x1BF7650 literal -- TWO backslashes
    // (5C 00 5C 00 00 00), a "\\server\share" UNC prefix.  (A single
    // leading backslash, "\foo", does NOT match and stays on the name-index
    // path.)  The null-data case is unreachable -- F3WString always carries a
    // valid data pointer -- and the original would fault reading the word at
    // address 0 there.
    if (str == 0 || wcsstr(str, L"\\\\") == str)
        return VirtualFileSystemOpenViaWin32Wrapper(out, name, mode);

    // the VFS name-index lookup under the +8 critical section
    LPCRITICAL_SECTION cs = (LPCRITICAL_SECTION)((char *)self + 8);
    EnterCriticalSection(cs);

    if (((BYTE *)self)[0x50] == 0)
        (void)VirtualFileSystemRebuildNodeMap(self);

    unsigned int hash = (unsigned int)GetWideStringHash(name);
    VfsEntryVector *nameIndex = (VfsEntryVector *)((char *)self + 0x38);
    const VfsNameKey *hit = (const VfsNameKey *)VfsNameKeyLowerBound(
        nameIndex->begin, nameIndex->end, hash);
    void *entry = 0;                       // the local result slot (var_14)

    if (hit != (const VfsNameKey *)nameIndex->end &&
        (unsigned int)hit->hash == hash)
    {
        int key = hit->key;
        VfsEntryVector *archives = (VfsEntryVector *)((char *)self + 0x20);
        unsigned int archiveIndex = (unsigned int)key & 0xFFFu;

        if (archiveIndex >=
            (unsigned int)VfsDiv36((int)((char *)archives->end -
                                         (char *)archives->begin)))
            F3InvalidParam();
        VfsArchiveEntry *archiveEntry =
            (VfsArchiveEntry *)((char *)archives->begin +
                                VFS_ENTRY_BYTES * archiveIndex);
        void *archive = archiveEntry->archive;
        void *hitSlot = 0;                 // the vt[3] out slot (var_34)

        ((long (__stdcall *)(void *, void **, int, int))F3_VT(archive)[3])(
            archive, &hitSlot, key >> 12, mode);
        VfsEntryAssign(&entry, &hitSlot);  // entry = hitSlot (+ AddRef)
        if (hitSlot != 0)
            ((void (WINAPI *)(void *))F3_VT(hitSlot)[2])(hitSlot);
    }

    LeaveCriticalSection(cs);

    // the final out-slot store happens OUTSIDE the critical section (the
    // original's first guard-release copy at 0x1A22440; the second
    // CsGuardRelease at 0x1A22460 then finds the flag clear -- a no-op).
    VfsEntryTakeFromSlot(out, &entry);     // *out = entry (+ AddRef)
    if (entry != 0)
        ((void (WINAPI *)(void *))F3_VT(entry)[2])(entry);
    return (long)out;
}


//  VirtualFileSystemCreateDirectory  (0x18AA770 - 0x18AA7BD, 77 bytes)  --
//  the LHVFS::CVirtualFileSystem vt[5] "create directory" method: directory
//  creation is always delegated to the process-wide CWin32FileSystem
//  wrapper (the VFS name index holds file records, no directories).
//
//  The original is a thiscall with three stack arguments (`retn 0Ch`):
//  (the out slot, the directory path, the mode); under the project's
//  "self is the first stdcall argument" vtable convention it is a
//  4-argument stdcall here.  The body never reads the object.  It either
//
//    - mode != 0 -- the wrapper cannot serve that create mode: the out
//      slot is cleared and returned;
//    - mode == 0 -- CreateFileSystemWrapper builds (or fetches) the
//      process-wide 48-byte CWin32FileSystem wrapper (which AddRefs it),
//      dispatches the wrapper's vt[5] (Win32FileSystemCreateDirectory,
//      sub_18AB770) with the same (out, path, 0), releases the wrapper's
//      extra reference through its vt[2], and returns the OUT SLOT pointer
//      (the original's EAX is the first stack argument, not the vt[5]
//      result).
//
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  CreateFileSystemWrapper and the indirect vt[5] / vt[2] dispatches).
static long __stdcall VirtualFileSystemCreateDirectory(void *self, void **out,
                                                       F3WString *path,
                                                       int mode)
{
    (void)self;
    if (mode != 0)
    {
        *out = 0;
        return (long)out;
    }

    void *wrapper = 0;
    CreateFileSystemWrapper(&wrapper);
    ((long (__stdcall *)(void *, void **, F3WString *, int))
        F3_VT(wrapper)[5])(wrapper, out, path, 0);
    if (wrapper != 0)
        ((void (WINAPI *)(void *))F3_VT(wrapper)[2])(wrapper);
    return (long)out;
}

//  VirtualFileSystemNameExists  (sub_18AA7C0, 0x18AA7C0 - 0x18AA926, 358
//  bytes)  -- the LHVFS::CVirtualFileSystem vt[12] (vtable offset 0x30 of
//  `??_7CVirtualFileSystem@LHVFS@@6B@` at 0x1BF7778; the very same 358 bytes
//  are also installed as the vt[12] of the NLHAudio::CFallbackVFS vtable at
//  0x1B6F390) "does this name exist" query: answer whether the VFS -- or,
//  for a drive-letter / absolute path, the process-wide Win32 file system --
//  serves the given wide name.
//
//  The original is a thiscall with one stack argument (`retn 4`): the name
//  F3WString; under the project's "self is the first stdcall argument"
//  vtable convention it is a 2-argument stdcall here.  It returns the bool
//  in AL (the original's setnz bl / mov al, bl).  Routing (the original's
//  order):
//
//    - a name whose data contains a ':' (a drive-letter / absolute path) --
//      CreateFileSystemWrapper builds (or fetches) the process-wide
//      CWin32FileSystem wrapper (which AddRefs it), dispatches the wrapper's
//      vt[4] (Win32FileSystemOpen, sub_18AB470) with (an out slot, the name,
//      mode 1 = read), tests the opened object for null, releases it through
//      its vt[2], releases the wrapper's extra reference through its vt[2],
//      and -- on a miss -- falls into the original's int 3 debugbreak trap
//      before returning false;
//    - otherwise the +0x38 name index is searched under the +8 critical
//      section: when the +0x50 "node map built" byte is clear run
//      VirtualFileSystemRebuildNodeMap, hash the name (GetWideStringHash)
//      and VfsNameKeyLowerBound the sorted {hash, key} vector -- the hit is
//      "the lower bound lies inside the live range AND its hash equals the
//      query hash" (the original wraps the lower bound in the MSVC
//      container-proxy iterator guards -- the cached-proxy identity and the
//      head->end bounds checks via __invalid_parameter_noinfo; modelled away
//      here with the plain begin / end pointers, exactly as
//      VirtualFileSystemOpen / VirtualFileSystemResolveEntry do).
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  _wcscspn / CreateFileSystemWrapper / EnterCriticalSection /
//  LeaveCriticalSection / VirtualFileSystemRebuildNodeMap /
//  GetWideStringHash / VfsNameKeyLowerBound, the high-VA L":" literal at
//  0x1BF7630 and the indirect vt[4] / vt[2] dispatches).
static bool __stdcall VirtualFileSystemNameExists(void *self, F3WString *name)
{
    const wchar_t *str = F3WStringData(name);
    if (str != 0 && str[wcscspn(str, L":")] != 0)
    {
        // drive-letter / absolute path -- ask the Win32 wrapper to open
        // the name read-only (mode 1) and test the opened object
        void *wrapper = 0;
        CreateFileSystemWrapper(&wrapper);
        void *opened = 0;
        ((long (__stdcall *)(void *, void **, F3WString *, int))
            F3_VT(wrapper)[4])(wrapper, &opened, name, 1);
        bool found = (opened != 0);
        if (opened != 0)
            ((void (WINAPI *)(void *))F3_VT(opened)[2])(opened);   // Release
        if (wrapper != 0)
            ((void (WINAPI *)(void *))F3_VT(wrapper)[2])(wrapper);
        if (!found)
            __debugbreak();                 // the original's int 3 trap
        return found;
    }

    // the VFS name-index lookup under the +8 critical section
    LPCRITICAL_SECTION cs = (LPCRITICAL_SECTION)((char *)self + 8);
    EnterCriticalSection(cs);

    if (((BYTE *)self)[0x50] == 0)
        (void)VirtualFileSystemRebuildNodeMap(self);

    unsigned int hash = (unsigned int)GetWideStringHash(name);
    VfsEntryVector *nameIndex = (VfsEntryVector *)((char *)self + 0x38);
    const VfsNameKey *hit = (const VfsNameKey *)VfsNameKeyLowerBound(
        nameIndex->begin, nameIndex->end, hash);
    bool found = (hit != (const VfsNameKey *)nameIndex->end &&
                  (unsigned int)hit->hash == hash);

    LeaveCriticalSection(cs);
    return found;
}

//  VirtualFileSystemGetFileList  (sub_18AA4C0, 0x18AA4C0 - 0x18AA6B1, 497
//  bytes)  -- the LHVFS::CVirtualFileSystem vt[6] "file list" method (shared
//  with the NLHAudio::CFallbackVFS vtable at 0x1B6F390 -- the same
//  IVirtualFileSystem interface method the CWin32FileSystem wrapper's vt[6]
//  twin, Win32FileSystemGetFileList sub_18AB010, mirrors): build a fresh
//  32-byte CFileManifest enumerating the VFS's +0x38 name index -- one
//  36-byte F3WString record per index entry, e1 = the entry's hash and
//  e2 = the entry's position -- and return it into the out slot.
//
//  The original is a thiscall with three stack arguments (`retn 0Ch`):
//  (the out slot, the mode, the flag); the mode argument is never read.
//  Under the project's "self is the first stdcall argument" vtable convention
//  it is a 4-argument stdcall here, and it always returns the OUT SLOT
//  pointer.  Routing (the original's order):
//
//    - flag bit 0 set -- the out slot is cleared and returned without
//      touching the object (the ReindexArchives vt[6] dispatch's
//      `name.len != 0 ? -1 : 2` flag takes this path for named archives);
//    - otherwise: enter the VFS's +8 critical section; when the +0x50
//      "node map built" byte is clear run VirtualFileSystemRebuildNodeMap,
//      and always set the +0x51 guard byte (AddArchive rejects new archives
//      while it is set);
//    - LHAlloc(32) + FileManifestCtor (sub_5AF390); AddRef the fresh
//      manifest through vt[1].  On an allocation / constructor failure the
//      record-vector owner degrades to the literal pointer 8 (the original's
//      `manifest + 8` over a null manifest) and the reserve / push calls run
//      against it -- the original's shape, kept;
//    - RecordVectorReserve (sub_5AF760) the manifest's +8 record-vector owner
//      for the name index's entry count, then walk the index's 8-byte
//      VfsNameKey entries (keeping the original's inline MSVC iterator debug
//      checks -- the cached proxy identity and bounds guards via
//      F3InvalidParam) and FileManifestPushRecord (sub_5AF900) one 36-byte
//      record per entry: the empty SSO string layout (cap 7 / len 0 / the +4
//      word 0, the +0 d0 word left as the original leaves it) with e1 = the
//      entry's hash and e2 = the entry's position; free the record's heap
//      buffer when cap >= 8 through the heap-table free slot (modelled as
//      LHFree -- dead, cap is always 7);
//    - leave the critical section, store the manifest in the out slot and
//      AddRef it through vt[1] + Release it through vt[2] -- the net-zero
//      pair leaves the constructor's reference as the caller's own -- and
//      return the out slot.
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  LHAlloc / EnterCriticalSection / LeaveCriticalSection /
//  VirtualFileSystemRebuildNodeMap / FileManifestCtor / RecordVectorReserve /
//  FileManifestPushRecord, the indirect vt[1] / vt[2] dispatches, and the
//  __security_cookie prologue).
static long __stdcall VirtualFileSystemGetFileList(void *self, void **out,
                                                   int mode, int flags)
{
    (void)mode;
    if ((flags & 1) != 0)
    {
        *out = 0;
        return (long)out;
    }

    LPCRITICAL_SECTION cs = (LPCRITICAL_SECTION)((char *)self + 8);
    EnterCriticalSection(cs);

    int rebuild = ((BYTE *)self)[0x50] == 0;
    ((BYTE *)self)[0x51] = 1;           // the +0x51 guard byte, always set
    if (rebuild)
        (void)VirtualFileSystemRebuildNodeMap(self);

    void *manifest = 0;
    void *m = LHAlloc(32);
    if (m != 0)
    {
        manifest = FileManifestCtor(m);             // sub_5AF390
        if (manifest != 0)
            ((void (WINAPI *)(void *))F3_VT(manifest)[1])(manifest);
    }
    // the record-vector owner: manifest + 8 -- the literal pointer 8 when the
    // manifest is null (the original's null-manifest degrade, kept)
    void *owner = (char *)manifest + 8;

    VfsEntryVector *nameIndex = (VfsEntryVector *)((char *)self + 0x38);
    RecordVectorReserve(owner,
        (unsigned int)(((int)nameIndex->end -
                        (int)nameIndex->begin) >> 3));

    void *proxy = nameIndex->node;      // cached before the loop (ebx)
    char *cursor = (char *)nameIndex->begin;
    for (;;)
    {
        DWORD end = (DWORD)nameIndex->end;
        if ((DWORD)nameIndex->begin > end)
            F3InvalidParam();
        if (proxy == 0 || proxy != nameIndex->node)
            F3InvalidParam();
        if (cursor == (char *)end)
            break;
        DWORD begin = (DWORD)nameIndex->begin;
        if (begin > end)
            F3InvalidParam();
        if (proxy == 0 || proxy != nameIndex->node)
            F3InvalidParam();
        int index = (int)(((DWORD)cursor - begin) >> 3);
        VfsEntryVector *head;
        if (proxy != 0)
            head = (VfsEntryVector *)*(void **)proxy;
        else
        {
            F3InvalidParam();
            head = 0;
        }
        if ((DWORD)cursor >= (DWORD)head->end)
            F3InvalidParam();

        int hash = *(int *)cursor;
        F3WString rec;                  // the empty SSO record (+0 d0 left
        rec.u.buf[0] = 0;               //   untouched, as in the original)
        rec.len = 0;
        rec.cap = 7;
        rec.e1 = hash;                  // the name-index entry's hash
        rec.e2 = index;                 // the entry's position
        FileManifestPushRecord(owner, &rec);
        if (rec.cap >= 8)
            LHFree((void *)rec.u.ptr);  // dead -- cap is always 7

        VfsEntryVector *head2;
        if (proxy != 0)
            head2 = (VfsEntryVector *)*(void **)proxy;
        else
        {
            F3InvalidParam();
            head2 = 0;
        }
        if ((DWORD)cursor >= (DWORD)head2->end)
            F3InvalidParam();
        cursor += 8;
    }

    LeaveCriticalSection(cs);

    *out = manifest;
    if (manifest != 0)
    {
        ((void (WINAPI *)(void *))F3_VT(manifest)[1])(manifest);   // AddRef
        ((void (WINAPI *)(void *))F3_VT(manifest)[2])(manifest);   // Release
    }
    return (long)out;
}


//  The arity-matched placeholder for the slots dispatched with stack
//  arguments.  It is no longer routed through by any slot -- sub_18AA4C0
//  (vt[6], the CVirtualFileSystem "file list" / manifest method) is now the
//  real VirtualFileSystemGetFileList above -- but it stays as the documented
//  reference for the 3-argument shape: a thiscall taking three stack
//  arguments (`retn 0Ch`) needs a slot that cleans 12 bytes too, so under
//  the project's "self is the first stdcall argument" vtable convention a
//  call through it must clean 12 bytes as well -- routing it through the
//  zero-argument F3VfsStub above instead would leave those 12 bytes on the
//  stack and drift every later frame read (the same trap F3CallVtable's
//  prototype documents).
static long __stdcall F3VfsStub3(void *self, void *a1, void *a2, void *a3)
{
    (void)self; (void)a1; (void)a2; (void)a3;
    return 0;
}

//  VirtualFileSystemClearOutSlot  (sub_18A9870, 0x18A9870 - 0x18A987D, 13
//  bytes)  -- the LHVFS::CVirtualFileSystem vt[7] (vtable offset 0x1C of
//  `??_7CVirtualFileSystem@LHVFS@@6B@` at 0x1BF7778) / NLHAudio::CFallbackVFS
//  vt[7] (0x1B6F390) "clear the out slot" method.
//
//  The original body is the three instructions
//      mov     eax, [esp+arg_0]     ; 8B 44 24 04
//      mov     dword ptr [eax], 0   ; C7 00 00 00 00 00
//      retn    8                    ; C2 08 00
//  i.e. a thiscall over ECX that never reads `this`, takes TWO stack
//  arguments and cleans all 8 of them, stores 0 into the first stack
//  argument (the caller's out slot) and returns that out-slot pointer in EAX.
//  It is byte-for-byte the same 13 bytes as the two sibling slot-0x1C
//  implementations already named in this project --
//  `Win32FileSystemClearOutSlot` (0x18AAB50, engine/gamemain_filesys.cpp, the
//  LHVFS::CWin32FileSystem vt[7]) and sub_180A040 (the LHVFS::
//  CManifestFileSystem vt[7], `ManifestFileSystemGetNull2` here in the
//  project) -- so the whole LHVFS IFileSystem/IVirtualFileSystem family
//  answers slot 0x1C with "zero the out slot and hand it back".
//
//  [BYTE-IDENTICAL] no E8 call / no E9 jmp / no 0F 8x long conditional / no
//  high-VA global or IAT ref -- the body is the original's exact instruction
//  sequence, emitted as naked asm so the 13 emitted bytes match the original
//  exactly (the same treatment Win32FileSystemClearOutSlot gets).
//
//  Vtable wiring: F3VirtualFileSystemVtable[7] now carries the real body, in
//  place of the arity placeholder F3VfsStub1 (an object-first `return 0`,
//  `retn 4`) that crash #38 introduced.  That crash was an arity trap: the
//  vt[7] dispatches in this build (BankEntrySize and the BankFileSystemOpen /
//  Bink stream-length guards) push the object as a single stdcall argument and
//  expect the callee to clean 4, so a zero-argument F3VfsStub left those 4
//  bytes on the stack and shifted every later frame read (the same trap
//  F3VfsStub3 documents for the 3-argument slots) -- the BankFileSystemOpen
//  guard re-reads its cached out slot from [esp+2Ch] right after the vt[7]
//  call, and with the drift that load picked up the adjacent zeroed frame slot
//  instead and the `*out = 0` store faulted on a null pointer (crash #38, the
//  streaming manager as the bank-open entry on the AnimsBankMount /
//  SpeechCallback path).
//
//  Residual arity note (kept, not hidden): offset 0x1C is shared by two
//  different interfaces.  The original's own vt[7] call sites -- the
//  bank-entry "size" guards, e.g. 0x1805997 in BankFileSystemOpen (sub_1805950)
//  -- push NO stack arguments and read the 64-bit result out of EDX:EAX, while
//  sub_18A9870 itself is the 2-argument `retn 8` out-slot clear above.  Under
//  the project's "self is the first stdcall argument" convention the slot-7
//  dispatchers push one argument, so a call through this slot pops 4 bytes
//  more than the dispatcher pushed; the object itself then plays the role of
//  the out slot the original zeroes.  The engine test still reports
//  GAME_THREAD_OK with the real body installed.
static __declspec(naked) void *VirtualFileSystemClearOutSlot(void *out)
{
    __asm
    {
        mov     eax, [esp+4]
        mov     dword ptr [eax], 0
        retn    8
    }
}

//  VirtualFileSystemDtor  (0x18A9890 - 0x18A98E6)  -- the complete-object
//  destructor of the 88-byte LHVFS::CVirtualFileSystem (thiscall, no stack
//  argument, plain `retn`).  Re-stores the 0x1BF7778 CVirtualFileSystem
//  vftable, frees the +0x38 name-index vector's begin buffer (+0x44) when
//  set, clears its begin / end / capEnd triple and frees the index node's
//  proxy block (+0x38), destroys the +0x20 archives vector through
//  VfsEntryVectorDestroy (which destroys every entry's name and releases
//  its archive handle), deletes the +8 critical section and finally
//  installs the 0x1BF77B4 CAddRelQueryImp<IVirtualFileSystem,...> vftable.
//  Shared: the CFallbackVFS destructor at 0x145EC70 tail-jumps here
//  (0x145EC85) and sub_145EFD0 calls it at 0x145EFE4.
//  [NOT byte-identical] placement-dependent (the E8 relative calls to
//  VfsEntryVectorDestroy / DeleteCriticalSection, the high-VA heap-table
//  free slot via LHFree and the two high-VA vftable constants).
static void VirtualFileSystemDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0x1BF7778;                        // &CVirtualFileSystem::vftable
    if (o[0x44 / 4] != 0)
        LHFree((void *)o[0x44 / 4]);         // the name-index begin buffer
    {
        void *indexNode = (void *)o[0x38 / 4];   // the name-index node proxy
        o[0x44 / 4] = 0;
        o[0x48 / 4] = 0;
        o[0x4C / 4] = 0;
        LHFree(indexNode);
    }
    VfsEntryVectorDestroy((VfsEntryVector *)((char *)obj + 0x20));
    DeleteCriticalSection((LPCRITICAL_SECTION)((char *)obj + 8));
    o[0] = 0x1BF77B4;   // &CAddRelQueryImp<IVirtualFileSystem,...>::vftable
}


//  VirtualFileSystemDeletingDtor  (0x5B2330 - 0x5B2353)  -- the vt[13]
//  scalar deleting destructor (the original is a thiscall + `retn 4` with
//  the free flag on the stack): run the complete-object dtor
//  VirtualFileSystemDtor, then free the object itself through the heap
//  ([dword_2075B24+0x10], LHFree here) when the flag's bit 0 is set, and
//  return the object.  F3VfsRelease dispatches it as vt[2] -> vt[13]
//  (obj, 1) at refcount zero; the project's vtable convention passes
//  `self` as the first stdcall argument, so the slot is arity-matched
//  stdcall here.
//  [NOT byte-identical] placement-dependent (the E8 relative call to
//  VirtualFileSystemDtor and the high-VA heap-table global).
static void *WINAPI VirtualFileSystemDeletingDtor(void *self, int flag)
{
    VirtualFileSystemDtor(self);
    if (flag & 1)
        LHFree(self);
    return self;
}

// The two IIDs the CVirtualFileSystem vt[0] QueryInterface accepts, kept at
// their original addresses: 0x1BF7604 the IUnknown IID and 0x1BF77EC the
// LHVFS::IVirtualFileSystem IID (the interface the
// CAddRelQueryImp<IVirtualFileSystem,...> COM base composes -- the same
// vt[0] body the NLHAudio::CFallbackVFS vtable at 0x1B6F390 and the
// CAddRelQueryImp vtable at 0x1BF77B4 share).
static const IID g_riid_vfs_iunknown = { 0, 0, 0,
    { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };    // 0x1BF7604
static const IID g_riid_vfs_ivirtualfilesystem = { 0xD329FCF3, 0x72C3,
    0x426A, { 0x9E, 0xD3, 0xC5, 0x67, 0xA4, 0x2A, 0xE7, 0x7D } };  // 0x1BF77EC


//  VirtualFileSystemQueryInterface  (0x5B2470 - 0x5B24DC)  -- the
//  LHVFS::CVirtualFileSystem vt[0] QueryInterface (also the vt[0] body the
//  NLHAudio::CFallbackVFS vtable at 0x1B6F390 and the
//  CAddRelQueryImp<IVirtualFileSystem,...> vtable at 0x1BF77B4 carry).
//  stdcall, three stack arguments (self / riid / ppv), `retn 0Ch`.  If riid
//  matches either accepted IID (the IUnknown IID 0x1BF7604 or the
//  IVirtualFileSystem IID 0x1BF77EC), *ppv is set to the object, the
//  object's vtable[1] (AddRef) is dispatched, and S_OK (0) is returned;
//  otherwise *ppv is cleared and 0x80004002 (E_NOINTERFACE) is returned.
//  The original has no ppv-null check and compares the IIDs word-wise
//  through the 16-byte compare sub_5AE060.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls to the IID compare + the
//  indirect AddRef dispatch through the object's vtable + the high-VA IID
//  globals).
static long __stdcall VirtualFileSystemQueryInterface(void *obj,
                                                      const void *riid,
                                                      void **ppv)
{
    if (memcmp(riid, &g_riid_vfs_iunknown, sizeof(IID)) != 0 &&
        memcmp(riid, &g_riid_vfs_ivirtualfilesystem, sizeof(IID)) != 0)
    {
        *ppv = 0;
        return (long)0x80004002;   // E_NOINTERFACE
    }
    *ppv = obj;
    ((void (WINAPI *)(void *))F3_VT(obj)[1])(obj);   // AddRef (vtable[1])
    return 0;                                         // S_OK
}


//  VirtualFileSystemResetRootPath  (0x5B2190 - 0x5B21BD, 45 bytes)  -- the
//  LHVFS::CVirtualFileSystem vt[8] (vtable offset 0x20 of
//  `??_7CVirtualFileSystem@LHVFS@@6B@` at 0x1BF7778; the very same 45 bytes
//  are also installed as the vt[8] of the NLHAudio::CFallbackVFS vtable at
//  0x1B6F390): reset the object's embedded SSO wide path string to the
//  virtual root L"/" and hand the string back.
//
//  The original body is
//      push    esi
//      mov     esi, [esp+4+arg_0]      ; the string / the object
//      push    1                       ; the 1-wchar length
//      xor     eax, eax
//      mov     dword ptr [esi+18h], 7  ; cap = 7  (SSO)
//      mov     dword ptr [esi+14h], 0  ; len = 0
//      push    1BF76FCh                ; L"/"
//      mov     ecx, esi
//      mov     [esi+4], ax             ; the SSO buffer's first wchar = 0
//      call    sub_435C10              ; F3WStringAssign
//      mov     eax, esi
//      pop     esi
//      retn    4
//  i.e. a `retn 4` STACK-ARGUMENT function, not a true thiscall -- ECX is
//  loaded FROM the argument -- and it never reads the incoming `this`: the
//  single argument is both the 36-byte F3WString and the returned pointer.
//  Under the project's "self is the first stdcall argument" vtable
//  convention that is a plain one-argument stdcall here.
//
//  Slot 0x20 is the LHVFS family's "file-system path / name" method, and
//  this is a three-way body twin: `Win32FileSystemGetPath` (0x5AF5E0,
//  engine/gamemain_filesys.cpp -- the LHVFS::CWin32FileSystem vt[8], which
//  copies the wrapper's own embedded root path in),
//  `ManifestFileSystemResetName` (0x180A8A0, engine/gamemain_filesys.cpp --
//  the LHVFS::CManifestFileSystem vt[8], instruction-for-instruction this
//  body over the 8-wchar L"MANIFEST" literal) and this one, the
//  CVirtualFileSystem / CFallbackVFS twin over the 1-wchar L"/" root
//  literal.  All three reset (cap 7 / len 0 / SSO NUL) and then
//  F3WStringAssign the literal in; the slot-9 constant-1 query (sub_5AF450,
//  `ManifestFileSystemAlwaysOne`) is the other shared LHVFS twin.
//
//  Over the 88-byte CVirtualFileSystem the string's +0x04 / +0x14 / +0x18 /
//  +0x1C / +0x20 fields land on the refcount word, the +8 critical
//  section's OwningThread / LockSemaphore / SpinCount words and the +0x20
//  archive-list head's first word -- the same member-overlap / heap-slop
//  idiom `ManifestFileSystemResetName` documents over its 20-byte block.
//  The overlap stays inert in this build: no `call [reg+20h]` / vtable
//  index-8 dispatch site in the image reaches this slot.
//
//  [NOT byte-identical] placement-dependent (the E8 relative call into
//  F3WStringAssign at 0x435C10 -- the original's rel32 is 0xFFE83A59 from
//  0x5B21B7 -- plus the high-VA 0x1BF76FC L"/" literal ref).
static void *WINAPI VirtualFileSystemResetRootPath(void *obj)
{
    F3WString *path = (F3WString *)obj;
    path->cap = 7;                      // +0x18 (SSO capacity)
    path->len = 0;                      // +0x14
    path->u.buf[0] = 0;                 // +0x04 (the SSO buffer's NUL)
    F3WStringAssign(path, L"/", 1);
    return obj;
}


static const void *F3VirtualFileSystemVtable[] = {
    (const void *)VirtualFileSystemQueryInterface,  // 0 -- QueryInterface (sub_5B2470)
    (const void *)F3VfsAddRef,      //  1 -- AddRef (sub_5B23D0)
    (const void *)F3VfsRelease,     //  2 -- Release (sub_5B2410)
    //  3 -- sub_18AA6C0, VirtualFileSystemResolveEntry: the name-index entry
    // resolve.  Arity-matched like F3VfsStub3 below: the original is a
    // thiscall taking three stack arguments (`retn 0Ch`), so the slot must
    // clean 12 bytes too.
    (const void *)VirtualFileSystemResolveEntry,
    // 4 -- sub_18AA930, VirtualFileSystemOpen: the name-index open.
    // Arity-matched: the original is a thiscall taking three stack arguments
    // (`retn 0Ch`), so the slot must clean 12 bytes too (the F3VfsStub3
    // trap).  Reached with the streaming manager as the entry once the dir
    // handle reassignment (the InitFrontendData v38 = v19 step) landed.
    (const void *)VirtualFileSystemOpen,   //  4 -- VirtualFileSystemOpen (sub_18AA930)
    //  5 -- VirtualFileSystemCreateDirectory (sub_18AA770): the wrapper-
    // delegated directory create.  Arity-matched: the original is a
    // thiscall taking three stack arguments (`retn 0Ch`), so the slot must
    // clean 12 bytes too (the F3VfsStub3 trap).
    (const void *)VirtualFileSystemCreateDirectory,
    //  6 -- VirtualFileSystemGetFileList (sub_18AA4C0): the name-index file
    // manifest.  Arity-matched: the original is a thiscall taking three
    // stack arguments (`retn 0Ch`), so the slot must clean 12 bytes too (the
    // F3VfsStub3 trap).
    (const void *)VirtualFileSystemGetFileList,
    //  7 -- VirtualFileSystemClearOutSlot (sub_18A9870): the vt[7] out-slot
    // clear (byte-identical to the CWin32FileSystem / CManifestFileSystem
    // slot-0x1C twins).  The BankEntrySize / BankFileSystemOpen-guard vt[7]
    // dispatches push the object as their single stdcall argument, so the
    // object itself plays the out slot the original zeroes.
    (const void *)VirtualFileSystemClearOutSlot,
    //  8 -- VirtualFileSystemResetRootPath (sub_5B2190): reset the
    // embedded wide path string to the virtual root L"/" (the vt[8]
    // "file-system path" slot, the CVirtualFileSystem / CFallbackVFS twin
    // of Win32FileSystemGetPath / ManifestFileSystemResetName).
    // Arity-matched: the original is a `retn 4` one-argument function.
    (const void *)VirtualFileSystemResetRootPath,
    (const void *)F3VfsStub,        //  9 -- sub_5AF450  [STUB]
    (const void *)VirtualFileSystemAddArchive,  // 10 -- AddArchive (sub_18AA190)
    // 11 -- VirtualFileSystemRemoveArchive (sub_18A99A0): the archive
    // un-registration.  Arity-matched: the original is a thiscall taking
    // one stack argument (`retn 4`), so the slot cleans 4 bytes too.
    (const void *)VirtualFileSystemRemoveArchive,
    // 12 -- VirtualFileSystemNameExists (sub_18AA7C0): the name-existence
    // query.  Arity-matched: the original is a thiscall taking one stack
    // argument (`retn 4`), so the slot takes the name as its second stdcall
    // argument and cleans it (the F3VfsStub3 trap).
    (const void *)VirtualFileSystemNameExists,
    // 13 -- VirtualFileSystemDeletingDtor (sub_5B2330): the scalar deleting
    // destructor.  Arity-matched: the original is a thiscall taking one
    // stack argument (`retn 4`), so the slot takes the flag as its second
    // stdcall argument and cleans it.
    (const void *)VirtualFileSystemDeletingDtor
};


// VirtualFileSystemCtor  (0x18A98F0 - 0x18A9961)  -- construct the 88-byte
//  LHVFS::CVirtualFileSystem object (thiscall in ECX).  Installs the
//  CAddRelQueryImp / CVirtualFileSystem vtables, initialises the critical
//  section at +8, and builds the two 20-byte intrusive list heads at +0x20 /
//  +0x38 (each with a 4-byte heap back-pointer).  Returns this.
extern void *VirtualFileSystemCtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    BYTE  *b = (BYTE *)obj;
    o[0] = 0x1BF77B4;   // &LHCOMUtils::CAddRelQueryImp<IVirtualFileSystem,...>::vftable
    o[1] = 0;
    InitializeCriticalSection((LPCRITICAL_SECTION)((char *)obj + 8));
    o[0] = (DWORD)F3VirtualFileSystemVtable;   // the CVirtualFileSystem vftable (0x1BF7778)
    DWORD *n1 = (DWORD *)((char *)obj + 0x20);
    void *h1 = LHAlloc(4); if (h1 != 0) *(void **)h1 = n1;
    n1[0x00 / 4] = (DWORD)h1;
    n1[0x0C / 4] = 0; n1[0x10 / 4] = 0; n1[0x14 / 4] = 0;
    DWORD *n2 = (DWORD *)((char *)obj + 0x38);
    void *h2 = LHAlloc(4); if (h2 != 0) *(void **)h2 = n2;
    n2[0x00 / 4] = (DWORD)h2;
    n2[0x0C / 4] = 0; n2[0x10 / 4] = 0; n2[0x14 / 4] = 0;
    b[0x51] = 0;
    b[0x50] = 1;
    return obj;
}


// CreateFallbackVfs  (0x145EF80 - 0x145EFC8)  -- allocate (LHAlloc 88) and
//  construct the NLHAudio::CFallbackVFS object, storing its pointer at *out.
//  Sets the +0x54 slot to archiveObj (taking a reference: vtable slot 1 on
//  archiveObj when non-null), then takes a reference on the new object
//  (vtable slot 1).  Returns out.
extern void *CreateFallbackVfs(void *out, DWORD archiveObj)
{
    void *obj = LHAlloc(0x58);   // 88
    if (obj != 0) {
        VirtualFileSystemCtor(obj);                       // 0x18A98F0
        *(void **)obj = (void *)0x1B6F390;                // &NLHAudio::CFallbackVFS::vftable
        *(DWORD *)((char *)obj + 0x54) = archiveObj;
        if (archiveObj != 0) F3CallVtable((void *)archiveObj, 1);
    }
    *(void **)out = obj;
    if (obj != 0) F3CallVtable(obj, 1);
    return out;
}


//  VfsComponentMapCtor  (0x14B2460 - 0x14B24BD)  -- thiscall.  Builds the
//  48-byte (0x30) NFramework component map (the wrapper built by
//  VfsRefCountCtor): four intrusive CMaps at 12-byte stride --
//  CRegisteredSourceProgramComponent (+0x00), CRegisteredEffectProgramComponent
//  (+0x0C), and two CTableLookupEntry maps (+0x18 / +0x24) -- each: CBase vtable,
//  CMapBaseCtor, CMap vtable (overwriting the CBase vtable).  Returns obj.
//  [NOT byte-identical] four relative E8 calls (CMapBaseCtor) plus the six
//  high-VA CBase/CMap vftables (0x1B7229C / 0x1B7234C / 0x1B722C8 / 0x1B72378 /
//  0x1B722F4 / 0x1B723A4).
extern void *CMapBaseCtor(void *obj);

static void *VfsComponentMapCtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0x1B7229C;                       // CBase<RegisteredSourceProgramComponent> vftable
    CMapBaseCtor((void *)((char *)obj + 4));// 0x150C5A0
    o[0] = 0x1B7234C;                       // CMap<RegisteredSourceProgramComponent> vftable
    o[3] = 0x1B722C8;                       // CBase<RegisteredEffectProgramComponent> vftable
    CMapBaseCtor((void *)((char *)obj + 0x0C + 4));   // 0x150C5A0
    o[3] = 0x1B72378;                       // CMap<RegisteredEffectProgramComponent> vftable
    o[6] = 0x1B722F4;                       // CBase<TableLookupEntry> vftable
    CMapBaseCtor((void *)((char *)obj + 0x18 + 4));   // 0x150C5A0
    o[6] = 0x1B723A4;                       // CMap<TableLookupEntry> vftable
    o[9] = 0x1B722F4;                       // CBase<TableLookupEntry> vftable
    CMapBaseCtor((void *)((char *)obj + 0x24 + 4));   // 0x150C5A0
    o[9] = 0x1B723A4;                       // CMap<TableLookupEntry> vftable
    return obj;
}


// VfsRefCountCtor  (0x146DEC0 - 0x146DEEC)  -- construct the 4-byte VFS
//  refcount wrapper (thiscall in ECX): *this = 0, then LHAlloc(48) and build
//  the component map (VfsComponentMapCtor) into the slot (0 on failure).
extern void *VfsRefCountCtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0;
    void *mem = LHAlloc(0x30);   // 48
    o[0] = (mem != 0) ? (DWORD)VfsComponentMapCtor(mem) : 0;
    return obj;
}


// ============================================================
//  InitVirtualFileSystem  (0x1460650 - 0x1460701)  -- the LHVFS audio
//  virtual-filesystem bring-up that CreateVirtualFilesystem runs after the
//  fallback VFS is published (reached only when the descriptor's +0x00 archive
//  slot is non-null).  It is a one-time (g_byte_1DDC828) chain that, in order:
//    1. brings up the 7-thread worker pool       (VfsWorkerPoolInit,        0x1476B50)
//    2. initialises the small allocation cache   (VfsAllocCacheInit,        0x14743F0)
//    3. identity-probes the descriptor cache     (VfsAllocCacheIdentity,    0x146D870,
//       + the concurrency reader-writer-lock init, VfsCacheQueryInit        0x146D8E0 -> 0x14972C0)
//    4. builds the audio process delegate        (AudioProcessDelegateInit, 0x147A750)
//    5. runs the two provider capability queries (VfsQueryProviderPair,     0x1477990)
//    6. allocates + builds the 16-byte CProcessDelegateThiscall object into
//       g_dword_1DDC820, builds the 80/4096 main allocation cache into
//       g_unk_1DDC830, and registers the {vtable, VfsGetQueryTable} pair with
//       worker slot 0 (VfsWorkerCallbackRegister,                          0x1476D00)
//  returning 1 (success) only when every step succeeds; 0 otherwise (and on a
//  repeat call, g_byte_1DDC828 already set).  desc[1]/desc[2] (the descriptor's
//  +0x04/+0x08) are the worker count / ideal-processor affinity.
//
//  [NOT byte-identical] placement-dependent: ten relative E8 calls (the worker-
//  pool / allocation-cache / process-delegate / provider-query / query-table
//  subsystem callees + the LHAlloc IAT thunk) and the high-VA globals
//  g_byte_1DDC828 / g_dword_1DDC820 / g_unk_1DDC830 / g_off_1D6A80C.
//
//  The deep leaves of the audio/VFS subsystem (the engine fader CMap, the
//  provider buffer allocation, the query-table build / drain, the worker
//  add-callback) are documented stubs returning their fresh-state success
//  values, matching the original's happy path when given a valid VFS descriptor.

// ---- audio/VFS bring-up globals (original BSS addresses kept) ----
extern const DWORD kCProcessDelegateThiscallVftable = 0x01B6FCC0;  // ??_7 CProcessDelegateThiscall<CEngine>::`vftable'

extern const DWORD kCProcessDelegateStaticVftable   = 0x01B6F768;  // ??_7 CProcessDelegateStatic::`vftable'


extern F3SharedBuffer *g_dword_1DDC818 = 0;   // 0x1DDC818: the audio mastering-profile path slot

extern F3SharedBuffer *g_dword_1DDC81C = 0;   // 0x1DDC81C: the GAME path slot (the ApplyMasteringProfile path)

extern BYTE  g_byte_1DDC828 = 0;              // 0x1DDC828: InitVirtualFileSystem done flag

extern DWORD g_dword_1DDC820 = 0;             // 0x1DDC820: the CProcessDelegateThiscall object (16 bytes)

extern DWORD g_dword_1DDC824 = 0;             // 0x1DDC824: query-table mode (2 = drain)

extern DWORD g_off_1D6A80C[2] = { kCProcessDelegateStaticVftable, 0 };  // 0x1D6A80C: {vtable, VfsGetQueryTable}

extern DWORD g_off_1D6E9C8[2] = { kCProcessDelegateStaticVftable, 0 };  // 0x1D6E9C8: {vtable, AudioProcessDelegateTick}

extern BYTE  g_byte_1DDCF28 = 0;              // 0x1DDCF28: slot-1 callback registered flag

extern DWORD g_dword_1DDCF2C = 0;             // 0x1DDCF2C: slot-1 callback pair value

extern BYTE  g_unk_1DDCF30 = 0;               // 0x1DDCF30: slot-1 callback pair (address taken)

extern BYTE  g_byte_1DDCFB0 = 0;              // 0x1DDCFB0: slot-2 callback registered flag

extern DWORD g_dword_1DDCFB4 = 0;             // 0x1DDCFB4: slot-2 callback pair value

extern BYTE  g_unk_1DDCFB8 = 0;               // 0x1DDCFB8: slot-2 callback pair (address taken)

extern __declspec(align(8)) BYTE g_unk_1DDCF00[0x20] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};  // 0x1DDCF00: the second 0x20-byte audio queue control block (all 0xFF = empty; 8-byte aligned for the 64-bit CAS)

extern __declspec(align(8)) BYTE g_unk_1DDCF88[0x20] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};  // 0x1DDCF88: the first 0x20-byte audio queue control block (all 0xFF = empty; 8-byte aligned for the 64-bit CAS)

extern __declspec(align(8)) BYTE g_unk_1DDCF40[0x20] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};  // 0x1DDCF40: the +0x20-slot audio queue control block used by AudioQueueNoDispatchInsert (all 0xFF = empty; 8-byte aligned for the 64-bit CAS)

extern __declspec(align(8)) BYTE g_unk_1DDCED8[0x20] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};  // 0x1DDCED8: the +0x00-slot audio queue control block used by AudioQueueInsertStep (all 0xFF = empty; 8-byte aligned for the 64-bit CAS)


// worker-pool / allocation-cache state (BSS, zero-initialised here)
static BYTE  g_byte_1DDC9C0 = 0;              // 0x1DDC9C0: worker pool initialised

static BYTE  g_byte_1DDC9C1 = 0;              // 0x1DDC9C1: worker pool high-bit

static DWORD g_dword_1DDCB50 = 0;             // 0x1DDCB50: pool worker count (desc[1])

static DWORD g_unk_1DDCB38[7 * 9];            // 0x1DDCB38: the seven 36-byte worker objects

static DWORD g_dword_1DDC9C8[7 * 7];          // 0x1DDC9C8: per-worker callback-list head

static DWORD g_dword_1DDC9DC[7 * 7];          // 0x1DDC9DC: per-worker callback-list data

static BYTE  g_byte_1DDC94C = 0;              // 0x1DDC94C: small (48/2048) allocation-cache init flag

static BYTE  g_unk_1DDC950[28];               // 0x1DDC950: the 48/2048 allocation-cache object

extern DWORD g_dword_1DDCCD0 = 0;             // 0x1DDCCD0: the audio-engine object (340 bytes)

static BYTE  g_unk_1DDCC40[72];               // 0x1DDCC40: provider query cache #1

static BYTE  g_unk_1DDCC88[72];               // 0x1DDCC88: provider query cache #2

extern DWORD g_dword_1DDCD74 = 0;             // 0x1DDCD74: the concurrency reader-writer-lock object

extern DWORD g_dword_1DDCCD8 = 0xffffffff;   // 0x1DDCCD8: the concurrency RW-lock critical-section source object (initialized at startup; 0xffffffff placeholder in the file image)

extern DWORD g_dword_1DDCD34 = 0;             // 0x1DDCD34: the commit-command counter (incremented by CommitCommand)

extern BYTE  g_byte_1DDCCE0 = 0;              // 0x1DDCCE0: the SetProcessedCommitNumber gate flag

extern BYTE  g_unk_1DDCCE8[28] = {0};// 0x1DDCCE8: the audio-comms command-wrapper allocation cache object (28 bytes)

extern const DWORD kCSetProcessedCommitNumberVftable = 0x01B71390;  // ??_7 CSetProcessedCommitNumber::`vftable'

extern const DWORD kCCommitCommandVftable     = 0x01B71450;  // ??_7 CCommitCommand::`vftable'

static const DWORD kCInitializeXAudio2SystemAtExitVftable = 0x01B711A0;  // ??_7 CInitializeXAudio2System@?1??InitializeXAudio2System@NComms@NMixer@NLHAudio@@YAXXZ@6B@ (NMixer CInitializeXAudio2System vftable)

static const DWORD kCShutdownXAudio2SystemAtExitVftable  = 0x01B711B0;  // ??_7 CShutdownXAudio2System@?1??ShutdownXAudio2System@NComms@NMixer@NLHAudio@@YAXXZ@6B@ (NMixer CShutdownXAudio2System vftable)


// GetVfsDesc  (0x145DAF0 - 0x145DAF5)  -- return the global 80-byte VFS descriptor.
extern DWORD *GetVfsDesc(void) { return g_dword_1D6A720; }


// VfsWorkerStartThread  (0x18C58F0 - 0x18C5929)  -- the worker thread entry
//  (__stdcall, retn 4): the worker object's own entry function (the vtable
//  slot 1 entry at [[obj] + 4]) is called thiscall with the object as ECX;
//  its result is returned to the OS.  Then the +0x0C state byte is set to 2,
//  the +0x04 thread handle is closed if not -1, the handle slot is reset to
//  -1 and the +0x08 thread id to 0.  [NOT byte-identical] placement-dependent
//  (indirect thiscall through [[obj] + 4] + the CloseHandle IAT thunk).
static int __stdcall VfsWorkerStartThread(void *obj)
{
    DWORD *o = (DWORD *)obj;
    int v1 = ((int (__thiscall *)(void *))((DWORD *)o[0])[1])(obj);
    HANDLE h = (HANDLE)o[0x04 / 4];
    o[0x0C / 4] = 2;
    if (h != (HANDLE)-1)
        CloseHandle(h);
    o[0x04 / 4] = (DWORD)-1;
    o[0x08 / 4] = 0;
    return v1;
}


// VfsWorkerSpawnThread  (0x18C59D0 - 0x18C5A0E)  -- spawn one worker thread:
//  when the +0x04 handle slot still holds -1 (the thread is not spawned),
//  StartThread via CreateThread (CREATE_SUSPENDED 4, the +0x10 stack size, the
//  +0x08 thread-id out slot, lpStartAddress = VfsWorkerStartThread,
//  lpParameter = the worker object), stores the handle back at +0x04, and on
//  success ResumeThread (resuming the suspended thread) returns 1; otherwise
//  resets the +0x04 slot to -1 and returns 0.  A handle other than -1 means
//  the thread is already spawned (returns 0 without spawning).  [NOT
//  byte-identical] placement-dependent (CreateThread / ResumeThread IAT
//  thunks).
static int VfsWorkerSpawnThread(void *obj)
{
    DWORD *o = (DWORD *)obj;
    if (o[0x04 / 4] == (DWORD)-1) {
        HANDLE thread = CreateThread(NULL, o[0x10 / 4],
            (LPTHREAD_START_ROUTINE)VfsWorkerStartThread, obj, 4,
            (DWORD *)&o[0x08 / 4]);
        o[0x04 / 4] = (DWORD)thread;
        if (thread != NULL && ResumeThread(thread) != -1)
            return 1;
        o[0x04 / 4] = (DWORD)-1;
    }
    return 0;
}


// VfsWorkerCtor  (0x18C5A60 - 0x18C5A89)  -- start one worker: if the +0x0C
//  state byte is already 1 (already spawned) return 0; otherwise mark it 1,
//  spawn the thread via VfsWorkerSpawnThread, and on failure reset the state
//  byte to 2 and return 0; otherwise return 1.  [NOT byte-identical]
//  placement-dependent (the relative E8 call to VfsWorkerSpawnThread).
static int VfsWorkerCtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    if (o[0x0C / 4] == 1) return 0;
    o[0x0C / 4] = 1;
    if (VfsWorkerSpawnThread(obj) == 0) {
        o[0x0C / 4] = 2;
        return 0;
    }
    return 1;
}


// VfsWorkerSetAffinity  (0x18C5970 - 0x18C597D)  -- SetThreadIdealProcessor on
//  the worker's +0x04 thread handle (0 pre-spawn), so this is a no-op here.
static DWORD VfsWorkerSetAffinity(void *obj, DWORD proc)
{
    DWORD *o = (DWORD *)obj;
    return SetThreadIdealProcessor((HANDLE)o[0x04 / 4], proc);
}


// VfsWorkerPoolInit  (0x1476B50 - 0x1476BA8)  -- bring up the 7-thread VFS
//  worker pool (one-time, g_byte_1DDC9C0).  Seeds g_dword_1DDCB50 = a2, builds
//  the seven 36-byte workers (g_unk_1DDCB38 + i*0x24, +0x14 = i) each via
//  VfsWorkerCtor + VfsWorkerSetAffinity(dwIdealProcessor), sets the flag and
//  returns 1; returns 0 when already initialised.
extern int VfsWorkerPoolInit(DWORD dwIdealProcessor, int a2)
{
    if (g_byte_1DDC9C0 != 0)
        return 0;
    g_byte_1DDC9C1 = 0;
    g_dword_1DDCB50 = (DWORD)a2;
    for (int i = 0; i < 7; ++i) {
        DWORD *w = &g_unk_1DDCB38[i * 9];
        w[0x14 / 4] = i;                          // +0x14: the worker index
        VfsWorkerCtor(w);                         // 0x18C5A60
        VfsWorkerSetAffinity(w, dwIdealProcessor); // 0x18C5970
    }
    g_byte_1DDC9C0 = 1;
    return 1;
}


// ============================================================
//  LHVFS::CBasicRequestManager -- the process-wide VFS request manager
//  singleton (the object global 0x20B5FB4 behind the critical section
//  0x2122E08).  GetRequestManagerSlot (sub_18A4670) is the accessor the
//  CWin32FileSystem wrapper stores at its +0x28 member.  The singleton is
//  a 304-byte record:
//
//    +0x00  the manager vtable (`??_7CBasicRequestManager@LHVFS@@6B@`,
//           the original 0x1BF7AF0)
//    +0x04  the embedded LHThread::CThread head: +0x04 the thread handle
//           (-1 = not spawned), +0x08 the thread id, +0x0C the thread state
//           (0 = never spawned, 1 = spawned, 2 = spawn failed / the thread
//           already ran), +0x10 the 0x10000 thread stack size
//    +0x14  the embedded IRequestOperationManager COM base
//           (`CSingletonAddRelQueryImp<IRequestOperationManager,...>`
//           vtable, the original 0x1BF7AFC -- the tail of the manager
//           vtable array, so one array serves both)
//    +0x18  the 4-byte self-ref wrapper block (its first word points back
//           at +0x18); +0x30 the request-list sentinel and +0x34 its count
//           (both seeded by RequestListInit)
//    +0x38  the stop byte the worker thread polls
//    +0x40  the 0x24-byte audio-queue control block (AudioQueueInit, the
//           AudioQueuePop 0x5BC1C0 producer-side counterpart)
//    +0x68  the embedded LHVFS::CBasicRequestFinalizer worker (196 bytes:
//           the same CThread head, the
//           "CBasicRequestManager_FinalizerThread::ShutdownSignal" name at
//           +0x14, the +0x94 shutdown event, the +0xA0 queue block)
// ============================================================

// 0x20B5FB4: the global CBasicRequestManager singleton (zero-filled .bss in
// the original; NULL until GetRequestManagerSlot brings it up).
static DWORD g_dword_20B5FB4 = 0;

// 0x2122E08: the singleton's critical section.  The original zero-fills it in
// .bss and brings it up in its CRT-init function sub_1A5AEA0
// (InitializeCriticalSection + atexit(sub_1AC1C90) -> DeleteCriticalSection),
// so it is live before any caller; this build initialises it on first use.
static CRITICAL_SECTION g_stru_2122E08;
static int              g_stru_2122E08Init = 0;

// 0x207553D: the opaque owner word the two queue/list ctors below store at
// +0x20 of the object they build (a zero-filled .bss placeholder).
static BYTE g_unk_207553D = 0;


//  AudioQueueInit  (sub_5BBF50 - 0x5BBF50 - 0x5BBF9E)  -- the 0x24-byte
//  audio-queue control-block ctor (thiscall: the block in ECX, the owner word
//  on the stack).  Zeroes the queue's head / tail pair, the +0x10 count and
//  the +0x14..+0x1C spinlock (the AudioQueuePop 0x5BC1C0 control block),
//  stores the caller's owner word at +0x20, and pre-allocates the 16-byte
//  queue item (its +8 / +0xC words zeroed) that both the head (+0x00) and
//  the tail (+0x08) start out pointing at.  [NOT byte-identical]
//  placement-dependent (the LHAlloc call).  The other four call sites of
//  sub_5BBF50 (0x5BC3F0 / 0x5BC990) are out of scope.
static void *AudioQueueInit(void *queue, void *owner)
{
    DWORD *q = (DWORD *)queue;
    q[0] = 0;  q[1] = 0;  q[2] = 0;  q[3] = 0;      // head / tail / tail+1
    q[5] = 0;  q[6] = 0;  q[7] = 0;                 // the +0x14..+0x1C spinlock
    q[8] = (DWORD)owner;                            // +0x20 the owner word
    void *item = LHAlloc(16);
    if (item != 0)
    {
        ((DWORD *)item)[2] = 0;
        ((DWORD *)item)[3] = 0;
    }
    else
    {
        item = 0;
    }
    ((DWORD *)item)[2] = 0;      // the original's second (folded) store pair,
    ((DWORD *)item)[3] = 0;      // which also runs on the null-item path
    q[0] = (DWORD)item;          // the head
    q[2] = (DWORD)item;          // the tail
    q[4] = 0;                    // the count
    return queue;
}


//  RequestListInit  (sub_5BD1D0 - 0x5BD1D0 - 0x5BD214)  -- seed the holder's
//  +0x18 request-list sentinel: LHAlloc(92) a node, zero its first three
//  words, set its +0x58 / +0x59 flag bytes to 1, self-link its +0x00 / +0x04
//  / +0x08 words to the node itself (the one-element circular list the
//  request pump walks), store the node in the holder's +0x18 slot and zero
//  the holder's +0x1C count; return the node.  [NOT byte-identical]
//  placement-dependent (the LHAlloc call).  The `!= -4` / `!= -8` null-page
//  guards the original emits around the two middle stores are folded here.
//  The other four call sites of sub_5BD1D0 are out of scope.
static void *RequestListInit(void *holder)
{
    BYTE *node = (BYTE *)LHAlloc(92);
    if (node != 0)
        *(DWORD *)node = 0;
    ((DWORD *)node)[1] = 0;
    ((DWORD *)node)[2] = 0;
    node[88] = 1;
    void **slot = (void **)((BYTE *)holder + 0x18);
    *slot = node;
    node[89] = 1;
    ((DWORD *)node)[1] = (DWORD)node;
    *(DWORD *)node      = (DWORD)node;
    ((DWORD *)node)[2]  = (DWORD)node;
    ((DWORD *)holder)[7] = 0;                  // holder + 0x1C: the count
    return node;
}


// 0x1BE777C: `??_7CThread@LHThread@@6B@` -- the base LHThread::CThread
// vtable both worker dtors below re-store over their derived vtables once the
// members are gone (the original writes the rdata tag directly).
static const DWORD kCThreadVftable = 0x01BE777C;


//  CThreadKillThread  (IDA sub_1_18C5A10 at 0x18C5A20 - 0x18C5A5B)  -- the
//  base LHThread::CThread kill (the object in ESI in the original): force the
//  +0x0C thread state to 2, TerminateThread the +0x04 handle (exit code -1)
//  when it is not the -1 "never spawned" marker, then CloseHandle it and
//  reset the slot to -1; returns whether the TerminateThread itself
//  succeeded.  [NOT byte-identical] placement-dependent (the relative E8
//  calls, the TerminateThread / CloseHandle IAT slots).  The two other call
//  sites (inside 0x5A9C60 and 0x18C5A90) are out of scope.
static int CThreadKillThread(void *obj)
{
    DWORD *o = (DWORD *)obj;
    DWORD handle = o[1];                        // +0x04 the thread handle
    o[3] = 2;                                   // +0x0C the thread state
    if (handle == (DWORD)-1)
        return 0;
    int terminated = TerminateThread((HANDLE)handle, (DWORD)-1) != 0;
    if (o[1] != (DWORD)-1)
    {
        CloseHandle((HANDLE)o[1]);
        o[1] = (DWORD)-1;
    }
    return terminated;
}


//  RequestListEraseRange  (IDA sub_1_5BD0D0 at 0x5BD0F0 - 0x5BD1CE)  -- the
//  request-list container erase behind RequestListHolderRelease (the original
//  is a __userpurge over EAX + five stack args, `retn 0x14`): validate the
//  (holder / sentinel / iterator) quadruple through __invalid_parameter_noinfo
//  and either reset the self-linked sentinel (the free walk sub_5BDA70, the
//  +0x00 / +0x04 / +0x08 re-links, the count zero) or erase the [a4, a6)
//  iterator range through sub_5BD4A0 / sub_5BD550.
//  [remaining stub] the erase walk (sub_5BD550 alone is 858 bytes of the
//  map/set machinery) is out of scope, so the body is empty -- in this build
//  the list only ever holds the RequestListInit sentinel, which the caller
//  frees right after the call anyway.
static void *RequestListEraseRange(void *holder, void *out,
                                   DWORD a3, DWORD a4, DWORD a5, DWORD a6)
{
    (void)holder; (void)out; (void)a3; (void)a4; (void)a5; (void)a6;
    return 0;
}


//  RequestListHolderRelease  (IDA sub_1_5BC4E0 at 0x5BC4F0 - 0x5BC53B)  --
//  tear down the "+0x18 self-ref wrapper block + the request list" holder
//  (the original takes it in ESI): run the container erase (sub_5BD0F0) over
//  the sentinel, free the +0x18 sentinel node through the heap, zero the
//  +0x18 / +0x1C pair and free the holder's own +0x00 block (the self-ref
//  cell RequestManagerCtor built) through the heap.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls, the sub_5BD0F0 call and the
//  [dword_2075AE4 + 0x10] heap-table free slots).
static void RequestListHolderRelease(void *holder)
{
    char *h = (char *)holder;
    void *node = *(void **)(h + 0x18);          // the request-list sentinel
    DWORD nodeHead = (node != 0) ? *(DWORD *)node : 0;   // the original reads it unconditionally
    DWORD ownerCell = *(DWORD *)h;              // the +0x18 self-ref block
    void *pair[2];                              // the 8-byte out pair the original passes

    RequestListEraseRange(holder, pair, ownerCell, nodeHead, ownerCell,
                          (DWORD)(UINT_PTR)node);

    LHFree(node);
    *(DWORD *)(h + 0x18) = 0;
    *(DWORD *)(h + 0x1C) = 0;
    LHFree(*(void **)h);
}


//  CBasicRequestFinalizerDtor  (IDA sub_1_5BBD50 at 0x5BBD60 - 0x5BBDB0)  --
//  the embedded worker's complete-object dtor (the original takes the
//  CBasicRequestFinalizer in EAX and moves it to ESI): free the +0xA0
//  completion-queue items (the +0x08 next-pointer walk, every item through
//  the heap), CloseHandle the +0x94 shutdown event unconditionally, re-store
//  the base LHThread::CThread vtable at +0x00 and -- when the +0x0C state is
//  neither 2 (the thread already ran / the spawn failed) nor 0 (never
//  spawned) -- CThreadKillThread the live worker.  Returns the object.
//  [NOT byte-identical] placement-dependent (the two E8 calls and the
//  [dword_2075AE4 + 0x10] heap-table free slot).
static void *CBasicRequestFinalizerDtor(void *obj)
{
    char *o = (char *)obj;

    void *item = *(void **)(o + 0xA0);          // the +0xA0 queue head
    while (item != 0)
    {
        void *next = *(void **)((char *)item + 0x08);
        LHFree(item);
        item = next;
    }

    CloseHandle((HANDLE)(*(DWORD *)(o + 0x94)));

    *(DWORD *)o = kCThreadVftable;              // +0x00 back to the base vtable

    DWORD state = *(DWORD *)(o + 0x0C);
    if (state != 2 && state != 0)
        CThreadKillThread(obj);
    return obj;
}


// ---- the manager vtable's slots ----
// The original keeps the three vtables of this cluster in one contiguous
// .rdata array at 0x1BF7AE4: [0..2] the CBasicRequestFinalizer vtable
// (0x1BF7AE4), [3..5] the CBasicRequestManager vtable (0x1BF7AF0) and
// [6..8] the embedded COM base vtable (0x1BF7AFC).  The split below keeps
// that layout (the base vtable is the tail of the manager array).

static void *CBasicRequestManagerDtor(void *obj);   // 0x18A4740, below the vtable

//  CBasicRequestManagerDeletingDtor  (sub_5BBD20 - 0x5BBD20 - 0x5BBD43)  --
//  the manager vt[0] deleting dtor (thiscall + retn 4, the free flag on the
//  stack): run the complete-object dtor CBasicRequestManagerDtor (0x18A4740,
//  below), then free the object through the heap when the flag bit is set;
//  return the object.  This is the vt[0](obj, 1) teardown
//  GetRequestManagerSlot runs when the very first CreateThread of the
//  singleton fails.  [NOT byte-identical] placement-dependent (the two E8
//  calls and the [dword_2075AE4 + 0x10] heap-table free slot).
static void *CBasicRequestManagerDeletingDtor(void *obj, int freeFlag)
{
    CBasicRequestManagerDtor(obj);
    if (freeFlag & 1)
        LHFree(obj);
    return obj;
}

//  CBasicRequestManagerThread  (sub_18A47A0 - 0x18A47A0 - 0x18A4CC1)  -- the
//  "VFS - Request Manager" worker thread body (the manager vt[1], the entry
//  VfsWorkerStartThread dispatches through [[obj] + 4]).  [remaining stub]
//  the deep request pump (SetThreadName, the +0x68 finalizer handshake, the
//  +0x40 queue drain through AudioQueuePop and the SleepEx(1, TRUE) park on
//  the +0x38 stop byte) is out of scope, so the spawned thread returns at
//  once; VfsWorkerStartThread then runs its own teardown (the +0x0C state
//  2, the handle close and the handle-slot reset).
//  Pure thiscall (the object in ECX, plain `retn`, exactly like the original
//  sub_18A47A0): VfsWorkerStartThread dispatches it with `mov ecx,obj;
//  call edx` and pushes NO stack argument, so a stdcall body here would drift
//  the caller's stack by 4 and pop its saved registers through the wrong
//  slots.  Naked asm, since MSVC has no free-function __thiscall.
static __declspec(naked) int CBasicRequestManagerThread(void)
{
    __asm
    {
        xor     eax, eax
        ret
    }
}

// 0x1BF7604: the IUnknown IID (the same blob the device / file COM bases
// accept).  0x1BF7B28: the IRequestOperationManager IID.
static const IID g_riid_1BF7604 = { 0, 0, 0, { 0xC0, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x46 } };
static const IID g_riid_1BF7B28 = { 0x19B5BA59, 0xD6A5, 0x4731,
    { 0xAA, 0xA4, 0xFB, 0xC4, 0x9E, 0x4C, 0xBC, 0x2D } };


//  CBasicRequestManagerQueryInterface  (sub_5BC380 - 0x5BC380 - 0x5BC3EC)  --
//  the embedded COM base's vt[0]: the IUnknown IID (0x1BF7604) or the
//  IRequestOperationManager IID (0x1BF7B28); on a match *ppv gets the object
//  and the object's vt[1] (AddRef) is dispatched, S_OK is returned; otherwise
//  *ppv is cleared and E_NOINTERFACE (0x80004002) is returned.  stdcall, three
//  stack args (self / riid / ppv), `retn 0Ch`.  [NOT byte-identical]
//  placement-dependent (the memcmp / AddRef dispatch / the high-VA IID
//  globals; the original compares the IIDs word-wise through sub_5AE060).
static long WINAPI CBasicRequestManagerQueryInterface(void *obj,
                                                      const IID *riid,
                                                      void **ppv)
{
    if (memcmp(riid, &g_riid_1BF7604, sizeof(IID)) != 0 &&
        memcmp(riid, &g_riid_1BF7B28, sizeof(IID)) != 0)
    {
        *ppv = 0;
        return (long)0x80004002;   // E_NOINTERFACE
    }
    *ppv = obj;
    ((long (WINAPI *)(void *))F3_VT(obj)[1])(obj);   // AddRef (vtable slot 1)
    return 0;                                        // S_OK
}

//  CBasicRequestManagerAddRef  (sub_5BC360 - 0x5BC360 - 0x5BC368)  -- the
//  embedded COM base's vt[1]: the CSingletonAddRelQueryImp base carries no
//  refcount at all, so AddRef is the constant 2 (and Release the constant 1,
//  sub_5BC370) -- a permanent single "owner" reference.  Both are stdcall
//  `retn 4` single-argument slots.
static long WINAPI CBasicRequestManagerAddRef(void *obj)
{
    (void)obj;
    return 2;
}

static long WINAPI CBasicRequestManagerRelease(void *obj)
{
    (void)obj;
    return 1;
}

// sub_18A4570 (0x18A4570 - 0x18A45CD) -- the embedded COM base vt[3]
// "publish operation" (thiscall + retn 4: the view in ECX, the operation on
// the stack): reject while the +0x38 stop byte is set, clear the operation's
// manager binding through its vt[8] (sub_189BB20, engine/gamemain_filesys.cpp)
// with the original's (manager == 0) ? view : 0 argument -- null here, the
// view is the manager + 0x14 base -- AddRef the operation through its vt[1]
// thunk, and push it onto the +0x40 completion queue (AudioQueueInsertLockFree,
// sub_5BBFC0, engine/gamemain_audio.cpp), releasing the operation and
// returning E_INVALIDARG when the queue insert fails.  Returns 0.  The
// CWin32File publish fallback (Win32FileReadRequest /
// Win32FileCreateScatterRequest, engine/gamemain_filesys.cpp) dispatches it
// through the wrapper's +0x24 member when the caller gave no request-out
// slot.  MSVC 2008 has no free-function __thiscall, so the slot body is a
// naked thiscall shim over the cdecl implementation.
static long RequestManagerPublishOperationImpl(void *view, void *operation);

static __declspec(naked) long RequestManagerPublishOperation(void)
{
    __asm
    {
        push    esi
        mov     esi, ecx                // the COM-base view (manager + 0x14)
        push    dword ptr [esp+8]       // arg_0 -- the operation view
        push    esi
        call    RequestManagerPublishOperationImpl
        add     esp, 8                   ; drop the two pushed args (the cdecl
                                         ; body cleans 0 -- the `retn 4` below
                                         ; only cleans the thiscall argument)
        pop     esi
        retn    4
    }
}

static long RequestManagerPublishOperationImpl(void *view, void *operation)
{
    char *manager = (char *)view - 0x14;
    if (*(BYTE *)(manager + 0x38) != 0)                 // the stop byte
        return (long)0x80004005;                        // E_INVALIDARG
    // the original's vt[8] argument idiom: (manager == 0) ? view : 0
    void *bind = (manager != 0) ? 0 : view;
    long hr = ((long (__thiscall *)(void *, int))
                   F3_VT(operation)[8])(operation, (int)(INT_PTR)bind);
    if (hr < 0)
        return (long)0x80004005;
    ((void (WINAPI *)(void *))F3_VT(operation)[1])(operation);           // AddRef
    if (AudioQueueInsertLockFree((void *)(manager + 0x40),
                                 (DWORD)(UINT_PTR)operation) == 0)
    {
        ((void (WINAPI *)(void *))F3_VT(operation)[2])(operation);       // Release
        return (long)0x80004005;
    }
    return 0;
}

// sub_18A42F0 (0x18A42F0 - 0x18A4304) -- the embedded COM base vt[4]: the
// constant guard (a2 < 2 -> 0, else E_INVALIDARG); stdcall, two stack args.
static long WINAPI RequestManagerBaseSlot4(void *obj, unsigned int n)
{
    (void)obj;
    return (n < 2u) ? 0 : (long)0x80004005;
}


//  The MSVC RTTI Complete Object Locator (??_R4): the five-word
//  {signature, offset, cdOffset, typeDescriptor, hierarchyDescriptor} record
//  the compiler emits per class.  sub_1C6E044 / sub_1C6E058 / sub_1C6E06C
//  are three of the original image's locators for the request-manager COM
//  base cluster -- RTTI data, not functions (each sits in .rdata and each is
//  referenced exactly once, from one of the vtable slots below).  The project
//  keeps RTTI unmodelled (no dynamic_cast / typeid reaches these vtables), so
//  the locators are carried as named statics whose words match the original
//  .rdata bytes; the type- and hierarchy-descriptor pointers are the
//  original's high-VA addresses, which nothing follows here, and the three
//  vtable slots that reference them are never dispatched.
typedef struct
{
    unsigned int signature;             // +0x00, always 0
    unsigned int offset;                // +0x04, the base-class byte offset
    unsigned int cdOffset;              // +0x08, always 0
    const void *typeDescriptor;         // +0x0C, the ??_R0 type descriptor
    const void *hierarchyDescriptor;    // +0x10, the ??_R3 class hierarchy descriptor
} F3CompleteObjectLocator;

//  sub_1C6E044 (0x1C6E044) -- the ??_R4 locator for the COM base class
//  CSingletonAddRelQueryImp<IRequestOperationManager@LHVFS,
//  CNULLCompose@LHCOMUtils, CNULLCompose, CNULLCompose, LHCOMUtils> (the
//  embedded COM base of LHVFS::CBasicRequestManager); the COM base vtable's
//  vt[5] (0x1BF7B10) is its only reference.  pTD 0x1DBC700 / pCHD 0x1C6E0FC.
static const F3CompleteObjectLocator kRttiColRequestOperationManagerComBase =
{ 0u, 0u, 0u, (const void *)0x01DBC700, (const void *)0x01C6E0FC };

//  sub_1C6E058 (0x1C6E058) -- the ??_R4 locator for the CBasicRequestManager
//  COM-base sub-object (offset 0x14); the manager vtable's vt[2] (0x1BF7AF8)
//  is its only reference.  pTD 0x1DBC778 / pCHD 0x1C6E080.
static const F3CompleteObjectLocator kRttiColCBasicRequestManagerComBase =
{ 0u, 0x14u, 0u, (const void *)0x01DBC778, (const void *)0x01C6E080 };

//  sub_1C6E06C (0x1C6E06C) -- the ??_R4 locator for LHVFS::CBasicRequestManager
//  itself (offset 0); the finalizer vtable's vt[2] (0x1BF7AEC) is its only
//  reference.  pTD 0x1DBC778 / pCHD 0x1C6E080.
static const F3CompleteObjectLocator kRttiColCBasicRequestManager =
{ 0u, 0u, 0u, (const void *)0x01DBC778, (const void *)0x01C6E080 };


// The LHVFS::CBasicRequestManager vtable (the original 0x1BF7AF0): the first
// two slots are the manager vtable's functions (vt[0] the deleting dtor,
// vt[1] the worker thread body), and the rest are the embedded COM base
// vtable's functions (the original 0x1BF7AFC: QI / AddRef / Release / the
// publish operation / the constant guard) -- the object's +0x14 member points
// at entry 3 below.  The COM base's vt[3] (the publish operation) is
// dispatched for real by the CWin32File publish fallback, and the array MUST
// stay long enough to cover every slot the COM-base view dispatches: the
// six-entry version read its vt[3] one dword past the array end and picked up
// the adjacent finalizer vtable's 0x005BBF20 stub literal as the call target
// (the crash-#46 fault).  Entries [2] and [8] are NOT functions -- they are
// the original image's ??_R4 RTTI Complete Object Locators the compiler packed
// into the same .rdata region (the manager vtable has two functions and the
// COM base five, so neither COL slot is ever dispatched); they are carried as
// the named statics above.
static void *g_CBasicRequestManagerVtable[9] =
{
    (void *)CBasicRequestManagerDeletingDtor,    // [0] sub_5BBD20
    (void *)CBasicRequestManagerThread,          // [1] sub_18A47A0
    (void *)&kRttiColCBasicRequestManagerComBase,// [2] 0x1C6E058 -- the ??_R4 COL (not a function)
    // [3..8] the embedded COM base vtable (the original 0x1BF7AFC), which is
    // exactly the tail of this array -- the object's +0x14 member points at
    // entry 3 below.
    (void *)CBasicRequestManagerQueryInterface,  // [3] sub_5BC380
    (void *)CBasicRequestManagerAddRef,          // [4] sub_5BC360
    (void *)CBasicRequestManagerRelease,         // [5] sub_5BC370
    (void *)RequestManagerPublishOperation,      // [6] sub_18A4570 (the COM base vt[3])
    (void *)RequestManagerBaseSlot4,             // [7] sub_18A42F0 (the COM base vt[4])
    (void *)&kRttiColRequestOperationManagerComBase // [8] 0x1C6E044 (sub_1C6E044) -- the ??_R4 COL (the COM base vt[5]; not a function)
};


//  CBasicRequestManagerDtor  (IDA CBasicRequestManagerThread_0 at
//  0x18A4740 - 0x18A479D)  -- the 304-byte LHVFS::CBasicRequestManager
//  complete-object dtor, the body CBasicRequestManagerDeletingDtor (0x5BBD20)
//  runs before the heap free: re-store both vtables (the manager vtable and
//  the +0x14 COM base -- the original writes the 0x1BF7AF0 / 0x1BF7AFC rdata
//  tags, the two stores are NOT folded here because the finalizer teardown
//  below still dispatches through the derived vt[0]), tear the embedded
//  CBasicRequestFinalizer worker down (0x5BBD60), free the +0x40
//  completion-queue items (+0x08 next-pointer walk, every item through the
//  heap), release the "+0x18 self-ref block + the request list" holder
//  (0x5BC4F0), re-store the base LHThread::CThread vtable at +0x00 and --
//  when the +0x0C state is neither 2 nor 0 -- CThreadKillThread the worker.
//  Returns the object.
//  [NOT byte-identical] placement-dependent (the relative E8 calls, the
//  [dword_2075AE4 + 0x10] heap-table free slot and the high-VA vtable refs).
static void *CBasicRequestManagerDtor(void *obj)
{
    char *o = (char *)obj;

    *(DWORD *)o       = (DWORD)g_CBasicRequestManagerVtable;        // +0x00
    *(DWORD *)(o + 0x14) = (DWORD)g_CBasicRequestManagerVtable + 12; // +0x14 the COM base

    CBasicRequestFinalizerDtor(o + 0x68);      // 0x5BBD60, the embedded worker

    void *item = *(void **)(o + 0x40);         // the +0x40 queue head
    while (item != 0)
    {
        void *next = *(void **)((char *)item + 0x08);
        LHFree(item);
        item = next;
    }

    RequestListHolderRelease(o + 0x18);        // 0x5BC4F0

    *(DWORD *)o = kCThreadVftable;             // +0x00 back to the base vtable

    DWORD state = *(DWORD *)(o + 0x0C);
    if (state != 2 && state != 0)
        CThreadKillThread(obj);
    return obj;
}


// ---- the finalizer worker ----

//  CBasicRequestFinalizerThread  (sub_18A4420 - 0x18A4420 - 0x18A44CA)  --
//  the "VFS - Request Finalizer" worker thread body (the finalizer vt[1]).
//  [remaining stub] the original waits on the +0x94 shutdown event
//  (WaitForSingleObjectEx, INFINITE), maps the wait result onto its exit code
//  (WAIT_TIMEOUT / WAIT_OBJECT_0 / WAIT_ABANDONED_0), bails on the +0x98 flag
//  byte and drains the +0xA0 queue (AudioQueuePop, then the item's vt[7] +
//  vt[2]); this build's thread returns at once and VfsWorkerStartThread runs
//  its own teardown.  [NOT byte-identical] (the stub body).
//  Pure thiscall like its manager twin (see the comment there): the object in
//  ECX and a plain `retn`, implemented as a naked stub.
static __declspec(naked) int CBasicRequestFinalizerThread(void)
{
    __asm
    {
        xor     eax, eax
        ret
    }
}

// 0x1BF7AE4: the LHVFS::CBasicRequestFinalizer vtable (3 slots): vt[0]
// sub_5BBF20 [remaining stub], vt[1] the finalizer thread body, and vt[2] --
// not a function but the original image's ??_R4 RTTI Complete Object Locator
// for LHVFS::CBasicRequestManager (0x1C6E06C, the sub_1C6E06C the compiler
// packed into the same .rdata region), carried as the named static above.
// Nothing dispatches vt[0] / vt[2] in this build.
static void *g_CBasicRequestFinalizerVtable[3] =
{
    (void *)0x005BBF20,                          // [0] sub_5BBF20 [STUB]
    (void *)CBasicRequestFinalizerThread,        // [1] sub_18A4420
    (void *)&kRttiColCBasicRequestManager        // [2] 0x1C6E06C -- the ??_R4 COL (not a function)
};


//  RequestFinalizerCtor  (sub_18A4500 - 0x18A4500 - 0x18A456E)  -- build the
//  196-byte LHVFS::CBasicRequestFinalizer worker at the tail of the manager
//  object (the original takes the object in ESI and returns it in EAX).  The
//  CThread head (+0x04 handle = -1, +0x08 id = 0, +0x0C state = 0, +0x10 the
//  0x10000 stack), the finalizer vtable (the original first stores the
//  LHThread::CThread vtable, immediately overwritten -- folded), the 128-byte
//  "CBasicRequestManager_FinalizerThread::ShutdownSignal" name at +0x14, the
//  auto-reset +0x94 shutdown event, the +0x98 flag byte and the +0xA0 queue
//  control block; returns the object.  [NOT byte-identical] placement-
//  dependent (the _strcpy_s / CreateEventA / sub_5BBF50 calls).
static void *RequestFinalizerCtor(void *obj)
{
    BYTE *o = (BYTE *)obj;
    ((DWORD *)o)[0] = (DWORD)g_CBasicRequestFinalizerVtable;   // +0x00
    ((DWORD *)o)[1] = (DWORD)-1;                              // +0x04 handle
    ((DWORD *)o)[2] = 0;                                      // +0x08 id
    ((DWORD *)o)[3] = 0;                                      // +0x0C state
    ((DWORD *)o)[4] = 0x10000;                                // +0x10 stack
    strcpy_s((char *)(o + 0x14), 0x80,
             "CBasicRequestManager_FinalizerThread::ShutdownSignal");
    *((HANDLE *)(o + 0x94)) = CreateEventA(0, FALSE, FALSE, 0);
    o[0x98] = 0;
    AudioQueueInit((void *)(o + 0xA0), (void *)&g_unk_207553D);
    return obj;
}


//  RequestManagerCtor  (sub_18A45D0 - 0x18A45D0 - 0x18A466A)  -- build the
//  304-byte LHVFS::CBasicRequestManager singleton (the original takes the
//  object in EDI and returns it in EAX; its only caller is
//  GetRequestManagerSlot).  The CThread head, the two vtable stores, the
//  +0x18 self-ref wrapper block, the request-list sentinel, the stop byte,
//  the +0x40 queue block, the embedded finalizer worker and the engine-time
//  capture (InitEngineTime); then it starts the finalizer worker the same way
//  VfsWorkerCtor (0x18C5A60) does -- +0x74 state 1, VfsWorkerSpawnThread, and
//  state 2 when the spawn fails.  Returns the object.  [NOT byte-identical]
//  placement-dependent (the E8 calls and the folded vtable stores).
static void *RequestManagerCtor(void *obj)
{
    BYTE *o = (BYTE *)obj;
    ((DWORD *)o)[0] = (DWORD)g_CBasicRequestManagerVtable;      // +0x00
    ((DWORD *)o)[1] = (DWORD)-1;                               // +0x04 handle
    ((DWORD *)o)[2] = 0;                                       // +0x08 id
    ((DWORD *)o)[3] = 0;                                       // +0x0C state
    ((DWORD *)o)[4] = 0x10000;                                 // +0x10 stack
    ((DWORD *)o)[5] = (DWORD)g_CBasicRequestManagerVtable + 12; // +0x14 the COM base vtable

    // +0x18: the 4-byte self-ref wrapper block -- the block's first word is
    // the address of +0x18 and +0x18 holds the block (NULL when the alloc
    // fails).  [NOT byte-identical] the original's `push 4` is hoisted above
    // the vtable stores.
    void **selfRef = (void **)(o + 0x18);
    void *block = LHAlloc(4);
    if (block != 0)
        *((DWORD *)block) = (DWORD)selfRef;
    *selfRef = block;

    RequestListInit((void *)(o + 0x18));                        // sub_5BD1D0
    o[0x38] = 0;                                                // the stop byte
    AudioQueueInit((void *)(o + 0x40), (void *)&g_unk_207553D); // sub_5BBF50
    RequestFinalizerCtor((void *)(o + 0x68));                   // sub_18A4500
    InitEngineTime();

    DWORD *state = (DWORD *)(o + 0x74);   // the finalizer's +0x0C state word
    if (*state != 1)
    {
        *state = 1;
        if (VfsWorkerSpawnThread((void *)(o + 0x68)) == 0)
            *state = 2;
    }
    return obj;
}


//  RequestManagerJoinThread  (sub_18A4370 - 0x18A4370 - 0x18A43DA)  -- stop
//  and join the manager worker: set the +0x38 stop byte, then poll
//  GetExitCodeThread over the +0x04 thread handle until it reports anything
//  but STILL_ACTIVE (259) or the handle stops being valid.  The first poll
//  decides whether the wait loop runs at all (the thread may already be
//  gone).  Returns 0.  [NOT byte-identical] placement-dependent (the
//  GetExitCodeThread IAT slot and the high-VA singleton global).
static int RequestManagerJoinThread(void)
{
    BYTE *o = (BYTE *)g_dword_20B5FB4;
    DWORD exitCode = 0;
    BOOL  ok = GetExitCodeThread((HANDLE)(DWORD_PTR)((DWORD *)o)[1], &exitCode);
    int   done = (exitCode != 259 || ok == 0) ? 1 : 0;
    o[0x38] = 1;                       // the stop byte the thread polls
    while (done == 0)
    {
        DWORD code = 0;
        BOOL  ok2 = GetExitCodeThread((HANDLE)(DWORD_PTR)((DWORD *)o)[1], &code);
        if (code != 259 || ok2 == 0)
            break;
    }
    return 0;
}


//  ShutdownRequestManagerSingleton  (sub_18A43E0, the original's `Func` -
//  0x18A43E0 - 0x18A4411)  -- the _onexit handler GetRequestManagerSlot
//  registers when the worker thread comes up: under the 0x2122E08 critical
//  section, join the worker and clear the singleton pointer (the object
//  itself is left for the process to reclaim).  Returns 0.  [NOT
//  byte-identical] placement-dependent (the two E8 calls and the high-VA
//  globals).  Only ever reached after the getter ran, so the critical
//  section is already up.
static int ShutdownRequestManagerSingleton(void)
{
    EnterCriticalSection(&g_stru_2122E08);
    if (g_dword_20B5FB4 != 0)
    {
        RequestManagerJoinThread();
        g_dword_20B5FB4 = 0;
    }
    LeaveCriticalSection(&g_stru_2122E08);
    return 0;
}


//  GetRequestManagerSlot  (sub_18A4670 - 0x18A4670 - 0x18A4732)  -- the
//  request-manager singleton accessor (the same shape as GetWin32DeviceSlot,
//  0x18C4270): on first use, under the 0x2122E08 critical section, LHAlloc(304)
//  + RequestManagerCtor and spawn the manager's own "VFS - Request Manager"
//  worker thread (+0x0C state 1, VfsWorkerSpawnThread, the _onexit shutdown
//  registration on success; state 2 plus a vt[0](obj, 1) teardown and a
//  cleared singleton when the spawn fails).  Then store the object's +0x14
//  IRequestOperationManager COM base into the caller's out slot, AddRef it
//  through its vt[1] and return the out slot -- every caller reads the object
//  back with `*GetRequestManagerSlot(&s)`.  [NOT byte-identical]
//  placement-dependent (the E8 calls, the high-VA globals and the indirect
//  vtable dispatches).
extern void **GetRequestManagerSlot(void **out)
{
    if (g_dword_20B5FB4 == 0)
    {
        if (g_stru_2122E08Init == 0)
        {
            InitializeCriticalSection(&g_stru_2122E08);
            g_stru_2122E08Init = 1;
        }
        EnterCriticalSection(&g_stru_2122E08);
        if (g_dword_20B5FB4 == 0)
        {
            void *raw = LHAlloc(304);
            void *obj = (raw != 0) ? RequestManagerCtor(raw) : 0;   // sub_18A45D0
            g_dword_20B5FB4 = (DWORD)obj;
            DWORD *state = (DWORD *)((BYTE *)obj + 0x0C);   // the CThread state
            if (*state != 1)
            {
                *state = 1;
                if (VfsWorkerSpawnThread(obj) != 0)
                {
                    _onexit(ShutdownRequestManagerSingleton);
                }
                else
                {
                    *state = 2;
                    void *live = (void *)g_dword_20B5FB4;
                    if (live != 0)
                        ((void (*)(void *, int))F3_VT(live)[0])(live, 1);
                    g_dword_20B5FB4 = 0;
                }
            }
            LeaveCriticalSection(&g_stru_2122E08);
        }
        else
        {
            LeaveCriticalSection(&g_stru_2122E08);
        }
    }

    void *obj = (void *)g_dword_20B5FB4;
    void *sub = (obj != 0) ? (void *)((BYTE *)obj + 0x14) : 0;
    *out = sub;
    if (sub != 0)
        ((long (WINAPI *)(void *))F3_VT(sub)[1])(sub);   // AddRef (vtable slot 1)
    return out;
}


//  GetMemoryDeviceSlot  (sub_18A4230, 0x18A4230 - 0x18A426A)  -- the
//  LHVFS::CMemoryDevice singleton accessor (the same shape as
//  GetRequestManagerSlot): on first use, set the init flag (bit 0 of the
//  0x2127280 word) and install the CMemoryDevice vftable (0x01BF7B60)
//  into the 0x212727C singleton's vptr slot.  Then store the singleton's
//  address into the caller's out slot, AddRef it through its vt[1] and
//  return the out slot -- every caller reads the object back with
//  `*GetMemoryDeviceSlot(&s)` (the XWMA item-check chain compares the
//  codec object's vt[9] stream result against it).  [NOT byte-identical]
//  placement-dependent (the E8 AddRef dispatch + the high-VA globals).
static DWORD g_dword_212727C = 0;   // 0x212727C: the CMemoryDevice singleton's vptr slot
static DWORD g_dword_2127280 = 0;   // 0x2127280: the singleton's init flag (bit 0)
static const DWORD kCMemoryDeviceVftable = 0x01BF7B60;  // LHVFS::CMemoryDevice vftable

void **GetMemoryDeviceSlot(void **out)
{
    if ((g_dword_2127280 & 1) == 0)
    {
        g_dword_2127280 |= 1;
        g_dword_212727C = kCMemoryDeviceVftable;
    }
    void *memDev = &g_dword_212727C;
    ((void (WINAPI *)(void *))F3_VT(memDev)[1])(memDev);   // AddRef (vtable slot 1)
    *out = memDev;
    return out;
}


// EventStringCtor  (0x18C4690 - 0x18C46D5)  -- thiscall + retn 0Ch.  The 0x84-byte
//  event-wrapper string writer: copies Source into the 0x80-byte Destination buffer
//  (strcpy_s), then creates a Win32 event at Destination+0x80
//  (manualReset = a3 == 1, initialState = a4 != 0).  Returns Destination.
static void *EventStringCtor(void *Destination, const char *Source, int a3, int a4)
{
    strcpy_s((char *)Destination, 0x80, Source);
    *(HANDLE *)((char *)Destination + 0x80) =
        CreateEventA(NULL, (a3 == 1) ? 1 : 0, (a4 != 0) ? 1 : 0, NULL);
    return Destination;
}


// EventStringDuplicate  (0x18C45F0 - 0x18C4640)  -- thiscall + retn 4.  Re-points the
//  target event wrapper at Source's event: closes the handle at Destination+0x80,
//  duplicates the Source+0x80 handle into it (DUPLICATE_SAME_ACCESS = 2, inheritable),
//  and copies Source's string into Destination (strcpy_s).  Returns Destination.
static void *EventStringDuplicate(void *Destination, const char *Source)
{
    CloseHandle(*(HANDLE *)((char *)Destination + 0x80));
    HANDLE CurrentProcess = GetCurrentProcess();
    HANDLE SourceHandle = *(HANDLE *)((char *)Source + 0x80);
    HANDLE w = GetCurrentProcess();
    DuplicateHandle(w, SourceHandle, CurrentProcess,
                    (HANDLE *)((char *)Destination + 0x80), 0, 1, 2);
    strcpy_s((char *)Destination, 0x80, Source);
    return Destination;
}


// EventStringClose  (0x18C45E0 - 0x18C45EE)  -- thiscall + retn.  Close the handle at
//  this+0x80.
static BOOL EventStringClose(void *obj)
{
    return CloseHandle(*(HANDLE *)((char *)obj + 0x80));
}


// RingBufferEventProbe  (0x1473B50 - 0x1473CCC)  -- thiscall + retn.  The 268-byte
//  control block's ring-buffer READ/WRITE event probe over the 0x84-byte event
//  wrapper at Destination (obj+4 of the caller's block):
//   1. the READ string  "LH_RingBuffer_READ_0x%p_%u_%u_%u" is formatted into a
//      0x80-byte scratch with Destination / GetCurrentProcessId / GetCurrentThreadId /
//      rand() (sprintf_s);
//   2. the WRITE string "LH_RingBuffer_WRITE_0x%p_%u_%u_%u" likewise with
//      Destination / the PID / GetCurrentThreadId / rand();
//   3. the READ wrapper is built from the READ string (EventStringCtor over a 132-byte
//      local array), duplicated into Destination+132 (the second wrapper, obj+0x88),
//      and the local READ handle is closed (EventStringClose);
//   4. the WRITE wrapper is built from the WRITE string, duplicated into Destination
//      (the first wrapper, obj+4), and the local WRITE handle is closed.
//  Returns 1.  [NOT byte-identical] the strcpy_s / sprintf_s / rand / GetCurrent*Id
//  / EventStringCtor / EventStringDuplicate / EventStringClose chain are relative E8
//  calls, so the body cannot be emitted naked; it is a C++ mirror instead.
static int RingBufferEventProbe(void *Destination)
{
    DWORD CurrentProcessId = GetCurrentProcessId();
    int v8 = rand();
    DWORD CurrentThreadId = GetCurrentThreadId();
    char Buffer[128];
    char Source[128];
    HANDLE Destinationa[33];

    sprintf_s(Buffer, 0x80, "LH_RingBuffer_READ_0x%p_%u_%u_%u",
              Destination, CurrentProcessId, CurrentThreadId, (unsigned int)v8);
    int v9 = rand();
    DWORD v4 = GetCurrentThreadId();
    sprintf_s(Source, 0x80, "LH_RingBuffer_WRITE_0x%p_%u_%u_%u",
              Destination, CurrentProcessId, v4, (unsigned int)v9);

    void *v5 = EventStringCtor(Destinationa, Buffer, 0, 0);
    EventStringDuplicate((char *)Destination + 132, (const char *)v5);
    EventStringClose(Destinationa);

    void *v6 = EventStringCtor(Destinationa, Source, 0, 0);
    EventStringDuplicate(Destination, (const char *)v6);
    EventStringClose(Destinationa);
    return 1;
}


// VfsAllocCacheBlockCtor  (0x14741A0 - 0x147421F)  -- the 268-byte per-block
//  control-block constructor (thiscall, retn 8: obj in ECX, a2/a3 on the
//  stack).  Stores the caller's (block + a2 + 4) address at obj+0x00, stamps
//  the two Win32 event wrappers at obj+4 (this+0x04) and obj+0x88 (this+0x88)
//  (manualReset=1, initialState=0, via EventObjCtor), writes the block's
//  usable-space word -- a3 - 272 = outer capacity * element size -- at
//  block+(a2+4)+0x100 (the address stored in obj+0x00), then zeroes the
//  trailing +0x10C/+0x108/+0x104 words, and runs the ring-buffer READ/WRITE
//  event-duplicate probe (RingBufferEventProbe, the 0x1473B50 chain) over obj+4.
//  Returns obj (the control block).  [NOT byte-identical] the two EventObjCtor
//  calls plus the RingBufferEventProbe call are relative E8 calls, so the body
//  cannot be emitted naked; it is a C++ mirror instead.
static void *VfsAllocCacheBlockCtor(void *obj, int a2, int a3)
{
    BYTE *v4 = (BYTE *)obj + 4;
    *(DWORD *)obj = (DWORD)a2;
    EventObjCtor((char *)obj + 4, 1, 0);           // the obj+4 event wrapper
    EventObjCtor((char *)obj + 0x88, 1, 0);        // the obj+0x88 event wrapper
    DWORD blockAddr = (DWORD)*(DWORD *)obj;         // = a2 = block + (a2+4)
    *(DWORD *)(blockAddr + 0x100) = (DWORD)(a3 - 272);
    *(DWORD *)(blockAddr + 0x10C) = 0;
    *(DWORD *)(blockAddr + 0x108) = *(DWORD *)(blockAddr + 0x10C);
    *(DWORD *)(blockAddr + 0x104) = *(DWORD *)(blockAddr + 0x108);
    RingBufferEventProbe(v4);                       // 0x1473B50
    return obj;
}


// VfsAllocCacheCtor  (0x1473CF0 - 0x1473D64)  -- the 28-byte LHVFS allocation-
//  cache constructor (thiscall, retn 8: obj in ECX, a2/a3 on the stack).  No-op
//  (returns 0) when the +0x18 init flag is already set; otherwise records the
//  capacity (a3) at +0x10 and element size (a2+4) at +0x14, allocates the
//  contiguous block (a3*(a2+4)+272 + a2+4 bytes) into +0x00/+0x08, then the
//  268-byte control block (the 0x14741A0 ctor over block+(a2+4), passing
//  inner a2 = block+(a2+4) and inner a3 = the blockSize); a null control
//  block is tolerated (set to 0).  Sets the +0x18 flag and returns 1.
extern int VfsAllocCacheCtor(void *obj, int a2, int a3)
{
    DWORD *o = (DWORD *)obj;
    if (o[0x18 / 4] != 0)
        return 0;
    o[0x10 / 4] = a3;
    int blockSize = a3 * (a2 + 4) + 272;
    o[0x14 / 4] = a2 + 4;
    void *block = LHAlloc(blockSize + a2 + 4);
    o[0] = (DWORD)block;
    o[2] = (DWORD)block;
    void *cache = LHAlloc(268);
    o[1] = (cache != 0) ? (DWORD)VfsAllocCacheBlockCtor(cache, (DWORD)((char *)block + (a2 + 4)), blockSize) : 0;
    o[0x18 / 4] = 1;
    return 1;
}


// VfsAllocCacheInit  (0x14743F0 - 0x1474418)  -- one-time (g_byte_1DDC94C) init
//  of the small 48/2048 allocation cache (g_unk_1DDC950); returns 1 on the first
//  successful build, 0 otherwise.
extern int VfsAllocCacheInit(void)
{
    if (g_byte_1DDC94C != 0)
        return 0;
    if (VfsAllocCacheCtor(g_unk_1DDC950, 48, 2048) == 0)
        return 0;
    g_byte_1DDC94C = 1;
    return 1;
}


// VfsAllocCacheIdentity  (0x146D870 - 0x146D872)  -- identity thiscall.
extern void *VfsAllocCacheIdentity(void *obj) { return obj; }


// VfsAllocCacheAlloc  (0x1473D70 - 0x1473E12)  -- stage an allocation from a
//  28-byte LHVFS allocation cache (thiscall, retn 4: the cache in ECX, the
//  wait flag on the stack).  Returns 0 (no critical section taken) when the
//  cache is not initialised (+0x18 == 0).  Otherwise, under the cache
//  critical section (+0x1C, sub_1A00A60 / sub_1A00A50 wrappers): when no
//  staged object is pending (+0x0C == 0), free = cb[+0x100] - cb[+0x10C]
//  (cb = the 272-byte control block pointed to by the cache's +0x04 slot);
//  with the wait flag an alertable SleepEx(0, 1) spins until free >= the
//  element size (+0x14).  When there is room, the staged pointer =
//  cb + 0x110 + cb[+0x104] (the cursor) is stored in +0x0C and returned --
//  leaving the critical section LOCKED (VfsAllocCacheFinalize releases it).
//  0 otherwise (section released).  96 audio-comms command wrappers use the
//  pair; returns 0 in this build (g_unk_1DDC830 is zero BSS pre-VFS-init).
//  [NOT byte-identical] placement-dependent (relative calls to the
//  critical-section / SleepEx IAT thunks) and refs the high-VA cache object.
extern void *VfsAllocCacheAlloc(void *cache, int wait)
{
    DWORD *o = (DWORD *)cache;
    if (o[0x18 / 4] == 0)
        return 0;
    EnterCriticalSection((LPCRITICAL_SECTION)((char *)cache + 0x1C));
    void *staged = 0;
    if (o[0x0C / 4] == 0) {
        DWORD *cb = (DWORD *)o[1];          // the +0x04 slot
        cb = (DWORD *)cb[0];                // ...points to the 272-byte control block
        DWORD free = cb[0x100 / 4] - cb[0x10C / 4];
        if (wait) {
            while (free < o[0x14 / 4]) {
                SleepEx(0, 1);
                free = cb[0x100 / 4] - cb[0x10C / 4];
            }
        }
        if (free >= o[0x14 / 4]) {
            staged = (char *)cb + 0x110 + cb[0x104 / 4];
            o[0x0C / 4] = (DWORD)staged;
            return staged;                  // the CS stays locked on success
        }
    }
    LeaveCriticalSection((LPCRITICAL_SECTION)((char *)cache + 0x1C));
    return 0;
}


// VfsAllocCacheFree  (0x1474240 - 0x14742AF)  -- return a staged slot to the
//  pool (thiscall, retn 4: the cache's +0x04 slot in ECX, the size on the
//  stack).  newCursor = cb[+0x104] + size (cb = the control block the slot
//  points at); `int 3` when it would run past the limit cb[+0x100] (a ring),
//  wrap the cursor to 0 exactly at the limit, store it at cb[+0x104], add
//  the size to the used counter (cb[+0x10C], InterlockedExchangeAdd), and
//  return SetEvent(*(slot + 0x84)) (0x18C4540) to wake a sleeping allocator.
//  [NOT byte-identical] placement-dependent (relative calls to the SetEvent
//  IAT thunk).
static int VfsAllocCacheFree(void *slot, unsigned size)
{
    DWORD *cb = (DWORD *)slot;
    cb = (DWORD *)cb[0];                    // the 272-byte control block
    DWORD cur = cb[0x104 / 4] + size;
    if (cur > cb[0x100 / 4])
        __debugbreak();
    cb[0x104 / 4] = (cur == cb[0x100 / 4]) ? 0 : cur;
    InterlockedExchangeAdd((volatile LONG *)&cb[0x10C / 4], (LONG)size);
    return SetEvent(*(HANDLE *)((char *)slot + 0x84));   // 0x18C4540
}


// VfsAllocCacheFinalize  (0x1473E20 - 0x1473E5F)  -- commit / release the
//  staged object (thiscall in ECX, plain retn).  No-op (the EAX is left to
//  the caller in the original; 0 here) when the cache is not initialised
//  (+0x18 == 0) or nothing is staged (+0x0C == 0).  Otherwise r = the staged
//  object's ICommand slot 1 (the size getter); when r <= the element size
//  (+0x14) the slot is returned to the pool (VfsAllocCacheFree), +0x0C is
//  cleared, and the critical section taken by VfsAllocCacheAlloc is released
//  (tail call into sub_1A00A50); when r > the element size +0x0C is simply
//  cleared (the original leaves the critical section locked on that path).
//  96 audio-comms command wrappers use the pair with VfsAllocCacheAlloc.
//  [NOT byte-identical] placement-dependent (relative calls to
//  VfsAllocCacheFree / the critical-section IAT thunks).
extern int VfsAllocCacheFinalize(void *cache)
{
    DWORD *o = (DWORD *)cache;
    if (o[0x18 / 4] == 0)
        return 0;
    DWORD staged = o[0x0C / 4];
    if (staged == 0)
        return 0;
    int elem = o[0x14 / 4];
    void **vt = *(void ***)staged;
    int r = ((int (*)(void *))vt[1])((void *)staged);                    // ICommand slot 1
    if (r <= elem) {
        int ret = VfsAllocCacheFree((void *)o[1], (unsigned)elem);
        o[0x0C / 4] = 0;
        LeaveCriticalSection((LPCRITICAL_SECTION)((char *)cache + 0x1C));
        return ret;
    }
    o[0x0C / 4] = 0;                         // the CS stays locked (as in the original)
    return r;
}


// F3AudioNotifInitXAudio2System  (0x1461BF0 - 0x1461C14)  -- the
// InitializeXAudio2System ICommand thunk (CInitializeXAudio2System).
// No-arg, stdcall, retn 0.  Stage a 1-slot allocation in the audio allocation
// cache (unk_1DDC830, g_unk_1DDC830 -- the 28-byte cache object the
// InitVirtualFileSystem path builds) via VfsAllocCacheAlloc (wait = 1) --
// returns 0 when the cache is not initialised (+0x18 == 0, the only path live
// in this build, where g_unk_1DDC830 is zero BSS because InitVirtualFileSystem
// is never reached, the archive slot being null).  On success, install the
// CInitializeXAudio2System vftable into the staged object, then finalize the
// cache (VfsAllocCacheFinalize -- the staged object's ICommand slot 1 reports
// its 4-byte size, which fits the element, so the slot is returned to the
// pool and the critical section released).
// [NOT byte-identical] placement-dependent (relative calls to the
// VfsAllocCacheAlloc / VfsAllocCacheFinalize callees) and refs the high-VA
// global g_unk_1DDC830 (0x01DDC830).
static void *F3AudioNotifXAudio2SystemDtor(void *obj, int free)
{
    *(DWORD *)obj = 0x01B6F458;   // &NLHAudio::NThreading::ICommand::`vftable' (original VA)
    if (free & 1)
        LHFree(obj);
    return obj;
}

// F3AudioNotifXAudio2SystemSize  (0x1462740 - 0x1462746 / 0x1462120 - 0x1462126)  -- the
// ICommand "size getter" (slot 1 of the CInitializeXAudio2System / CShutdownXAudio2System
// vftables).  Both original addresses emit the same 6-byte body (mov eax, 4; retn) --
// no args, no globals, no calls.  [BYTE-IDENTICAL] placement-independent.
static __declspec(naked) int F3AudioNotifXAudio2SystemSize(void)
{
    __asm {
        mov eax, 4
        retn
    }
}

// F3AudioNotifXAudio2SystemAtExitInit  (0x14601F0 - 0x14601FF)  -- the dynamic atexit
// destructor for the badAllocExceptionPtr shared_ptr (the atexit destructor thunk).
// Gated on the process-delegate global (g_dword_1DDC820) -- when non-null, stage a
// 1-slot allocation from the audio-comms command-wrapper allocation cache
// (g_unk_1DDCCE8, 0x1DDCCE8) via VfsAllocCacheAlloc (wait = 1), install the NMixer
// CInitializeXAudio2System vftable (0x01B711A0) into the staged object when one is
// staged, then finalize the cache (VfsAllocCacheFinalize -- unconditional inside the
// gate, as in the original: the jz skips only the vftable store, never the finalize).
// The original's dead tail-jump chain (the ecx scratch register computed from the
// dword_1DDC820 +0x0C dereference and the sub_1495860() call whose return value is
// overwritten before use) is not reproduced.  [NOT byte-identical] placement-dependent
// (relative E8 calls to the VfsAllocCacheAlloc / VfsAllocCacheFinalize callees) and
// refs the high-VA globals g_dword_1DDC820 / g_unk_1DDCCE8.
static void F3AudioNotifXAudio2SystemAtExitInit(void)
{
    if (g_dword_1DDC820 == 0)
        return;
    DWORD *obj = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDCCE8, 1);
    if (obj != 0)
        obj[0] = (DWORD)kCInitializeXAudio2SystemAtExitVftable;
    VfsAllocCacheFinalize(g_unk_1DDCCE8);
}

// F3AudioNotifXAudio2SystemAtExitShutdown  (0x1460200 - 0x1460210)  -- the dynamic atexit
// destructor for the badAllocExceptionPtr shared_ptr (the atexit destructor thunk):
// the shutdown path, the sibling of F3AudioNotifXAudio2SystemAtExitInit.  Gated on the
// process-delegate global (g_dword_1DDC820) -- when non-null, call the sub_1495860() getter
// (its return value is passed to the sub_14956F0 thunk, which tail-jumps to sub_148DB00 and
// ignores it), stage a 1-slot allocation from the same audio-comms command-wrapper
// allocation cache (g_unk_1DDCCE8, 0x1DDCCE8) via VfsAllocCacheAlloc (wait = 1), install the
// NMixer CShutdownXAudio2System vftable (0x01B711B0) into the staged object when one is
// staged, then finalize the cache (VfsAllocCacheFinalize -- unconditional inside the gate,
// as in the original: the jz skips only the vftable store, never the finalize).  The
// original's dead sub_1495860()/sub_14956F0 tail-jump chain is not reproduced -- the getter
// return value is dead (the thunk tail-jumps into sub_148DB00, which takes no arguments).
// [NOT byte-identical] placement-dependent (relative E8 calls to the VfsAllocCacheAlloc /
// VfsAllocCacheFinalize callees) and refs the high-VA globals g_dword_1DDC820 / g_unk_1DDCCE8.
static void F3AudioNotifXAudio2SystemAtExitShutdown()
{
    if (g_dword_1DDC820 == 0)
        return;
    DWORD *obj = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDCCE8, 1);
    if (obj != 0)
        obj[0] = (DWORD)kCShutdownXAudio2SystemAtExitVftable;
    VfsAllocCacheFinalize(g_unk_1DDCCE8);
}

static const void *kCInitializeXAudio2SystemVftable[] = {
    (const void *)F3AudioNotifXAudio2SystemDtor,   // 0x1463450
    (const void *)F3AudioNotifXAudio2SystemSize,   // 0x1462740
    (const void *)F3AudioNotifXAudio2SystemAtExitInit,   // 0x14601F0
    (const void *)0x534c4146                        // rdata entry (original VA; garbage marker)
};

static const void *kCShutdownXAudio2SystemVftable[] = {
    (const void *)F3AudioNotifXAudio2SystemDtor,   // 0x1463470
    (const void *)F3AudioNotifXAudio2SystemSize,   // 0x1462120
    (const void *)F3AudioNotifXAudio2SystemAtExitShutdown,   // 0x1460200
    (const void *)0x1C40F94                         // rdata entry, original VA
};

static void F3AudioNotifInitXAudio2System()
{
    DWORD *obj = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDC830, 1);
    if (obj != 0) {
        obj[0] = (DWORD)kCInitializeXAudio2SystemVftable;
        VfsAllocCacheFinalize(g_unk_1DDC830);
    }
}

// F3AudioNotifShutdownXAudio2System  (0x14609E0 - 0x1460A04)  -- the
// ShutdownXAudio2System ICommand thunk (CShutdownXAudio2System).  The
// identical shape to F3AudioNotifInitXAudio2System, installing the
// CShutdownXAudio2System vftable.
static void F3AudioNotifShutdownXAudio2System()
{
    DWORD *obj = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDC830, 1);
    if (obj != 0) {
        obj[0] = (DWORD)kCShutdownXAudio2SystemVftable;
        VfsAllocCacheFinalize(g_unk_1DDC830);
    }
}

// F3AudioNotifDefaultFlow  (0x145E040 - 0x145E21B)  -- IMMNotificationClient
// "DefaultFlow" callback (vtable slot 6, 0x01B6F408).  stdcall, 4 stack args
// (self / a / b / c), retn 0x10.  The first parameter is the notification
// object (self); the second and third are flag words (a, b -- the walk only
// happens when both are 0); the fourth is the wide string carried in the
// notification event.  The body:
//   1. sub_1A00310 (the wide-slot ctor, inlined): the c slot is nulled, the
//      wide live-slot counter is bumped (InterlockedIncrement on
//      g_WideSlotCount), and when the wide string is non-empty (non-NULL and
//      not an empty string) a fresh 16-byte wide block is built from it via
//      SharedBlockFromWide (the -1 auto-count case) and stored in the slot.
//   2. When both flags are 0 and the wide string arg is non-NULL: the
//      sub-struct at self+8 is walked -- [self+0x14] (start) is validated
//      against [self+0x18] (end); each 8-byte slot is compared against the
//      fresh id block (by block pointer, or by length + data contents via
//      CompareWideStrings).  On a match, the slot's state word (second DWORD)
//      is tested: 1 -> F3AudioNotifInitXAudio2System (the InitializeXAudio2System
//      thunk), anything else -> F3AudioNotifShutdownXAudio2System (the
//      ShutdownXAudio2System thunk); the self+0x20 word is set to the matched
//      array element pointer; the fresh id block is released and the function
//      returns 0.
//   3. When both flags are 0 and the wide string arg is NULL (the v4 == 0
//      case): F3AudioNotifShutdownXAudio2System is called and the self+0x20
//      word is cleared.
//   4. The fresh id block is released (ReleaseSharedSlotWide) and the
//      function returns 0 (whether the walk matched, found nothing, or was
//      skipped because a flag was set).
// [NOT byte-identical] placement-dependent (relative E8 calls to the wide
// slot ctor / SharedBlockFromWide / the ReleaseSharedSlotWide family, the
// CompareWideStrings comparator, the VfsAllocCacheAlloc / Finalize pair, and
// the InitializeXAudio2System / ShutdownXAudio2System thunks -- the original
// body walks the slot array and dispatches through the pair).
static long __stdcall F3AudioNotifDefaultFlow(void *self, unsigned a, unsigned b, void *c)
{
    WCHAR *wide = (WCHAR *)c;   // the wide string carried in the fourth arg
    c = 0;                      // ctor: slot = 0
    InterlockedIncrement(&g_WideSlotCount);
    if (wide != 0 && wide[0] != 0)
        c = (void *)SharedBlockFromWide(wide, -1);

    if (a == 0 && b == 0)
    {
        if (wide != 0)
        {
            BYTE *start = *(BYTE **)((BYTE *)self + 0x14);
            BYTE *end   = *(BYTE **)((BYTE *)self + 0x18);
            BYTE *raw   = *(BYTE **)((BYTE *)self + 8);   // the notification object pointer
            F3SharedBuffer *fresh = (F3SharedBuffer *)c;

            if ((unsigned int)start > (unsigned int)end)
                F3InvalidParam();
            if ((unsigned int)(*(DWORD *)((BYTE *)self + 0x14)) > (unsigned int)end)
                F3InvalidParam();

            for (;;)
            {
                if (raw == 0)
                    F3InvalidParam();
                if (start == end)
                    break;
                if (raw != 0 && (unsigned int)start >= *(DWORD *)(*(BYTE **)raw + 0x10))
                    F3InvalidParam();
                F3SharedBuffer *slot = *(F3SharedBuffer **)start;
                if (slot == fresh ||
                    (slot != 0 && fresh != 0 &&
                     ((DWORD *)slot)[1] == ((DWORD *)fresh)[1] &&
                     CompareWideStrings((WCHAR *)((F3SharedBuffer *)slot)->data,
                                        (WCHAR *)((F3SharedBuffer *)fresh)->data) == 0))
                {
                    // matched
                    if (raw != 0 && (unsigned int)start >= *(DWORD *)(*(BYTE **)raw + 0x10))
                        F3InvalidParam();
                    if (((DWORD *)start)[1] == 1)
                        F3AudioNotifInitXAudio2System();
                    else
                        F3AudioNotifShutdownXAudio2System();
                    if (raw != 0 && (unsigned int)start >= *(DWORD *)(*(BYTE **)raw + 0x10))
                        F3InvalidParam();
                    *(DWORD *)((BYTE *)self + 0x20) = (DWORD)start;
                    ReleaseSharedSlotWide((F3SharedBuffer **)&c);
                    return 0;
                }
                if (raw != 0 && (unsigned int)start >= *(DWORD *)(*(BYTE **)raw + 0x10))
                    F3InvalidParam();
                start += 8;
            }
        }
        else
        {
            F3AudioNotifShutdownXAudio2System();
            *(DWORD *)((BYTE *)self + 0x20) = 0;
        }
    }

    ReleaseSharedSlotWide((F3SharedBuffer **)&c);
    return 0;
}


// ============================================================
//  The VfsCacheQuery bring-up chain (VfsCacheQueryImpl 0x14972C0 and its
//  callees): the audio-comms COM object, the CLSystemXAudio2 / CLSystemCommon
//  audio-system objects, the 56-byte query state and the small engine-object
//  release chain.  All the addresses below are the original VAs.
// ============================================================

// x3daudio1_7 import (engine/x3daudio1_7.def).  The original calls it cdecl
// with a single pushed argument at 0x14931E6 (the real function reads three;
// the other two are the dead vtable-call leftovers, exactly as the original).
extern "C" int __cdecl X3DAudioInitialize(int config);

// 0x20B6514: the audio-comms reset critical section (referenced from the CRT
// startup / debug-trace cluster in the original; zeroed BSS stand-in here --
// the same convention as g_cs_20FC8AC).
static CRITICAL_SECTION g_cs_20B6514;

static DWORD g_dword_1DDC928 = 0;         // 0x1DDC928: the audio-comms COM object (the CoCreateInstance ppv)
static DWORD g_dword_1DDC92C = 0;         // 0x1DDC92C: the audio-comms callback/submix handle (vtable[10] out)
static DWORD g_dword_1DDCD3C = 0;         // 0x1DDCD3C: engine object #5 (released by AudioEngineObjectFlush)
static DWORD g_dword_1DDCD40 = 0;         // 0x1DDCD40: engine object #4
static DWORD g_dword_1DDCD44 = 0;         // 0x1DDCD44: engine object #3
static DWORD g_dword_1DDCD48 = 0;         // 0x1DDCD48: engine object #2
static DWORD g_dword_1DDCD4C = 0;         // 0x1DDCD4C: engine object #1
static BYTE  g_byte_1DDCD50 = 0;          // 0x1DDCD50: the engine-chain init gate flag

// 0x1D6D994: the two-word CEngineCallback object block passed to the comms
// object's vtable[6]; the two words are the original CEngineCallback vftable
// and type_info vftable VAs (never called through in this build).
static void *g_off_1D6D994[2] = { (void *)0x01B6FB1C, (void *)0x01B74A5C };

extern const CLSID g_rclsid_1B6FAF8 = { 0x3EDA9B49, 0x2085, 0x498B,
    { 0x9B, 0xB2, 0x39, 0xA6, 0x77, 0x84, 0x93, 0xDE } };   // 0x1B6FAF8: the audio-comms CLSID

extern const IID   g_riid_1B6FAE8  = { 0x581FCF8B, 0xE79F, 0x8345,
    { 0x8A, 0xC6, 0xE2, 0xAD, 0xC4, 0x65, 0xC8, 0xBB } };   // 0x1B6FAE8: the audio-comms IID

// 0x1B7146C: the XMA2 engine CLSID queried by AudioEngineCreateChain; the IID
// it asks for is the plain g_riid_1BF7604 IUnknown above.
extern const CLSID g_rclsid_1B7146C = { 0xCECEC95A, 0xD894, 0x491A,
    { 0xBE, 0xE3, 0x10, 0x5E, 0x2D, 0x9F, 0xB5, 0x6F } };   // 0x1B7146C: the XMA2 engine CLSID

// AudioSystemIsRunning  (0x148CD70 - 0x148CD74)  -- the CLSystemCommon/CLSystemXAudio2
//  vtable[29] slot: return the +0x68 "initialized" byte (thiscall; ECX = the object).
//  [BYTE-IDENTICAL] placement-independent (no calls, no refs).
static __declspec(naked) int AudioSystemIsRunning(int obj)
{
    __asm {
        mov al, [ecx+68h]
        retn
    }
}

// AudioSystemSampleRate  (0x1492200 - 0x1492284)  -- the vtable[25] slot: the
//  cached sample-rate word at +0x1A8.  Returns 0 when the +0x68 flag is clear;
//  otherwise, when the cache is empty, queries the comms object's vtable[4]
//  (g_dword_1DDC928, table-call pattern: f(comms, 0, buf)) into a 1030-byte
//  local and caches the BYTE at local[1030] (movzx) at +0x1A8 on success.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  security-cookie frame) and refs the high-VA global g_dword_1DDC928.
static int AudioSystemSampleRate(void *obj)
{
    DWORD *o = (DWORD *)obj;
    if (*(BYTE *)((char *)obj + 0x68) == 0)
        return 0;
    if (o[0x1A8 / 4] == 0)
    {
        if (g_dword_1DDC928 == 0)
            return 0;
        BYTE local[1032];
        int r = ((int (__cdecl *)(void *, int, BYTE *))(
            ((DWORD **)g_dword_1DDC928)[4]))((void *)g_dword_1DDC928, 0, local);
        if (r < 0)
            return 0;
        o[0x1A8 / 4] = local[1030];
    }
    return (int)o[0x1A8 / 4];
}

// AudioSystemSampleRateProbe  (0x1492300 - 0x149236E)  -- the vtable[31] slot:
//  the same comms vtable[4] query, but returning the INT at local[1048] of a
//  1048-byte local when the result is >= 0 (else 0), gated on the +0x68 flag
//  and the comms object.  [NOT byte-identical] placement-dependent (the E8
//  calls + the security-cookie frame) and refs the high-VA global.
static int AudioSystemSampleRateProbe(void *obj)
{
    if (*(BYTE *)((char *)obj + 0x68) == 0)
        return 0;
    if (g_dword_1DDC928 == 0)
        return 0;
    BYTE local[1052];
    int r = ((int (__cdecl *)(void *, int, BYTE *))(
        ((DWORD **)g_dword_1DDC928)[4]))((void *)g_dword_1DDC928, 0, local);
    return (r < 0) ? 0 : *(int *)(local + 1048);
}

// AudioVectorRangeCtor  (0x1494B50 - 0x1494B87)  -- thiscall + retn 0Ch:
//  the 2-word vector-range constructor.  out = 0; when the vector is null or
//  vec[3] > a4 or a4 > vec[4], __invalid_parameter_noinfo fires (the stores
//  still execute afterwards, as in the original); otherwise out = { vec[0],
//  a4 }.  a3 is never read.  [NOT byte-identical] placement-dependent (the E9
//  tail-call to __invalid_parameter_noinfo) and the retn-0Ch thiscall hybrid.
static void *AudioVectorRangeCtor(void *vec, DWORD *out, DWORD a3, DWORD a4)
{
    (void)a3;
    out[0] = 0;
    DWORD *v = (DWORD *)vec;
    if (v == 0 || v[3] > a4 || a4 > v[4])
        F3InvalidParam();
    out[1] = a4;
    out[0] = v[0];
    return out;
}

// AudioMixListErase  (0x1493BE0 - 0x1493C4D)  -- thiscall + retn 4: unlink one
//  node of the intrusive list whose two-word head pair sits at obj (+0x00 = the
//  "forward" end, the node whose +0x28 word is 0; +0x04 = the "back" end, the
//  node whose +0x24 word is 0) and whose nodes carry
//  {+0x24 back, +0x28 forward, +0x2C owning head}.  No-op unless the node's
//  +0x2C owner word still points at this head; on a match the two neighbours
//  are spliced together (or the head end is retargeted / cleared when the node
//  sits at one end) and the node's three words are zeroed.  Shared with the
//  0x1492770 / 0x1492F6A / 0x1493447 list-maintenance paths.  [NOT
//  byte-identical] placement-dependent (the four unlink cases branch out into
//  their own retn-4 epilogues in the original).
static void AudioMixListErase(void *obj, void *node)
{
    DWORD *h = (DWORD *)obj;
    DWORD *n = (DWORD *)node;
    if (n[0x2C / 4] != (DWORD)h)
        return;
    DWORD fwd = n[0x28 / 4];
    DWORD bwd = n[0x24 / 4];
    if (fwd != 0)
    {
        if (bwd != 0)
        {
            *(DWORD *)((char *)fwd + 0x24) = bwd;
            *(DWORD *)((char *)bwd + 0x28) = fwd;
        }
        else
        {
            h[1] = fwd;
            *(DWORD *)((char *)fwd + 0x24) = 0;
        }
    }
    else
    {
        if (bwd != 0)
        {
            h[0] = bwd;
            *(DWORD *)((char *)bwd + 0x28) = 0;
        }
        else
        {
            h[0] = 0;
            h[1] = 0;
        }
    }
    n[0x24 / 4] = 0;
    n[0x28 / 4] = 0;
    n[0x2C / 4] = 0;
}

// AudioMixListUnlink  (0x1493D30 - 0x1493D9D)  -- thiscall + retn 4: the same
//  head-pair unlink for the sibling node layout {+0x04 back, +0x08 forward,
//  +0x0C owning head} (+0x00 / +0x04 head pair).  Same owner-word gate and the
//  same four unlink cases as AudioMixListErase.  Shared with the 0x1492843 /
//  0x14929BD / 0x1492AC1 / 0x1493013 paths (0x1492A30 among them).
//  [NOT byte-identical] placement-dependent (same branch-out epilogue shape).
static void AudioMixListUnlink(void *obj, void *node)
{
    DWORD *h = (DWORD *)obj;
    DWORD *n = (DWORD *)node;
    if (n[0x0C / 4] != (DWORD)h)
        return;
    DWORD fwd = n[0x08 / 4];
    DWORD bwd = n[0x04 / 4];
    if (fwd != 0)
    {
        if (bwd != 0)
        {
            *(DWORD *)((char *)fwd + 0x04) = bwd;
            *(DWORD *)((char *)bwd + 0x08) = fwd;
        }
        else
        {
            h[1] = fwd;
            *(DWORD *)((char *)fwd + 0x04) = 0;
        }
    }
    else
    {
        if (bwd != 0)
        {
            h[0] = bwd;
            *(DWORD *)((char *)bwd + 0x08) = 0;
        }
        else
        {
            h[0] = 0;
            h[1] = 0;
        }
    }
    n[0x04 / 4] = 0;
    n[0x08 / 4] = 0;
    n[0x0C / 4] = 0;
}

// AudioMixVoiceRelease  (0x1512E20 - 0x1512E60)  -- thiscall: tear one node of
//  the +0x70 / +0x78 / +0x80 lists down.  Releases the +0x1C slot through the
//  CLSystemXAudio2 getter sub_146D840 (0x146D840 -- `mov eax, [g_dword_1DDCCD8]`
//  / `retn`, inlined here) feeding sub_1_1492A20 (0x1492A30, thiscall + retn 4;
//  [remaining stub]), releases the +0x20 object through its vtable[18], then
//  CloseHandle(+0x30).  The original returns the CloseHandle result; every
//  caller discards it, so this is void.  Shared with 0x1492033.  [NOT
//  byte-identical] placement-dependent (the relative E8 calls).
static void AudioMixVoiceRelease(void *obj)
{
    DWORD *o = (DWORD *)obj;
    if (o[0x1C / 4] != 0)
    {
        void *sys = (void *)g_dword_1DDCCD8;        // sub_146D840 (0x146D840)
        ((void (__thiscall *)(void *, int))(void *)0x01492A30)(sys, (int)o[0x1C / 4]);
        o[0x1C / 4] = 0;
    }
    if (o[0x20 / 4] != 0)
    {
        F3CallVtable((void *)o[0x20 / 4], 18);
        o[0x20 / 4] = 0;
    }
    CloseHandle((HANDLE)o[0x30 / 4]);
}

// AudioMixVoiceListDrain  (inlined x3 in the original, 0x1493963 - 0x14939F0)
//  -- drain the head pair at obj+offset: pop the head word, AudioMixListErase
//  the node out, AudioMixVoiceRelease + LHFree it, repeat until the head word
//  is 0.  [NOT byte-identical] placement-dependent.
static void AudioMixVoiceListDrain(void *obj, int offset)
{
    DWORD *head = (DWORD *)((char *)obj + offset);
    DWORD *node = (DWORD *)head[0];
    while (node != 0)
    {
        AudioMixListErase(head, node);
        if (node != 0)
        {
            AudioMixVoiceRelease(node);
            LHFree(node);
        }
        node = (DWORD *)head[0];
    }
}

// AudioMixReleaseListDrain  (inlined x3 in the original, 0x14939F2 - 0x1493A7A)
//  -- the same drain for the +0x88 / +0x90 / +0x98 lists, whose nodes are
//  released through the deleting destructor vtable[0](node, 1) instead of
//  AudioMixVoiceRelease + LHFree.  [NOT byte-identical] placement-dependent.
static void AudioMixReleaseListDrain(void *obj, int offset)
{
    DWORD *head = (DWORD *)((char *)obj + offset);
    DWORD *node = (DWORD *)head[0];
    while (node != 0)
    {
        AudioMixListUnlink(head, node);
        if (node != 0)
            F3CallVtable(node, 0);                  // the releasing-deleting dtor
        node = (DWORD *)head[0];
    }
}

// AudioMixElementVectorPush  (0x1495120 - 0x1495184)  -- thiscall + retn 4:
//  push the word at *value onto the std::vector triple at vec
//  {+0x00 bx allocator block, +0x0C _Myfirst, +0x10 _Mylast, +0x14 _Myend}.
//  With room (_Mylast - _Myfirst < _Myend - _Myfirst) it stores the word and
//  bumps _Mylast; otherwise the original runs the _Myfirst > _Mylast bound
//  check (__invalid_parameter_noinfo) and tail-calls the grow helper
//  sub_1_1495070 (0x1495070, thiscall + retn 10h -- the bx-bucket reallocate /
//  move-insert, itself calling sub_1_1494E80; [remaining stub], reached only
//  through its single caller).  The grow branch's out-iterator pair is a
//  dead local here, exactly as in the original.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls + the grow tail call).
static void AudioMixElementVectorPush(void *vec, void *value)
{
    DWORD *v = (DWORD *)vec;
    DWORD first = v[0x0C / 4];
    DWORD last = v[0x10 / 4];
    int room = (first != 0) ? ((int)(v[0x14 / 4] - first) >> 2) : 0;
    if (((int)(last - first) >> 2) < room)
    {
        *(DWORD *)last = *(DWORD *)value;
        v[0x10 / 4] = last + 1;
        return;
    }
    if (first > last)
        F3InvalidParam();
    DWORD outIter[2];                               // the original's dead var_8
    ((void (__thiscall *)(void *, void *, void *, void *, void *))
        (void *)0x01495070)(vec, outIter, (void *)v[0], (void *)last, value);
}

// AudioMixElementRelease  (0x15133E0 - 0x1513435)  -- thiscall: tear one node
//  of the +0x14C element list down.  Frees the +0x150 slot (the 1-byte
//  nullsub_184 (0x1512DC0) `retn` no-op "dtor" then LHFree), then releases the
//  +0x18C slot through the CLSystemXAudio2 getter sub_146D840 (inlined) feeding
//  sub_1_1492760 (0x1492770, thiscall + retn 4; [remaining stub]).  The
//  original returns that release result; the single caller discards it.
//  [NOT byte-identical] placement-dependent (the relative E8 calls).
static void AudioMixElementRelease(void *obj)
{
    DWORD *o = (DWORD *)obj;
    if (o[0x150 / 4] != 0)
    {
        DWORD slot = o[0x150 / 4];
        if (slot != 0)
        {
            ((void (__thiscall *)(void *))(void *)0x01512DC0)((void *)slot);
            LHFree((void *)slot);
        }
        o[0x150 / 4] = 0;
    }
    if (o[0x18C / 4] != 0)
    {
        void *sys = (void *)g_dword_1DDCCD8;        // sub_146D840 (0x146D840)
        ((void (__thiscall *)(void *, int))(void *)0x01492770)(sys, (int)o[0x18C / 4]);
        o[0x18C / 4] = 0;
    }
}

// AudioSystemShutdown  (0x14938C0 - 0x1493A83)  -- the vtable[28] slot: the
//  CLSystemXAudio2 teardown.  Gated on the +0x68 "initialized" byte: clears
//  +0x64 and +0x68 and the cached sample-rate word at +0x1A8, then drains the
//  +0x14C element list (per node: the vtable[9](node, 1, 0) / vtable[11](node)
//  pair under the (+0x2FE == 0 || +0x2FF == 0) && +0x300 == 0 test, then
//  AudioMixElementVectorPush onto the +0x15C vector and AudioMixElementRelease;
//  the walk ends when a node's +0x0C owner word stops matching &obj[0x14C]),
//  then the three +0x70 / +0x80 / +0x78 voice-list drains
//  (AudioMixVoiceListDrain) and the three +0x88 / +0x98 / +0x90
//  releasing-delete drains (AudioMixReleaseListDrain), in that order.  Always
//  returns 1.  Reachable only on a re-init (the comms object already alive at
//  AudioCommsInit entry), which never happens on the single VfsCacheQuery
//  bring-up.  [NOT byte-identical] placement-dependent (the relative E8 calls,
//  the peeled first-iteration guards on the six drains, and the security-cookie
//  frame).
static int AudioSystemShutdown(void *obj)
{
    DWORD *o = (DWORD *)obj;
    if (*(BYTE *)((char *)obj + 0x68) == 0)
        return 1;

    o[0x64 / 4] = 0;                                // +0x64
    *(BYTE *)((char *)obj + 0x68) = 0;              // +0x68
    o[0x1A8 / 4] = 0;                               // +0x1A8 (the cached rate)

    // the +0x14C element-list drain (the list head word lives at +0x14C and
    // every node points its +0x0C owner word back at it).
    DWORD *headRef = (DWORD *)((char *)obj + 0x14C);
    DWORD *node = (DWORD *)o[0x14C / 4];
    while (node != 0)
    {
        BYTE *b = (BYTE *)node;
        if ((b[0x2FE] == 0 || b[0x2FF] == 0) && b[0x300] == 0)
        {
            ((void (__stdcall *)(void *, int, int))(((DWORD **)node)[9]))(node, 1, 0);
            F3CallVtable(node, 11);
        }
        AudioMixElementVectorPush((char *)obj + 0x15C, &node);
        AudioMixElementRelease(node);
        if (node[0x0C / 4] != (DWORD)headRef)
            break;                                  // the owner word moved on
        node = (DWORD *)node[0x04 / 4];
    }

    AudioMixVoiceListDrain(obj, 0x70);
    AudioMixVoiceListDrain(obj, 0x80);
    AudioMixVoiceListDrain(obj, 0x78);
    AudioMixReleaseListDrain(obj, 0x88);
    AudioMixReleaseListDrain(obj, 0x98);
    AudioMixReleaseListDrain(obj, 0x90);
    return 1;
}

// AudioSystemInitialize  (0x14931C0 - 0x149336B)  -- the vtable[27] slot: the
//  CLSystemXAudio2 initialize.  Calls its own vtable[31] probe (340.29001f,
//  obj+0xA0 -- the extra args are dead), sets the +0x68 flag, feeds the probe
//  result to X3DAudioInitialize, re-zeros the fader / rate float blocks
//  (+0xB4.. / +0xE8.. / +0x11C..), stamps clock() at +0x1A4, clears +0x5C and
//  sets +0x64 = 1, then walks the (always empty in this build) element vector
//  at +0x15C with the __invalid_parameter_noinfo bound checks and a
//  vector-range-ctor tail whose result is discarded.  Returns 1.
//  [NOT byte-identical] placement-dependent (the E8 calls to memset / clock /
//  X3DAudioInitialize / AudioVectorRangeCtor) and refs the float constants
//  340.29001f (0x43AA251F) / 1.0f (0x3F800000).
static int AudioSystemInitialize(void *obj)
{
    DWORD *o = (DWORD *)obj;
    int (*slot31)(void *) = (int (*)(void *))((DWORD **)obj)[31];
    int v3 = slot31(obj);                     // (340.29001f, obj+0xA0 -- dead args)
    *(BYTE *)((char *)obj + 0x68) = 1;
    X3DAudioInitialize(v3);
    memset((char *)obj + 0xB4, 0, 0x34);
    memset((char *)obj + 0xE8, 0, 0x34);
    o[0x11C / 4] = 0; o[0x120 / 4] = 0;
    o[0x124 / 4] = 0; o[0x128 / 4] = 0;
    o[0x12C / 4] = 0; o[0x130 / 4] = 0;
    o[58] = 0;                                // +0xE8
    o[59] = 0;                                // +0xEC
    o[60] = 0x3F800000;                       // +0xF0 = 1.0f
    o[61] = 0;
    o[62] = 0x3F800000;                       // +0xF8 = 1.0f
    o[63] = 0;
    *(float *)((char *)obj + 0x13C) = 0.0f;
    o[80] = 0x3F800000;                       // +0x140 = 1.0f
    o[81] = 0x3F800000;                       // +0x144 = 1.0f
    o[82] = 0x3F800000;                       // +0x148 = 1.0f
    o[78] = 2;                                // +0x138
    o[77] = (DWORD)((char *)obj + 0x13C);     // +0x134 = obj + 0x13C
    o[105] = (DWORD)clock();                  // +0x1A4
    o[23] = 0;                                // +0x5C
    o[25] = 1;                                // +0x64

    // the element-vector walk (the vector at +0x15C is empty in this build --
    // the ctor leaves +0x168 / +0x16C / +0x170 zeroed -- so the loop breaks on
    // the first iteration and the tail ctor is a no-op range copy).
    DWORD *vec = (DWORD *)((char *)obj + 0x15C);
    DWORD *cur = (DWORD *)vec[3];
    DWORD *last = (DWORD *)vec[4];
    if ((unsigned)cur > (unsigned)last)
        F3InvalidParam();
    DWORD *iter = (DWORD *)vec[0];
    if (vec[3] > vec[4])
        F3InvalidParam();
    DWORD *iterEnd = (DWORD *)vec[0];
    for (;;)
    {
        if (iter == 0 || iter != iterEnd)
            F3InvalidParam();
        if (cur == last)
            break;
        DWORD *v8;
        if (iter != 0) v8 = (DWORD *)(*iter);
        else { F3InvalidParam(); v8 = 0; }
        if ((unsigned)cur >= (unsigned)v8[4])
            F3InvalidParam();
        DWORD elem = *cur;
        ((void (__thiscall *)(void *, int, int))(((DWORD **)elem)[9]))((void *)elem, 0, 200);
        DWORD *v9;
        if (iter != 0) v9 = (DWORD *)(*iter);
        else { F3InvalidParam(); v9 = 0; }
        if ((unsigned)cur >= (unsigned)v9[4])
            F3InvalidParam();
        ++cur;
    }
    if (vec[3] > vec[4])
        F3InvalidParam();
    DWORD local;
    AudioVectorRangeCtor(vec, &local, vec[0], vec[3]);   // result discarded
    return 1;
}

// the NLHAudio::NMixer::CLSystemXAudio2 vftable (original 0x01B714B4).  The
// called slots are the local implementations above (25 / 27 / 28 / 29 / 31);
// the untouched slots keep their original-VA entries (never called in this
// build), matching the kCShutdownXAudio2SystemVftable convention.
static const void *kCLSystemXAudio2Vftable[] = {
    (const void *)0x01495190, (const void *)0x0148C1A0, (const void *)0x0148C190,
    (const void *)0x01493070, (const void *)0x014930A0, (const void *)0x01492AE0,
    (const void *)0x014930D0, (const void *)0x01492070, (const void *)0x0148C470,
    (const void *)0x0148C500, (const void *)0x014923D0, (const void *)0x01493370,
    (const void *)0x014935F0, (const void *)0x014925D0, (const void *)0x01492650,
    (const void *)0x01492130, (const void *)0x01492160, (const void *)0x01492180,
    (const void *)0x01492190, (const void *)0x0148C7C0, (const void *)0x014921A0,
    (const void *)0x014921C0, (const void *)0x014921D0, (const void *)0x014921E0,
    (const void *)0x014921F0, (const void *)AudioSystemSampleRate,      // 25
    (const void *)0x01492290, (const void *)AudioSystemInitialize,      // 27
    (const void *)AudioSystemShutdown,       (const void *)AudioSystemIsRunning,  // 28 / 29
    (const void *)0x01493130, (const void *)AudioSystemSampleRateProbe, // 30 / 31
};

// CLSystemCommonCtor  (0x148C3A0 - 0x148C439)  -- thiscall + retn 4: the
//  NLHAudio::NMixer::CLSystemCommon base constructor.  Installs the
//  CLSystemCommon vftable (0x01B70D94), inits the +0x04 critical section, the
//  +0x1C CProcessDelegateThiscall pair (vftable 0x01B70D04, fn 0x0148CBE0 --
//  original VAs, never called in this build), zeroes the worker-pair / float
//  blocks, stores the rwlock at +0x58, the 1.0f pair at +0x30 / +0x34 and the
//  self / fn pair at +0x20 / +0x24, then registers the pair with worker slot 4
//  (VfsWorkerCallbackRegister).  [NOT byte-identical] placement-dependent (the
//  relative E8 calls) and refs the original high-VA vftable constants.
static void *CLSystemCommonCtor(void *obj, DWORD rwlock)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0x01B70D94;                        // CLSystemCommon vftable
    InitializeCriticalSection((CRITICAL_SECTION *)((char *)obj + 4));
    o[7] = 0x01B70D04;                        // CProcessDelegateThiscall vftable (+0x1C)
    o[8] = 0; o[9] = 0; o[10] = 0; o[11] = 0; // +0x20..0x2C
    o[16] = 0; o[17] = 0; o[18] = 0; o[19] = 0;   // +0x40..0x4F
    o[20] = 0; o[21] = 0;                     // +0x50, +0x54
    o[22] = rwlock;                           // +0x58
    o[23] = 0; o[24] = 0; o[25] = 0;          // +0x5C..0x64
    *(BYTE *)((char *)obj + 0x68) = 0;
    o[12] = 0x3F800000;                       // +0x30 = 1.0f
    o[13] = 0x3F800000;                       // +0x34 = 1.0f
    o[10] = 0; o[11] = 0;                     // +0x28, +0x2C
    o[8] = (DWORD)obj;                        // +0x20 = this
    o[9] = 0x0148CBE0;                        // +0x24 = the worker callback fn (original VA)
    VfsWorkerCallbackRegister((void *)((char *)obj + 0x1C), 4);
    return obj;
}

// CLSystemXAudio2Ctor  (0x1493720 - 0x14938B1)  -- thiscall + retn 4: the
//  432-byte NLHAudio::NMixer::CLSystemXAudio2 constructor.  Runs the
//  CLSystemCommon base ctor, installs the CLSystemXAudio2 vftable, zeroes the
//  +0x70.. / +0x14C.. blocks, builds the +0x15C wrapper pair (the 4-byte heap
//  node pointing back at +0x15C), inits the +0x174 bank tree (InitBankTree),
  // seeds the +0x194.. / fader / rate blocks (1.0f pairs, the +0x138 = 2 and
//  the +0x134 -> +0x13C self-link) and clears the +0x64 / +0x68 flags.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the ctor
//  chain / LHAlloc / memset / InitBankTree) and refs the local vftable.
static void *CLSystemXAudio2Ctor(void *obj, DWORD rwlock)
{
    CLSystemCommonCtor(obj, rwlock);
    DWORD *o = (DWORD *)obj;
    o[0] = (DWORD)kCLSystemXAudio2Vftable;
    o[28] = 0; o[29] = 0; o[30] = 0; o[31] = 0;
    o[32] = 0; o[33] = 0; o[34] = 0; o[35] = 0;
    o[36] = 0; o[37] = 0; o[38] = 0; o[39] = 0;      // +0x70..0x9C
    o[83] = 0; o[84] = 0; o[85] = 0; o[86] = 0;      // +0x14C..0x158
    DWORD *tree = (DWORD *)((char *)obj + 0x15C);    // this + 87
    void *wrapper = LHAlloc(4);
    if (wrapper != 0)
        *(DWORD *)wrapper = (DWORD)tree;
    else
        wrapper = 0;
    *(DWORD *)tree = (DWORD)wrapper;
    tree[3] = 0; tree[4] = 0; tree[5] = 0;           // +0x168..0x170
    InitBankTree((void *)((char *)obj + 0x174));     // this + 93 (the two stack args are unused)
    o[101] = 1;                                      // +0x194
    o[102] = 0x8000;                                 // +0x198
    o[103] = 0x3F800000;                             // +0x19C = 1.0f
    o[104] = 0; o[105] = 0; o[106] = 0;              // +0x1A0..0x1A8
    memset((char *)obj + 0xB4, 0, 0x34);
    memset((char *)obj + 0xE8, 0, 0x34);
    o[0x11C / 4] = 0; o[0x120 / 4] = 0;
    o[0x124 / 4] = 0; o[0x128 / 4] = 0;
    o[0x12C / 4] = 0; o[0x130 / 4] = 0;
    o[58] = 0;                                       // +0xE8
    o[77] = (DWORD)((char *)obj + 0x13C);            // +0x134 = obj + 0x13C
    o[59] = 0;                                       // +0xEC
    o[60] = 0x3F800000;                              // +0xF0 = 1.0f
    o[61] = 0;
    o[62] = 0x3F800000;                              // +0xF8 = 1.0f
    o[63] = 0;
    o[79] = 0;                                       // +0x13C
    o[80] = 0x3F800000;                              // +0x140 = 1.0f
    o[81] = 0x3F800000;                              // +0x144 = 1.0f
    o[82] = 0x3F800000;                              // +0x148 = 1.0f
    o[78] = 2;                                       // +0x138
    o[25] = 0;                                       // +0x64
    *(BYTE *)((char *)obj + 0x68) = 0;
    return obj;
}

// AudioEngineObjectFlush  (0x1490470 - 0x14904D4)  -- the gated engine-object
//  release chain: under the g_byte_1DDCD50 gate (cleared first), releases the
//  five engine objects (0x1DDCD4C / 0x1DDCD44 / 0x1DDCD48 / 0x1DDCD40 /
//  0x1DDCD3C, in that order) through their vtable[18] slot, nulling each.
//  Returns the last release result (the old 0x1DDCD3C pointer when it was
//  already null; an uninitialised register on the gated-off path -- modelled
//  as 0).  [NOT byte-identical] placement-dependent (the relative E8 calls)
//  and refs the high-VA globals.
static int AudioEngineObjectFlush(void)
{
    int result = 0;
    if (g_byte_1DDCD50 != 0)
    {
        g_byte_1DDCD50 = 0;
        if (g_dword_1DDCD4C != 0) { F3CallVtable((void *)g_dword_1DDCD4C, 18); g_dword_1DDCD4C = 0; }
        if (g_dword_1DDCD44 != 0) { F3CallVtable((void *)g_dword_1DDCD44, 18); g_dword_1DDCD44 = 0; }
        if (g_dword_1DDCD48 != 0) { F3CallVtable((void *)g_dword_1DDCD48, 18); g_dword_1DDCD48 = 0; }
        if (g_dword_1DDCD40 != 0) { F3CallVtable((void *)g_dword_1DDCD40, 18); g_dword_1DDCD40 = 0; }
        result = (int)g_dword_1DDCD3C;
        if (g_dword_1DDCD3C != 0)
        {
            result = F3CallVtableRet((void *)g_dword_1DDCD3C, 18);
            g_dword_1DDCD3C = 0;
        }
    }
    return result;
}

// AudioEngineParamsLevel  (inlined in the original, 0x148FF0B - 0x148FF2C) --
//  the log10-derived level byte: the original truncates the scaled log10 with
//  `cvttss2si` and then clamps (n + 8) into [0, 8] through the
//  `cmp eax,-8 / jge / mov eax,-8 / add eax,8` pair.  Kept as its own helper
//  because the pattern appears twice (the >= 1.0 and the < 1.0 branch).
static BYTE AudioEngineParamsLevel(int n)
{
    if (n >= 0)
        return 8;
    if (n < -8)
        return 0;
    return (BYTE)(n + 8);
}

// AudioEngineParamsConvert  (0x148FE90 - 0x1490060)  -- the 52-byte audio
//  engine parameter-block conversion (cdecl: the source descriptor, then the
//  destination block; the result is unused by all three callers).  Reads the
//  52-byte descriptor (mixed float / int words -- the +0x04/+0x08/+0x18/+0x20
//  words are converted with `cvtsi2ss`, every other float word with
//  `movss`/`fld`) and writes the 52-byte engine block:
//    +0x00 f  = src[+0x00] f                                    (copy)
//    +0x04 d  = clamp(src[+0x1C] f * 1000, 1, 299) truncated      (x87 round-toward-zero)
//    +0x08 b  = min(src[+0x24] f * 1000, 84) truncated
//    +0x09 b  = 5,  +0x0A/+0x0B b = 6,  +0x0C/+0x0D b = 27         (constants)
//    +0x0E/+0x0F b = (BYTE)(src[+0x28] f * 0.15)
//    +0x10 b / +0x12 b  the log10 level pair: for src[+0x14] f >= 1.0 the
//              (log10(src[+0x14]) * -4) level at +0x10 with +0x12 = 8; else
//              +0x10 = 8 with the (log10(src[+0x14]) * 4) level at +0x12
//              (AudioEngineParamsLevel)
//    +0x11 b  = 4,  +0x13 b = 6                                   (constants)
//    +0x14 f  = src[+0x30] f
//    +0x18 f  = src[+0x04] * 0.01      (int -> float)
//    +0x1C f  = src[+0x08] * 0.01
//    +0x20 f  = src[+0x18] * 0.01
//    +0x24 f  = src[+0x20] * 0.01
//    +0x28 f  = src[+0x10] * src[+0x14] (the >= 1.0 path) / src[+0x10] (else)
//    +0x2C f  = src[+0x2C] f                                    (copy)
//    +0x30 f  = 100.0                                            (constant)
//  The other two callers (sub_1_14905F0 / sub_1_1490780, both remaining stubs)
//  build the same descriptor from an engine descriptor record / from the same
//  fixed default table and hand the block to sub_146D830.
//  [NOT byte-identical] placement-dependent (the three relative E8 calls to
//  ___libm_sse2_log10, AudioEngineParamsLevel and the fld/fstp copies) and
//  refs the high-VA rdata float constants (0.01 / -4.0 / 1.0 / 4.0 / 1000.0 /
//  300.0 / 299.0 / 85.0 / 84.0 / 0.15 / 100.0) as immediates.
static void AudioEngineParamsConvert(const DWORD *src, BYTE *dst)
{
    const float *sf = (const float *)src;
    float *df = (float *)dst;

    dst[0x09] = 5;
    dst[0x0A] = 6;
    dst[0x0B] = 6;
    dst[0x0C] = 27;
    dst[0x0D] = 27;
    dst[0x11] = 4;
    dst[0x13] = 6;

    df[0x18 / 4] = (float)src[0x04 / 4] * 0.01f;
    df[0x1C / 4] = (float)src[0x08 / 4] * 0.01f;
    df[0x20 / 4] = (float)src[0x18 / 4] * 0.01f;
    df[0x24 / 4] = (float)src[0x20 / 4] * 0.01f;

    // The original narrows the log10 double to a float (`cvtsd2ss`) before the
    // scaling multiply, so the scale happens in float precision.
    float logv = (float)log10((double)sf[0x14 / 4]);
    if (sf[0x14 / 4] < 1.0f)
    {
        int level = (int)(logv * 4.0f);
        dst[0x10] = 8;
        dst[0x12] = AudioEngineParamsLevel(level);
        df[0x28 / 4] = sf[0x10 / 4];
    }
    else
    {
        int level = (int)(logv * -4.0f);
        dst[0x10] = AudioEngineParamsLevel(level);
        dst[0x12] = 8;
        df[0x28 / 4] = sf[0x10 / 4] * sf[0x14 / 4];
    }

    {
        // +0x04: clamp to [1.0, 299.0] then truncate (the original saves the
        // control word, ORs 0xC00 in -- the round-toward-zero mode -- and uses
        // `fistp`).
        float v = sf[0x1C / 4] * 1000.0f;
        if (v >= 300.0f)
            v = 299.0f;
        else if (v <= 1.0f)
            v = 1.0f;
        ((DWORD *)dst)[0x04 / 4] = (DWORD)(int)v;
    }
    {
        // +0x08: saturate at 84.
        float v = sf[0x24 / 4] * 1000.0f;
        if (v >= 85.0f)
            v = 84.0f;
        dst[0x08] = (BYTE)(int)v;
    }
    {
        BYTE v = (BYTE)(int)(sf[0x28 / 4] * 0.15f);
        dst[0x0E] = v;
        dst[0x0F] = v;
    }

    df[0x00 / 4] = sf[0x00 / 4];
    df[0x2C / 4] = sf[0x2C / 4];
    df[0x14 / 4] = sf[0x30 / 4];
    df[0x30 / 4] = 100.0f;
}

// AudioEngineCreateChain  (0x1490060 - 0x14902D3)  -- the XMA2 engine create
//  chain (cdecl: the comms object, then the 12-byte id descriptor from
//  AudioEngineChainBuild; returns the last HRESULT).  CoCreateInstance the
//  0x1B7146C engine CLSID as IUnknown, then drives two engine objects through
//  the comms object's vtable[9] creator (kind 4 -> g_dword_1DDCD48, then kind
//  3 -> g_dword_1DDCD44), wiring each one up through its vtable[16]:
//    * the kind-4 object gets the vtable[16](obj, g_dword_1DDCD3C, 1, id, the
//      eight-float 1.0 block, 0) attach, then the AudioEngineParamsConvert
//      block through its vtable[6](obj, 0, block, 52);
//    * the kind-3 object gets vtable[16](obj, g_dword_1DDCD48, id, 1, the
//      zeroed block, 0).
//  Each failure releases the object it just made through vtable[18] and nulls
//  the global; the two vtable[9] creator calls take an eight-argument spec
//  pair (the 28-byte kind block + the 20-byte ppv block), all four calls
//  stdcall-clean their own arguments.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  CoCreateInstance / AudioEngineParamsConvert / F3CallVtableRet + the
//  __security_cookie-free frame) and refs the high-VA CLSID/IID constants.
static int AudioEngineCreateChain(void *a1, void *a2)
{
    const DWORD *id = (const DWORD *)a2;
    DWORD spec[7];      // the kind block: +0x00 kind, +0x04 -> +0x0C, +0x08
                        //   (never written by the original), +0x0C = 0,
                        //   +0x10 = the owner (g_dword_1DDCD3C), +0x14/+0x18
                        //   only for the kind-3 spec
    DWORD out[5];       // +0x00 = 1, +0x04 -> +0x08, +0x08 = the ppv, +0x0C = 0,
                        //   +0x10 = 1
    float scale[8];     // the vtable[16] float block (all 1.0f, +0x0C = 0.0f)
    BYTE  block[52];    // the AudioEngineParamsConvert destination
    DWORD defaults[13]; // the fixed default descriptor table
    float *df = (float *)defaults;
    void *ppv = NULL;
    int result;
    int i;

    result = CoCreateInstance(g_rclsid_1B7146C, NULL, 1, g_riid_1BF7604, &ppv);
    if (result < 0)
        return result;

    spec[0] = 1;
    spec[1] = (DWORD)&spec[3];
    spec[3] = 0;
    spec[4] = (DWORD)g_dword_1DDCD3C;
    out[0] = 1;
    out[1] = (DWORD)&out[2];
    out[2] = (DWORD)ppv;
    out[3] = 0;
    out[4] = 1;

    result = ((int (__stdcall *)(void *, DWORD *, int, int, int, int, DWORD *, DWORD *))
              (((DWORD **)a1)[9]))(a1, (DWORD *)&g_dword_1DDCD48, 1, id[2], 0, 4,
                                   spec, out);
    if (result < 0)
    {
        g_dword_1DDCD48 = 0;
        return result;
    }

    for (i = 0; i < 8; ++i)
        scale[i] = 1.0f;
    scale[3] = 0.0f;
    result = ((int (__stdcall *)(void *, DWORD, int, int, float *, int))
              (((DWORD **)g_dword_1DDCD48)[16]))((void *)g_dword_1DDCD48,
              (DWORD)g_dword_1DDCD3C, 1, id[1], scale, 0);
    if (result < 0)
    {
        result = F3CallVtableRet((void *)g_dword_1DDCD48, 18);
        g_dword_1DDCD48 = 0;
        return result;
    }

    df[0x00 / 4] = 100.0f;
    defaults[0x04 / 4] = (DWORD)(int)-10000;
    defaults[0x08 / 4] = 0;
    df[0x0C / 4] = 0.0f;
    df[0x10 / 4] = 1.0f;
    df[0x14 / 4] = 0.5f;
    defaults[0x18 / 4] = (DWORD)(int)-10000;
    df[0x1C / 4] = 0.02f;
    defaults[0x20 / 4] = (DWORD)(int)-10000;
    df[0x24 / 4] = 0.04f;
    df[0x28 / 4] = 100.0f;
    df[0x2C / 4] = 100.0f;
    df[0x30 / 4] = 5000.0f;
    AudioEngineParamsConvert(defaults, block);
    ((int (__stdcall *)(void *, int, BYTE *, int))
     (((DWORD **)g_dword_1DDCD48)[6]))((void *)g_dword_1DDCD48, 0, block, 0x34);

    spec[0] = 2;
    spec[1] = (DWORD)&spec[3];
    spec[3] = 0;
    spec[4] = (DWORD)g_dword_1DDCD3C;
    spec[5] = 0;
    spec[6] = (DWORD)g_dword_1DDCD48;
    result = ((int (__stdcall *)(void *, DWORD *, int, int, int, int, DWORD *, DWORD *))
              (((DWORD **)a1)[9]))(a1, (DWORD *)&g_dword_1DDCD44, id[1], id[2], 0, 3,
                                   spec, 0);
    if (result < 0)
    {
        g_dword_1DDCD44 = 0;
        return result;
    }

    for (i = 0; i < 8; ++i)
        scale[i] = 0.0f;
    result = ((int (__stdcall *)(void *, DWORD, int, int, float *, int))
              (((DWORD **)g_dword_1DDCD44)[16]))((void *)g_dword_1DDCD44,
              (DWORD)g_dword_1DDCD48, id[1], 1, scale, 0);
    if (result >= 0)
        return result;

    result = F3CallVtableRet((void *)g_dword_1DDCD44, 18);
    g_dword_1DDCD44 = 0;
    return result;
}

// AudioEngineChainBuild  (0x14902E0 - 0x14903B5)  -- the engine-object chain
//  bring-up behind the AudioEngineChainInit gate (cdecl: the comms object, then
//  the descriptor object).  Reads the three-word id block out of the
//  descriptor's vtable[0], creates the four engine objects through the comms
//  object's vtable[9] creator -- kind 5 -> g_dword_1DDCD3C, kind 2 ->
//  g_dword_1DDCD40, then the AudioEngineCreateChain sub-chain (which makes the
//  kind-4 / kind-3 pair), then kind 2 -> g_dword_1DDCD4C -- nulling each global
//  when its creation fails, and always returns 1.  The three dead stores into
//  the unused 12-byte scratch block (the original's var_C / var_8 / var_4
//  triple) are not reproduced.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  AudioEngineCreateChain + the vtable thunks).
static int AudioEngineChainBuild(void *a1, void *a2)
{
    DWORD id[3];        // the descriptor vtable[0] out block (word 0 is unused)
    DWORD spec[4];      // +0x00 = 1, +0x04 -> +0x08, +0x08 = 0, +0x0C = the owner
    int result;

    ((int (__stdcall *)(void *, DWORD *))(F3_VT(a2)[0]))(a2, id);

    result = ((int (__stdcall *)(void *, DWORD *, int, int, int, int, DWORD *, DWORD *))
              (((DWORD **)a1)[9]))(a1, (DWORD *)&g_dword_1DDCD3C, id[1], id[2], 0, 5, 0, 0);
    if (result < 0)
        g_dword_1DDCD3C = 0;

    spec[0] = 1;
    spec[1] = (DWORD)&spec[2];
    spec[2] = 0;
    spec[3] = (DWORD)g_dword_1DDCD3C;

    result = ((int (__stdcall *)(void *, DWORD *, int, int, int, int, DWORD *, DWORD *))
              (((DWORD **)a1)[9]))(a1, (DWORD *)&g_dword_1DDCD40, id[1], id[2], 0, 2,
                                   spec, 0);
    if (result < 0)
        g_dword_1DDCD40 = 0;

    AudioEngineCreateChain(a1, id);               // the result is discarded

    result = ((int (__stdcall *)(void *, DWORD *, int, int, int, int, DWORD *, DWORD *))
              (((DWORD **)a1)[9]))(a1, (DWORD *)&g_dword_1DDCD4C, id[1], id[2], 0, 2,
                                   spec, 0);
    if (result < 0)
        g_dword_1DDCD4C = 0;

    return 1;
}

// AudioEngineChainInit  (0x1490440 - 0x149046A)  -- the gated engine-chain
//  init: returns 1 when the g_byte_1DDCD50 gate is already set, otherwise
//  runs AudioEngineChainBuild and closes the gate on success.  [NOT
//  byte-identical] placement-dependent (the relative E8 calls).
static int AudioEngineChainInit(void *a1, void *a2)
{
    if (g_byte_1DDCD50 != 0)
        return 1;
    int result = AudioEngineChainBuild(a1, a2);
    if (result != 0)
    {
        g_byte_1DDCD50 = 1;
        return 1;
    }
    return result;
}

// AudioCommsReset  (0x146D4F0 - 0x146D555)  -- the audio-comms teardown under
//  the 0x20B6514 critical section (CsGuardAcquire / CsGuardRelease):
//  Sleep(1000), AudioEngineObjectFlush, then releases the comms callback
//  handle (g_dword_1DDC92C, vtable[18]) and the comms object (g_dword_1DDC928,
//  vtable[2]), nulling each.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls) and refs the high-VA globals.
static void AudioCommsReset(void)
{
    F3CsGuard guard;
    CsGuardAcquire(&guard, &g_cs_20B6514, 0);
    Sleep(1000);
    AudioEngineObjectFlush();
    if (g_dword_1DDC92C != 0)
    {
        F3CallVtable((void *)g_dword_1DDC92C, 18);
        g_dword_1DDC92C = 0;
    }
    if (g_dword_1DDC928 != 0)
    {
        F3CallVtable((void *)g_dword_1DDC928, 2);
        g_dword_1DDC928 = 0;
    }
    CsGuardRelease(&guard);
}

// AudioNotifStageShutdownCmd  (0x148DB00 - 0x148DB1E)  -- stage a 1-slot
//  allocation from the audio-comms command-wrapper allocation cache
//  (g_unk_1DDCCE8) via VfsAllocCacheAlloc (wait = 1), install the NMixer
//  CShutdownXAudio2System vftable (0x01B711B0) into the staged object when one
//  is staged, then finalize the cache (unconditional, as in the original).
//  [NOT byte-identical] placement-dependent (the relative E8 calls).
static void AudioNotifStageShutdownCmd(void)
{
    DWORD *obj = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDCCE8, 1);
    if (obj != 0)
        obj[0] = (DWORD)kCShutdownXAudio2SystemAtExitVftable;
    VfsAllocCacheFinalize(g_unk_1DDCCE8);
}

// AudioCommsInit  (0x146D710 - 0x146D832)  -- thiscall + retn 4 (the rwlock
//  on the stack): the audio-comms bring-up.  When the comms object is already
//  alive, shuts it down through the CLSystemXAudio2 vtable[28] +
//  AudioCommsReset.  Then CoInitializeEx(0, 0) + CoCreateInstance over the
//  0x1B6FAF8 CLSID / 0x1B6FAE8 IID (dwClsContext 1); on success the comms
//  object's vtable[5] runs (result kept; the object is released through
//  vtable[2] on failure, else stored at g_dword_1DDC928), a 432-byte
//  CLSystemXAudio2 block is built (g_dword_1DDCCD8), its vtable[27] initialize
//  runs, and the comms object's vtable[6] (the 0x1D6D994 CEngineCallback
//  block) / vtable[10] (the g_dword_1DDC92C handle out) / AudioEngineChainInit
//  chain must all succeed -- any failure stages the shutdown command
//  (AudioNotifStageShutdownCmd) and returns 0.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls + the COM IAT thunks) and refs
//  the high-VA GUID / callback constants.
static int AudioCommsInit(DWORD rwlock)
{
    if (g_dword_1DDC928 != 0)
    {
        F3CallVtable((void *)g_dword_1DDCCD8, 28);
        if (g_dword_1DDC928 != 0)
            AudioCommsReset();
    }
    GetVfsDesc();                                      // the result is discarded
    CoInitializeEx(NULL, 0);                            // COINIT_APARTMENTTHREADED
    void *I = NULL;
    if (CoCreateInstance(g_rclsid_1B6FAF8, NULL, 1, g_riid_1B6FAE8, &I) < 0)
        return 0;
    DWORD *vt = *(DWORD **)I;
    int v2 = ((int (__cdecl *)(void *, int, int))vt[5])(I, 0, -1);
    if (v2 < 0)
        ((void (__cdecl *)(void *))vt[2])(I);
    else
        g_dword_1DDC928 = (DWORD)I;
    if (v2 < 0)
        return 0;
    void *block = LHAlloc(432);
    if (block == 0)
    {
        g_dword_1DDCCD8 = 0;
        AudioNotifStageShutdownCmd();
        return 0;
    }
    DWORD v3 = (DWORD)CLSystemXAudio2Ctor(block, rwlock);
    g_dword_1DDCCD8 = v3;
    if (v3 == 0)
    {
        AudioNotifStageShutdownCmd();
        return 0;
    }
    F3CallVtable((void *)v3, 27);                      // AudioSystemInitialize
    if (((int (__cdecl *)(void *, void *))(
            ((DWORD **)g_dword_1DDC928)[6]))(
            (void *)g_dword_1DDC928, (void *)g_off_1D6D994) < 0)
    {
        AudioNotifStageShutdownCmd();
        return 0;
    }
    if (((int (__cdecl *)(void *, DWORD *, int, int, int, int, int))(
            ((DWORD **)g_dword_1DDC928)[10]))(
            (void *)g_dword_1DDC928, &g_dword_1DDC92C, 0, 0, 0, 0, 0) < 0)
    {
        AudioNotifStageShutdownCmd();
        return 0;
    }
    if (AudioEngineChainInit((void *)g_dword_1DDC928, (void *)g_dword_1DDC92C) == 0)
    {
        AudioNotifStageShutdownCmd();
        return 0;
    }
    return 1;
}

// AudioCommsObjectReady  (0x146D680 - 0x146D69E)  -- the CLSystemXAudio2
//  vtable[29] readiness probe: 0 when g_dword_1DDCCD8 is null, otherwise the
//  normalised (+0x68 flag) vtable[29] result.  [NOT byte-identical]
//  placement-dependent (the indirect vtable call) and refs the high-VA global.
static int AudioCommsObjectReady(void)
{
    DWORD obj = g_dword_1DDCCD8;
    if (obj == 0)
        return 0;
    int r = F3CallVtableRet((void *)obj, 29);
    return (r & 0xFF) != 0 ? 1 : 0;
}

// AudioSampleRateQuery  (0x148D360 - 0x148D383)  -- the gated sample-rate
//  query: 0 unless the command-wrapper cache is bound (g_byte_1DDCCE0) and the
//  comms object is ready (AudioCommsObjectReady), otherwise the CLSystemXAudio2
//  vtable[25] result on g_dword_1DDCCD8.  [NOT byte-identical] placement-
//  dependent (the relative E8 calls) and refs the high-VA globals.
static int AudioSampleRateQuery(void)
{
    if (g_byte_1DDCCE0 == 0 || !AudioCommsObjectReady())
        return 0;
    return F3CallVtableRet((void *)g_dword_1DDCCD8, 25);
}

// AudioCommsCacheBind  (0x148D220 - 0x148D253)  -- one-time (g_byte_1DDCCE0)
//  bind: builds the 60/4096 audio-comms command-wrapper allocation cache
//  (g_unk_1DDCCE8) through VfsAllocCacheCtor, runs the AudioCommsInit COM
//  bring-up (the result is discarded -- the original ignores it), sets the
//  g_byte_1DDCCE0 gate and returns 1.  Returns 0 when the gate is already set
//  or the cache ctor fails.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls) and refs the high-VA globals.
static int AudioCommsCacheBind(DWORD rwlock)
{
    if (g_byte_1DDCCE0 != 0)
        return 0;
    if (VfsAllocCacheCtor(g_unk_1DDCCE8, 60, 4096) == 0)
        return 0;
    AudioCommsInit(rwlock);
    g_byte_1DDCCE0 = 1;
    return 1;
}

// VfsCacheQueryStateCtor  (0x1496E90 - 0x1496EDC)  -- thiscall + retn 4: the
//  56-byte VfsCacheQuery state constructor.  Zeroes +0x00..0x24, sets +0x1C =
//  1, stores the rwlock at +0x28, sets +0x30 / +0x34 = 1, then fills +0x2C
//  with GetRwLockCriticalSection() and +0x00 with AudioSampleRateQuery().
//  [NOT byte-identical] placement-dependent (the relative E8 calls).
static void *VfsCacheQueryStateCtor(void *obj, DWORD rwlock)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0; o[1] = 0; o[2] = 0; o[3] = 0; o[4] = 0; o[5] = 0; o[6] = 0;
    o[7] = 1;                                       // +0x1C
    o[8] = 0; o[9] = 0;                             // +0x20, +0x24
    o[10] = rwlock;                                 // +0x28
    o[11] = 0;                                      // +0x2C
    o[12] = 1; o[13] = 1;                           // +0x30, +0x34
    o[11] = (DWORD)GetRwLockCriticalSection();      // +0x2C
    o[0] = (DWORD)AudioSampleRateQuery();           // +0x00
    return obj;
}

// VfsCacheQueryImpl  (0x14972C0 - 0x1497324)  -- one-time (g_dword_1DDCD74)
//  concurrency init: the 8-byte Concurrency reader-writer lock (the 0x1515710
//  ctor zeroes both words), the AudioCommsCacheBind bind (the rwlock passed
//  through to the COM bring-up) and the 56-byte VfsCacheQueryStateCtor query
//  state.  Returns the bind result (0) on a bind failure, else 1.  On the
//  56-byte OOM path the original still calls the ctor with ECX = 0 (a null
//  write -- never taken in practice); modelled as storing 0.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  LHAlloc / bind / ctor callees) and refs the high-VA globals.
static int VfsCacheQueryImpl(void)
{
    if (g_dword_1DDCD74 != 0)
        return 0;
    void *lock = LHAlloc(8);                        // the Concurrency RWLock (8 bytes)
    DWORD rwlock = 0;
    if (lock != 0)
    {
        *(DWORD *)lock = 0;                         // _ReaderWriterLock ctor (0x1515710)
        *(DWORD *)((char *)lock + 4) = 0;
        rwlock = (DWORD)lock;
    }
    if (AudioCommsCacheBind(rwlock) == 0)
        return 0;
    void *q = LHAlloc(56);                          // the 56-byte query state
    g_dword_1DDCD74 = (q != 0) ? (DWORD)VfsCacheQueryStateCtor(q, rwlock) : 0;
    return 1;
}


// VfsCacheQueryInit  (0x146D8E0 - 0x146D8E7)  -- the retn-4 wrapper around
//  VfsCacheQueryImpl (the (ECX) argument is unused).
extern int VfsCacheQueryInit(int unused) { (void)unused; return VfsCacheQueryImpl(); }


// AudioNodeListInit  (sub_147D080 -> 0x147D080 - 0x147D0F2)  -- thiscall.  The
//  32-byte provider/audio node-list block: +0x00 = a 4-byte wrapper holding
//  the node pointer (0 on OOM); +0x18 = a 20-byte self-linked block whose
//  [0]/[1]/[2] DWORDs all point back into itself, with bytes +0x10 and +0x11
//  set to 1 (0 on OOM); +0x1C = 0.  Returns the node.  [NOT byte-identical]
//  placement-dependent (the LHAlloc E8 call).
extern void *AudioNodeListInit(void *node)
{
    DWORD *n = (DWORD *)node;

    DWORD *wrapper = (DWORD *)LHAlloc(4);
    if (wrapper != 0)
        *wrapper = (DWORD)node;
    else
        wrapper = 0;
    n[0] = (DWORD)wrapper;

    DWORD *blk = (DWORD *)LHAlloc(20);
    if (blk != 0)
        blk[0] = 0;
    if ((DWORD)blk != (DWORD)-4)
        blk[1] = 0;
    if ((DWORD)blk != (DWORD)-8)
        blk[2] = 0;
    if (blk != 0)
    {
        ((BYTE *)blk)[0x10] = 1;
        n[6] = (DWORD)blk;
        ((BYTE *)blk)[0x11] = 1;
        blk[1] = (DWORD)blk;
        blk[0] = (DWORD)blk;
        blk[2] = (DWORD)blk;
    }
    n[7] = 0;
    return node;
}


// VfsProviderAlloc  (0x1477DA0 - 0x1477E55)  -- thiscall.  Fill the caller-
//  provided 32-byte provider-query block (the this in ECX): +0x00 = count,
//  +0x04 = totalBytes, +0x08 = totalBytes / count, +0x0C = the data buffer
//  (LHAlloc(totalBytes + (a6 ? (totalBytes / count) * a5 : 0))), +0x10 = 0,
//  +0x14 = totalBytes / count, +0x18 (byte) = a6, +0x19 (byte) = a4,
//  +0x1C = a5; then the buffer is filled (bound = totalBytes / count; for
//  v9 = 0 .. bound-2: *(buffer + v9 * count + (a6 ? v9 * a5 : 0)) = v9 + 1)
//  and -1 is written at buffer + (bound-1) * count + (a6 ? (bound-1) * a5 : 0).
//  On allocation failure the original int 3 (debug break); this build returns
//  the block with the data pointer zeroed (the original's OOM crash is not
//  reproducible through the C++ heap path).  Returns the block.  [NOT
//  byte-identical] placement-dependent (the LHAlloc call).
extern void *VfsProviderAlloc(void *obj, unsigned int totalBytes, unsigned int count, int a4, unsigned int a5, int a6)
{
    DWORD *blk = (DWORD *)obj;
    DWORD bound = (count != 0) ? totalBytes / count : 0;

    blk[0] = count;
    blk[1] = totalBytes;
    blk[2] = bound;
    blk[4] = 0;
    ((BYTE *)blk)[0x18] = (BYTE)a6;
    ((BYTE *)blk)[0x19] = (BYTE)a4;
    blk[7] = a5;
    blk[5] = bound;

    DWORD v7 = (a6 != 0) ? bound * a5 : 0;
    unsigned int bytes = totalBytes + v7;
    void *buf = (bytes != 0) ? LHAlloc(bytes) : 0;
    blk[3] = (DWORD)buf;

    if (buf != 0 && bound >= 1)
    {
        if (bound >= 2)
        {
            DWORD v9 = 0;
            do
            {
                DWORD v10 = (a6 != 0) ? v9 * (DWORD)a5 : 0;
                *(DWORD *)((char *)buf + (DWORD)v9 * count + v10) = v9 + 1;
                v9++;
            }
            while (v9 + 1 < bound);
        }
        DWORD v12 = bound - 1;
        DWORD v13 = (a6 != 0) ? v12 * (DWORD)a5 : 0;
        *(DWORD *)((char *)buf + (DWORD)v12 * count + v13) = (DWORD)-1;
    }
    return obj;
}


// VfsProviderQueryCtor  (0x14778E0 - 0x147794A)  -- the 72-byte provider-
//  capability query cache (thiscall, retn 8).  No-op (0) when the +0x44 flag is
//  set; otherwise records the descriptor dimension at +0x04/+0x08, allocates the
//  32-byte provider buffer (VfsProviderAlloc over the descriptor's +0x3C byte),
//  and sets the +0x44 flag + returns 1.
static int VfsProviderQueryCtor(void *obj, int a2, int a3)
{
    DWORD *o = (DWORD *)obj;
    if (o[0x44 / 4] != 0)
        return 0;
    o[1] = a3;
    o[2] = a3;
    DWORD *v5 = GetVfsDesc();
    void *block = LHAlloc(32);
    void *p = block ? (void *)VfsProviderAlloc(block, (unsigned int)(a3 * a2), (unsigned int)a2, 1, (unsigned int)((BYTE *)v5)[60], 0) : 0;
    o[0] = (DWORD)p;
    if (p == 0)
        return 0;
    o[0x44 / 4] = 1;
    return 1;
}


// VfsQueryProviderPair  (0x1477990 - 0x14779C8)  -- run the two provider
//  capability queries over the descriptor's (+0x20,+0x28) and (+0x24,+0x2C)
//  dimension pairs (into g_unk_1DDCC40 / g_unk_1DDCC88); returns the AND of the
//  two results.
extern int VfsQueryProviderPair(void)
{
    DWORD *v0 = GetVfsDesc();
    int r1 = VfsProviderQueryCtor(g_unk_1DDCC40, v0[8], v0[10]);
    if (r1 != 0)
        return VfsProviderQueryCtor(g_unk_1DDCC88, v0[9], v0[11]) != 0;
    return r1;
}


//  VfsWorkerAddCallback  (0x1477840 - 0x1477898)  -- append a callback to a
//  worker's callback list: LHAlloc(12); the new 12-byte node holds the list
//  structure (the "data" pointer) at +0, the old tail (the value at +4 of the
//  list) at +4 and the pair pointer (*a3) at +8; bumps the worker's 7-slot
//  group counter (slot 6 of g_dword_1DDC9C8 -- the sub_1477720 sibling, usercall,
//  ecx = the counter slot group address -- threshold 0x3FFFFFFF, throw
//  std::length_error("list<T> too long") via the documented approximation of the
//  original's F3AStringAssign + sub_401BD0 + std::_Throw throw chain); then
//  re-points the list's +4 word at the new node and re-points the old tail's
//  pointee at the new node.  [NOT byte-identical] placement-dependent
//  (the relative E8 calls to LHAlloc and the sub_1477720 sibling) and refs the
//  high-VA globals g_dword_1DDC9C8 / g_dword_1DDC9DC at their original VAs.
//  Both callers ignore the return value.
//
//  int VfsWorkerAddCallback(int listStruct, void **fn, DWORD *counterSlot)
//
//  listStruct  = the data (dword_1DDC9DC[7*index]): the list structure pointer
//  fn          = the address of the pair-pointer local (the pair pointer)
//  counterSlot = the address of the per-worker callback-list-head slot group
//                (&g_dword_1DDC9C8[index*7]; the callee bumps [counterSlot+0x18]
//                 = slot 6 of the group)
static int VfsWorkerAddCallback(int listStruct, void **fn, DWORD *counterSlot)
{
    // the old tail (the value at offset 4 of the list structure)
    DWORD v9 = *(DWORD *)((char *)listStruct + 4);

    // LHAlloc(12)
    DWORD *node = (DWORD *)LHAlloc(12);
    if (node == 0)
    {
        // the original wild-writes addresses 4/8 here (the heap-alloc failure
        // path crashes in the binary) -- treated as a lookup failure for safety;
        // the caller ignores the return.
        return 0;
    }
    node[0] = (DWORD)listStruct;
    if (node != (DWORD *)-4)
        node[1] = v9;
    if (node != (DWORD *)-8)
        node[2] = *(DWORD *)fn;

    // the sub_1477720 sibling (usercall, ecx = counterSlot): bump the worker's
    // 7-slot group counter (slot 6) with threshold 0x3FFFFFFF.
    unsigned *count = (unsigned *)((char *)counterSlot + 0x18);
    if (0x3FFFFFFFu - *count < 1u)
    {
        std::length_error err("list<T> too long");
        if (g_dword_1DDCFC8 != 0)
            g_dword_1DDCFC8(&err);
        throw err;
    }
    ++*count;

    // re-publish: the list structure's +4 word is now the new node, and the old
    // tail's pointee is re-pointed at the new node.
    *(DWORD *)((char *)listStruct + 4) = (DWORD)node;
    *(DWORD *)node[1] = (DWORD)node;

    return (int)v9;
}


// VfsWorkerCallbackRegister  (0x1476D00 - 0x1476D5D)  -- register an 8-byte
//  {vtable, function} callback pair with worker slot `index` (0..6) under that
//  worker's critical section (the CsGuardAcquire/CsGuardRelease pair (sub_1A22480/sub_1A22460) over stru_1DDCA90 +
//  index*24) and its per-worker list (g_dword_1DDC9C8 / g_dword_1DDC9DC).
//  No-op for index >= 7; the add is the VfsWorkerAddCallback above (the CS
//  enter/leave wraps it but is omitted -- the workers are not spawned in this
//  build, so their CS blocks are uninitialised BSS).
extern void VfsWorkerCallbackRegister(void *pair, int index)
{
    if (index < 0 || index >= 7)
        return;
    VfsWorkerAddCallback(g_dword_1DDC9DC[index * 7], &pair, &g_dword_1DDC9C8[index * 7]);
}


// ============================================================
//  CEngineFader (the 976-byte NLHAudio::NFramework::CEngineFader) and the
//  small container helpers its constructor drives.
// ============================================================
//  CCharStringCtor  (0x1488CC0 / 0x14761A0 / 0x1489000)  -- thiscall + retn 8.
//  Builds a 32-byte LHString::CCharString at obj: a 4-byte heap owner node
//  (holding a back-pointer to obj) into obj+0x00, and a `capacity`-byte heap
//  buffer whose three leading words are self-linked (an empty circular list)
//  with a 0x01/0x01 flag pair at its tail (byte capacity-4 / capacity-3),
//  stored into obj+0x18 (count obj+0x1C = 0).  `capacity` is 0x18 (24) for the
//  0x1488CC0 variant, 0x1C (28) for 0x14761A0, 0x2C (44) for 0x1489000.
//  [NOT byte-identical] two relative LHAlloc calls; the OOM branch is
//  replicated (the unguarded tail writes deref the buffer, as the original).
extern void *CCharStringCtor(void *obj, unsigned capacity)
{
    DWORD *o = (DWORD *)obj;
    void *node = LHAlloc(4);
    if (node) *(DWORD *)node = (DWORD)obj;
    o[0] = (DWORD)node;
    DWORD *buf = (DWORD *)LHAlloc(capacity);
    if (buf) { buf[0] = 0; buf[1] = 0; buf[2] = 0; }
    BYTE *b = (BYTE *)buf;
    b[capacity - 3] = 0;
    b[capacity - 4] = 1;
    o[6] = (DWORD)buf;               // obj + 0x18
    b[capacity - 3] = 1;
    buf[1] = (DWORD)buf;
    buf[0] = (DWORD)buf;
    buf[2] = (DWORD)buf;
    o[7] = 0;                         // obj + 0x1C
    return obj;
}
