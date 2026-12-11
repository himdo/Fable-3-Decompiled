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


// forward declaration (the tail of the routine is below)
static long VirtualFileSystemReindexArchives(void *archive, void *vfs,
                                             int entryCount,
                                             F3WString *name, int flags);


//  VirtualFileSystemReindexArchives  (sub_18A9C60 - 0x18AA190)  --
//  rebuild the VFS's name hash index for one archive.
//
//  The original is a thiscall with the ARCHIVE handle in ECX and four
//  stack arguments (the VFS object, the entry count, the name string,
//  the flags), `retn 10h`.  Its head, literally:
//
//    - enter the VFS's critical section (+8);
//    - when the VFS's +0x50 "node map built" byte is clear, run
//      LHVFS::CVirtualFileSystem::RebuildNodeMap (sub_18AA2D0, 490
//      bytes -- it sets +0x50 and re-dispatches this routine over every
//      entry of the +0x20 archive vector) and return its result;
//    - ask the archive for its file list through the archive's own vtable
//      slot 6 with (out = &list, 1, name.len != 0 ? -1 : 2); a null list
//      returns 0x80004005;
//    - otherwise walk the list's 36-byte entries, hash each name
//      (GetWideStringHash, sub_5B20E0) and merge (flags << 12 | index)
//      keys into the VFS's +0x38 hash map.
//
//  [STUB] the hash-merge tail is not ported.  The archive handle
//  installed by this build is the CWin32FileSystem wrapper, whose vtable
//  slot 6 (g_Win32FileSystemVtable[6]) is still a stub, so the file list
//  always comes back null and the whole routine returns 0x80004005 --
//  exactly the original's behaviour while the wrapper's slot 6 is
//  unimplemented.  The tail also needs the +0x38 map's insert / find
//  cluster (sub_5B42E0 / sub_5B2890 / sub_5B29C0 / sub_5B4490 ...),
//  which no other caller in this build reaches.
static long VirtualFileSystemReindexArchives(void *archive, void *vfs,
                                             int entryCount,
                                             F3WString *name, int flags)
{
    LPCRITICAL_SECTION cs = (LPCRITICAL_SECTION)((char *)vfs + 8);

    (void)entryCount;
    (void)flags;

    EnterCriticalSection(cs);

    if (((BYTE *)vfs)[0x50] == 0)
    {
        // the "node map not built yet" path -- dead in this build:
        // VirtualFileSystemCtor (sub_18A98F0) always sets +0x50 to 1.
        LeaveCriticalSection(cs);
        return 0;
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

        // [STUB] the hash-merge tail over the file list.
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


// The LHVFS::CVirtualFileSystem placeholder vtable (the original's rdata
// vftable is at 0x1BF7778).  The reference-counting slots the callers
// dispatch and the "add archive" slot are modelled:
//
//   vt[1]  = sub_5B23D0 -- _InterlockedIncrement(obj + 4)      (AddRef)
//   vt[2]  = sub_5B2410 -- _InterlockedDecrement(obj + 4); at
//                           zero, obj->vt[13](obj, 1)          (Release)
//   vt[10] = sub_18AA190 -- VirtualFileSystemAddArchive, the archive
//                           registration (offset 0x28; the original is a
//                           thiscall + `retn 10h`, the project's vtable
//                           convention passes `self` as the first stdcall
//                           argument)
//
// The remaining slots keep the raw rdata vftable tags they carry in the
// original (0x5B2470 QI, 0x18AA6C0 / 0x18AA930 / ... / sub_18A99A0 at
// vt[11], sub_5B2330 at vt[13]); they are documented no-ops here because
// the VFS query / bank / device methods are still stubs.  Installing the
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
        // destructor (sub_5B2330).  That slot is a documented no-op here.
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

//  The arity-matched placeholder for the slots dispatched with stack
//  arguments.  sub_18AA4C0 (vt[6], the CVirtualFileSystem "file list" / manifest
//  method) is a thiscall taking three stack arguments (`retn 0Ch`), so under
//  the project's "self is the first stdcall argument" vtable convention a
//  call through it must clean 12 bytes too -- routing it through the
//  zero-argument F3VfsStub above instead would leave those 12 bytes on the
//  stack and drift every later frame read (the same trap F3CallVtable's
//  prototype documents).
static long __stdcall F3VfsStub3(void *self, void *a1, void *a2, void *a3)
{
    (void)self; (void)a1; (void)a2; (void)a3;
    return 0;
}

//  The arity-matched placeholder for the vt[7] size-accessor slot.  Every
//  vt[7] dispatch in the build (BankEntrySize and the BankFileSystemOpen / Bink
//  stream-length guards) pushes the object as a single stdcall argument and
//  expects the callee to clean 4, so a zero-argument F3VfsStub here would
//  leave those 4 bytes on the stack and shift every later frame read -- the
//  same trap F3VfsStub3 documents for the 3-argument slots.  Concretely the
//  BankFileSystemOpen guard re-reads its cached out slot from [esp+2Ch] right
//  after the vt[7] call; with the 4-byte drift that load picks up the adjacent
//  zeroed frame slot instead and the `*out = 0` store faults on a null pointer.
//  Reached with the streaming manager as the bank-open entry on the
//  AnimsBankMount / SpeechCallback path (crash #38).
static long __stdcall F3VfsStub1(void *self)
{
    (void)self;
    return 0;
}

static void F3VfsDeletingDtor(void *self, int flag)
{
    (void)self; (void)flag;
}

static const void *F3VirtualFileSystemVtable[] = {
    (const void *)F3VfsStub,        //  0 -- QueryInterface (sub_5B2470) [STUB]
    (const void *)F3VfsAddRef,      //  1 -- AddRef (sub_5B23D0)
    (const void *)F3VfsRelease,     //  2 -- Release (sub_5B2410)
    (const void *)F3VfsStub,        //  3 -- sub_18AA6C0 [STUB]
    // 4 -- sub_18AA930 (the VFS "open"): arity-matched via F3VfsStub3 -- the
    // VfsReloadFileEntry / CLegacyFileOpen-style vt[4] dispatches push three
    // stack arguments (out / key / flag), so a zero-argument stub would leave
    // 12 bytes on the stack and drift every later frame read (the F3VfsStub3
    // trap).  Reached with the streaming manager as the entry once the dir
    // handle reassignment (the InitFrontendData v38 = v19 step) landed.
    (const void *)F3VfsStub3,       //  4 -- sub_18AA930 [STUB] (3 stack args)
    (const void *)F3VfsStub,        //  5 -- sub_18AA770 [STUB]
    (const void *)F3VfsStub3,       //  6 -- sub_18AA4C0 [STUB] (3 stack args)
    // 7 -- sub_18A9870 (the VFS size accessor): arity-matched via F3VfsStub1
    // because the BankEntrySize / BankFileSystemOpen-guard vt[7] dispatches
    // push the object (one stdcall argument, retn 4); a zero-argument stub
    // would drift the guard's later frame reads (the F3VfsStub3 trap).
    (const void *)F3VfsStub1,       //  7 -- sub_18A9870 [STUB] (1 stack arg)
    (const void *)F3VfsStub,        //  8 -- sub_5B2190  [STUB]
    (const void *)F3VfsStub,        //  9 -- sub_5AF450  [STUB]
    (const void *)VirtualFileSystemAddArchive,  // 10 -- AddArchive (sub_18AA190)
    (const void *)F3VfsStub,        // 11 -- sub_18A99A0 [STUB]
    (const void *)F3VfsStub,        // 12 -- sub_18AA7C0 [STUB]
    (const void *)F3VfsDeletingDtor // 13 -- sub_5B2330, the deleting dtor [STUB]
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


// ---- the manager vtable's slots ----
// The original keeps the three vtables of this cluster in one contiguous
// .rdata array at 0x1BF7AE4: [0..2] the CBasicRequestFinalizer vtable
// (0x1BF7AE4), [3..5] the CBasicRequestManager vtable (0x1BF7AF0) and
// [6..8] the embedded COM base vtable (0x1BF7AFC).  The split below keeps
// that layout (the base vtable is the tail of the manager array).

//  CBasicRequestManagerDeletingDtor  (sub_5BBD20 - 0x5BBD20 - 0x5BBD43)  --
//  the manager vt[0] deleting dtor (thiscall + retn 4, the free flag on the
//  stack): run the complete-object dtor sub_18A4740, then free the object
//  through the heap when the flag bit is set; return the object.
//  [NOT byte-identical] placement-dependent (the two E8 calls).  The
//  complete-object dtor sub_18A4740 (re-store both vtables, sub_5BBD60, the
//  +0x40 queue-item free walk, sub_5BC4F0 and the CThread stop / join)
//  stays a [remaining stub] -- this path only runs when the very first
//  CreateThread of the singleton fails.
static void *CBasicRequestManagerDeletingDtor(void *obj, int freeFlag)
{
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

// The LHVFS::CBasicRequestManager vtable (the original 0x1BF7AF0, 3 slots):
// vt[0] the deleting dtor, vt[1] the worker thread body, vt[2] sub_1C6E058.
// [remaining stub] vt[2] (the releasing-deleting dtor pair's second half) --
// nothing dispatches it in this build.
static void *g_CBasicRequestManagerVtable[6] =
{
    (void *)CBasicRequestManagerDeletingDtor,    // [0] sub_5BBD20
    (void *)CBasicRequestManagerThread,          // [1] sub_18A47A0
    (void *)0x01C6E058,                          // [2] sub_1C6E058 [STUB]
    // [3..5] the embedded COM base vtable (the original 0x1BF7AFC), which is
    // exactly the tail of this array -- the object's +0x14 member points at
    // entry 3 below.
    (void *)CBasicRequestManagerQueryInterface,  // [3] sub_5BC380
    (void *)CBasicRequestManagerAddRef,          // [4] sub_5BC360
    (void *)CBasicRequestManagerRelease          // [5] sub_5BC370
};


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
// sub_5BBF20, vt[1] the finalizer thread body, vt[2] sub_1C6E06C.
// [remaining stub] vt[0] / vt[2] -- nothing dispatches them in this build.
static void *g_CBasicRequestFinalizerVtable[3] =
{
    (void *)0x005BBF20,                          // [0] sub_5BBF20 [STUB]
    (void *)CBasicRequestFinalizerThread,        // [1] sub_18A4420
    (void *)0x01C6E06C                           // [2] sub_1C6E06C [STUB]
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


// VfsCacheQueryImpl  (0x14972C0 - 0x149731C)  -- one-time (g_dword_1DDCD74)
//  concurrency init: the 8-byte Concurrency reader-writer lock + the 56-byte
//  query state.  [STUB] the lock / state builders (sub_148D220 / sub_1496E90)
//  are unimplemented, treated as their success values.
static int VfsCacheQueryImpl(void)
{
    if (g_dword_1DDCD74 != 0)
        return 0;
    void *lock = LHAlloc(8);              // the Concurrency RWLock (8 bytes)
    (void)lock;                           // sub_148D220 (bind lock) -- stub, success
    void *q = LHAlloc(56);                // the 56-byte query state
    g_dword_1DDCD74 = (q != 0) ? (DWORD)q : 0;   // sub_1496E90 (identity) -- stub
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
