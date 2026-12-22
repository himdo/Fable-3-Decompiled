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



// sub_61E6A0 (thiscall) -- copy-assign the 8-byte pair `this = a2`, taking a
// refblock reference (the shared-pair copy-assign).
static void *SehVecCopyElem(void *elem, const void *a2)
{
    DWORD *t = (DWORD *)elem;
    t[0] = *(DWORD *)a2;
    t[1] = *(DWORD *)((char *)a2 + 4);
    if (t[1] != 0)
        InterlockedIncrement((volatile LONG *)t[1]);
    return elem;
}


// sub_6223A0 (cdecl) -- copy the elements in [srcBegin, srcEnd) to dstBegin,
// taking a refblock reference on each.  Returns the new dst end.
static void *SehVecCopy(void *srcBegin, void *srcEnd, void *dstBegin)
{
    char *s = (char *)srcBegin, *e = (char *)srcEnd, *d = (char *)dstBegin;
    if (s == e)
        return dstBegin;
    do
    {
        if (d != 0)
        {
            *(void **)d       = *(void **)s;
            void *rb          = *(void **)(s + 4);
            *(void **)(d + 4) = rb;
            if (rb != 0)
                InterlockedIncrement((volatile LONG *)rb);
        }
        s += 8;
        d += 8;
    } while (s != e);
    return d;
}


// sub_622BB0 (cdecl) -- fill count 8-byte slots at dstBegin with the value
// pair, taking a refblock reference on each.
static void SehVecFill(void *dstBegin, int count, const void *value)
{
    char   *d      = (char *)dstBegin;
    void   *vobj   = *(void **)value;
    void   *vrb    = *(void **)((char *)value + 4);
    for (int i = 0; i < count; ++i)
    {
        if (d != 0)
        {
            *(void **)d       = vobj;
            *(void **)(d + 4) = vrb;
            if (vrb != 0)
                InterlockedIncrement((volatile LONG *)vrb);
        }
        d += 8;
    }
}


// sub_623320 (stdcall) -- fill count slots, return the new dst end.
static void * __stdcall SehVecFillRet(void *dstBegin, int count, const void *value)
{
    SehVecFill(dstBegin, count, value);
    return (char *)dstBegin + 8 * count;
}


// sub_624910 (stdcall) -- copy [srcBegin, srcEnd) to dstBegin, return the new dst end.
static void * __stdcall SehVecCopyRet(void *srcBegin, void *srcEnd, void *dstBegin)
{
    return SehVecCopy(srcBegin, srcEnd, dstBegin);
}


// sub_621970 (cdecl) -- assign the value pair over the [a1, a2) slots, first
// releasing each old refblock that differs from the new one.
static void SehVecAssignRange(void *a1, void *a2, const void *value)
{
    char  *s       = (char *)a1, *e = (char *)a2;
    void  *newObj  = *(void **)value;
    void  *newRb   = *(void **)((char *)value + 4);
    while (s != e)
    {
        void *oldRb = *(void **)(s + 4);
        if (oldRb != newRb)
        {
            if (oldRb != 0 && InterlockedDecrement((volatile LONG *)oldRb) == 0)
            {
                void **b = (void **)oldRb;
                ((void (*)(void *))b[1])(b[2]);
                LHFree(oldRb);
            }
            *(void **)s       = newObj;
            *(void **)(s + 4) = newRb;
            if (newRb != 0)
                InterlockedIncrement((volatile LONG *)newRb);
        }
        s += 8;
    }
}


// sub_61F580 (cdecl) -- allocate 8 * count bytes; throws stdext::bad_alloc when
// the size overflows (0xFFFFFFFF / count < 8).  That path is unreachable here,
// so the throw is emulated with a plain C++ throw.
static void *SehVecAlloc(unsigned int count)
{
    if (count != 0 && 0xFFFFFFFFu / count < 8u)
        throw 1;   // the original throws stdext::bad_alloc
    return LHAlloc(8 * count);
}


// the exception hook shared by the overflow paths (the original's
// dword_1DDCFC8 at 0x01DDCFC8; 0 here -- the callback is never armed)
extern void (*g_dword_1DDCFC8)(const void *) = 0;


// SehVecThrowLengthError  (0x624480 - 0x624509)  -- throw
// std::length_error("vector<T> too long")
//
// Thiscall; always throws.  The original builds the "vector<T> too long"
// 18-byte string (F3AStringAssign, the SSO-cap-15 F3AString), seeds the
// 8-byte exception record {&std::logic_error::vftable, "unknown"}, copies
// the string into a fresh 20-byte buffer (sub_401BD0), overwrites the record
// vftable with &std::length_error::vftable, invokes the non-NULL callback at
// the high-VA global dword_1DDCFC8 (0x01DDCFC8), destroys the record via its
// vftable slot +8, and throws with std::_Throw.  Emulated with a plain C++
// std::length_error throw matching the other overflow paths in this module.
// [NOT byte-identical] refs the exception machinery (F3AStringAssign,
// sub_401BD0, the dword_1DDCFC8 callback, the std::length_error vftable,
// std::_Throw).  Unreachable for a video vector this size.
__declspec(noreturn) static void SehVecThrowLengthError()
{
    std::length_error err("vector<T> too long");
    if (g_dword_1DDCFC8 != 0)
        g_dword_1DDCFC8(&err);
    throw err;
}


// sub_624D60 (thiscall + retn 0x10) -- insert `count` copies of the `value`
// 8-byte pair at byte position `position`, growing the allocation when needed.
//   obj       = the 24-byte video vector
//   position  = byte offset of the insertion point (== current for push_back)
//   count     = number of elements to insert
//   value     = pointer to the 8-byte {obj, refblock} pair to insert
static void *SehVecInsert(void *obj, void *position, int count, void *value)
{
    DWORD *v       = (DWORD *)obj;
    DWORD  begin   = v[3];
    DWORD  current = v[4];
    DWORD  capEnd  = v[5];
    DWORD  capacity = (begin != 0) ? (capEnd - begin) / 8 : 0;

    if (count == 0)
        return obj;

    DWORD n = (current - begin) / 8;
    if (0x1FFFFFFFu - n < (DWORD)count)
        SehVecThrowLengthError();
    DWORD newCount = n + (DWORD)count;

    DWORD local[2];   // the insert value; {value pointer, 0} until copied
    local[0] = (DWORD)value;
    local[1] = 0;

    char *pos = (char *)position;
    char *cur = (char *)current;

    if (capacity >= newCount)
    {
        // In-place insert: shift [pos, cur) right by count*8 (taking a
        // reference on the moved elements), fill the vacated [pos, pos+count*8)
        // (and any slots past the old current) with the value, advance current.
        // Unreachable for push_back (the grow path always reallocates).
        SehVecCopyElem(local, value);
        DWORD tail = (DWORD)(cur - pos) / 8;
        SehVecCopyRet(pos, cur, pos + 8 * count);
        SehVecAssignRange(pos, pos + 8 * count, local);
        if ((DWORD)count > tail)
            SehVecFill(cur, (int)((DWORD)count - tail), local);
        v[4] = (DWORD)cur + 8 * count;
        SehVecDestructElem(local);
        return obj;
    }

    // Reallocation: grow by 1.5x (clamped to newCount, overflow -> bad_alloc),
    // fill the value at the insertion point, move the prefix and suffix into the
    // new storage, destroy + free the old storage, repoint the vector.
    DWORD newCap;
    if (0x1FFFFFFFu - capacity / 2 >= capacity)
    {
        DWORD grown = capacity / 2 + capacity;
        newCap = (grown < newCount) ? newCount : grown;
    }
    else
    {
        newCap = newCount;
    }
    char *newBuf = (char *)SehVecAlloc(newCap);
    if (newBuf == 0)
        return obj;
    DWORD posIndex = (DWORD)(pos - (char *)begin) / 8;
    SehVecFill(newBuf + 8 * posIndex, count, value);
    SehVecCopy((char *)begin, pos, newBuf);
    SehVecCopy(pos, cur, newBuf + 8 * ((DWORD)count + posIndex));
    if (begin != 0)
    {
        // destroy the old elements [begin, current): release each refblock
        // (zero -> dtor + LHFree).  (The original does this via
        // SehBlockArrayDtor; the memory is freed immediately after, so the
        // element zeroing that helper also performs is omitted.)
        for (char *i = (char *)begin; i != (char *)current; i += 8)
        {
            void *block = *(void **)(i + 4);
            if (block != 0 && InterlockedDecrement((volatile LONG *)block) == 0)
            {
                void **b = (void **)block;
                ((void (*)(void *))b[1])(b[2]);
                LHFree(block);
            }
        }
        LHFree((void *)begin);
    }
    v[3] = (DWORD)newBuf;
    v[4] = (DWORD)newBuf + 8 * newCount;
    v[5] = (DWORD)newBuf + 8 * newCap;
    SehVecDestructElem(local);
    return obj;
}


// sub_6213F0 (thiscall + retn 8) -- bounds-checked element access.  `obj` is
// the {buffer, begin} pair (buffer = the self-ref wrapper, begin = the storage
// base); the original bounds-checks begin + 8*index against [vector+12, +16]
// (== [begin, current], reached through buffer[0] == &vector) and, on success,
// writes {buffer, begin + 8*index} to `out` and returns it.
static void *SehVecAt(void *obj, void **out, int index)
{
    DWORD *pair = (DWORD *)obj;
    DWORD  buffer = pair[0];
    if (buffer == 0)
        return 0;   // the original's __invalid_parameter_noinfo (unreachable)
    DWORD vec      = *(DWORD *)buffer;
    DWORD indexPos = pair[1] + 8 * (DWORD)index;
    if (indexPos < vec + 12 || indexPos > vec + 16)
        return 0;   // the original's __invalid_parameter_noinfo (out of range)
    out[0] = (void *)buffer;
    out[1] = (void *)indexPos;
    return out;
}


// sub_625600 (thiscall + retn 0x10) -- the push_back grow path: insert one
// element at `current` (growing), then return the iterator to it.  The original
// also validates (current-begin) alignment / ordering; those pass here.
static void *SehVecPushBackGrow(void *obj, void **out, void *value)
{
    DWORD *v = (DWORD *)obj;
    int index = ((DWORD)v[4] - (DWORD)v[3]) / 8;   // the new element's index
    out[0] = 0;
    SehVecInsert(obj, (void *)v[4], 1, value);    // insert at current (grow)
    void *pair[2];
    pair[0] = (void *)v[0];   // buffer (self-ref wrapper)
    pair[1] = (void *)v[3];   // begin (re-read after the grow)
    return SehVecAt(pair, out, index);
}


// sub_625E20 (thiscall + retn 4) -- push_back: append the 8-byte {obj, refblock}
// pair to the video vector, taking a refblock reference.  When the vector is not
// full the element is written in place; otherwise the grow path reallocates.
static void SehVecPushBack(void *obj, void *elem)
{
    DWORD *v = (DWORD *)obj;
    DWORD  begin    = v[3];
    DWORD  capacity = (begin != 0) ? (v[5] - begin) / 8 : 0;
    DWORD  n        = (v[4] - begin) / 8;
    if (n >= capacity)
    {
        void *dummy[2];   // the grow path's caller-side iterator out-buffer
        SehVecPushBackGrow(obj, (void **)dummy, elem);
        return;
    }
    DWORD current = v[4];
    if (current != 0)
    {
        *(DWORD *)current       = *(DWORD *)elem;
        DWORD rb                = *(DWORD *)((char *)elem + 4);
        *(DWORD *)(current + 4) = rb;
        if (rb != 0)
            InterlockedIncrement((volatile LONG *)rb);
    }
    v[4] = current + 8;
}


//  ReleaseVideoFile  (0x61E230 - 0x61E241)  -- the 16-byte video
//  (CLegacyMemoryFile) wrapper dtor: run the object's vtable slot 0
//  (release, the free-it flag = 1) when the pointer is nonzero.  cdecl.
static int ReleaseVideoFile(void *obj)
{
    if (obj != 0)
    {
        void **vt = (void **)(*(void **)obj);
        return (int)((int(__thiscall *)(void *, int))vt[0])(obj, 1);
    }
    return 0;
}


//  MountVideoFile  (0x61BFE0 - 0x61C079)  -- mount a video by shared-slot
//  file id: build the 16-byte CLegacyMemoryFile (CLegacyMemoryFileCtor
//  over the path slot with the 1 / 2 flags), wrap it in the 12-byte
//  { refcount, dtor = ReleaseVideoFile, obj } block, append the value to
//  the +0x30 video vector (SehVecPushBack), then drop the local wrapper
//  reference (the InterlockedDecrement-to-zero -> dtor -> LHFree idiom).
//  The original is thiscall + retn 4 (the owner in ECX, the file id on the
//  stack); here a plain free function.  [NOT byte-identical]
//  placement-dependent (the E8 calls above) and refs the
//  InterlockedDecrement IAT slot at its original high VA.
extern int MountVideoFile(void *obj, F3SharedBuffer **slotId)
{
    void *video = 0;
    void *buf = LHAlloc(16);
    if (buf != 0)
        video = (void *)CLegacyMemoryFileCtor(buf, slotId, 1, 2);
    void *wrapper = 0;
    if (video != 0)
    {
        void *w = LHAlloc(12);
        if (w != 0)
        {
            *(DWORD *)w = 1;
            *(void **)((char *)w + 4) = (void *)ReleaseVideoFile;
            *(void **)((char *)w + 8) = video;
            wrapper = w;
        }
    }
    // The pushed element is the 8-byte {obj, refblock} pair, and the original
    // forms it implicitly: sub_61BFE0 keeps `v8` (the CLegacyMemoryFile) and
    // `lpAddend` (the 12-byte wrapper) in adjacent stack slots at [esp+8h] /
    // [esp+0Ch] and passes &v8, so the pair it hands SehVecPushBack is
    // {video, wrapper}.  Spelling the pair out here keeps the refblock word
    // defined instead of reading whatever local happens to follow.
    void *value[2];
    value[0] = video;
    value[1] = wrapper;
    SehVecPushBack((char *)obj + 0x30, value);
    int result = 0;
    if (wrapper != 0)
    {
        result = (int)InterlockedDecrement((volatile LONG *)wrapper);
        if (result == 0)
        {
            (*(void (*)(void *))(*(void **)((char *)wrapper + 4)))(
                *(void **)((char *)wrapper + 8));
            LHFree(wrapper);
        }
    }
    return result;
}


// 0x2075EAC: the GDB loader wrapper (published by CreateGdbLoader).
static void *g_dword_2075EAC = 0;


//  GdbHashGrow  (0x50A160 - 0x50A213)  -- the GDB reader state block's hash-table
//  grow step: when the new capacity exceeds the old (or the block is empty),
//  allocate a 4*capacity zeroed buffer, rehash the old entries (linear probe
//  from the slot, re-inserting on a same-key match or an empty slot), free
//  the old buffer, and publish the new (capacity, buffer) pair in the block.
//  Same entry layout as the original (the entry pointer at each slot, the
//  key read from *entry, the mask = capacity - 1).  [NOT byte-identical]
//  placement-dependent (the E8 calls to LHAlloc / LHFree / _memset).
static DWORD GdbHashGrow(DWORD newCapacity, DWORD *a2)
{
    DWORD oldCapacity = a2[0];
    if (newCapacity > oldCapacity || oldCapacity == 0)
    {
        DWORD *oldBuffer = (DWORD *)a2[1];   // the old 4*capacity buffer
        DWORD newSize    = 4 * newCapacity;
        DWORD v9         = oldCapacity;      // the number of old slots to walk

        a2[0] = newCapacity;                // [a2+0] = the new capacity
        DWORD *newBuffer = (DWORD *)LHAlloc(newSize);
        a2[1] = (DWORD)newBuffer;            // [a2+4] = the new buffer
        memset(newBuffer, 0, newSize);

        DWORD mask = a2[0] - 1;              // the slot mask (capacity - 1)
        DWORD index = 0;
        while (index < v9)
        {
            DWORD *entry = *(DWORD **)((char *)oldBuffer + 4 * index);
            if (entry != 0)
            {
                DWORD key = *entry;          // the entry's key (*entry)
                DWORD slot = mask & key;     // the initial hash slot
                if (newBuffer[slot] == 0)
                {
                    newBuffer[slot] = (DWORD)entry;   // empty slot: insert
                }
                else
                {
                    // Collision: linear-probe.  The original loop is
                    //   loop: existing = newBuffer[slot]
                    //         if (*existing == key) break;      // equal -> store at slot
                    //         slot = mask & (slot + 1);
                    //         if (newBuffer[slot] == 0) break;  // empty -> store at slot
                    // so the equal-key case keeps the ORIGINAL slot and the
                    // empty-slot case keeps the PROBED slot.
                    for (;;)
                    {
                        DWORD *existing = (DWORD *)newBuffer[slot];
                        if (*existing == key)
                            break;
                        slot = mask & (slot + 1);
                        if (newBuffer[slot] == 0)
                            break;
                    }
                    newBuffer[slot] = (DWORD)entry;
                }
            }
            ++index;
        }
        if (oldBuffer != 0)
            LHFree(oldBuffer);               // free the old buffer (the high-VA free slot)
    }
    return a2[0];   // the new capacity (the original returns eax, unobservable)
}


//  GdbReaderStateCtor  (0x50C740 - 0x50C781)  -- construct the 36-byte GDB
//  reader state block (inside the 56-byte GDB file reader): zero the capacity
//  words, take the self-referencing 4-byte tag block (the block holds the
//  address of this +0x8, the slot holds the block), zero the +0x14..+0x20
//  words, then grow the hash table to 0x10000 entries through GdbHashGrow
//  (allocates + zeroes the 4*capacity buffer and publishes it at +0x4).
//  The original is thiscall (this in ECX, no stack args, no `retn` payload);
//  declared object-first here.  [NOT byte-identical] placement-dependent
//  (the E8 calls to LHAlloc / GdbHashGrow / _memset).
static void *GdbReaderStateCtor(void *thisObj)
{
    DWORD *a1 = (DWORD *)thisObj;
    a1[0] = 0;
    a1[1] = 0;

    DWORD *entry = (DWORD *)LHAlloc(4);
    if (entry != 0)
        *entry = (DWORD)(a1 + 2);      // the block holds the +8 slot's address
    else
        entry = 0;
    a1[2] = (DWORD)entry;             // [a1+8] = the self-referencing block

    a1[5] = 0;                        // [a1+0x14]
    a1[6] = 0;                        // [a1+0x18]
    a1[7] = 0;                        // [a1+0x1C]
    a1[8] = 0;                        // [a1+0x20]
    GdbHashGrow(0x10000, a1);
    return thisObj;
}


//  GdbFileReaderCtor  (0x50A540 - 0x50A5EB)  -- construct the 56-byte GDB
//  file-reader object: allocate + initialize the self-referencing 4-byte tag
//  block (the block holds the reader pointer, the +0 slot holds the block),
//  the self-referencing 16-byte block (the block holds its own address at
//  +0 and +4), zero +0x18, run GdbReaderStateCtor over the 36-byte buffer
//  (the reader state: capacity at +0, buffer at +4, the self-referencing tag
//  block at +8, zeroed +0x14/+0x18/+0x1C/+0x20), allocate + zero the 2 MB
//  buffer with capacity word 0x40000, and allocate + zero the 8 KB buffer
//  with capacity word 0x400.  The original is usercall
//  (the reader in ECX, returned in eax -- the same pointer); declared
//  object-first here.  [NOT byte-identical] placement-dependent (the E8
//  calls to LHAlloc / _memset / GdbReaderStateCtor).
//
//  Note: the original's v2 self-reference branch writes *(v2+4) unconditionally
//  unless v2 == -4 (the disasm writes through ecx = v2+4, which skips only
//  when v2 == -4 and therefore also writes to address 4 on an allocation
//  failure); reproducing the failure-path crash is not meaningful, so the
//  stores are skipped when the block could not be allocated (the success
//  path is byte-identical in behavior).
static void *GdbFileReaderCtor(void *obj)
{
    DWORD *a1 = (DWORD *)obj;

    DWORD *v1 = (DWORD *)LHAlloc(4);
    if (v1 != 0)
        *v1 = (DWORD)a1;              // the block holds the reader pointer
    a1[0] = (DWORD)v1;

    DWORD *v2 = (DWORD *)LHAlloc(16);
    if (v2 != 0 && v2 != reinterpret_cast<DWORD *>(-4))
    {
        *v2 = (DWORD)v2;              // the block holds its own address
        v2[1] = (DWORD)v2;            // at +4 as well
    }
    a1[5] = (DWORD)v2;

    a1[6] = 0;

    DWORD *v3 = (DWORD *)LHAlloc(36);
    DWORD *v4 = (v3 != 0) ? (DWORD *)GdbReaderStateCtor(v3) : 0;
    a1[7] = (DWORD)v4;

    DWORD *v5 = (DWORD *)LHAlloc(0x200000);
    a1[8] = (DWORD)v5;
    a1[9] = 0x40000;
    memset(v5, 0, 0x200000);
    a1[10] = 0;

    DWORD *v6 = (DWORD *)LHAlloc(0x2000);
    a1[11] = (DWORD)v6;
    a1[12] = 0x400;
    memset(v6, 0, 0x2000);
    a1[13] = 0;

    return a1;
}


//  CreateGdbLoader  (0x1A19D20 - 0x1A19D69)  -- allocate the 4-byte wrapper
//  holding the 56-byte GDB file reader (GdbFileReaderCtor) and
//  publish the wrapper in dword_2075EAC; returns the wrapper (0 on
//  allocation failure, in which case the global is cleared).
//  [NOT byte-identical] placement-dependent (the LHAlloc E8 calls) and refs
//  the high-VA global dword_2075EAC (0x02075EAC).
extern void *CreateGdbLoader(void)
{
    void *wrapper = LHAlloc(4);
    if (wrapper != 0)
    {
        void *reader = LHAlloc(0x38);
        *(void **)wrapper = (reader != 0) ? GdbFileReaderCtor(reader) : 0;
        g_dword_2075EAC = wrapper;
        return wrapper;
    }
    g_dword_2075EAC = 0;
    return 0;
}


// 0x1DBD032: the dev-build flag (the dev_roots_built.txt gate in
// LoadGlobalGdbFiles); zero in this build.
static BYTE g_byte_1DBD032 = 0;


extern void CopyFileToSharedSlot(void *file, F3SharedBuffer **out);


//  GdbLookupBlockInit  (0x1926A10 - 0x1926A69) -- the 64-byte lookup block
//  init: publish the reader's +0x1C slot pointer at the block's +0x18 word
//  (the caller passes the reader's +0x1C slot address as the first argument,
//  the block as the second), zero +0x20, write 15 at +0x3C, zero +0x38 and
//  +0x28, then return the block.  When the slot pointer is null (never taken
//  at the sub_1A19D70 call site, where it is always reader+0x1C), the
//  original allocates a 4-byte block holding the 36-byte state block (the
//  GdbReaderStateCtor return value, or 0 on allocation failure) and
//  publishes the 4-byte block instead -- reproduced for fidelity.
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc /
//  GdbReaderStateCtor).
static void *GdbLookupBlockInit(void *slot, void *block)
{
    if (slot == 0)
    {
        DWORD *d4 = (DWORD *)LHAlloc(4);
        if (d4 != 0)
        {
            void *state = LHAlloc(0x24);
            DWORD *init = (state != 0) ? (DWORD *)GdbReaderStateCtor(state) : 0;
            *d4 = (DWORD)init;
        }
        slot = d4;
    }
    *(DWORD *)((char *)block + 0x18) = (DWORD)slot;
    *(DWORD *)((char *)block + 0x20) = 0;
    *(DWORD *)((char *)block + 0x3C) = 15;
    *(DWORD *)((char *)block + 0x38) = 0;
    *(BYTE *)((char *)block + 0x28) = 0;
    return block;
}


// Forward decls for the deep GDB chain (the hash-insert stub + the remaining
// stubs, defined below).
static int GdbFileLookup(void *block, const char *src, int a3);

static int GdbStateHashInsert(DWORD stateBlock, DWORD *fakeObj);

static int GdbReaderRebuildHash(void *reader, int a1, int a2);

static int GdbReaderPublishSelfRefBlock(int a1, int a2, int a3, DWORD *a4);


//  GdbReaderLookup  (0x1A19D70 - 0x1A19E04) -- the file lookup in the GDB reader:
// allocate the 4-byte block, grow the 64-byte lookup block via
// GdbLookupBlockInit (sub_1926A10), run the file lookup through GdbFileLookup
// (sub_1926AA0), and -- when the lookup succeeds -- dispatch GdbReaderRebuildHash and
// GdbReaderPublishSelfRefBlock over the reader.  The reader rebuild
// (GdbReaderRebuildHash, the
// sub_1926950 / sub_50A310 / sub_50A440 / sub_50A4C0 chain) and the heap-block
// publish (GdbReaderPublishSelfRefBlock, with the inlined sub_50AEA0 /
// AStringCountBump count-bump) are implemented; the sub_50CA60 hash-insert (GdbStateHashInsert)
// is now implemented up to the entry-insert step -- the entry-insert step
// (sub_50C9F0) itself is implemented (GdbStateEntryInsert, with its worker
// GdbStateEntryInsertWorker), and so is the deep entry-span growth chain behind
// it (the 0x4F2xxx span-vector family: SpanVectorResize sub_4F2420 /
// SpanVectorReserve sub_4F2650 / the sub_4F2C70 + sub_4831D0 truncate helpers /
// SpanVectorFill sub_4F2E00 / SpanVectorMoveSpan sub_4F30B0 /
// SpanVectorMoveSpanBack sub_4F3100 / SpanVectorThrowTooLong sub_4804A0 /
// AStringAlloc sub_403400, plus the GdbStateEntryRebase sub_50C8B0 entry
// re-base) -- the entry records are appended into the state block's +0x14..+0x1C
// entry span now, not allocated fresh.  (sub_50A540 /
// sub_50C740 / sub_50A160 -- the file-reader ctor / state ctor / hash grow --
// are implemented above, and the two family members that are not separate
// ports are named in IDA: sub_50AD00 = F3AStringAppend (engine/XLip.cpp) and
// sub_50AEA0 = AStringCountBump (inlined here).)
// [NOT byte-identical] placement-dependent (the E8 calls) -- the deep chain is
// not byte-identical.
static int GdbReaderLookup(void *reader, const char *src, int a3, int a4)
{
    DWORD *block4 = (DWORD *)LHAlloc(4);
    char *block64 = 0;

    if (block4 != 0)
    {
        // grow the 64-byte lookup block via GdbLookupBlockInit; on a
        // 64-byte-alloc failure the block stores 0 (as the original does).
        block64 = (char *)LHAlloc(0x40);
        if (block64 != 0)
        {
            GdbLookupBlockInit((char *)reader + 0x1C, block64);
            *block4 = (DWORD)block64;                  // the 64-byte block
        }
        else
        {
            *block4 = 0;
            block64 = 0;
        }
    }

    if (block4 == 0)
    {
        // the original dereferences address 0 here (the 4-byte-block alloc
        // failure path crashes in the binary) -- treated as a lookup failure
        // for safety.
        return -1;
    }

    // The file lookup (GdbFileLookup); its `this` = the 64-byte block.
    int v6 = GdbFileLookup(block64, src, a4);

    if (v6 != -1)
    {
        // GdbReaderRebuildHash(block4, a3) -- the reader state rebuild
        GdbReaderRebuildHash(reader, (int)(void *)block4, a3);

        // The reader's 16-byte self-ref block (+0x14) and the self-tag
        // block (+0x00) are threaded into the heap-publish.
        DWORD v7 = *(DWORD *)((char *)reader + 0x14);   // the 16-byte v2 block
        v7 = *(DWORD *)v7;                              // v2[0] = the same block
        DWORD v8 = *(DWORD *)reader;                    // the 4-byte self-tag block

        // v10 = { block4, a3 }
        DWORD v10[2];
        v10[0] = (DWORD)block4;
        v10[1] = (DWORD)a3;

        // GdbReaderPublishSelfRefBlock(reader, v8, v7, v10)
        GdbReaderPublishSelfRefBlock((int)(void *)reader, (int)v8, (int)v7, v10);
    }

    return v6;
}


//  GdbFileLookup  (0x1926AA0 - 0x1926C7D)  -- the GDB file lookup over the
//  64-byte lookup block: the SetSharedSlot + CLegacyMemoryFileCtor memory-file
//  trio (the 16-byte LHSFS::CLegacyMemoryFile), the F3AStringAssign over the
//  Source string, the inner-stream release, the first CLegacyMemoryFileReadChunk
//  (the 24-byte header at the 6-DWORD stack block, the first word = the count),
//  the hash-entry buffer allocation, the GdbStateHashInsert hash-insert, the
//  CLegacyMemoryFileReleaseFileHandle and the entry-loop.
//  The original is cdecl + `retn 8` (the 64-byte block in EDI, the Source
//  string and the a3 count on the stack); here a plain free function per the
//  project convention.  [NOT byte-identical] placement-dependent (the E8 calls
//  to SetSharedSlot / CLegacyMemoryFileCtor / F3AStringAssign /
//  CLegacyMemoryFileReadChunk / LHAlloc / SharedBufferFree /
//  ReleaseLegacyMemoryFile + the Interlocked IAT slots).
//
//  The sub_50CA60 hash-insert is now GdbStateHashInsert (implemented): the
//  4-byte count read / capacity-grow / buffer alloc / entry-loop probe walk
//  are all live.  The entry-insert step (sub_50C9F0 -- now GdbStateEntryInsert,
//  with the GdbStateEntryInsertWorker append worker) is implemented too, and so
//  is the entry-span growth chain behind it (the 0x4F2xxx span-vector family
//  below -- SpanVectorResize / SpanVectorReserve / SpanVectorFill /
//  SpanVectorMoveSpan / SpanVectorMoveSpanBack / SpanVectorThrowTooLong -- plus
//  the GdbStateEntryRebase entry re-base).  The hash-table rebuild chain
//  (sub_50A440 / sub_50A4C0) is implemented below for the GdbReaderRebuildHash
//  reader rebuild chain.
static int GdbFileLookup(void *block, const char *src, int a3)
{
    DWORD *obj = (DWORD *)block;

    // The original bails when the 64-byte block's +0x20 word is already set.
    if (obj[8] != 0)
        return -1;

    // SetSharedSlot: the slot holds the source path (g_Addend++).
    F3SharedBuffer *slot = 0;
    SetSharedSlot(&slot, src, -1);

    // CLegacyMemoryFileCtor: the 16-byte LHSFS::CLegacyMemoryFile over the slot
    // (mode 1, flag 2).  The object is a stack local; the open handle lives at +8.
    DWORD innerStream[4];
    CLegacyMemoryFileCtor(innerStream, &slot, 1, 2);

    // Release the SetSharedSlot reference (InterlockedDecrement at +0xC;
    // SharedBufferFree at zero), then clear the slot.
    if (slot != 0)
    {
        if (InterlockedDecrement(&slot->refcount) <= 0)
            SharedBufferFree(slot);
        slot = 0;
    }
    InterlockedDecrement(&g_Addend);

    if (CLegacyMemoryFileReleaseInnerStream(innerStream) == 0)
    {
        ReleaseLegacyMemoryFile(innerStream);
        return -1;
    }

    // F3AStringAssign over the Source string (the 28-byte F3AString at +0x24;
    // the capacity word at +0x3C was written by GdbLookupBlockInit -- the SSO
    // fast path leaves it as it was).
    F3AStringAssign((F3AString *)((char *)obj + 0x24), src, (unsigned int)strlen(src));

    // CLegacyMemoryFileReadChunk: the 24-byte header read (six 4-byte words at
    // the [+0x14..+0x2C) stack block, the first = the count).  The naked reader
    // takes the object in ECX and (out, count, extra) on the stack.
    typedef int (__thiscall *F3ReadChunkFn)(void *obj, void *out, int count, int a4);
    F3ReadChunkFn readChunk = (F3ReadChunkFn)CLegacyMemoryFileReadChunk;

    int v19 = 0, v20 = 0, v21 = 0, v22 = 0, v23 = 0, v24 = 0;
    readChunk(innerStream, &v19, 24, 0);
    if ((DWORD)v19 < (DWORD)a3)
    {
        ReleaseLegacyMemoryFile(innerStream);
        return -1;
    }

    // The hash-entry buffer allocation.
    int v3 = v21 + v22 + 2 * ((v20 & 1) + 3 * v20 + 4 * (v23 + v24));
    DWORD *v4 = (DWORD *)LHAlloc((unsigned int)v3);
    obj[8] = (DWORD)v4;                                 // +0x20 = the buffer
    readChunk(innerStream, (void *)v4, v3, 0);           // read the buffer

    // +0x20 = v4;  +0x1C = v4 + v21;  +0x00 = v4 + v21 + v22;  +0x04 = v20;
    // +0x08 = v4;  +0x0C = (v21 << 8) / v20 (0 when v20 == 0);  +0x10 = v4 +
    // v3 - 8 * (v23 + v24);  +0x14 = v23.
    obj[7] = (DWORD)((char *)v4 + v21);
    obj[0] = (DWORD)((char *)v4 + v21 + v22);
    obj[1] = (DWORD)v20;
    obj[2] = (DWORD)v4;
    obj[3] = (v20 != 0) ? (int)((v21 << 8) / v20) : 0;
    obj[4] = (DWORD)((char *)v4 + v3 - 8 * (v23 + v24));
    obj[5] = (DWORD)v23;

    // The hash-insert over the reader state block via the {vftable, stream}
    // fake object.  The block's +0x18 word holds the *address* of the reader's
    // +0x1C slot (GdbLookupBlockInit publishes reader+0x1C there); the original
    // passes the slot's contents -- the 36-byte GDB reader state block -- to the
    // hash-insert (`mov ecx,[edi+18h]` / `mov eax,[ecx]` / `push eax` at
    // 0x1926BE4-0x1926BFE), so the slot is dereferenced once more here.
    // GdbStateHashInsert is implemented; the original discards its return value.
    typedef int (__thiscall *F3ReleaseFileHandleFn)(void *obj);
    DWORD fakeObj[2];
    fakeObj[0] = 0x1BE62D0;    // &NGDB::CAFileIOInterface::vftable (original VA 0x1BE62D0)
    fakeObj[1] = (DWORD)innerStream;
    DWORD *readerSlot = (DWORD *)(*(DWORD *)((char *)obj + 0x18));   // the reader's +0x1C slot
    DWORD stateBlock = *readerSlot;                                  // the reader state block
    GdbStateHashInsert(stateBlock, fakeObj);

    // CLegacyMemoryFileReleaseFileHandle: release the +8 file handle (the
    // handle's vt[2] dispatch) and null it.
    ((F3ReleaseFileHandleFn)CLegacyMemoryFileReleaseFileHandle)(innerStream);

    // The entry loop: for each entry, bump the buffer word at the buffer +
    // 4 * (stride + index).
    for (unsigned int i = 0; i < (unsigned int)v20; ++i)
    {
        int total = (int)((DWORD)(i * (int)obj[3]) >> 10);
        int b = (short)*(short *)((char *)(DWORD)obj[0] + 2 * ((int)i + 2 * obj[1]));
        DWORD *v15 = (DWORD *)((char *)(DWORD)obj[2] + 4 * (total + b));
        *v15 += (DWORD)obj[7];
    }

    int v16 = v19;
    ReleaseLegacyMemoryFile(innerStream);
    return v16;
}


//  GdbStateHashInsert  (0x50CA60 - 0x50CB84)  -- the hash-insert over the reader
//  state block: the vtable-dispatched count read / capacity-grow / entry-loop
//  rehash.  The fake object is {vftable, stream} (the {NGDB::CAFileIOInterface::
//  `vftable', CLegacyMemoryFile} pair the caller publishes -- the vftable's slot
//  1 (sub_50CC40, a 5-instruction tail-call trampoline to the stream's vt[3])
//  loads the stream, its vftable, and the slot, writes 0 into the third stack
//  arg, and tail-calls CLegacyMemoryFileReadChunk, so the effective vtable
//  dispatch is: CLegacyMemoryFileReadChunk(stream, out, count, 0).  The function
//  reads a 4-byte slot count, grows the hash table through GdbHashGrow when the
//  count exceeds the old capacity (the same grow step the reader ctor uses),
//  reads the alloc size into v18 and the entry count into v21, allocates the
//  entry buffer, fills it, and then -- for each entry -- reads the offset, walks
//  the hash slot (linear probe, same layout as the rest of the GDB chain), and
//  -- when the final slot is empty (or the -4 marker) -- inserts the entry.
//  The entry insert (sub_50C9F0 -- GdbStateEntryInsert + the
//  GdbStateEntryInsertWorker append worker) is implemented: the worker probes /
//  dedups / bumps the count word / appends the {key, string, NUL} record into
//  the state block's entry span, and the outer function grows the hash table
//  when (3 * capacity) >> 2 == the count, re-probes, and publishes the entry.
//  The entry-span growth chain behind the worker (the 0x4F2xxx span-vector
//  family -- SpanVectorResize sub_4F2420 / SpanVectorReserve sub_4F2650 /
//  SpanVectorFill sub_4F2E00 / SpanVectorMoveSpan sub_4F30B0 /
//  SpanVectorMoveSpanBack sub_4F3100 / SpanVectorThrowTooLong sub_4804A0 --
//  with the sub_1_4F2C60 / sub_1_4831C0 truncate helpers folded into
//  SpanVectorResize) and the GdbStateEntryRebase sub_50C8B0 entry re-base are
//  implemented too.  The original returns the heap-table free
//  of the entry buffer (dword_2075B24 + 16, LHFree here); the return value is
//  discarded by the caller.
//  [NOT byte-identical] placement-dependent (the E8 calls to GdbHashGrow / LHAlloc /
//  LHFree + the thiscall CLegacyMemoryFileReadChunk dispatch).
typedef int (__thiscall *F3StateHashReadFn)(void *obj, void *out, int count, int a4);


// ============================================================
//  The 0x4F2xxx "span vector" family -- the third byte-span instantiation in
//  the binary (siblings: the F3ChunkBuffer family at 0x5C7xxx and the
//  myvector family at 0x463xxx, both implemented in engine/gamemain_gui.cpp;
//  this instantiation keeps its own copies because the split modules share no
//  statics, exactly as ChunkBufferAlloc duplicates AStringAlloc there).
//
//  Layout -- a 12-byte prefix followed by the three span pointers:
//
//      +0x00 .. +0x0B  the 12-byte prefix (+0x00 = the self-ref node whose
//                      first word points back at the vector object -- the
//                      sub_1_4F2C60 range check walks that indirection)
//      +0x0C           base    -- the heap buffer (0 while the span is empty)
//      +0x10           end     -- the write cursor (the live span end)
//      +0x14           capEnd  -- the capacity end (base + capacity)
//
//  The GDB reader state block embeds one at block + 8: the block's +0x08
//  self-ref node (GdbReaderStateCtor) is the prefix word, and the span
//  pointers are the block's +0x14 / +0x18 / +0x1C words -- the three words
//  GdbReaderStateCtor zeroes.  The records the state block's hash table
//  publishes live inside this span, which is why a span move has to re-base
//  every published entry pointer (GdbStateEntryRebase, sub_50C8B0).
// ============================================================
typedef struct F3SpanVector
{
    char    prefix[12];   // +0x00 (the GDB state block's +0x08 self-ref node)
    char   *base;         // +0x0C  (the state block's +0x14)
    char   *end;          // +0x10  (the state block's +0x18)
    char   *capEnd;       // +0x14  (the state block's +0x1C)
} F3SpanVector;


//  SpanVectorThrowTooLong  (sub_1_480490, 0x4804A0 - 0x480529) -- the
//  capacity-overflow refusal of the span-growth chain: builds the
//  std::length_error record over "vector<T> too long" (the logic_error ->
//  length_error vftable swap idiom, the dword_4_1DDCF88 report hook, the
//  vftable slot-+8 dtor and std::_Throw) and throws.  noreturn in the
//  original.  Same shape as this module's SehVecThrowLengthError (the 0x1DDCFC8
//  hook) and banktree.cpp's map/set<T> throw.
//  [NOT byte-identical] placement-dependent (the F3AStringAssign /
//  AStringAssignRange / _Throw calls + the high-VA hook / vftable slots).
__declspec(noreturn) static void SpanVectorThrowTooLong()
{
    throw std::length_error("vector<T> too long");
}


//  SpanVectorAlloc  (AStringAlloc, sub_403400) -- a copy of the
//  bad_alloc-guarded game-heap alloc the grow path routes through (the binary
//  carries the same body as engine/gamemain_filesys.cpp's AStringAlloc and
//  gamemain_gui.cpp's ChunkBufferAlloc): a zero size allocates 0, the size
//  overflow throws, else LHAlloc(n).
//  [NOT byte-identical] placement-dependent (the std::bad_alloc throw).
static void *SpanVectorAlloc(unsigned int n)
{
    if (n == 0)
        return LHAlloc(0);
    if (0xFFFFFFFFu / n == 0)
        throw std::bad_alloc();             // the original throws stdext::bad_alloc
    return LHAlloc(n);
}


//  SpanVectorFill  (sub_1_4F2DF0, 0x4F2E00 - 0x4F2E2A) -- __stdcall:
//  fill `n` bytes at dst with *fillPtr and return dst + n.
static char *SpanVectorFill(char *dst, unsigned int n, const BYTE *fillPtr)
{
    for (unsigned int i = 0; i < n; ++i)
        dst[i] = *fillPtr;
    return dst + n;
}


//  SpanVectorMoveSpan  (sub_1_4F30B0, 0x4F30C0 - 0x4F30DE) -- __fastcall
//  (ECX = the destination, EDX = the source, the span end on the stack):
//  memmove [src, spanEnd) up to dst and return dst + (spanEnd - src).
static char *SpanVectorMoveSpan(char *dst, char *src, char *spanEnd)
{
    unsigned int n = (unsigned int)(spanEnd - src);
    if (spanEnd != src)
        memmove_s(dst, n, src, n);
    return dst + n;
}


//  SpanVectorMoveSpanBack  (sub_4F3100, 0x4F3100 - 0x4F311F) -- the
//  ChunkBufferMoveSpanBack twin (engine/gamemain_gui.cpp): move [src, spanEnd)
//  down to (anchor - (spanEnd - src)) and return that address.
static char *SpanVectorMoveSpanBack(char *anchor, char *src, char *spanEnd)
{
    unsigned int n = (unsigned int)(spanEnd - src);
    char *dst = anchor - n;
    if ((int)n > 0)
        memmove_s(dst, n, src, n);
    return dst;
}


//  SpanVectorReserve  (sub_1_4F2640, 0x4F2650 - 0x4F2828) -- the space maker
//  (__fastcall: ECX = the vector, EDX = the `need` count, the {a0, cursor,
//  fill-value pointer} stack triple): make room for `need` more bytes at the
//  `src` cursor.  When the grown total still fits the capacity the shift
//  happens in place -- the [src, end) span moves up (or, when the cursor sits
//  past it, down) by `need` and the vacated `need` bytes are filled with
//  *fillPtr.  Otherwise a buffer of (cap + cap/2, floored at the grown total)
//  bytes is allocated (SpanVectorAlloc == AStringAlloc), the fill covers the
//  `need` gap, the live prefix [base, src) and the tail [src, end) are copied
//  across it, the old heap buffer is freed through the heap table
//  ([dword_2075AE4 + 0x10] -- the LHFreeCore idiom) and base / end / capEnd are
//  re-pointed at the new buffer.  A zero `need` returns the current base
//  untouched; a span too small for the request throws the
//  SpanVectorThrowTooLong length_error.  The in-place paths return the last
//  memmove / memset result (every caller in the binary ignores it).
//  [NOT byte-identical] placement-dependent (the E8 calls to the fill / move
//  helpers / SpanVectorAlloc / the heap-table free slot / _memset).
static char *SpanVectorReserve(F3SpanVector *v, unsigned int need, char *src,
                               const BYTE *fillPtr)
{
    BYTE fill = *fillPtr;
    char *base = v->base;
    unsigned int cap = (base != 0) ? (unsigned int)(v->capEnd - base) : 0u;
    if (need == 0)
        return base;

    char *cur = v->end;
    if ((unsigned int)(base - cur - 1) < need)
        SpanVectorThrowTooLong();           // the original's sub_1_480490

    unsigned int needTotal = (unsigned int)(cur - base) + need;
    if (cap >= needTotal)
    {
        // in place: shift the live span by `need` bytes
        if ((unsigned int)(cur - src) >= need)
        {
            char *shifted = SpanVectorMoveSpan(cur, cur - need, cur);  // [cur-need, cur) -> cur
            SpanVectorMoveSpanBack(cur, src, cur - need);              // [src, cur-need) -> src+need
            v->end = shifted;
            if (src != src + need)
                memset(src, fill, need);
            return src + need;
        }
        SpanVectorMoveSpan(src + need, src, cur);                      // [src, cur) -> src+need
        SpanVectorFill(cur, (unsigned int)(src + need - cur), &fill);
        v->end = cur + need;
        if (src != cur)
            memset(src, fill, (unsigned int)(cur - src));
        return src;
    }

    // grow: newCap = cap + cap/2 (saturating at 0 on the overflow), floored at needTotal
    unsigned int newCap;
    {
        unsigned int half = cap >> 1;
        newCap = ((0xFFFFFFFFu - half) >= cap) ? (cap + half) : 0u;
    }
    if (newCap < needTotal)
        newCap = needTotal;

    char *fresh = (char *)SpanVectorAlloc(newCap);
    unsigned int prefix = (unsigned int)(src - base);
    char *afterGap = SpanVectorFill(fresh + prefix, need, &fill);   // the fill first (the original's order)
    if (src != base)
        memmove_s(fresh, prefix, base, prefix);
    unsigned int tail = (unsigned int)(cur - src);
    if (tail != 0)
        memmove_s(afterGap, tail, src, tail);
    if (base != 0)
        LHFreeCore(base);                  // the [dword_2075AE4+0x10] heap-table free slot
    v->base  = fresh;
    v->end   = fresh + needTotal;
    v->capEnd = fresh + newCap;
    return fresh;
}


//  SpanVectorResize  (sub_1_4F2410, 0x4F2420 - 0x4F24E4) -- the resize core
//  (__thiscall, no retn payload: the vector in ECX, the new total on the
//  stack).  When the new total is above the live span, SpanVectorReserve makes
//  room for (newTotal - span) bytes at the end cursor with a 0 fill.  When it
//  is below, the span is truncated -- the original's sub_1_4F2C60 range check
//  ({node, base + pos} out pair) feeding sub_1_4831C0 (the tail move) -- and
//  because the cursor IS the span end the tail is empty, so the pair collapses
//  to `end = base + newTotal` (the out pair is a dead stack slot for every
//  caller).  When the two are equal nothing happens and the (stale) span is
//  returned.  The return value is the truncate out pointer or the helper's
//  result -- every caller in scope ignores it.
//  [NOT byte-identical] placement-dependent (the E8 calls to the reserve /
//  range-check / tail helpers + the __security_check_cookie prologue).
static char *SpanVectorResize(F3SpanVector *v, unsigned int newTotal)
{
    char *base = v->base;
    char *end  = v->end;
    unsigned int span = (unsigned int)(end - base);
    BYTE fill = 0;                         // the grow fill (the original's zeroed stack byte)

    if (newTotal <= span)
    {
        if (newTotal < span)
            v->end = base + newTotal;      // the truncate path (sub_1_4F2C60 + sub_1_4831C0)
        return (char *)span;               // the equal path: the stale span, no work at all
    }
    return SpanVectorReserve(v, newTotal - span, end, &fill);
}


//  GdbStateEntryRebase  (sub_1_50C8A0, 0x50C8B0 - 0x50C8CB) -- re-base every
//  published entry pointer after the entry span moved: for each of the state
//  block's capacity hash slots, a non-null slot takes `delta`.  The original
//  is usercall (the state block in EDX, the delta in ESI) and re-reads the
//  table pointer per slot.
//  [NOT byte-identical] placement-dependent (placement only -- no calls).
static void GdbStateEntryRebase(DWORD *block, int delta)
{
    DWORD *table = (DWORD *)block[1];
    DWORD  capacity = block[0];
    for (DWORD i = 0; i < capacity; ++i)
    {
        if (table[i] != 0)
            table[i] += delta;
    }
}


//  GdbStateEntryInsertWorker  (0x50C8D0 - 0x50C9E4)  -- the entry-append step
//  of the GDB state-block entry insert: probe the state block's hash table for
//  the key's slot (the 4*capacity entry-pointer buffer at +4, the mask =
//  capacity - 1, the entry's first word = its key, the -4 marker treated as
//  empty), bail with NULL when the slot already publishes a live entry -- the
//  caller treats that as a dedup -- then bump the +0x20 entry count and append
//  the {key, string, NUL} record into the state block's entry span:
//
//      - the span (the F3SpanVector at block + 8: base / end / capEnd at
//        +0x14 / +0x18 / +0x1C) is grown through SpanVectorResize to
//        (oldSpan + strlen(Src) + 5) bytes -- the 5 = the 4-byte key word plus
//        the NUL -- with a 0 fill, so the record lands at (the new base +
//        oldSpan) and `end` moves past it;
//      - when the span moved, GdbStateEntryRebase re-bases every published
//        hash-table entry pointer by the base delta (the original computes the
//        write pointer first and re-bases before the record write -- the same
//        thing here, the re-base does not touch the span);
//      - the record is then written: [0] = the key word, [1..] = the source
//        string bytes (a strlen(Src) + 1 byte copy).
//
//  The worker returns the new record pointer, or NULL when the entry already
//  exists.  The original is cdecl + `retn 0Ch` (the state block, the key and
//  the source string on the stack); declared object-first here.  Its two
//  `_invalid_parameter_noinfo` guards are folded out: the empty-span base
//  clamp (oldBase = 0 while the span is empty, which only skips the re-base)
//  is kept, and the post-resize `oldSpan < newSpan` recheck always holds
//  because the resize grows by strlen + 5 bytes.
//  [NOT byte-identical] placement-dependent (the E8 calls to SpanVectorResize /
//  GdbStateEntryRebase / _memcpy).
static DWORD *GdbStateEntryInsertWorker(DWORD stateBlock, DWORD key, const char *entrySrc)
{
    DWORD *block = (DWORD *)stateBlock;
    DWORD *table = (DWORD *)block[1];       // the 4*capacity entry-pointer buffer
    DWORD  mask  = block[0] - 1;            // the slot mask
    DWORD  slot  = key & mask;

    // Probe the hash table: an empty slot (or the -4 marker) is the insertion
    // point; a published entry with the same key is a duplicate.  (The original
    // reads through the -4 marker as if it were an entry pointer -- treated as
    // empty here instead of the wild read.)
    for (;;)
    {
        DWORD existing = table[slot];
        if (existing == 0 || existing == (DWORD)-4)
            break;
        if (*(DWORD *)existing == (DWORD)key)
            break;
        slot = mask & (slot + 1);
    }
    if (table[slot] != 0 && table[slot] != (DWORD)-4)
        return 0;                           // already published (the caller's dedup)

    ++block[8];                             // the +0x20 entry count

    unsigned int len = (unsigned int)strlen(entrySrc);
    F3SpanVector *spanVec = (F3SpanVector *)((char *)block + 8);
    unsigned int oldSpan = (unsigned int)(spanVec->end - spanVec->base);
    char *oldBase = (oldSpan != 0) ? spanVec->base : 0;   // the empty-span clamp

    // Grow the span so the record fits at the end cursor (a 0 fill).
    SpanVectorResize(spanVec, oldSpan + len + 5);

    // The record lands at (the current base + the old span end); when the span
    // moved, re-base the published entry pointers first.
    char *entry = spanVec->base + oldSpan;
    if (oldBase != 0 && spanVec->base != oldBase)
        GdbStateEntryRebase(block, (int)(spanVec->base - oldBase));

    *(DWORD *)entry = key;
    memcpy(entry + 4, entrySrc, len + 1);
    return (DWORD *)entry;
}


//  GdbStateEntryInsert  (0x50C9F0 - 0x50CA47)  -- the entry-insert step of the
//  GDB state-block insert: publish the entry into the state block's hash table.
//  The worker (GdbStateEntryInsertWorker) allocates + fills the entry; when the
//  entry was already published (the worker returns NULL), this returns 0.  When
//  the +0x20 count word equals (3 * capacity) >> 2, the hash table is grown to
//  2 * capacity through GdbHashGrow (the grow re-hashes the existing entries and
//  leaves the worker's freshly allocated entry untouched -- exactly the original's
//  order).  The function then re-probes the (possibly re-grown) hash table for
//  the slot that holds an entry with the same key or an empty slot and publishes
//  the new entry there.  The original is usercall (state block in ECX, the entry
//  source in EAX, the key in EDI, the slot index in EAX); declared object-first
//  here.  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc /
//  GdbHashGrow / _memcpy).
static int GdbStateEntryInsert(DWORD stateBlock, DWORD *entrySrc, DWORD key)
{
    DWORD *block = (DWORD *)stateBlock;

    DWORD *entry = GdbStateEntryInsertWorker(stateBlock, key, (const char *)entrySrc);
    if (entry == 0)
        return 0;                            // the entry exists (worker dedup)

    // The hash-table growth: the count word vs (3 * capacity) >> 2.
    if (block[8] == (3 * block[0]) >> 2)
        GdbHashGrow(2 * block[0], block);

    // Re-probe the (possibly re-grown) hash table and publish the entry.
    DWORD capacity = block[0];
    DWORD *buffer = (DWORD *)block[1];
    DWORD mask = capacity - 1;
    DWORD slot = key & mask;
    for (;;)
    {
        DWORD existing = buffer[slot];
        if (existing == 0)
            break;                           // empty slot: publish here
        if (*(DWORD *)existing == key)
            break;                           // same key: publish here
        slot = mask & (slot + 1);
    }
    buffer[slot] = (DWORD)entry;
    return (int)slot;
}


static int GdbStateHashInsert(DWORD stateBlock, DWORD *fakeObj)
{
    F3StateHashReadFn readChunk = (F3StateHashReadFn)CLegacyMemoryFileReadChunk;
    void *stream = (void *)fakeObj[1];   // the 16-byte CLegacyMemoryFile stream

    // The growth check: read the 4-byte count and regrow the hash table when it
    // exceeds the current capacity (the original's > comparison, in the reader's
    // 36-byte state block -- see GdbReaderStateCtor).
    int temp = 0;
    readChunk(stream, &temp, 4, 0);
    if (temp > (int)*(DWORD *)stateBlock)
        GdbHashGrow((DWORD)temp, (DWORD *)stateBlock);

    // Read the alloc size into v18 and the entry count into v21.
    int v18 = 0;
    int v21 = 0;
    readChunk(stream, &v18, 4, 0);
    readChunk(stream, &v21, 4, 0);

    // Allocate the entry buffer and fill it.
    // The original wild-writes through a null buffer on allocation failure (the
    // failure path crashes in the binary) -- treated as a no-op lookup here.
    DWORD *buffer = (DWORD *)LHAlloc((unsigned int)v18);
    if (buffer == 0)
        return 0;
    readChunk(stream, buffer, v18, 0);

    for (int i = 0; i != v21; i++)
    {
        // Read the next entry's offset; -1 means the file is exhausted.
        int v19 = -1;
        readChunk(stream, &v19, 4, 0);
        if (v19 == -1)
            break;

        DWORD key = *(DWORD *)((char *)buffer + v19);   // the entry key
        DWORD *hashBuffer = (DWORD *)*(DWORD *)((char *)stateBlock + 4);  // state block [+4]
        DWORD v13 = *(DWORD *)stateBlock - 1;            // the capacity - 1
        DWORD v14 = key & v13;                           // the initial slot
        bool v15 = (hashBuffer[v14] == 0);               // the slot is empty
        DWORD entryPtr = (DWORD)((char *)buffer + v19 + 4);   // the entry source pointer
        if (!v15)
        {
            // Linear probe: find the slot holding an entry with the same key, or
            // an empty slot (the original breaks on a same-key match and stops
            // on an empty slot).
            do
            {
                DWORD existing = hashBuffer[v14];
                if (existing != 0 && *(DWORD *)existing == (DWORD)key)
                    break;
                v14 = v13 & (v14 + 1);
            }
            while (hashBuffer[v14] != 0);
        }
        DWORD v16 = hashBuffer[v14];
        if (v16 == 0 || v16 == (DWORD)-4)
            (void)GdbStateEntryInsert(stateBlock, (DWORD *)entryPtr, key);
        // the loop counter is bumped by the natural `i++`
    }

    // The original returns the heap-table free of the entry buffer (the free
    // slot at dword_2075B24 + 16, LHFree here); the caller discards it.
    LHFree(buffer);
    return 0;
}


//  GdbHashNextCapacity  (0x50A4C0 - 0x50A516)  -- the next-power-of-two capacity
//  calc for the GDB hash table: 1 for the <= 1 case, otherwise the power of
//  two just above the largest power of two below (the original's bsr helper).
//  [NOT byte-identical] placement-dependent (the bsr helper).
static int GdbHashNextCapacity(unsigned int x)
{
    if (x <= 1)
        return 1;
    DWORD v1;
    _BitScanReverse(&v1, (unsigned int)(x - 1));
    return 2 << v1;
}


//  GdbHashTableInsert  (0x50A440 - 0x50A488)  -- the linear-probe hash-table
//  insert over the 8-byte {key, value} entries: the initial slot is the hash
//  of the key (key * 16777619, masked to capacity - 1), the probe linear-walks
//  until an empty slot or a same-key match, the {key, value} pair is written
//  at that slot, the table's count word (+0x08) is bumped, and the slot is
//  returned.  The original is thiscall (the table object in ECX, key and
//  value on the stack); declared object-first here.
//  [NOT byte-identical] placement-dependent (the thiscall convention is
//  emulated via the object parameter).
static int GdbHashTableInsert(void *table, DWORD key, DWORD value)
{
    DWORD *obj = (DWORD *)table;
    DWORD capacity = obj[1];
    DWORD slot = (key * 0x1000193u) & (capacity - 1);
    DWORD *buf = (DWORD *)obj[0];

    while (buf[2 * slot] != 0)
    {
        if (buf[2 * slot] == key)
            break;
        ++slot;
        if (slot == capacity)
            slot = 0;
    }

    buf[2 * slot] = key;
    buf[2 * slot + 1] = value;
    ++obj[2];
    return (int)slot;
}


//  GdbHashTableFind  (sub_1_50A3F0, 0x50A400 - 0x50A43C)  -- the
//  linear-probe hash-table get over the 8-byte {key, value} entries: the
//  initial slot is the hash of the key (key * 16777619, masked to
//  capacity - 1), the probe linear-walks until a same-key match (returning
//  the slot's value) or an empty slot (returning 0).  The get counterpart
//  of GdbHashTableInsert; SplitChainNext (engine/gamemain_gui.cpp) resolves
//  the splitter chain's next segment through the dword_2075E6C reader's
//  +0x20 / +0x2C tables with it.
//  [NOT byte-identical] placement-dependent (the thiscall convention is
//  emulated via the object parameter).
int GdbHashTableFind(void *table, unsigned int key)
{
    DWORD *obj = (DWORD *)table;
    DWORD capacity = obj[1];
    unsigned int slot = (key * 0x1000193u) & (capacity - 1);
    DWORD *buf = (DWORD *)obj[0];

    for (;;)
    {
        DWORD v = buf[2 * slot];
        if (v == key)
            return (int)buf[2 * slot + 1];
        if (v == 0)
            return 0;
        ++slot;
        if (slot == capacity)
            slot = 0;
    }
}


//  GdbHashTableRebuild  (0x50A310 - 0x50A3E5)  -- the hash-table rebuild: the
//  capacity regrow (when the new capacity exceeds the old, allocate + zero a
//  new 8*newCapacity buffer, re-insert the old entries into the new table,
//  free the old buffer), then the insert over the freshly built entry buffer.
//  The original takes the table object (this) and the {count, buffer} scratch
//  block on the stack (the only re-entrant scratch the target fills in); the
//  re-insert and final insert both dispatch through GdbHashTableInsert.
//  [NOT byte-identical] placement-dependent (the LHAlloc / LHFree E8 calls).
static int GdbHashTableRebuild(void *table, DWORD *dst)
{
    DWORD *obj = (DWORD *)table;
    DWORD count = dst[0];
    DWORD newCapacity = (DWORD)GdbHashNextCapacity((4 * (count + obj[2])) / 3u);
    DWORD oldCapacity = obj[1];

    if (newCapacity > oldCapacity)
    {
        DWORD oldBuffer = obj[0];
        obj[0] = 0;
        obj[1] = 0;
        obj[2] = 0;
        DWORD *newBuffer = (DWORD *)LHAlloc(8 * newCapacity);
        obj[0] = (DWORD)newBuffer;
        obj[1] = newCapacity;
        memset(newBuffer, 0, (size_t)(8 * newCapacity));
        obj[2] = 0;
        if (oldCapacity != 0 && oldBuffer != 0)
        {
            DWORD *v7 = (DWORD *)oldBuffer;
            for (DWORD i = 0; i < oldCapacity; ++i)
            {
                if (v7[0] != 0)
                    (void)GdbHashTableInsert(table, v7[0], v7[1]);
                v7 += 2;
            }
        }
        if (oldBuffer != 0)
            LHFree((void *)oldBuffer);
    }

    DWORD *buf = (DWORD *)dst[1];
    int result = 0;
    for (DWORD i = 0; i < count; ++i)
        result = GdbHashTableInsert(table, buf[2 * i], buf[2 * i + 1]);
    return result;
}


//  GdbHashBuildEntryBuffer  (0x1926950 - 0x19269D2)  -- the capacity regrow +
//  hash-slot re-init over the 64-byte lookup block: read the file's entry
//  count (block + 0x04) and the 8-byte {key, value} entries from the block's
//  data array (block + 0x00, the first word per entry), allocate the new
//  8*count-byte entry buffer (LHAlloc; LHAlloc(-1) when the count is beyond
//  2^29), and publish {count, buffer} to the target's stack block.  [NOT
//  byte-identical] placement-dependent (the LHAlloc E8 call).
static int GdbHashBuildEntryBuffer(DWORD *dst, DWORD b4)
{
    DWORD *block = (DWORD *)*(DWORD *)b4;      // the 64-byte lookup block
    DWORD dataArray = block[0];               // the file's data array
    DWORD count = block[1];                   // the file's entry count
    DWORD fileBuffer = block[2];               // the file's buffer
    DWORD stride = block[3];                   // the file's stride

    LHFree((void *)dst[1]);                   // the old buffer (dst[1] = 0 here)
    dst[0] = count;
    DWORD size = ((count >> 29) != 0) ? (DWORD)-1 : 8 * count;
    DWORD *newBuffer = (DWORD *)LHAlloc(size);
    dst[1] = (DWORD)newBuffer;

    for (DWORD i = 0; i < count; ++i)
    {
        DWORD key = *(DWORD *)((char *)dataArray + 4 * i);
        int total = (int)((DWORD)(i * stride) >> 10);
        int b = (short)*(short *)((char *)dataArray + 2 * (i + 2 * count));
        DWORD value = (DWORD)((char *)fileBuffer + 4 * (total + b));
        newBuffer[2 * i] = key;
        newBuffer[2 * i + 1] = value;
    }
    return (int)count;
}


//  GdbReaderRebuildHash  (0x1A198D0 - 0x1A19922)  -- the state rebuild:
//  GdbHashBuildEntryBuffer (the capacity regrow over the 64-byte lookup block,
//  with the hash-slot re-init loop) and GdbHashTableRebuild (the hash-table
//  rebuild -- the capacity regrow / old-entry re-insert / new-entry insert),
//  then the old-buffer free (the heap-table free slot).  The target reads the
//  reader from EDI (passed by the caller, like the original) and rehashes
//  into the reader's +0x20 (big, 0x40000-entry) or +0x2C (small, 0x400-entry)
//  hash-table object depending on whether the second argument is 3.
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc / the
//  heap-table free).
static int GdbReaderRebuildHash(void *reader, int a1, int a2)
{
    DWORD dst[2] = { 0, 0 };
    GdbHashBuildEntryBuffer(dst, (DWORD)a1);

    DWORD *table = (DWORD *)((char *)reader + (a2 == 3 ? 0x2C : 0x20));
    GdbHashTableRebuild(table, dst);

    LHFree((void *)dst[1]);
    return 0;
}


//  GdbReaderPublishSelfRefBlock  (0x50AA60 - 0x50AABF)  -- the heap-block publish
//  over the reader: LHAlloc(16); the new block holds the old self-ref 16-byte
//  block (a3) at +0, the old block's +4 word at +4, and the 2 out-words
//  (*a4, a4[1]) at +8/+12; the reader's +0x18 counter is bumped via the
//  sub_50AEA0 / AStringCountBump sibling inlined here (threshold 0x1FFFFFFF, throw
//  std::length_error("list<T> too long") -- the documented approximation of
//  the original's F3AStringAssign + sub_401BD0 + std::_Throw throw chain);
//  the old block's +4 word is overwritten with the new block and the old +4
//  word's pointee is re-pointed at the new block.  [NOT byte-identical]
//  placement-dependent (the E8 call to LHAlloc).
static int GdbReaderPublishSelfRefBlock(int a1, int a2, int a3, DWORD *a4)
{
    (void)a2;   // the 4-byte self-tag block -- unused by the original

    // the old self-ref 16-byte block's +4 word (v9)
    DWORD v9 = *(DWORD *)((char *)a3 + 4);

    // LHAlloc(16)
    DWORD *block = (DWORD *)LHAlloc(16);
    if (block == 0)
    {
        // the original wild-writes addresses 4/8/12 here (the heap-alloc
        // failure path crashes in the binary) -- treated as a lookup
        // failure for safety; the caller ignores the return.
        return 0;
    }
    block[0] = (DWORD)a3;
    if (block != (DWORD *)-4)
        block[1] = v9;
    if (block != (DWORD *)-8)
    {
        block[2] = *a4;
        block[3] = a4[1];
    }

    // the sub_50AEA0 / AStringCountBump sibling (usercall, ebx = a3+4 /
    // esi = a1): bump the
    // reader's +0x18 counter with threshold 0x1FFFFFFF.
    unsigned *count = (unsigned *)((char *)a1 + 0x18);
    int result = 0x1FFFFFFF - (int)*count;
    if (*count == 0x1FFFFFFF)
    {
        std::length_error err("list<T> too long");
        if (g_dword_1DDCFC8 != 0)
            g_dword_1DDCFC8(&err);
        throw err;
    }
    ++*count;

    // re-publish: the old block's +4 word and the address the old +4 word
    // pointed to both become the new block.
    *(DWORD *)((char *)a3 + 4) = (DWORD)block;
    *(DWORD *)block[1] = (DWORD)block;

    return result;
}


//  LoadOneGdbFile  (0x1A19E10 - 0x1A19F76) -- load one GDB file through the
//  file-reader: the GdbReaderLookup file lookup (the GdbStateHashInsert hash-
//  insert is implemented, the entry-insert step's entry-span growth chain and
//  the GdbStateEntryRebase entry re-base included), then,
//  on a successful lookup, build the "<path>.tu"
//  string (F3AStringAssign + sub_50AD00 / F3AStringAppend, the F3AString append
//  variant), open
//  it through the SetSharedSlot + LegacyFileCtor memory-file trio, dispatch
//  the reader vtable slot 10 (LegacyFileHasData: the +8 file handle is set),
//  close the object (LegacyFileDtor), release the shared slot's refcount,
//  drop the global live-slot counter (g_Addend), and -- when the file has
//  data -- re-dispatch the lookup with the same string and the original
//  lookup result, then free the heap-allocated string buffer.  Returns 1.
//  Thiscall + `retn 8` in the original (ECX this unused -- the reader is
//  threaded into every lookup); declared object-first here.
//  [NOT byte-identical] placement-dependent (the E8 calls) and refs the
//  high-VA string literal ".tu".
static long LoadOneGdbFile(void *loader, const char *path, int a3)
{
    void *reader = (loader != 0) ? *(void **)loader : 0;    // the 56-byte GDB file-reader
    int result  = GdbReaderLookup(reader, path, a3, 0);
    if (result == -1)
        return 0;                                          // the file did not load

    // Build the "<path>.tu" string (Source + ".tu").
    F3AString str;
    F3AStringReset(&str);                                  // default SSO ctor (cap = 15)
    F3AStringAssign(&str, path, (unsigned int)strlen(path));
    F3AStringAppend(&str, ".tu", 3);
    const char *src = (str.cap < 0x10) ? str.u.buf : (const char *)str.u.ptr;

    // SetSharedSlot: the slot holds the string.
    F3SharedBuffer *slot = 0;
    SetSharedSlot(&slot, src, -1);

    // LegacyFileCtor over the path slot (the 16-byte LHSFS::CLegacyFile).
    DWORD fileObj[4] = { 0, 0, 0, 0 };
    void *file  = LegacyFileCtor(fileObj, &slot, 1, 2);

    // The reader vtable slot 10: does the legacy file have data (+8 handle set)?
    int hasData = LegacyFileHasData(file);

    LegacyFileDtor(fileObj);

    if (slot != 0)
    {
        if (InterlockedDecrement(&slot->refcount) <= 0 && slot != 0)
            SharedBufferFree(slot);
        slot = 0;
    }
    InterlockedDecrement(&g_Addend);
    slot = 0;

    if (hasData != 0)
    {
        // Re-dispatch the lookup with the same string and the original
        // lookup result.
        GdbReaderLookup(reader, src, a3, result);
    }

    // Free the heap-allocated string buffer (the v15 >= 0x10 branch).
    F3AStringFree(&str);

    return 1;
}


//  LoadGlobalGdbFiles  (0x61A100 - 0x61A211)  -- load the five permanent
//  global GDB files through the GDB loader: Globals.gdb, gui.gdb,
//  SpeechAction.gdb, InteractiveCutscenes.gdb, and animatedcutscenes.gdb,
//  then -- only in the dev build (byte_1DBD032 set, not running from disk)
//  -- reads Globals\\dev_roots_built.txt through the memory-file trio and
//  loads Entity.gdb when it begins with "true".  The last load's result is
//  returned.  The original is thiscall + retn 4 (the ECX this is never used
//  -- the loader from the stack arg is threaded into every load); here a
//  plain free function.  [NOT byte-identical] placement-dependent (the E8
//  calls) and refs the high-VA string literals + byte_1DBD032 / byte_1DBD02A.
extern int LoadGlobalGdbFiles(void *loader)
{
    long result = LoadOneGdbFile(loader, "data\\Globals\\Globals.gdb", 0);
    LoadOneGdbFile(loader, "data\\Art\\GUI\\gui.gdb", 0);
    LoadOneGdbFile(loader, "data\\Globals\\SpeechAction.gdb", 0);
    LoadOneGdbFile(loader, "data\\InteractiveCutscenes\\InteractiveCutscenes.gdb", 0);
    result = LoadOneGdbFile(loader, "data\\animatedcutscenes\\animatedcutscenes.gdb", 0);
    if (g_byte_1DBD032 != 0 && g_byte_1DBD02A == 0)
    {
        F3SharedBuffer *outSlot  = 0;
        F3SharedBuffer *fileSlot = 0;
        F3SharedBuffer *memBuf   = 0;
        InitSharedSlot(&outSlot);
        SetSharedSlot(&fileSlot, "Globals\\dev_roots_built.txt", -1);
        void *memFile = LegacyFileCtor(&memBuf, &fileSlot, 1, 2);
        CopyFileToSharedSlot(memFile, &outSlot);
        LegacyFileDtor(&memBuf);
        ReleaseSharedSlot(&fileSlot);
        const char *s = (outSlot != 0 && outSlot->data != 0) ? outSlot->data : "";
        int isTrue = (strncmp(s, "true", 4) == 0);
        result = ReleaseSharedSlot(&outSlot);
        if (isTrue != 0)
            result = LoadOneGdbFile(loader, "data\\Entity\\Entity.gdb", 0);
    }
    return (int)result;
}


// Globals the +0x1C string init (InitBankStringCollection) publishes.
// 0x1DC48E0: the bank-string buffer (the target the string collection fills).
static void *g_bankStringBuffer = 0;   // 0x1DC48E0

// 0x1DC28C8: the current bank-string writer object (the object writing the
// buffer; null = none).
static DWORD  g_bankStringWriter = 0;  // 0x1DC28C8

// 0x1DC28CC: DestinationSize -- the bank-string buffer's size in bytes.
static DWORD  g_destinationSize = 0;   // 0x1DC28CC (DestinationSize)


//  BankStringFill  (0x727E40 - 0x727E69)  -- sub_727E40: fill [a1, a1 + a2)
//  with *a3 (the appended element's value).  The original is __stdcall; here a
//  plain free function.  [NOT byte-identical] placement-dependent (no calls).
static void *BankStringFill(void *a1, int a2, void *a3)
{
    DWORD *i = (DWORD *)a1;
    DWORD value = *(DWORD *)a3;
    int v3 = a2;
    while (v3 != 0)
    {
        *i++ = value;
        --v3;
    }
    return (void *)((DWORD *)a1 + a2);
}


//  BankStringFillRange  (0x725A40 - 0x725A5D)  -- sub_725A40: fill [a1, a2)
//  with *a3.  [NOT byte-identical] placement-dependent (no calls).
static void *BankStringFillRange(void *a1, void *a2, void *a3)
{
    DWORD *result = (DWORD *)a1;
    DWORD *end = (DWORD *)a2;
    DWORD value = *(DWORD *)a3;
    while (result != end)
    {
        *result++ = value;
    }
    return (void *)result;
}


//  BankStringCopy  (0x727670 - 0x7276A1)  -- sub_727670: move
//  [Source, Source + 4 * ((a2 - Source) >> 2)) bytes from Source to Destination
//  and return &Destination[4 * ((a2 - Source) >> 2)].  The original is
//  __stdcall; here a plain free function.  [NOT byte-identical]
//  placement-dependent (the _memmove_s call).
static void *BankStringCopy(void *Source, int a2, void *Destination)
{
    int v3 = (a2 - (int)Source) >> 2;
    char *v4 = (char *)Destination + 4 * (DWORD)v3;
    if (v3 != 0)
        memmove_s(Destination, 4 * (DWORD)v3, Source, 4 * (DWORD)v3);
    return (void *)v4;
}


//  BankStringShiftBy  (0x725A60 - 0x725A92)  -- sub_725A60: shift the elements
//  in [Source, Source + 4 * v3) to (Destination - 4 * v3), where
//  v3 = (a2 - Source) >> 2; return Destination - 4 * v3.  [NOT
//  byte-identical] placement-dependent (the _memmove_s call).
static int BankStringShiftBy(void *Source, int a2, int a3)
{
    int v3 = (a2 - (int)Source) >> 2;
    int v4 = a3 - 4 * v3;
    if (v3 > 0)
        memmove_s((void *)((DWORD)a3 - 4 * (DWORD)v3), 4 * (DWORD)v3, Source, 4 * (DWORD)v3);
    return v4;
}


//  BankStringThrowTooLong  (0x7289F0 - 0x728A??)  -- sub_7289F0: always throws
//  std::length_error("vector<T> too long"); the non-NULL dword_1DDCFC8
//  exception hook is invoked first (the same emulation as the sibling
//  SehVecThrowLengthError path).  [NOT byte-identical] refs the exception
//  machinery.
__declspec(noreturn) static void BankStringThrowTooLong()
{
    std::length_error err("vector<T> too long");
    if (g_dword_1DDCFC8 != 0)
        g_dword_1DDCFC8(&err);
    throw err;
}


//  BankStringAlloc  (0x722CD0 - 0x722D3D)  -- sub_722CD0: LHAlloc(4 * count);
//  throws std::bad_alloc when the size overflows (0xFFFFFFFF / count < 4).
//  [NOT byte-identical] refs the bad_alloc machinery (the exception hook).
static void *BankStringAlloc(unsigned int count)
{
    if (count != 0 && 0xFFFFFFFFu / count < 4u)
    {
        std::bad_alloc err;
        if (g_dword_1DDCFC8 != 0)
            g_dword_1DDCFC8(&err);
        throw err;
    }
    return LHAlloc(4u * count);
}


//  BankStringVerifyCursor  (0x7255B0 - 0x72560E)  -- sub_7255B0: the
//  bounds-checked out-block writer.  thisPair = the {tag block, array start}
//  pair (this[0] -- the +0x1C self-tag block, and the element-array start);
//  a2 = the out byref ({tag block, new cursor} to publish); count = the new
//  element count.  The tag block must be non-NULL (the __invalid_parameter_noinfo
//  path); the new cursor (start + 4 * count) must not exceed the cursor word
//  (+0x2C) and must not fall below the start word (+0x28); on success the
//  out byref is published and its address returned.  The original is
//  __thiscall; here a plain free function.  [NOT byte-identical] placement-
//  dependent (the __invalid_parameter_noinfo IAT slot).
static void *BankStringVerifyCursor(void **thisPair, void **a2, int count)
{
    DWORD *pair = (DWORD *)thisPair;
    DWORD tagBlock = pair[0];
    DWORD start = pair[1];
    DWORD m = 0;
    if (tagBlock != 0)
        m = *(DWORD *)tagBlock;
    else
        F3InvalidParam();

    DWORD newCursor = start + 4 * (DWORD)count;
    if (newCursor > *(DWORD *)(m + 16))
        F3InvalidParam();
    if (newCursor < *(DWORD *)(m + 12))
        F3InvalidParam();

    ((DWORD **)a2)[0] = (DWORD *)tagBlock;
    ((DWORD **)a2)[1] = (DWORD *)newCursor;
    return a2;
}


//  BankStringGrowInsert  (0x729FA0 - 0x72A0CD)  -- sub_729FA0: the insert-chain
//  worker.  The collection is an MSVC debug-mode dynamic array; this = the
//  +0x1C self-tag block slot (the +0x1C member of the 192-byte bank container):
//  the array start at this+0x0C, the write cursor at this+0x10 and the
//  capacity limit at this+0x14 (the start and limit in bytes).  a2 = the tag
//  block (this[0]); Source = the write cursor; a4 = the appended element
//  count (1); a5 = the element byref.  When the current capacity holds the
//  new element the element is filled into the slot and the cursor advanced in
//  place; otherwise the collection reallocates (grow by 1.5x, clamped to the
//  count needed, overflow -> bad_alloc), copies the prefix and suffix into
//  the new storage, destroys and frees the old storage, repoints the
//  collection and returns the new cursor.  Overflows (0x3FFFFFFF -
//  currentCount < count) throw std::length_error("vector<T> too long").
//  The original is __thiscall; here a plain free function.  [NOT
//  byte-identical] placement-dependent (the E8 calls to LHAlloc / LHFree /
//  the helper chain).
static void BankStringGrowInsert(void *coll, int a2, void *Source, int a4, void *a5)
{
    DWORD *o = (DWORD *)coll;
    DWORD start = o[3];
    int capacity = 0;
    if (start != 0)
        capacity = (int)((DWORD)(o[5] - start) >> 2);   // (end - start) >> 2

    if (a4 == 0)
        return;

    char *cursor = (char *)(DWORD)o[4];
    int currentCount = (int)((int)cursor - (int)start) >> 2;
    if (0x3FFFFFFFu - (DWORD)currentCount < (unsigned int)a4)
        BankStringThrowTooLong();

    if (capacity >= currentCount + a4)
    {
        // In-place insert: fill the appended slot(s) with the element value,
        // then advance the cursor.
        int v16 = 4 * a4;
        DWORD elementValue = *(DWORD *)a5;
        if ((cursor - (char *)Source) >> 2 >= a4)
        {
            // Shift the current contents up by `a4` elements and fill the
            // vacated slots (the original's shift-left path; not taken for a
            // push_back-style insert).  The original re-publishes the new
            // cursor (the BankStringCopy return value) in the cursor word.
            o[4] = (DWORD)BankStringCopy((char *)cursor - v16, (int)cursor, cursor);
            BankStringShiftBy(Source, (int)cursor - 4 * (DWORD)a4, (int)cursor);
            BankStringFillRange(Source, (char *)Source + v16, &elementValue);
        }
        else
        {
            BankStringCopy(Source, (int)cursor, (char *)Source + v16);
            BankStringFill((void *)(DWORD)o[4], a4 - (((DWORD)o[4] - (int)Source) >> 2), &elementValue);
            o[4] = (DWORD)((DWORD *)o[4] + (DWORD)a4);
            BankStringFillRange(Source, (DWORD *)o[4] - (DWORD)a4, &elementValue);
        }
    }
    else
    {
        // Reallocation: grow by 1.5x (clamped to the count needed; the
        // overflow -> bad_alloc path is unreachable here).
        int growth;
        if (0x3FFFFFFFu - (DWORD)((DWORD)capacity >> 1) >= (unsigned int)capacity)
            growth = (capacity >> 1) + capacity;
        else
            growth = 0;
        if (growth < currentCount + a4)
            growth = currentCount + a4;

        char *newBlock = (char *)BankStringAlloc((unsigned int)growth);
        int sourceIndex = (int)((int)Source - (int)start) >> 2;

        // Append the element into the new slot.
        BankStringFill((void *)(newBlock + 4 * sourceIndex), a4, a5);
        // Move the prefix [start, cursor) into the new block.
        BankStringCopy((void *)start, (int)Source, newBlock);
        // Move the suffix [cursor, cursor) into the new block (a no-op).
        BankStringCopy(Source, (int)o[4], newBlock + 4 * a4 + 4 * sourceIndex);
        DWORD oldStart = o[3];
        DWORD oldCursor = o[4];
        int newTotal = (((DWORD)oldCursor - (DWORD)oldStart) >> 2) + a4;
        if (oldStart != 0)
            LHFree((void *)oldStart);
        o[3] = (DWORD)newBlock;
        o[5] = (DWORD)(newBlock + 4 * growth);
        o[4] = (DWORD)(newBlock + 4 * newTotal);
    }
}


//  BankStringInsertWorker  (0x72ACE0 - 0x72AD6E)  -- sub_72ACE0: the +0x1C
//  insert-chain worker.  this = the +0x1C slot address (the +0x1C self-tag
//  block slot); a2 = the out byref ({tag block, new cursor} to publish);
//  a3 = this[0] (the tag block); Source = the write cursor; a5 = the element
//  byref.  When (cursor - start) is misaligned (not a multiple of 4) the
//  current element count is computed and the guards run; otherwise the count
//  is 0.  The __invalid_parameter_noinfo guards (start > cursor, a3 == 0 /
//  a3 != this[0]) are kept.  Then the insert worker (BankStringGrowInsert) is
//  called, the collection is re-validated (start must not exceed the cursor),
//  and the out byref is published via BankStringVerifyCursor.  The original
//  is __thiscall; here a plain free function.  [NOT byte-identical]
//  placement-dependent (the E8 calls).
extern DWORD BankStringInsertWorker(void *coll, void **a2, DWORD a3, DWORD Source, DWORD a5)
{
    DWORD *o = (DWORD *)coll;
    DWORD start = o[3];
    int v7 = 0;
    if (((o[4] - start) & 0xFFFFFFFCu) != 0)
    {
        if (start > o[4])
            F3InvalidParam();
        if (a3 == 0 || a3 != o[0])
            F3InvalidParam();
        v7 = (int)((int)Source - (int)start) >> 2;
    }
    BankStringGrowInsert(coll, a3, (void *)Source, 1, (void *)a5);
    if (o[3] > o[4])
        F3InvalidParam();
    // The {tag block, array start} pair -- the tag block is o[0], the array
    // start is re-read from o[3] (the collection may have re-allocated).
    void *pairData[2] = { (void *)o[0], (void *)o[3] };
    return (DWORD)BankStringVerifyCursor(pairData, a2, v7);
}


//  InsertBankString  (0x72B7B0 - 0x72B814)  -- the +0x1C string-collection
//  insert (chain head).  The collection stores the element-array start at
//  +0x0C, the write cursor at +0x10 and the capacity limit at +0x14 (an
//  MSVC debug-mode dynamic array, the cursor and limit in bytes).  When the
//  current element count ((cursor - start) >> 2) is below the capacity
//  ((limit - start) >> 2), the element is written into the slot and the
//  cursor advanced in place; when the collection is full, the guarded
//  re-entry of the insert chain (BankStringInsertWorker) is made.
//  The original is __thiscall (this in ECX = the +0x1C member, a single
//  stack arg = &element, callee-cleans retn 4); here a plain free function
//  returning the DWORD result the original leaves in EAX.  The
//  __invalid_parameter_noinfo guard (start > cursor, unsigned) is kept.
//  [NOT byte-identical] placement-dependent (the E8 call to the insert chain
//  and the __invalid_parameter_noinfo IAT slot).
static DWORD InsertBankString(void *obj, void **a2)
{
    DWORD *o = (DWORD *)obj;
    DWORD v3 = o[3];                                     // [+0x0C] the array start
    DWORD v4 = 0;
    if (v3 != 0)
        v4 = (DWORD)((int)(o[5] - v3) >> 2);             // ([+0x14] - start) >> 2
    DWORD *v5 = (DWORD *)o[4];                           // [+0x10] the write cursor
    int diff = (int)((int)v5 - (int)v3) >> 2;            // current element count
    if ((unsigned int)diff >= v4)
    {
        // The collection is full: guard against a corrupt start cursor and
        // re-enter the insert chain.
        if (v3 > (DWORD)v5)
            F3InvalidParam();
        DWORD v7 = 0;
        return BankStringInsertWorker((void *)obj, (void **)&v7, (DWORD)o[0], (DWORD)v5, (DWORD)a2);
    }
    // The fast path: write the element into the slot and advance the cursor.
    *v5 = (DWORD)*a2;
    o[4] = (DWORD)(v5 + 1);
    return (DWORD)a2;
}




//  CreateBankStringElement  (0x72BF00 - 0x72BF64)  -- the +0x34 block init
//  (the +0x1C string collection's heap-object insert): allocate the 16-byte
//  string element ([0] = 2, [1] = 0, [2] = 0, [3] = a separately-allocated
//  0-byte data buffer from LHAlloc), pass its address by reference into the
//  +0x1C insert (InsertBankString -- the fast path is implemented; the
//  full-collection slow path re-enters BankStringInsertWorker), and return the
//  element in EAX (0 when the 16-byte allocation
//  failed).  The original is __thiscall (this in ECX, no stack args); here
//  a plain free function.  [NOT byte-identical] placement-dependent (the E8
//  calls to LHAlloc / InsertBankString) and refs the __security_cookie
//  prologue.
extern void *CreateBankStringElement(void *obj)
{
    void *element = LHAlloc(16);
    if (element != 0)
    {
        DWORD *el = (DWORD *)element;
        el[0] = 2;
        el[1] = 0;
        el[2] = 0;
        el[3] = (DWORD)LHAlloc(0);
    }

    //  the +0x1C insert (InsertBankString): the original calls it with
    //  (this = obj + 0x1C, a2 = &element).
    InsertBankString((char *)obj + 0x1C, &element);
    return element;
}


// =============================================================
//  The BankEntry family -- the impl + 0x04 keyed 12-byte-entry
//  collection (the sibling of the +0x58 Vect* family and the +0x1C
//  BankString* family): a sorted dynamic array of 12-byte entries
//  {key, word4, word8} ordered by word 0.  The vector header is the
//  block at obj + 0x04: [0] = the self-referencing 4-byte tag block
//  (the tag block's word 0 holds the header address), [3] = the
//  array start, [4] = the write cursor and [5] = the capacity limit.
//  BankEntryFindOrInsert (0x72B660) is the find-or-insert head: it
//  lower-bound-searches the array by the key word (BankEntrySearchFirst)
//  and on a hit returns &entry.word4; otherwise it inserts a
//  {key, 0, 0} entry through the guarded insert chain
//  (BankEntryFindOrInsertSlot -> BankEntryInsertSlot ->
//  BankEntryShiftRange / BankEntryRemoveBack / BankEntryFillN /
//  BankEntryFillRange / BankEntryAllocSlots / BankEntryTooLongThrow)
//  and publishes the new slot through BankEntryOutIterator.  The
//  family mirrors the Vect* find-or-insert chain of the +0x58 vector
//  (the same 12-byte slot shape, a separate instantiation).
// =============================================================


//  BankEntryAllocSlots  (sub_722EA0, 0x722EA0 - 0x722F0E) -- the LHAlloc
//  wrapper.  cdecl, one stack arg (a1 = the slot count).  Returns
//  LHAlloc(12 * a1) (LHAlloc(0) when a1 == 0); throws std::bad_alloc()
//  when the 12 * a1 would overflow (0xFFFFFFFF / a1 < 12), invoking the
//  non-NULL dword_1DDCFC8 exception hook first (the BankStringAlloc
//  emulation).  [NOT byte-identical] placement-dependent (the E8 call +
//  the exception machinery).
static void *BankEntryAllocSlots(unsigned int a1)
{
    unsigned int v1 = a1;
    if (a1 != 0)
    {
        if (0xFFFFFFFFu / a1 < 12u)
        {
            std::bad_alloc err;
            if (g_dword_1DDCFC8 != 0)
                g_dword_1DDCFC8(&err);
            throw err;
        }
    }
    else
    {
        v1 = 0;
    }
    return LHAlloc(12 * v1);
}


//  BankEntryTooLongThrow  (sub_729130, 0x729130 - 0x7291B9) -- the
//  "vector<T> too long" throw.  noreturn.  Builds the length_error
//  record {"vector<T> too long"} (the F3AStringAssign / sub_401BD0
//  machinery is folded into the std::length_error construction) --
//  invokes the non-NULL dword_1DDCFC8 hook, then throws
//  std::length_error("vector<T> too long").  [NOT byte-identical]
//  placement-dependent (the exception machinery).
__declspec(noreturn) static void BankEntryTooLongThrow(void)
{
    std::length_error err("vector<T> too long");
    if (g_dword_1DDCFC8 != 0)
        g_dword_1DDCFC8(&err);
    throw err;
}


//  BankEntryShiftRange  (sub_727F50, 0x727F50 - 0x727F85) -- the shift
//  helper.  __stdcall, 3 stack args (a1 = source, a2 = source end,
//  a3 = dest).  Copies the (a2 - a3) / 12 slots from a1 into a3 (the
//  slot at address 0 is skipped) -- returns a3 + (a2 - a1).  The same
//  shape as the Vect family's VectShiftRange.  [NOT byte-identical]
//  placement-dependent.
static int BankEntryShiftRange(int a1, int a2, int a3)
{
    int result = a3;
    if (a1 != a2)
    {
        int v4 = a1 - a3;
        do
        {
            if (result != 0)
            {
                *(DWORD *)(result) = *(DWORD *)(v4 + result);
                *(DWORD *)(result + 4) = *(DWORD *)(v4 + result + 4);
                *(DWORD *)(result + 8) = *(DWORD *)(v4 + result + 8);
            }
            result += 12;
        }
        while (v4 + result != a2);
    }
    return result;
}


//  BankEntryFillN  (sub_727500, 0x727500 - 0x72753D) -- the count-fill
//  helper.  __stdcall, 3 stack args (a1 = start, a2 = count, a3 =
//  &pattern).  Fills the a2 slots at [a1, a1 + 12 * a2) with the
//  12-byte pattern at a3 (the slot at address 0 is skipped); returns
//  a1 + 12 * a2.  [NOT byte-identical] placement-dependent.
static int BankEntryFillN(int a1, int a2, const DWORD *a3)
{
    int v3 = a2;
    for (int i = a1; v3 != 0; i += 12)
    {
        if (i != 0)
        {
            *(DWORD *)(i) = a3[0];
            *(DWORD *)(i + 4) = a3[1];
            *(DWORD *)(i + 8) = a3[2];
        }
        --v3;
    }
    return a1 + 12 * a2;
}


//  BankEntryFillRange  (sub_725A10, 0x725A10 - 0x725A38) -- the fill
//  helper.  cdecl, 3 stack args (a1 = start, a2 = end, a3 = &pattern).
//  Fills the 12-byte slots [a1, a2) with the pattern at a3 -- returns
//  a2.  [NOT byte-identical] placement-dependent.
static int BankEntryFillRange(int a1, int a2, const DWORD *a3)
{
    int result = a1;
    for (; result != a2; result += 12)
    {
        *(DWORD *)(result) = a3[0];
        *(DWORD *)(result + 4) = a3[1];
        *(DWORD *)(result + 8) = a3[2];
    }
    return result;
}


//  BankEntryRemoveBack  (sub_724B90, 0x724B90 - 0x724BEB) -- the
//  remove-shift helper (reached from BankEntryInsertSlot through the
//  sub_726A30 tail-call wrapper -- the sub_726A00-tail-call precedent
//  of the Vect family's VectRemoveBack).  cdecl, 3 stack args (a1 =
//  start, a2 = end, a3 = dest).  Shifts the slots [a1, a2) back into
//  [a3 - 12 * ((a2 - a1) / 12), a3) -- returns the start of the
//  destination region.  [NOT byte-identical] placement-dependent.
static int BankEntryRemoveBack(int a1, int a2, int a3)
{
    int v3 = a2;
    int result = a3 - 12 * ((a2 - a1) / 12);
    if (a1 != a2)
    {
        int v5 = a3 - a2;
        do
        {
            DWORD w0 = *(DWORD *)(v3 - 12);
            DWORD w1 = *(DWORD *)(v3 - 12 + 4);
            DWORD w2 = *(DWORD *)(v3 - 12 + 8);
            v3 -= 12;
            *(DWORD *)(v5 + v3) = w0;
            *(DWORD *)(v5 + v3 + 4) = w1;
            *(DWORD *)(v5 + v3 + 8) = w2;
        }
        while (v3 != a1);
    }
    return result;
}


//  BankEntrySearchFirst  (sub_725D10, 0x725D10 - 0x725D61) -- the binary
//  search helper (the lower_bound).  cdecl; the original call site pushes
//  five values but the callee reads only three (a1 = start, a2 = end,
//  a3 = &element -- the key is word 0).  Searches the 12-byte slots in
//  [a1, a2) for the first slot whose key word is >= the key at a3 --
//  returns the slot pointer (the insertion position).  The same shape
//  as the Vect family's VectSearchFirst.  [NOT byte-identical]
//  placement-dependent.
static int BankEntrySearchFirst(int a1, int a2, const DWORD *a3)
{
    int v3 = a1;
    int v4 = (a2 - a1) / 12;
    while (v4 > 0)
    {
        if (*(DWORD *)(v3 + 12 * (v4 / 2)) >= *a3)
        {
            v4 /= 2;
        }
        else
        {
            v3 += 12 * (v4 / 2) + 12;
            v4 += -1 - v4 / 2;
        }
    }
    return v3;
}


//  BankEntryOutIterator  (sub_725660, 0x725660 - 0x7256C4) -- the out
//  iterator.  thiscall + retn 8 (this = a pointer to the 2-word
//  {tag block, array start} struct in ECX; stack args: a2 = the out,
//  a3 = the slot index).  Guards the tag block (non-NULL) and the
//  target slot (start + 12 * a3 within [(*tag)[3], (*tag)[4]] = the
//  (post-insert) start / cursor bounds), then writes a2[1] = the
//  target slot pointer and *a2 = the tag block; returns a2.  The same
//  shape as the Vect family's VectOutIterator (12-byte stride).  [NOT
//  byte-identical] placement-dependent (the invalid-parameter
//  stand-in).
static DWORD *BankEntryOutIterator(DWORD *this_, DWORD *a2, int a3)
{
    DWORD *v3 = (DWORD *)this_[0];
    int v4 = (int)this_[1];
    DWORD *v5 = 0;
    if (this_[0] != 0)
    {
        v5 = (DWORD *)*v3;
    }
    else
    {
        F3InvalidParam();
    }
    int v6 = v4 + 12 * a3;
    DWORD *v7 = (v3 != 0) ? (DWORD *)*v3 : 0;
    if (v6 > *(DWORD *)((char *)v5 + 16) || v6 < *(DWORD *)((char *)v7 + 12))
        F3InvalidParam();
    a2[1] = (DWORD)v6;
    *a2 = (DWORD)v3;
    return a2;
}


//  BankEntryInsertSlot  (sub_729D30, 0x729D30 - 0x729F95) -- the vector
//  insert path.  thiscall + retn 0x10 (this = the +0x04 vector header
//  in ECX: [0] = the tag block, [3] = the array start, [4] = the write
//  cursor, [5] = the capacity limit; stack args: a2 = the tag block
//  (passed through, unused), a3 = the insertion position, a4 = the
//  number of slots to insert, a5 = the 12-byte insertion payload).
//  Fires the "vector<T> too long" throw when the array would overflow.
//  The same shape as the Vect family's VectInsertSlot.  [NOT
//  byte-identical] placement-dependent (the E8 calls + the
//  __security_cookie prologue).
static int BankEntryInsertSlot(int *this_, int a2, int a3, unsigned int a4, DWORD *a5)
{
    (void)a2;
    int result;
    unsigned int v7;
    int v8;
    int v9;
    unsigned int v10;
    int v11;
    int v12;
    int v13;
    unsigned int v14;
    unsigned int v15;
    int v17;
    __int64 v16;

    result = this_[3];
    if (result != 0)
    {
        result = (this_[5] - result) / 12;
        v7 = result;
    }
    else
    {
        v7 = 0;
    }

    if (a4 != 0)
    {
        v8 = this_[4];
        v9 = (v8 - this_[3]) / 12;
        if (357913941 - v9 < a4)
            BankEntryTooLongThrow();
        if (v7 >= v9 + a4)
        {
            // no growth needed -- the capacity is enough
            v16 = *(__int64 *)a5;
            v17 = a5[2];
            if ((v8 - a3) / 12 >= a4)
            {
                this_[4] = BankEntryShiftRange(v8 - 12 * a4, v8, v8);
                BankEntryRemoveBack(a3, v8 - 12 * a4, v8);
                return BankEntryFillRange(a3, a3 + 12 * a4, (DWORD *)&v16);
            }
            else
            {
                BankEntryShiftRange(a3, v8, 12 * a4 + a3);
                BankEntryFillN(this_[4], a4 - (this_[4] - a3) / 12, (DWORD *)&v16);
                this_[4] += 12 * a4;
                return BankEntryFillRange(a3, this_[4] - 12 * a4, (DWORD *)&v16);
            }
        }
        else
        {
            // growth -- allocate a bigger block, shift, fill, free
            if (357913941 - (v7 >> 1) >= v7)
            {
                v10 = (v7 >> 1) + v7;
                v15 = v10;
            }
            else
            {
                v15 = 0;
                v10 = 0;
            }
            if (v10 < v9 + a4)
            {
                v15 = v9 + a4;
                v10 = v9 + a4;
            }
            v11 = (int)BankEntryAllocSlots(v10);
            v12 = (a3 - this_[3]) / 12;
            BankEntryFillN(v11 + 12 * v12, a4, a5);
            BankEntryShiftRange(this_[3], a3, v11);
            BankEntryShiftRange(a3, this_[4], v11 + 12 * (a4 + v12));
            v13 = this_[3];
            v14 = (this_[4] - v13) / 12 + a4;
            if (v13 != 0)
                LHFree((void *)v13);
            this_[3] = v11;
            this_[5] = v11 + 12 * v15;
            this_[4] = v11 + 12 * v14;
            return 3 * v14;
        }
    }
    return result;
}


//  BankEntryFindOrInsertSlot  (sub_72AC30, 0x72AC30 - 0x72ACD5) -- the
//  guarded insert wrapper.  thiscall + retn 0x10 (this = the +0x04
//  vector header in ECX; stack args: a2 = the out pointer, a3 = the
//  tag block, a4 = the insertion position, a5 = the 12-byte insertion
//  payload).  When the array is non-empty it guards the cursor pair
//  (start <= cursor) and the tag block (a3 != 0 && a3 == this[0]) and
//  computes the slot index; then the insert path (BankEntryInsertSlot)
//  runs, the cursor pair is re-validated, and the out is published via
//  BankEntryOutIterator over the (possibly reallocated) {tag, start}
//  pair.  The same shape as the Vect family's VectFindOrInsertSlot.
//  [NOT byte-identical] placement-dependent (the E8 calls + the
//  __security_cookie prologue).
static DWORD *BankEntryFindOrInsertSlot(DWORD *this_, DWORD *a2, DWORD a3, DWORD a4, DWORD *a5)
{
    int v6 = this_[3];
    int v7;
    if ((this_[4] - v6) / 12 != 0)
    {
        if (v6 > this_[4])
            F3InvalidParam();
        if (a3 == 0 || a3 != this_[0])
            F3InvalidParam();
        v7 = (int)(a4 - v6) / 12;
    }
    else
    {
        v7 = 0;
    }
    BankEntryInsertSlot((int *)this_, (int)a3, (int)a4, 1, a5);
    if (this_[3] > this_[4])
        F3InvalidParam();
    {
        DWORD out[2];   // the {tag block, array start} struct for the out-iterator
        out[0] = this_[0];
        out[1] = this_[3];
        BankEntryOutIterator(out, a2, v7);
    }
    return a2;
}


//  BankEntryFindOrInsert  (sub_72B660, 0x72B660 - 0x72B7A2) -- the +0x04
//  vector find-or-insert head.  thiscall + retn 4 (this = the impl
//  block in ECX, the vector header at this + 0x04; one stack arg: a2 =
//  a pointer to the in-element's word 0 -- the key).  Lower-bound
//  searches the impl's 12-byte slot array (BankEntrySearchFirst) for
//  the key; on a hit (the slot's word 0 matches, with the cursor-pair
//  bounds guards through the tag block) returns the hit slot's +4
//  (the value-word byref for the caller's word 4 / word 8 writes);
//  otherwise inserts a {key, 0, 0} slot through the guarded insert
//  chain (BankEntryFindOrInsertSlot) and returns the new slot's +4.
//  The same shape as the +0x58 family's FindOrInsertNameBufferSlot
//  (minus the VectHashNone out-buffer repurposing -- the element here
//  is a local {key, 0, 0}).  [NOT byte-identical] placement-dependent
//  (the E8 calls + the __security_cookie prologue).
extern int *BankEntryFindOrInsert(int *obj, int *a2)
{
    DWORD *o = (DWORD *)obj;

    DWORD v5 = o[5];          // the END (the write cursor at +0x14)
    DWORD v8 = o[4];          // the START (the array start at +0x10)
    if (v8 > v5)
        F3InvalidParam();
    if (v8 > o[5])
        F3InvalidParam();

    //  the {key, 0, 0} element (the original builds it in a 12-byte
    //  stack local and rebuilds the same words on the insert path)
    DWORD element[3];
    element[0] = (DWORD)*a2;
    element[1] = 0;
    element[2] = 0;

    int searchResult = BankEntrySearchFirst((int)v8, (int)v5, element);
    DWORD v11 = o[5];         // the END (reloaded)
    if (o[4] > v11)
        F3InvalidParam();
    DWORD v9 = o[1];          // the tag block (+0x04)
    if (v9 == 0 || v9 != o[1])
        F3InvalidParam();     // the reload comparison (the debug-iterator guard)

    if (searchResult != v11)
    {
        //  the cursor-pair bounds guard through the tag block (the
        //  original runs it before the key comparison, on both branches)
        DWORD v13;
        if (v9 != 0)
            v13 = *(DWORD *)v9;
        else
        {
            F3InvalidParam();
            v13 = 0;
        }
        if ((unsigned int)searchResult >= *(DWORD *)(v13 + 16))
            F3InvalidParam();

        if (*(DWORD *)searchResult == (DWORD)*a2)
        {
            //  the found path -- the slot's word 0 matches the key; the
            //  same bounds guard is repeated, then the slot's +4 byref
            DWORD v14;
            if (v9 != 0)
                v14 = *(DWORD *)v9;
            else
            {
                F3InvalidParam();
                v14 = 0;
            }
            if ((unsigned int)searchResult >= *(DWORD *)(v14 + 16))
                F3InvalidParam();
            return (int *)((char *)searchResult + 4);
        }
        //  otherwise the key is not in the array -- fall through to the
        //  insert path
    }

    //  the insert path -- the guarded insert chain over the object's
    //  +0x04 vector header
    {
        DWORD out[2];   // the out pair ({tag block, new slot}) published by the chain
        DWORD *v12 = (DWORD *)BankEntryFindOrInsertSlot(o + 1, out, v9, (DWORD)searchResult, element);
        int v19 = *(int *)v12;
        int v20 = 0;
        if (v19 != 0)
            v20 = *(int *)v19;
        else
        {
            F3InvalidParam();
            v19 = *(int *)v12;
            if (v19 != 0)
                v20 = *(int *)v19;
        }
        if (*(int *)(v12 + 1) >= *(int *)((char *)v20 + 16))
            F3InvalidParam();
        return (int *)((char *)*(int *)(v12 + 1) + 4);
    }
}


//  InitBankStringCollection  (0x72C220 - 0x72C2FE)  -- the 192-byte bank
//  container's +0x1C string init.  thiscall + retn 4 (obj in ECX, the capacity
//  word on the stack, callee-cleans); declared object-first here.  Initialises
//  the two self-referencing 4-byte tag blocks (+0x04 / +0x1C: LHAlloc(4), the
//  block holds the slot's address, NULL -> the slot stays NULL), zeroes the
//  +0x10..+0x18 / +0x28..+0x30 words, writes the +0x34 heap object (CreateBankStringElement
//  -- the insert chain (BankStringInsertWorker)) and the +0x38 capacity word, then sizes + allocates
//  the bank-string buffer (trunc((unsigned)capacity * 1.1f), the int understood
//  as unsigned for a negative capacity, with the FPU round-toward-zero), frees
//  the superseded buffer (dword_1DC48E0, when the new buffer differs),
//  publishes the new buffer, size (DestinationSize) and resets the writer
//  object (dword_1DC28C8) to 0.  Returns this.  [NOT byte-identical]
//  placement-dependent (the LHAlloc / LHFree E8 calls) and refs the
//  static high-VA globals; the original also ends with a no-op LHFree(0).
static void *InitBankStringCollection(void *obj, int capacity)
{
    char *base = (char *)obj;

    // the +0x04 self-referencing tag block
    void *block1 = LHAlloc(4);
    if (block1 != 0)
        *(void **)block1 = base + 0x04;
    *(void **)(base + 0x04) = block1;
    *(DWORD *)(base + 0x10) = 0;
    *(DWORD *)(base + 0x14) = 0;
    *(DWORD *)(base + 0x18) = 0;

    // the +0x1C self-referencing tag block
    void *block2 = LHAlloc(4);
    if (block2 != 0)
        *(void **)block2 = base + 0x1C;
    *(void **)(base + 0x1C) = block2;
    *(DWORD *)(base + 0x28) = 0;
    *(DWORD *)(base + 0x2C) = 0;
    *(DWORD *)(base + 0x30) = 0;

    // the +0x34 heap object (CreateBankStringElement -- the fast-path insert is implemented and the full-collection slow path re-enters BankStringInsertWorker)
    *(void **)(base + 0x34) = CreateBankStringElement(obj);

    // the +0x38 capacity word
    *(DWORD *)(base + 0x38) = (DWORD)capacity;

    // the bank-string buffer sizing: trunc((unsigned)capacity * 1.1f), with
    // the FPU set to round-toward-zero (the original's or 0x0C00 cw before
    // fistp, restored afterwards).
    double scaled = (double)capacity;
    if (capacity < 0)
        scaled += 4294967296.0;    // the 0x4F800000 constant (2^32)
    unsigned short cw = _controlfp(0, 0);
    _controlfp(_RC_CHOP, _MCW_RC);
    int size = (int)(__int64)(scaled * 1.1f);
    _controlfp(cw, 0xFFFF);

    void *newBuf = LHAlloc((unsigned int)size);
    void *oldBuf = g_bankStringBuffer;
    if (newBuf != oldBuf)
        LHFree(oldBuf);           // the no-op LHFree(0) at the end of the original is skipped
    g_bankStringBuffer = newBuf;
    g_destinationSize = (DWORD)size;
    g_bankStringWriter = 0;       // dword_1DC28C8 = 0
    return obj;
}


//  InitBankContainer  (0x7201B0 - 0x720248)  -- construct the 192-byte
//  bank container in place: +0x18 = 15 (the string SSO capacity), +0x14 / +4
//  = 0, the +0x1C string init (InitBankStringCollection with the 0x4000
//  word), the 4-byte back-reference node into +0x5C, the +0x68 / +0x6C /
//  +0x70 zero words, the +0x74 / +0x94 / +0xCC collection inits (InitSubNodeTree
//  / InitNameMapTree / InitBankTree seeded with the 0x4000
//  word), the +0xB4 critical section (the CRT InitializeCriticalSection
//  thunk, unknown_libname_2585), and the +0xEC flag zero.  Returns this.
//  The original is thiscall + retn 8 (the 0x32 word is unused); here a
//  plain free function.  [NOT byte-identical] placement-dependent (the E8
//  calls) and refs the InitializeCriticalSection IAT slot.
extern void *InitBankContainer(void *obj, int unused, int capacity)
{
    (void)unused;
    char *o = (char *)obj;
    *(DWORD *)(o + 0x18) = 15;
    *(DWORD *)(o + 0x14) = 0;
    o[4] = 0;
    InitBankStringCollection(o + 0x1C, capacity);
    void *node = LHAlloc(4);
    if (node != 0)
        *(void **)node = o + 0x5C;
    *(void **)(o + 0x5C) = node;
    *(DWORD *)(o + 0x68) = 0;
    *(DWORD *)(o + 0x6C) = 0;
    *(DWORD *)(o + 0x70) = 0;
    InitSubNodeTree(o + 0x74);
    InitNameMapTree(o + 0x94);
    InitializeCriticalSection((CRITICAL_SECTION *)(o + 0xB4));
    InitBankTree(o + 0xCC);
    o[0xEC] = 0;
    return obj;
}


// ================================================================
//  InitGuiObject  (0x6AFD50 - 0x6AFFD0) -- the NUI::CGUI ctor
// ================================================================

// The 52-byte saved video-options record: forward-declared here so InitGuiObject
// can call InitVideoOptionsDefaults; the typedef and the function are defined
// in the video-options section below.
struct F3VideoOptions;   // incomplete
