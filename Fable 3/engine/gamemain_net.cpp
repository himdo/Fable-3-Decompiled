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


static DWORD g_dword_1DBE3A8 = 0;          // 0x1DBE3A8: one-time-install flag


// The packet manager is the CNetManager's +0x04 slot (sub_6A6820): mov eax,
// [ecx+4]; retn.  Static copy (the same one-liner lives in gamethread.cpp,
// unexported).  NULL net manager -> NULL packet manager (the real game reads
// it unconditionally; a null manager here is possible pre-start, so the NULL
// is carried through, matching the CNetSaveGameCtor idiom).
static void *PauseDebugPacketManager(void *obj)
{
    return (void *)*(DWORD *)((char *)obj + 4);
}


// sub_77DB70 (0x77DB70 - 0x77DB78) -- the 8-byte _ReaderWriterLock ctor:
// zero both words.  The original is thiscall; a C call cannot stage ECX, so
// zero the passed buffer directly (identical result).
static void PauseDebugLockCtor(void *lock)
{
    DWORD *dw = (DWORD *)lock;
    dw[0] = 0;
    dw[1] = 0;
}


// ===============================================================
//  The CNetPacketCallback registration cluster (PauseDebugRegisterPacket + helpers)
// ===============================================================

// Placeholder vtable for the CNetPacketCallback DNameNode base at +0x88 and
// the derived vftable the registration cluster stores into the {vftable, node}
// slots (the helpers below and the +0x88 base at PauseDebugInstanceCtor).
// Nothing dispatches through it in this build (CNetPacketCallbackDtor does
// not virtual-call), so the zeroed 8-slot placeholder preserves the
// observable behavior (the netinit.cpp g_CNetPacketCallbackVtable pattern).
static void *g_PauseDebugPacketCallbackVtable[8] = { 0 };   // NPacketCallback::CNetPacketCallback::`vftable'


// Placeholder for the base CBaseTrackingPointer vftable (the base vftable the
// DNameNode base ctor (PauseDebugDNameNodeCtor) stores into a freshly constructed object
// before the derived CNetPacketCallback vftable overwrite).  Zeroed, like
// the other placeholder vtables in this build.
static void *g_BaseTrackingPointerVtable[1] = { 0 };   // NTools::CBaseTrackingPointer::`vftable'


// Placeholder for the CNetPlayFMVPacket vftable (slot 0 = the packet-filling
// callee sub_680160, out of scope in this build) and the CApplicationPacket
// vftable (the base-dtored vftable word CApplicationPacketDtor writes back
// after the packet is serialized, also not dispatched in this build).  Zeroed,
// like the other placeholder vtables in this build.
static void *g_CNetPlayFMVPacketVtable[6] = { 0 };   // NTools::CNetPlayFMVPacket::`vftable'

static void *g_CNetStopFMVPacketVtable[6] = { 0 };   // NTools::CNetStopFMVPacket::`vftable' (0x1AEF740)

void *g_CApplicationPacketVtable[6] = { 0 };   // NTools::CApplicationPacket::`vftable'

//  CApplicationPacketDtor  (0x9EDB40 - 0x9EDB47, 7 bytes)  -- the
//  NTools::CApplicationPacket base destructor (thiscall, no arguments; the
//  `retn`, not `retn 4`).  CApplicationPacket owns nothing beyond its own
//  vftable word, so the dtor body is only the store of the base vftable back
//  into [ecx].  That single store is why the function is so widely reached:
//    - the scalar deleting destructors of the CApplicationPacket-derived
//    packet classes tail through it (`call CApplicationPacketDtor; if
//    (flag) LHFree()` -- e.g. 0x680C00 / 0x692BF0);
//    - it is the target of the ICF/thunk slots (0x680BF0, 0x9EDC60, 0x9EDCB0,
//    0x67CC70, 0x692D50) for the derived classes that add no virtuals of their
//    own;
//    - and every packet build/send scope ends with the call that puts the
//    base vftable back over the derived packet vftable (the "vftable reset"
//    the callers document -- e.g. NetManagerSendPacket's callers, the
//    pause-debug serialize handlers, SendPauseGamePacket).
//  The sibling 0x9EDBB0 is the same store with `mov eax, this; ret` (the ctor
//  form, which returns the object).
//  [NOT byte-identical] the original is `mov dword ptr [ecx], 1AF0CC4h; ret`
//  -- a direct immediate to the high-VA CApplicationPacket vftable -- while
//  this build routes the store through the zeroed g_CApplicationPacketVtable
//  placeholder (an extra load through the data segment).
void CApplicationPacketDtor(void *pkt)
{
    *(DWORD *)pkt = (DWORD)g_CApplicationPacketVtable;
}

// Placeholder for the PauseGamePacket vftable (original VA 0x1AEF9E0) that the
// pause-game packet build stores into the stack packet before serializing it.
// The PauseGamePacket vftable[0] method (sub_A25170) writes its +4/+5 byte
// fields and dispatches the packet-info call, vftable[1] (sub_680E30) returns
// the packet id (235), and vftable[2..5] are the packet release/finalize
// helpers -- none of which are dispatched in this build (the send chain below
// is a documented [STUB]), so the zeroed placeholder preserves the observable
// behavior, like the other placeholder vtables in this build.
static void *g_PauseGamePacketVtable[6] = { 0 };   // PauseGamePacket::`vftable'

// Placeholder for the CGameModePauseDebug vftable (original VA 0x1AF2C00)
// that the pause-debug instance ctor (PauseDebugCtor)
// stores into a freshly constructed object. Zeroed, like the other
// placeholder vtables in this build; the teardown dispatch through it is
// dead in this build.
static void *g_CGameModePauseDebugVtable[16] = { 0 };   // CGameModePauseDebug::`vftable'

// Placeholder for the base CGameModeBase vftable (original VA 0x1AEF7AC)
// that CGameModePauseCtor stores into a freshly constructed object before
// calling the sub-object builder. Zeroed, like the other placeholder vtables
// in this build (nothing dispatches through it in this build).
static void *g_CGameModeBaseVtable[16] = { 0 };   // CGameModeBase::`vftable'

// Placeholder for the CGameModePause vftable (original VA 0x1B31D60) that
// the CGameModePauseCtor replaces the base vftable with after the sub-object
// builder runs. Zeroed, like the other placeholder vtables in this build.
static void *g_CGameModePauseVtable[16] = { 0 };   // CGameModePause::`vftable'


// PauseDebugDNameNodeCtor (0x1898300 - 0x189830F) -- DNameNode::DNameNode
// the 8-byte base ctor: store the base CBaseTrackingPointer vftable, zero the
// node word.  [NOT byte-identical] placement-dependent (references the base
// vftable at a high VA).  Non-static: the interaction-menu close chain
// (InteractionMenuClose, sub_D71DD0) in gamemain_gui.cpp calls it through the
// gamemain_internal.h extern.
void PauseDebugDNameNodeCtor(DWORD *obj)
{
    obj[0] = (DWORD)g_BaseTrackingPointerVtable;
    obj[1] = 0;
}


// PauseDebugSharedNodeFinalize (0x1898350 - 0x1898395) -- the shared-object node finalizer:
// store the base CBaseTrackingPointer vftable, decrement the node's refcount
// (freeing the block when it hits zero and the stored value is null), zero
// the node word, and return the old node.
DWORD PauseDebugSharedNodeFinalize(DWORD *obj)   // non-static: gamemain_gui.cpp extern
{
    DWORD result = obj[1];
    obj[0] = (DWORD)g_BaseTrackingPointerVtable;
    if (result != 0)
    {
        InterlockedDecrement((volatile long *)((char *)result + 4));
        result = obj[1];
        if (*(DWORD *)((char *)result + 4) == 0 && *(DWORD *)result == 0)
            LHFree((void *)result);
        obj[1] = 0;
    }
    obj[1] = 0;
    return result;
}


// PauseDebugSharedNodeRelease (0x1898310 - 0x1898348) -- the shared-object node release:
// decrement the node's refcount (freeing the block when it hits zero and the
// stored value is null), zero the node word, and return the old node.
DWORD PauseDebugSharedNodeRelease(DWORD *obj)
{
    DWORD result = obj[1];
    if (result != 0)
    {
        InterlockedDecrement((volatile long *)((char *)result + 4));
        result = obj[1];
        if (*(DWORD *)((char *)result + 4) == 0 && *(DWORD *)result == 0)
            LHFree((void *)result);
        obj[1] = 0;
    }
    return result;
}


// PauseDebugSharedNodeRef (0x18983A0 - 0x1898427) -- the shared-object add/release helper
// (the 2-word {vftable, node} shared-object slot a DNameNode points at).
// Releases the old node (refcount drop + optional free) and, when a handler
// is non-null, shares its existing shared-object (refcount increment) or
// builds a fresh 8-byte {handler, refcount} block.  Returns the new refcount
// (InterlockedIncrement) or the old node value.
//
// this = the DNameNode object (2 words), a2 = the handler (the callback).
// Non-static: the interaction-menu close chain (InteractionMenuClose,
// sub_D71DD0) in gamemain_gui.cpp calls it through the gamemain_internal.h
// extern.
DWORD PauseDebugSharedNodeRef(DWORD *obj, DWORD a2)
{
    DWORD result = obj[1];
    if (result != 0)
    {
        if (*(DWORD *)result == a2 && a2 != 0)
            return result;
        InterlockedDecrement((volatile long *)((char *)result + 4));
        result = obj[1];
        if (*(DWORD *)((char *)result + 4) == 0 && *(DWORD *)result == 0)
            LHFree((void *)result);
        obj[1] = 0;
    }
    if (a2 != 0)
    {
        DWORD v4 = *(DWORD *)((char *)a2 + 4);
        if (v4 != 0)
        {
            obj[1] = v4;
            return (DWORD)InterlockedIncrement((volatile long *)((char *)v4 + 4));
        }
        DWORD *v5 = (DWORD *)LHAlloc(8);
        obj[1] = (DWORD)v5;
        if (v5 != 0)
        {
            *v5 = a2;
            *(DWORD *)((char *)v5 + 4) = 1;
        }
        result = obj[1];
        *(DWORD *)((char *)a2 + 4) = result;
    }
    return result;
}


// PauseDebugCompare (0x77DD10 - 0x77DD2C) -- the 2-word compare: the manager's
// +0x58 object must equal the lock's 2-word shape (both words) for the
// fast-path branch to fall through.
static BOOL PauseDebugCompare(const DWORD *a, const DWORD *b)
{
    return *a == *b && a[1] == b[1];
}


// PauseDebugRegisterCopy (0xA1D080 - 0xA1D0E1) -- the registration copy: build the
// holder object ({lock[0], lock[1], id, DNameNode{vftable, node}, ser, recv})
// from the lock and the registration object, sharing the callback's
// shared-object.  [NOT byte-identical] placement-dependent.
//
// this = the 7-word holder (7 dwords), a2 = the lock, a3 = the id,
// a4 = the registration object (the 1st DNameNode).
static DWORD *PauseDebugRegisterCopy(DWORD *holder, DWORD *lock, DWORD id, DWORD *obj1)
{
    holder[0] = lock[0];
    holder[1] = lock[1];
    holder[2] = id;

    // The DNameNode base ctor at holder+3, then the derived overwrite.
    PauseDebugDNameNodeCtor(&holder[3]);
    holder[3] = (DWORD)g_PauseDebugPacketCallbackVtable;   // derived vftable overwrite

    // The shared-object node for the callback: release the old slot, then
    // share the existing shared-object (or build a fresh one).
    DWORD v6 = obj1[1];
    DWORD v7 = 0;
    if (v6 != 0)
    {
        if (*(DWORD *)v6 != 0)
            v7 = *(DWORD *)v6;                              // the callback
        else
        {
            PauseDebugSharedNodeRelease(obj1);              // PauseDebugSharedNodeRelease(&obj1)
        }
    }
    PauseDebugSharedNodeRef(&holder[3], v7);

    holder[5] = obj1[2];   // the ser handler
    holder[6] = obj1[3];   // the recv handler
    return holder;
}


// ===============================================================
//  The 28-byte packet-callback record vector (the packet manager's +0x44
//  slot) -- the push_back cluster behind PauseDebugA1FE30
// ===============================================================
//  The record is the same 28-byte (7-dword) shape PauseDebugRegisterCopy
//  builds and PacketCallbackRecordBuild writes into the map nodes:
//  {word0, word1, id, CNetPacketCallback DNameNode{vftable, shared node,
//  ser, recv}}.  The vector object is the three-word
//  {+8 begin, +0xC used end, +0x10 capacity end} block SharedNodeVectorRelease
//  releases for the 20-byte twin.
//
//  IDA note: the cluster carries the project's `sub_1_XXXXXX` names, which sit
//  0x10 below the real function addresses (sub_1_A1CA80 = 0xA1CA90 and so on);
//  the comments and the IDA renames below use the real addresses.  None of
//  these is byte-identical: every one carries the relative E8 calls through
//  the cluster (plus the __security_cookie prologue in the two growth
//  helpers), so all are C++ reimplementations.  The element stride is 28
//  bytes = 7 dwords everywhere below.


//  PacketCallbackRecordCopy  (sub_1_A1CA80, 0xA1CA90 - 0xA1CAF1, 97 B) --
//  thiscall + `retn 4` (the destination record in ECX, the source record on
//  the stack, the callee cleans): the record copy-ctor.  The three leading
//  words are copied raw, then the DNameNode at +0xC is base-constructed and
//  its vftable overwritten with the derived CNetPacketCallback one; the shared
//  object is taken from the source's slot (releasing the source's DNameNode
//  when the slot's stored value is null, and passing 0 when the slot itself is
//  null), and the {ser, recv} handler words are copied.  Returns the
//  destination.  [NOT byte-identical] placement-dependent.
static DWORD *PacketCallbackRecordCopy(DWORD *dst, DWORD *src)
{
    dst[0] = src[0];
    dst[1] = src[1];
    dst[2] = src[2];

    DWORD *node = &dst[3];
    PauseDebugDNameNodeCtor(node);
    dst[3] = (DWORD)g_PauseDebugPacketCallbackVtable;   // derived vftable overwrite

    DWORD shared = src[4];
    if (shared == 0)
    {
        PauseDebugSharedNodeRef(node, 0);
    }
    else if (*(DWORD *)shared == 0)
    {
        PauseDebugSharedNodeRelease(&src[3]);
        PauseDebugSharedNodeRef(node, 0);
    }
    else
    {
        PauseDebugSharedNodeRef(node, *(DWORD *)shared);
    }

    dst[5] = src[5];   // the ser handler
    dst[6] = src[6];   // the recv handler
    return dst;
}


//  Vector28CopyRange  (sub_1_A1D790, 0xA1D7A0 - 0xA1D7D6, 54 B) -- cdecl,
//  3 stack args: copy-construct [src, srcEnd) into dest (a null destination
//  word is skipped per element, the _Stl_checked idiom) and return the
//  destination end.  The empty range returns dest untouched.  [NOT
//  byte-identical] placement-dependent.
static DWORD *Vector28CopyRange(DWORD *src, DWORD *srcEnd, DWORD *dest)
{
    DWORD *cur = src;
    DWORD *out = dest;

    if (cur == srcEnd)
        return out;

    do
    {
        if (out != 0)
            PacketCallbackRecordCopy(out, cur);
        cur += 7;
        out += 7;
    } while (cur != srcEnd);

    return out;
}


//  Vector28FillCopy  (sub_1_A1E930, 0xA1E940 - 0xA1E981, 65 B) -- `retn 0Ch`
//  (3 stack args, the callee cleans): copy-construct `count` copies of the
//  value into dest and return dest + 28 * count.  Same per-element null
//  guard as Vector28CopyRange.  [NOT byte-identical] placement-dependent.
static DWORD *Vector28FillCopy(DWORD *dest, int count, DWORD *value)
{
    DWORD *out = dest;

    for (int i = count; i != 0; ++i)
    {
        if (out != 0)
            PacketCallbackRecordCopy(out, value);
        out += 7;
    }
    return dest + 7 * count;
}


//  Vector28DestroyRange  (sub_1_A1E180, 0xA1E190 - 0xA1E1B4, 36 B) -- `retn 8`
//  (2 stack args, the callee cleans): finalise the DNameNode shared-object
//  slot (+0xC) of every element in [first, last).  The last finalizer's return
//  value is dead.  [NOT byte-identical] placement-dependent.
static void Vector28DestroyRange(DWORD *first, DWORD *last)
{
    DWORD *cur = first;

    while (cur != last)
    {
        PauseDebugSharedNodeFinalize(&cur[3]);
        cur += 7;
    }
}


//  Vector28CopyShift  (sub_1_A1F380, 0xA1F390 - 0xA1F3BC, 44 B) -- `retn 0Ch`
//  (3 real stack args plus two dead stack dwords, the callee cleans): the
//  thin forwarder the growth paths use for their in-place shift -- a plain
//  Vector28CopyRange(src, srcEnd, dest).  [NOT byte-identical] placement-
//  dependent.
static DWORD *Vector28CopyShift(DWORD *src, DWORD *srcEnd, DWORD *dest)
{
    return Vector28CopyRange(src, srcEnd, dest);
}


//  Vector28ReverseCopyBlocks  (sub_1_A1CE00, 0xA1CE10 - 0xA1CE81, 113 B) --
//  cdecl, 3 stack args: copy [src, srcEnd) into the 28 * count dwords ending
//  at dest, walking source and destination downwards in lockstep (the
//  destination is filled back-to-front, so the shared-object add-refs land in
//  reverse element order).  Same slot logic as PacketCallbackRecordCopy.  The
//  empty range returns dest.  [NOT byte-identical] placement-dependent.
static DWORD *Vector28ReverseCopyBlocks(DWORD *src, DWORD *srcEnd, DWORD *dest)
{
    DWORD *cur = srcEnd;
    DWORD *out = dest;

    if (cur == src)
        return out;

    for (;;)
    {
        cur -= 7;
        out -= 7;

        out[0] = cur[0];
        out[1] = cur[1];
        out[2] = cur[2];

        DWORD slot = cur[4];
        DWORD shared = 0;
        if (slot != 0)
        {
            if (*(DWORD *)slot == 0)
                PauseDebugSharedNodeRelease(&cur[3]);
            else
                shared = *(DWORD *)slot;
        }
        PauseDebugSharedNodeRef(&out[3], shared);

        out[5] = cur[5];
        out[6] = cur[6];

        if (cur == src)
            return out;
    }
}


//  Vector28ReverseCopyInto  (sub_1_A1D510, 0xA1D520 - 0xA1D583, 99 B) --
//  cdecl, 3 stack args: the reverse-copy driver -- run Vector28ReverseCopyBlocks
//  over [src, srcEnd) with the destination ending at dest and return the start
//  of the filled destination block (dest - 28 * count).  [NOT byte-identical]
//  placement-dependent.
static DWORD *Vector28ReverseCopyInto(DWORD *src, DWORD *srcEnd, DWORD *dest)
{
    Vector28ReverseCopyBlocks(src, srcEnd, dest);
    return dest - 7 * (int)((srcEnd - src) / 28);
}


//  Vector28ReverseCopyVia  (sub_1_A1E1E0, 0xA1E1F0 - 0xA1E220, 48 B) -- `retn
//  0Ch` (3 real stack args plus three dead stack dwords, the callee cleans):
//  the thin forwarder to Vector28ReverseCopyInto used by the in-place growth
//  path.  [NOT byte-identical] placement-dependent.
static DWORD *Vector28ReverseCopyVia(DWORD *src, DWORD *srcEnd, DWORD *dest)
{
    return Vector28ReverseCopyInto(src, srcEnd, dest);
}


//  Vector28AssignRange  (sub_1_A1D400, 0xA1D410 - 0xA1D471, 97 B) -- cdecl,
//  3 stack args: assign (count = srcEnd - src) copies of the value at src over
//  the [dest, dest + 28 * count) block *without* running the DNameNode ctor --
//  the three leading words, the shared-object add-ref (same slot logic as
//  PacketCallbackRecordCopy, the release taken on the source's DNameNode) and
//  the {ser, recv} words are written straight over the existing elements.
//  Returns nothing; the empty range is a no-op.  [NOT byte-identical]
//  placement-dependent.
static void Vector28AssignRange(DWORD *dest, DWORD *srcEnd, DWORD *value)
{
    while (dest != srcEnd)
    {
        dest[0] = value[0];
        dest[1] = value[1];
        dest[2] = value[2];

        DWORD slot = value[4];
        DWORD shared = 0;
        if (slot != 0)
        {
            if (*(DWORD *)slot == 0)
                PauseDebugSharedNodeRelease(value);
            else
                shared = *(DWORD *)slot;
        }
        PauseDebugSharedNodeRef(&dest[3], shared);

        dest[5] = value[5];
        dest[6] = value[6];

        dest += 7;
    }
}


//  Vector28Allocate  (sub_1_A1B530, 0xA1B540 - 0xA1B5B4, 116 B) -- the game-heap
//  allocation wrapper: 28 * count bytes through LHAlloc, with the original's
//  stdext::bad_alloc guard when 0xFFFFFFFF / count < 28 (modeled as a plain
//  std::bad_alloc throw -- the RecordTableAllocElements / sub_71AAA0
//  precedent in engine/gamemain_banks.cpp).  The original builds the bad_alloc
//  record over the 0x1AE58B8 vftable slot and std::_Throw's it.  [NOT
//  byte-identical] placement-dependent.
static DWORD *Vector28Allocate(unsigned int count)
{
    unsigned int n = count;

    if (count != 0)
    {
        if (0xFFFFFFFFu / count < 28u)
            throw std::bad_alloc();
    }
    else
    {
        n = 0;
    }
    return (DWORD *)LHAlloc(28 * n);
}


//  MyVectorTooLongThrow  (sub_1_A1ECF0, 0xA1ED00 - 0xA1ED8A, 138 B) -- noreturn:
//  the myvector capacity-overflow throw.  The original traps (int 3), builds
//  the std::length_error record over "myvector<T> too long" (the logic_error ->
//  length_error vftable swap idiom, the same shape as gamemain_banks.cpp's
//  ThrowVectorTooLong) and std::_Throw's it.  Modeled as a plain throw.  [NOT
//  byte-identical] placement-dependent.
static __declspec(noreturn) void MyVectorTooLongThrow(void)
{
    throw std::length_error("myvector<T> too long");
}


//  Vector28ReallocateFor  (sub_1_A1F530, 0xA1F540 - 0xA1F77C, 572 B) --
//  thiscall + `retn 10h` (the vector object in ECX; a4 = the number of extra
//  elements, a5 = the value to append, a3 = the range end the in-place path
//  shifts around; a2 is dead -- it is never read).  The checked-vector
//  reallocate driver: copy the value into a stack temp, reject the growth that
//  would exceed the addressable capacity (MyVectorTooLongThrow), then either
//  **(a)** extend in place when the spare capacity covers used + a4 (two
//  sub-shapes, split by whether the shifted tail still leaves room --
//  Vector28CopyShift + Vector28ReverseCopyVia + Vector28AssignRange, or
//  Vector28CopyShift + Vector28FillCopy + the tail assign), or
//  **(b)** allocate a fresh block (Vector28Allocate over the grown capacity --
//  cap + cap/2 clamped up to cap/2 + a4), copy the live range across
//  (Vector28CopyRange), fill the new tail (Vector28FillCopy), copy the
//  remainder, finalise + free the old block and repoint the three words.
//  The tail call finalises an *uninitialized* 8-byte stack slot (the original
//  reads a dead slot; zeroed here, the v12 precedent in PauseDebugRegisterPacket).
//  Returns the cookie-check result (dead at the single call site).
//  [NOT byte-identical] placement-dependent (the relative E8 calls through the
//  cluster + the __security_cookie prologue).
static int Vector28ReallocateFor(DWORD *vec, DWORD *deadEnd, DWORD *rangeEnd,
                                 unsigned int extra, DWORD *value)
{
    DWORD temp[7];
    DWORD junk[2];

    (void)deadEnd;

    memset(junk, 0, sizeof(junk));
    PacketCallbackRecordCopy(temp, value);

    DWORD *begin = (DWORD *)vec[0];
    int capCount = 0;
    if (begin != 0)
        capCount = (int)((DWORD *)vec[2] - begin) / 28;

    if (extra != 0)
    {
        DWORD *end = (DWORD *)vec[1];
        int used = (int)(end - begin) / 28;
        int total;

        if (153391689 - used < (int)extra)      // 0xFFFFFFFF / 28: the ceiling
            MyVectorTooLongThrow();
        total = used + (int)extra;

        if (capCount >= total)
        {
            // ---- (a) extend in place ----------------------------------
            if ((int)((DWORD *)end - rangeEnd) / 28 >= (int)extra)
            {
                // The tail still leaves room: lift the last `extra` elements
                // to the current end, walk the rest down over them, and
                // assign the new value into the vacated head slot.
                vec[1] = (DWORD)Vector28CopyShift(end - 7 * (int)extra, end,
                                                  (DWORD *)vec[1]);
                Vector28ReverseCopyVia(rangeEnd, end - 7 * (int)extra, end);
                Vector28AssignRange(rangeEnd, rangeEnd + 7 * (int)extra, temp);
            }
            else
            {
                // No room for the shift: move the range end up, fill the gap
                // and assign the new value over the tail.
                Vector28CopyShift(rangeEnd, end, rangeEnd + 7 * (int)extra);
                Vector28FillCopy((DWORD *)vec[1],
                                 (int)extra - (int)((DWORD *)vec[1] - rangeEnd) / 28,
                                 temp);
                vec[1] += 7 * (int)extra;
                Vector28AssignRange(rangeEnd, (DWORD *)vec[1] - 7 * (int)extra, temp);
            }
        }
        else
        {
            // ---- (b) allocate a fresh block ---------------------------
            int half = capCount >> 1;
            int newCap;
            DWORD *newBlock;
            DWORD *dest;
            int moved;

            if (153391689 - half >= capCount)
                newCap = capCount + half;
            else
                newCap = 0;
            if (newCap < half + (int)extra)
                newCap = half + (int)extra;

            newBlock = Vector28Allocate((unsigned int)newCap);

            dest = Vector28CopyRange(begin, rangeEnd, newBlock);
            dest = Vector28FillCopy(dest, (int)extra, temp);
            Vector28CopyRange(rangeEnd, end, dest);

            // The original recomputes the used count off the (still stale)
            // object and adds it to `extra` -- the same total it already had.
            moved = (int)((DWORD *)vec[1] - (DWORD *)vec[0]) / 28;
            total = (int)extra + moved;

            if (begin != 0)
            {
                Vector28DestroyRange(begin, end);
                LHFree((void *)begin);
            }

            vec[2] = (DWORD)(newBlock + 7 * newCap);
            vec[1] = (DWORD)(newBlock + 7 * total);
            vec[0] = (DWORD)newBlock;
        }
    }

    PauseDebugSharedNodeFinalize((DWORD *)junk);
    return 0;
}


//  Vector28GrowForPush  (sub_1_A1FB30, 0xA1FB40 - 0xA1FBDB, 155 B) -- thiscall
//  + `retn 10h` (the vector object in ECX, four stack args, the callee
//  cleans): the growth wrapper the push_back path routes through.  It latches
//  the used count (0 when the vector is empty), runs Vector28ReallocateFor
//  with one extra element and reports the resulting shape through the 8-byte
//  out pair {0, newBegin + 28 * count} -- a pair the only call site
//  (PauseDebugA1FE30) leaves dead.  [NOT byte-identical] placement-dependent
//  (the relative E8 call + the __security_cookie prologue).
static DWORD *Vector28GrowForPush(DWORD *vec, DWORD *out, DWORD *rangeEnd,
                                  DWORD *latchEnd, DWORD *value)
{
    DWORD *begin = (DWORD *)vec[0];
    int count = (int)((DWORD *)vec[1] - begin) / 28;

    if (count == 0)
        count = 0;
    else
        count = (int)(latchEnd - begin) / 28;

    Vector28ReallocateFor(vec, rangeEnd, latchEnd, 1, value);

    begin = (DWORD *)vec[0];
    out[0] = 0;
    out[1] = (DWORD)(begin + 7 * count);
    return out;
}


// PauseDebugA1FE30 (0xA1FE30 - 0xA1FEB9, 137 B) -- thiscall + `retn 4` (the
// vector object in ECX -- the packet manager's +0x44 record vector -- and the
// 28-byte record on the stack, the callee cleans): the record vector's
// push_back.  When the spare capacity covers the used count the record is
// copy-constructed in place at the used end and the end word advanced by 28;
// otherwise the growth wrapper (Vector28GrowForPush) reallocates around the
// record and the (dead) out pair is dropped.  The eax the original leaves
// behind is dead at the single call site (PauseDebugRegisterPacket).  [NOT
// byte-identical] placement-dependent (the relative E8 calls through the
// cluster).
static void PauseDebugA1FE30(DWORD *vec, DWORD *record)
{
    DWORD *begin = (DWORD *)vec[0];
    int capCount = 0;
    DWORD *end = (DWORD *)vec[1];
    int used;

    if (begin != 0)
        capCount = (int)((DWORD *)vec[2] - begin) / 28;
    used = (int)(end - begin) / 28;

    if (used >= capCount)
    {
        // The growth path: the out pair is a dead stack buffer in the
        // original (var_8, never read back).
        DWORD out[2];
        Vector28GrowForPush(vec, out, end, 0, record);
        return;
    }

    if (end != 0)
        PacketCallbackRecordCopy(end, record);
    vec[1] = (DWORD)(end + 7);
}


// ===============================================================
//  The packet-manager callback-map cluster (PauseDebugA1A530 + helpers)
// ===============================================================
//  IDA's names in this image run 0x10 behind the function's real entry
//  (sub_1_A1D990 -> 0xA1D9A0), so the comments below carry the real range.

//  NetEntryKeyLess  (0x77DCD0 - 0x77DD09)  -- the shared 8-byte entry-key
//  compare every tree walk in this cluster goes through (this module's copy:
//  the engine/gamemain_gui.cpp EntryKeyLess is static to that file).  1 when
//  a[0] < b[0], or a[0] == b[0] and a[1] < b[1] -- word 0 dominates the
//  ordering.  [NOT byte-identical] placement-dependent.
static int NetEntryKeyLess(int *a, int *b)
{
    if ((unsigned)a[0] < (unsigned)b[0])
        return 1;
    if ((unsigned)a[0] > (unsigned)b[0])
        return 0;
    return (unsigned)a[1] < (unsigned)b[1];
}


//  Tree29LowerBound  (sub_1_A1BA00, 0xA1BA10 - 0xA1BA49, 57 B) -- thiscall
//  (the map in ECX, the 8-byte key pointer on the stack, callee-popped): the
//  MSVC _Rb_tree lower-bound descent over the +0x29-flagged node shape
//  {left +0, right +8, key +0xC (8 bytes), payload +0x14, link word +0x18,
//  nil/stop flag +0x29}.  The tree header is the map's +0x18 word and the root
//  is header[1]; the descent goes right while the node key sorts below the
//  query and otherwise latches the node and goes left, returning the first
//  node whose key is >= the query key (the header sentinel when none
//  qualifies).  Deviation: the original derefs the header unconditionally, so
//  an absent (null-header) map is carried through here as a null node rather
//  than faulting.  [NOT byte-identical] placement-dependent (the relative E8
//  call to the shared key compare).
static int *Tree29LowerBound(int *map, int *key)
{
    int *header = *(int **)(map + 0x18);
    int *node;
    int *last;

    if (header == 0)
        return 0;
    node = *(int **)(header + 4);
    last = header;
    while (*(unsigned char *)((char *)node + 0x29) == 0)
    {
        if (NetEntryKeyLess(node + 3, key))
            node = *(int **)((char *)node + 8);   // node key < query -> right
        else
        {
            last = node;                          // node key >= query -> left
            node = *(int **)node;
        }
    }
    return last;
}


//  Tree15LowerBound  (sub_1_A1BB10, 0xA1BB20 - 0xA1BB59, 57 B) -- the twin of
//  Tree29LowerBound over the +0x15-flagged node shape (the same {left +0,
//  right +8, key +0xC, payload +0x14, link +0x18} layout, the nil/stop flag at
//  +0x15).  Same null-header deviation.  [NOT byte-identical]
//  placement-dependent.
static int *Tree15LowerBound(int *map, int *key)
{
    int *header = *(int **)(map + 0x18);
    int *node;
    int *last;

    if (header == 0)
        return 0;
    node = *(int **)(header + 4);
    last = header;
    while (*(unsigned char *)((char *)node + 0x15) == 0)
    {
        if (NetEntryKeyLess(node + 3, key))
            node = *(int **)((char *)node + 8);
        else
        {
            last = node;
            node = *(int **)node;
        }
    }
    return last;
}


//  Tree29FindPair  (sub_1_A1D990, 0xA1D9A0 - 0xA1DA3A, 154 B) -- thiscall +
//  `retn 8` (the map in ECX, the out pair + the key pointer on the stack, the
//  callee cleans): the lower-bound pair builder over the +0x29-flagged tree.
//  Runs Tree29LowerBound and latches {map[0] head, landed node}, then replaces
//  the pair with {head, the +0x18 end word} when the landed node is the header
//  sentinel or its key sorts above the query (the miss), else keeps the latch.
//  The map-null and head-null traps are the original's _Stl_checked
//  __invalid_parameter_noinfo calls -- both are evaluated AFTER the deref, so
//  they only ever fire as no-ops.  Returns the out pair.  [NOT byte-identical]
//  placement-dependent.
static int *Tree29FindPair(int *out, int *map, int *key)
{
    int *node = Tree29LowerBound(map, key);
    int latched[2];
    int head;
    int endWord;

    latched[1] = (int)node;
    latched[0] = (map != 0) ? (int)(*(int **)map) : 0;
    if (map == 0)
        F3InvalidParam();
    head = (map != 0) ? (int)(*(int **)map) : 0;
    endWord = (map != 0) ? (int)(*(int *)(map + 0x18)) : 0;
    if (head == 0)
        F3InvalidParam();
    if (node == 0 || node == (int *)endWord || NetEntryKeyLess(key, node + 3))
    {
        latched[0] = head;
        latched[1] = endWord;
    }
    else
    {
        latched[0] = head;
    }
    out[0] = latched[0];
    out[1] = latched[1];
    return out;
}


//  Tree15FindPair  (sub_1_A1DA30, 0xA1DA40 - 0xA1DADA, 154 B) -- the twin of
//  Tree29FindPair over the +0x15-flagged tree (same `retn 8` shape, same
//  miss/keep rule, same no-op traps).  Returns the out pair.  [NOT
//  byte-identical] placement-dependent.
static int *Tree15FindPair(int *out, int *map, int *key)
{
    int *node = Tree15LowerBound(map, key);
    int latched[2];
    int head;
    int endWord;

    latched[1] = (int)node;
    latched[0] = (map != 0) ? (int)(*(int **)map) : 0;
    if (map == 0)
        F3InvalidParam();
    head = (map != 0) ? (int)(*(int **)map) : 0;
    endWord = (map != 0) ? (int)(*(int *)(map + 0x18)) : 0;
    if (head == 0)
        F3InvalidParam();
    if (node == 0 || node == (int *)endWord || NetEntryKeyLess(key, node + 3))
    {
        latched[0] = head;
        latched[1] = endWord;
    }
    else
    {
        latched[0] = head;
    }
    out[0] = latched[0];
    out[1] = latched[1];
    return out;
}


//  PacketCallbackRecordBuild  (sub_1_A1C710, 0xA1C720 - 0xA1C778, 88 B) --
//  thiscall + `retn 8` (the record buffer in ECX, the id-word pointer and the
//  registration object on the stack, the callee cleans): build the 16-byte
//  {id word, CNetPacketCallback DNameNode{vftable, shared node, ser, recv}}
//  record -- the same shape PauseDebugRegisterCopy writes.  The id is a 2-byte
//  store; the DNameNode base ctor runs at record+4 before the derived vftable
//  overwrite; the shared-object add-ref shares the registration object's
//  existing shared-object (releasing the old slot first, and taking 0 when the
//  slot's stored value is null).  Returns the record.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls + the high-VA vftable).
static void *PacketCallbackRecordBuild(void *rec, unsigned short *idWord, DWORD *regObj)
{
    DWORD *node = (DWORD *)((char *)rec + 4);
    DWORD holder;
    DWORD shared = 0;

    *(unsigned short *)rec = *idWord;
    PauseDebugDNameNodeCtor(node);
    node[0] = (DWORD)g_PauseDebugPacketCallbackVtable;   // derived vftable overwrite

    holder = regObj[1];
    if (holder != 0)
    {
        if (*(DWORD *)holder == 0)
            PauseDebugSharedNodeRelease(regObj);
        else
            shared = *(DWORD *)holder;
    }
    PauseDebugSharedNodeRef(node, shared);
    node[2] = regObj[2];      // the ser handler
    node[3] = regObj[3];      // the recv handler
    return rec;
}


//  SharedNodeVectorRelease  (sub_1_A1E130, 0xA1E140 - 0xA1E187, 71 B) --
//  thiscall (the 20-byte-element vector object in ECX; the layout is
//  {+8 begin, +0xC end, +0x10 capacity end}): finalise every element's +4
//  shared-object slot (PauseDebugSharedNodeFinalize), free the buffer
//  (LHFree of the original begin pointer) and null the three words.  The
//  return value (the LHFree result) is dead at every call site.  [NOT
//  byte-identical] placement-dependent.
static void SharedNodeVectorRelease(DWORD *vec)
{
    DWORD cur = vec[2];

    if (cur != 0)
    {
        DWORD end = vec[3];
        while (cur != end)
        {
            PauseDebugSharedNodeFinalize((DWORD *)(cur + 4));
            cur += 20;
        }
        LHFree((void *)vec[2]);
    }
    vec[2] = 0;
    vec[3] = 0;
    vec[4] = 0;
}


//  The four remaining callees are carried as documented [STUB]s -- each needs
//  one more layer of unimplemented container plumbing (sub_1_A1F2C0 /
//  sub_1_A1DDB0 / sub_1_A1FBE0 / sub_1_A1CAF0 / sub_1_A20470 / sub_1_A20BA0 /
//  sub_1_A1B080), all out of scope for this function.

//  Vector20Assign  (sub_1_A1F320, 0xA1F340 - 0xA1F387, 71 B) -- [STUB] thiscall
//  + `retn 4`: the 20-byte-element vector assign.  The original reserves a
//  fresh buffer for the source's element count (sub_1_A1F2C0) and then range
//  copies into it (sub_1_A1DDB0), storing the new end at +0xC.  Both call sites
//  in PauseDebugA1A530 feed an always-empty source vector (the original zeroes
//  the source's +8/+0xC/+0x10 words before the first assign and the first
//  assign leaves the destination empty), so the reserve returns 0, no copy
//  runs, and the whole call reduces to the three zeroed words -- which is what
//  this stub does.
static void *Vector20Assign(void *dest, void *src)
{
    (void)src;
    ((DWORD *)dest)[2] = 0;
    ((DWORD *)dest)[3] = 0;
    ((DWORD *)dest)[4] = 0;
    return dest;
}


//  Vector20PushBack  (sub_1_A1FEC0, 0xA1FED0 - 0xA1FF52, 130 B) -- [STUB]
//  thiscall + `retn 4`: append one 20-byte element to the vector (grow through
//  sub_1_A1FBE0 when the size reaches the capacity, else construct in place
//  through sub_1_A1CAF0), then bump +0xC by 20.  The destination is a node's
//  +0xC vector slot, which no other implemented code in this build ever reads,
//  so the append is carried as a no-op.
static void *Vector20PushBack(void *vec, void *value)
{
    (void)vec; (void)value;
    return 0;
}


//  Vector20Sort  (sub_1_A206F0, 0xA20700 - 0xA20755, 85 B) -- [STUB] thiscall:
//  sort the vector's 20-byte elements (the 6-arg std::sort driver sub_1_A20470
//  over {0, begin, 0, end, count}).  Out of scope; the element order is not
//  observable in this build.
static void Vector20Sort(void *vec)
{
    (void)vec;
}


//  Tree29FindOrInsert  (sub_1_A20E40, 0xA20E50 - 0xA20F4C, 252 B) -- [STUB]
//  thiscall + `retn 8` (the map in ECX, the 12-byte out triple + the key
//  pointer on the stack, the callee cleans): the find-or-insert over the
//  +0x29-flagged tree.  The real body descends the tree, reports a hit as
//  {head, landed node, 0} and an insertion as {head, new node, 1} (the new node
//  built by sub_1_A20BA0, the rb-tree insert -- unimplemented).  The map is
//  only ever written by that insert, so in this build the map is always empty
//  and the original would always take the insert path; the stub reports the
//  hit shape off a static block so the caller's node deref chain
//  (node[0] and node[6]) stays readable.
static DWORD g_Tree29FindOrInsertNode[8] = { 0 };

static DWORD *Tree29FindOrInsert(DWORD *out, void *map, int *key)
{
    (void)map; (void)key;
    g_Tree29FindOrInsertNode[0] = (DWORD)g_Tree29FindOrInsertNode;   // node[0] -> readable
    out[0] = (DWORD)g_Tree29FindOrInsertNode;
    out[1] = (DWORD)g_Tree29FindOrInsertNode;
    out[2] = 1;
    return out;
}


//  PauseDebugA1A530  (0xA1A530 - 0xA1A6E7, 439 B) -- thiscall + `retn 0Ch`
//  (the object in ECX, three stack args, the callee cleans): the packet
//  manager's one-shot (fast-path) callback registration -- the sibling of the
//  PauseDebugRegisterCopy path in PauseDebugRegisterPacket, taken when the
//  packet manager's +0x60 flag is clear or its +0x58 object does not match the
//  lock's 2-word shape.  Faithful port of the original control flow:
//    (1) lower-bound the +4 callback map with the lock pair (lock[0], lock[1])
//        as the 8-byte key (Tree29FindPair); re-validate the landed node
//        against the map head;
//    (2) on a miss (the landed word == the map's +0x18 end word), latch the
//        lock pair, churn it through two empty 20-byte vectors (a documented
//        no-op -- see Vector20Assign), and run the find-or-insert
//        (Tree29FindOrInsert), replacing the landed pair with its result;
//    (3) still a miss -> return; otherwise build the {id, DNameNode} record
//        over the registration object (PacketCallbackRecordBuild), push it onto
//        the found node's 20-byte-element vector (the vector object lives at
//        node + 0x14: {begin, end, capacity end}) through Vector20PushBack and
//        finalise the record's shared-object slot;
//    (4) lower-bound the +0x24 map with the registration object as its key
//        (Tree15FindPair) and, when that lookup also lands inside the map
//        (its +0x3C end word), erase the record back out of the node's vector
//        (Vector20Sort).
//  The original's _Stl_checked __invalid_parameter_noinfo traps are carried as
//  F3InvalidParam no-ops.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls through the helper cluster + the __security_cookie
//  prologue).
static void PauseDebugA1A530(void *pm, unsigned int id, DWORD *lock, DWORD *obj1)
{
    // The stack frame the original lays out (all E-relative):
    //   E-0x64 recArea[5]  {+0 the id word, +4 the DNameNode{vftable, node},
    //                       +8/+0xC/+0x10 the empty vector words}
    //   E-0x50 keyOut[3]   the 12-byte find-or-insert out triple / the id word
    //   E-0x44 keyPair[2]  the latched {lock[0], lock[1]} key
    //   E-0x3C vec1[5]     the first (always empty) 20-byte vector
    //   E-0x28 pairB[2]    the key copy handed to the find-or-insert
    //   E-0x20 vec2[5]     the second (always empty) 20-byte vector
    //   E-0x0C landed[2]   the {head, landed word} pair
    DWORD *map = (DWORD *)((char *)pm + 4);       // the +4 callback map
    DWORD recArea[5];
    DWORD keyOut[3];
    DWORD keyPair[2];
    DWORD vec1[5];
    DWORD pairB[2];
    DWORD vec2[5];
    int landed[2];
    int node;
    int endWord;
    int head;
    int recordSlot;
    int *nodeValue;
    int *found2;

    // (1) the first lookup over the +4 map with the lock pair as the key.
    Tree29FindPair(landed, (int *)map, (int *)lock);
    node = landed[0];
    endWord = *(int *)(map + 0x18);
    head = *(int *)map;
    if (node != 0 && node != head)
        F3InvalidParam();

    // (2) a miss -> latch the key and run the find-or-insert.
    if (landed[1] == endWord)
    {
        DWORD *found;

        keyPair[0] = lock[0];
        keyPair[1] = lock[1];

        // The two empty-vector churns: the original assigns recArea's (empty)
        // vector into vec1, releases recArea's vector words, copies pairB into
        // vec2's source, then releases vec2 and vec1.  All four are no-ops on
        // the always-empty vectors (see Vector20Assign / SharedNodeVectorRelease).
        Vector20Assign(vec1, recArea);
        SharedNodeVectorRelease(recArea);
        pairB[0] = keyPair[0];
        pairB[1] = keyPair[1];
        Vector20Assign(vec2, vec1);

        found = Tree29FindOrInsert(keyOut, map, (int *)pairB);
        node = (int)found[0];
        landed[1] = (int)found[1];

        SharedNodeVectorRelease(vec2);
        SharedNodeVectorRelease(vec1);
    }

    // (3) re-validate and act on the landed node.
    endWord = *(int *)(map + 0x18);
    head = *(int *)map;
    if (node != 0 && node != head)
        F3InvalidParam();
    if (landed[1] == endWord)
        return;

    keyOut[0] = (DWORD)(unsigned char)id;      // the original's movzx byte read
    nodeValue = (node != 0) ? *(int **)node : (int *)0;
    if (node == 0)
        F3InvalidParam();
    if (landed[1] == *(nodeValue + 0x18))
        F3InvalidParam();

    recordSlot = landed[1] + 20;               // the node's +0x14 vector slot
    PacketCallbackRecordBuild(recArea, (unsigned short *)keyOut, obj1);
    Vector20PushBack((void *)recordSlot, recArea);
    PauseDebugSharedNodeFinalize((DWORD *)((char *)recArea + 4));

    // (4) the second lookup over the +0x24 map, keyed by the registration
    // object.  The out pair lands in keyOut (the original reuses the same
    // buffer) and is checked against the map's saved head / end words.
    head = *(int *)((char *)pm + 0x24);
    endWord = *(int *)((char *)pm + 0x3C);
    found2 = Tree15FindPair((int *)keyOut, (int *)((char *)pm + 0x24), (int *)obj1);
    if (found2[0] != 0 && found2[0] != head)
        F3InvalidParam();
    if (found2[1] == endWord)
    {
        nodeValue = (node != 0) ? *(int **)node : (int *)0;
        if (node == 0)
            F3InvalidParam();
        if (landed[1] == *(nodeValue + 0x18))
            F3InvalidParam();
        Vector20Sort((void *)recordSlot);
    }
}


// PauseDebugRegisterPacket (0xA1AA30 - 0xA1AB5B) -- the packet-callback registration on the
// net manager's packet manager.  [NOT byte-identical] placement-dependent
// (relative E8 calls / high-VA globals / the relative E8 chain through the
// shared-object helpers).
//
// thiscall in the original (the packet manager in ECX); the obj is passed
// explicitly.  Faithful port of the original control flow: the id/callback
// guard, the 1st DNameNode (the registration object) + the {ser, recv}
// handler-pair area, the 2nd DNameNode + the shared-object add-ref on the
// callback (PauseDebugSharedNodeRef), the +0x60 fast-path / +0x58 compare gate, the
// PauseDebugRegisterCopy + PauseDebugA1FE30 + release sequence (normal path) or the
// PauseDebugA1A530 one-shot (fast path), then the two finalizers (PauseDebugSharedNodeFinalize)
// whose return value is the function's result.
//
// [NOT byte-identical] and not byte-identical: refs the high-VA vtables and
// the relative E8 calls.  The NULL packet manager carrying NULL through is a
// documented safe deviation: the original reads [esi+60h] unconditionally
// (the original game always has a live packet manager), so this build guards
// it (the packet manager is 0, so no packets are ever delivered).
extern DWORD PauseDebugRegisterPacket(void *pm, int id, void *lock,
                                     void *callback, void *recv, void *ser)
{
    DWORD result = (DWORD)lock;
    if ((unsigned short)id < 0xFE || callback == 0)
        return result;

    // The packet manager is 0 in this build (the net manager's +0x04 slot is
    // never constructed), so the original's unconditional [esi+60h] flag read
    // would dereference a null pointer.  Carry the NULL through (the project's
    // established null-net-manager idiom).
    if (pm == 0)
        return result;

    BYTE *pmbyte = (BYTE *)pm;

    // The 1st DNameNode (the registration object): the base ctor + derived
    // overwrite.  16 bytes: {vftable, node, ser, recv}.
    DWORD obj1[4];
    PauseDebugDNameNodeCtor(obj1);
    obj1[0] = (DWORD)g_PauseDebugPacketCallbackVtable;

    // The 2nd DNameNode (the shared-object holder): the base ctor + derived
    // overwrite, then the shared-object add/release on the callback.
    DWORD obj2[2];
    PauseDebugDNameNodeCtor(obj2);
    obj2[0] = (DWORD)g_PauseDebugPacketCallbackVtable;

    // PauseDebugSharedNodeRef(&obj2, callback) -- the shared-object add/release.
    PauseDebugSharedNodeRef(obj2, (DWORD)callback);

    // eax = obj2[1] (the shared-object node); branch the same way the
    // original does (release the node when its stored value is null, else
    // share the pointed-to object).
    DWORD eax = obj2[1];
    if (eax != 0)
    {
        if (*(DWORD *)eax == 0)
        {
            PauseDebugSharedNodeRelease(obj2);
            eax = 0;
        }
        else
        {
            eax = *(DWORD *)eax;
        }
    }
    else
    {
        eax = 0;
    }

    // PauseDebugSharedNodeRef(&obj1, eax) -- the registration object's shared-object.
    PauseDebugSharedNodeRef(obj1, eax);

    // The _ReaderWriterLock ctor zeroes the {ser, recv} handler-pair area
    // (the original zeroes the lock area first, then writes the handlers in).
    // The original packs the pair via sub_11CAD00; the observable effect is
    // the same as writing the two handlers into the registration object.
    obj1[2] = (DWORD)ser;
    obj1[3] = (DWORD)recv;

    // The +0x60 fast-path / +0x58 compare gate.
    if (pmbyte[0x60] == 0 ||
        !PauseDebugCompare((DWORD *)((char *)pm + 0x58), (DWORD *)lock))
    {
        // The PauseDebugA1A530 one-shot registration (out of scope -- stubbed).
        PauseDebugA1A530(pm, (unsigned int)id, (DWORD *)lock, obj1);
    }
    else
    {
        // The PauseDebugRegisterCopy registration copy, then the +0x44 table write, then
        // the v12 finalizer.
        DWORD holder38[7];
        PauseDebugRegisterCopy(holder38, (DWORD *)lock, (DWORD)id, obj1);
        PauseDebugA1FE30((DWORD *)((char *)pm + 0x44), holder38);

        // PauseDebugSharedNodeFinalize(&v12) -- the 16-byte v12 buffer finalizer (zeroed: the
        // original reads the uninitialized stack slot free; zeroing is the
        // safe equivalent).
        DWORD v12[4];
        memset(v12, 0, sizeof(v12));
        PauseDebugSharedNodeFinalize(v12);
    }

    // The two finalizers (the return value of the second is the function's
    // result).
    PauseDebugSharedNodeFinalize(obj2);
    return PauseDebugSharedNodeFinalize(obj1);
}


// The receive / serialize handler pairs 519 and 520 of the pause-debug
// instance.  519: receive (wrapper + documented [STUB] state loader) +
// serialize (implemented).  520: both implemented (the receive handler is a
// tail-jump into the implemented stop-FMV state machine; the serialize
// handler is a faithful port of the original outer control flow).

// sub_67E030 (0x67E030 - 0x67E2CE) -- the FMV packet state loader behind the
// 519 receive handler.  [STUB] out of scope for this build — the body is a
// 682-byte (0x2A6) thiscall (the pause-debug instance in ECX; 7 stack args)
// that resolves the FMV "videos" settings slot path through the shared-slot
// machinery (CopySharedSlot / InitSharedSlot / SetSharedSlot /
// ResolveLipComponentSlotPath / MakeSettingsFilePath / SharedSlotConcat /
// ReleaseSharedSlot), checks the settings file exists (SharedFileExists),
// reads the FMV state into the instance (+0x14/+0x18), applies the sub-
// title/video gate (sub_7D4650 / sub_67DAF0 / the LHAlloc + DWORD-pool chain
// sub_42CE40 / sub_67F100 / sub_C0E130 / sub_452E70 / sub_18EAAF0) and writes
// the flags (+0x10/+0x54-+0x58, and the +0x98/+0xA0 double/byte).  The body
// depends on ~20 unimplemented callees (NetClientSideActive (sub_6A8760,
// implemented) / GetEngineTime / sub_18FB460 / sub_18F02C0 /
// GuiIsWidescreen (sub_18F1120, module-local in engine/gamemain_gui.cpp) /
// sub_7D4650 / sub_67DAF0 / unknown_libname_2583 / sub_42CE40 /
// sub_67F100 / sub_C0E130 / sub_452E70 / sub_18EAAF0 /
// PauseDebugSetStopState — all out of scope, so the body is NOT
// reimplemented here.  Faithful port of the wrapper (PauseDebugRecv519) only;
// the callee is an explicit stub carried the same way as PauseDebugA1A530 /
// PauseDebugA1FE30.
static int FmvPacketStateLoad(void *obj, void *stateObj, unsigned char a3,
                              unsigned char a4, unsigned char a5,
                              unsigned char a6, DWORD a7, int a8)
{
    (void)obj; (void)stateObj; (void)a3; (void)a4; (void)a5; (void)a6;
    (void)a7; (void)a8;
    return 0;
}


// PauseDebugRecv519  (0x6805B0 - 0x6805DC)  -- the receive handler for the
// pause-debug FMV packet (519): unpack the packet and delegate to the FMV
// state loader.
//
// This is a thin wrapper in the original (44 bytes, no frame): it reads the
// incoming packet (arg_0 = pkt) at +8..+11 (four bytes, movzx) and +12 (a
// DWORD), adds 4 to the packet pointer (the state object handed to the
// loader) and sets ECX to the pause-debug instance (arg_1 = obj) before
// calling sub_67E030 with seven stack args (pkt+4, *(pkt+8), *(pkt+9),
// *(pkt+10), *(pkt+11), *(pkt+12), 1).  The return value is the loader's
// result.  [NOT byte-identical] the body has relative E8 calls and references
// the (unimplemented) state loader, so it is a C++ reimplementation.  The
// callee is an explicit [STUB] carried as FmvPacketStateLoad above; the
// observable behavior in this build is unchanged (the packet manager is 0, so
// the handler is never called and only its address is registered).
static int PauseDebugRecv519(void *pkt, void *obj)
{
    BYTE *bytes = (BYTE *)pkt;
    return FmvPacketStateLoad(obj,
                              (char *)pkt + 4,
                              bytes[8],
                              bytes[9],
                              bytes[10],
                              bytes[11],
                              *(DWORD *)(bytes + 12),
                              1);
}


// PauseDebugSer519LowerSearch (sub_651F70, 0x651F70 - 0x651FC3) -- the "lower-bound"
// half of the two-call sorted-entry binary search the 519/520 serialize handlers
// run over the packet-state entry list (the sorted 20-byte entry list at the
// packet state's +8 (start) .. +0xC (end)).  Faithful port of the original
// binary search: starting at the list start, the probe entry is advanced by
// 20*(count/2); if the probe's first word is >= the target, the search advances
// to the next entry and recomputes the count (v4 += -1 - v4 / 2); otherwise
// the count is halved (the target is in the first half).  [NOT byte-identical]
// placement-dependent (the inline division-by-20 magic + the relative E8 calls).
int PauseDebugSer519LowerSearch(DWORD *obj, int *a2, unsigned short *a3)
{
    int v3 = *(obj + 2);                       // the list start (+8)
    int v4 = (*(obj + 3) - v3) / 20;           // the entry count
    *a2 = 0;
    a2[1] = v3;
    while (v4 > 0)
    {
        int v5 = *a2;
        int v6 = a2[1] + 20 * (v4 / 2);
        if (*a3 < *(unsigned short *)v6)
        {
            v4 /= 2;
        }
        else
        {
            a2[1] = v6 + 20;
            *a2 = v5;
            v4 += -1 - v4 / 2;
        }
    }
    return (int)a2;
}


// PauseDebugSer519UpperSearch (sub_651F00, 0x651F00 - 0x651F6E) -- the "upper-bound"
// half of the two-call sorted-entry binary search the serialize handlers run
// over the packet-state entry list.  Faithful port of the original: starting at
// the list start, the probe entry is advanced by 20*(count/2); if the probe's
// first word >= the target, the search backs out to the original entry and
// halves the count; otherwise the search advances to the next entry and
// recomputes the count (v4 += -1 - (v4 >> 1)).  [NOT byte-identical]
// placement-dependent (the inline division-by-20 magic + the relative E8 calls).
int PauseDebugSer519UpperSearch(DWORD *obj, int *a2, unsigned short *a3)
{
    int v3 = *(obj + 2);                       // the list start (+8)
    int v4 = (*(obj + 3) - v3) / 20;           // the entry count
    *a2 = 0;
    a2[1] = v3;
    while (v4 > 0)
    {
        int v5 = 20 * (v4 >> 1);
        int oldEntry = a2[1];
        a2[1] += v5;
        unsigned short *v6 = (unsigned short *)a2[1];
        if (*v6 >= *a3)
        {
            a2[1] = oldEntry;
            v4 >>= 1;
        }
        else
        {
            a2[1] += 20;
            v4 += -1 - (v4 >> 1);
        }
    }
    return (int)a2;
}


// PauseDebugSer519  (0x67F940 - 0x67FA4B)  -- the serialize handler for the
// pause-debug FMV packet (519): build the CNetPlayFMVPacket from the
// packet-state object, then iterate the sorted 20-byte entry list for the
// 519 id.  [NOT byte-identical] placement-dependent (relative E8 calls to
// sub_651F70 / sub_651F00 / ReleaseSharedSlot / CApplicationPacketDtor / the packet vftable
// call, plus the high-VA CNetPlayFMVPacket vftable).
//
// this = a4 = the packet-state object (the sorted 20-byte entry list at +8..+0xC
// with the entry's first WORD holding the packet id; the +0xAC byte read at the
// loop tail gates the "keep looping" condition); a1 = unused (the placeholder
// leading arg); a2 = the outer object handed to the packet-constructor thunk
// (the CNetPlayFMVPacket vftable[0] call, out of scope in this build); a3 = the
// object whose +0xAC byte gates the loop.
static int PauseDebugSer519(int a1, int a2, int a3, DWORD *a4)
{
    (void)a1;
    BYTE packet[16];
    memset(packet, 0, sizeof(packet));

    // The packet (the v11 local): the first word is the CNetPlayFMVPacket vftable.
    // (The original sub_9EDBB0 thunk originally writes &CApplicationPacket::vftable;
    // the write is immediately overwritten with the PlayFMV vftable, so only the
    // PlayFMV vftable matters.)
    *(DWORD *)(packet + 0) = (DWORD)g_CNetPlayFMVPacketVtable;

    // +0x04: the shared slot (the original InitSharedSlot call; a documented
    // [STUB]-adjacent helper, implemented in this build).
    InitSharedSlot((F3SharedBuffer **)(packet + 4));

    // The packet fields: the +0x0A/+0x0B byte pair (1, 1) and the +0x0C dword
    // (1) are written before the vftable[0] call in the original, as is the
    // +0x08/+0x09 byte pair (0, 0) (v13 / v14).
    packet[10] = 1;                     // +0x0A (v15)
    packet[11] = 1;                     // +0x0B (v16)
    *(DWORD *)(packet + 12) = 1;        // +0x0C (v17)
    packet[8] = 0;                      // +0x08 (v13)
    packet[9] = 0;                      // +0x09 (v14)

    // The packet-filling callee (the CNetPlayFMVPacket vftable[0] call,
    // sub_680160) -- out of scope for this build.  It writes the packet's
    // +0x08..+0x11 byte fields and the +0x0C dword through the outer object's
    // vftable slots [16] / [10] (0x40 / 0x28), plus calls sub_67FFC0 (the
    // 519-packet builder, which depends on a deep set of unimplemented callees
    // -- SetSaveGamePath / LHAlloc / sub_67FD50 / the LHFree finalizer).  The
    // handler is never called in this build (the packet manager is 0) -- only
    // its address is registered -- so the observable behavior is unchanged.
    // [STUB] -- documented no-op, mirroring FmvPacketStateLoad / PauseDebugA1FE30.
    (void)a2;

    // The two binary searches for the 519 id (sub_651F70 lower-bound +
    // sub_651F00 upper-bound -- together bracketed over the sorted entry list).
    DWORD lowerSearch[2];
    DWORD upperSearch[2];
    unsigned short target = 519;
    PauseDebugSer519LowerSearch(a4, (int *)lowerSearch, &target);
    PauseDebugSer519UpperSearch(a4, (int *)upperSearch, &target);

    // Iterate the entries from the found entry to the end of the list.
    // (The original reads an uninitialized "end" local from the loop's
    // comparison -- no store for it exists anywhere in the body; in the
    // original the loop would iterate against garbage.  The honest
    // interpretation is the search object's +0xC field (the list end, the
    // same pointer the binary searches read), so the loop runs from the
    // found entry to the actual list end.)
    DWORD foundEntry = upperSearch[1];
    DWORD endEntry = *(DWORD *)((char *)a4 + 12);
    if (foundEntry != endEntry)
    {
        DWORD v6 = foundEntry + 8;
        do
        {
            DWORD *holder = (DWORD *)*(DWORD **)v6;
            if (*(DWORD *)v6 != 0)
            {
                if (holder != 0 && *holder != 0)
                {
                    int v8 = *holder;
                    if (v8 != 0)
                    {
                        (*(void (__cdecl **)(char **, DWORD))(v6 + 8))(
                            (char **)packet, *(DWORD *)(v8 + 8));
                    }
                }
                else
                {
                    PauseDebugSharedNodeRelease((DWORD *)(v6 - 4));
                }
            }
            if (a3 != 0 && (*(unsigned char *)((char *)a3 + 172) & 2) == 0)
                break;
            foundEntry += 20;
            v6 += 20;
        } while (foundEntry != endEntry);
    }

    // The shared-slot destructor (the return value is the function's result,
    // as the original leaves EAX with ReleaseSharedSlot's result).
    long result = ReleaseSharedSlot((F3SharedBuffer **)(packet + 4));

    // The packet vftable reset: CApplicationPacketDtor puts the base
    // vftable back over the derived packet vftable.
    CApplicationPacketDtor(packet);

    (void)packet;
    return (int)result;
}


//  PauseDebugSetStopState  (sub_67CF30, 0x67CF30 - 0x67CF72) -- set the
//  FMV stop-state word (+0x30) under the instance's +0x34 critical section.
//  [NOT byte-identical] placement-dependent (the Enter/Leave critical-section
//  IAT slots).  The original is thiscall (obj in ECX; the state word on the
//  stack), so the obj is passed explicitly.
static void PauseDebugSetStopState(void *obj, int state)
{
    F3CsGuard guard;
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)((char *)obj + 52), 0);
    *(DWORD *)((char *)obj + 48) = (DWORD)state;
    CsGuardRelease(&guard);
}


//  PauseDebugGetStopState  (sub_67CF80, 0x67CF80 - 0x67CFBE) -- read the
//  FMV stop-state word (+0x30) under the instance's +0x34 critical section.
//  [NOT byte-identical] placement-dependent (the Enter/Leave critical-section
//  IAT slots).  The original is thiscall (obj in ECX), so the obj is passed
//  explicitly.
static int PauseDebugGetStopState(void *obj)
{
    F3CsGuard guard;
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)((char *)obj + 52), 0);
    int v2 = *(DWORD *)((char *)obj + 48);
    CsGuardRelease(&guard);
    return v2;
}


//  PauseDebugFmvActive  (sub_1_67D180, 0x67D190 - 0x67D217, 135 B) -- the
//  pause-debug instance's FMV-active gate (thiscall, no stack args, plain
//  `retn`).  Reads the +0x30 FMV stop-state word under the +0x34 critical
//  section and answers TRUE while an FMV is in flight -- state 3 (the stop
//  request), else a second read of 1 (the play received), else a third read
//  through the PauseDebugGetStopState getter of 2 (the play sent / pending) --
//  and FALSE for the idle / finished states 0 / 4 / 5.  The three reads are
//  three separate guard acquisitions, exactly as the original does (only the
//  last one goes through the getter).  15 call sites binary-wide, among them
//  the three sub_1_733150 / EngineLockWorkerRecreate (sub_1_7332B0) /
//  sub_1_733410 worker re-creation paths -- which skip the whole re-creation
//  step while an FMV runs -- the 0x678xxx pause cluster and the 0xB9Bxxx /
//  0xEB38xx pause pair.  Declared in gamemain_internal.h so
//  EngineLockWorkerRecreate (gamemain_gui.cpp) can run the gate.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  CsGuardAcquire / CsGuardRelease / PauseDebugGetStopState, the
//  __security_cookie prologue and the short-jump schedule).  The original is
//  thiscall (obj in ECX), so the obj is passed explicitly.
char PauseDebugFmvActive(void *obj)
{
    F3CsGuard guard;

    CsGuardAcquire(&guard, (CRITICAL_SECTION *)((char *)obj + 52), 0);
    int first = *(DWORD *)((char *)obj + 48);
    CsGuardRelease(&guard);
    if (first == 3)
        return 1;

    CsGuardAcquire(&guard, (CRITICAL_SECTION *)((char *)obj + 52), 0);
    int second = *(DWORD *)((char *)obj + 48);
    CsGuardRelease(&guard);
    if (second == 1)
        return 1;

    return PauseDebugGetStopState(obj) == 2 ? 1 : 0;
}


//  PauseDebugStopFmvReceive  (sub_67D310, 0x67D310 - 0x67D3A9) -- the
//  pause-debug instance's stop-FMV state machine.  [NOT byte-identical]
//  placement-dependent (the Enter/Leave critical-section IAT slots + the
//  tail-call structure).  The original is thiscall (obj in ECX); a C call
//  cannot stage ECX, so the obj is passed explicitly.
//
//  Faithful port of the original: acquire the +0x34 critical section, read
//  the +0x30 state word, release and re-acquire it, then:
//    state == 3  ->  state = 4
//    state == 1  ->  set state = 5
//    state == 2  ->  set state = 0
//  (the else branch re-reads the state word under the re-acquired section
//  before deciding; only the state == 2 path calls the getter, exactly as
//  the original does).
static void PauseDebugStopFmvReceive(void *obj)
{
    F3CsGuard guard;
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)((char *)obj + 52), 0);
    DWORD v3 = *(DWORD *)((char *)obj + 48);
    CsGuardRelease(&guard);
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)((char *)obj + 52), 0);
    if (v3 == 3)
    {
        *(DWORD *)((char *)obj + 48) = 4;
        CsGuardRelease(&guard);
        return;
    }
    DWORD v4 = *(DWORD *)((char *)obj + 48);
    CsGuardRelease(&guard);
    if (v4 == 1)
    {
        PauseDebugSetStopState(obj, 5);
    }
    else if (PauseDebugGetStopState(obj) == 2)
    {
        PauseDebugSetStopState(obj, 0);
    }
}


//  PauseDebugRecv520  (sub_67F4B0, 0x67F4B0 - 0x67F4B9) -- the receive handler
//  for the pause-debug FMV stop packet (520): tail-jump into the stop-FMV
//  state machine with the pause-debug instance in ECX.
//
//  This is a 9-byte (no-frame) wrapper in the original: `mov ecx,
//  [esp+arg_4]; jmp sub_67D310` -- the second argument (obj) becomes the
//  thiscall's ECX and the state machine runs with it.  [NOT byte-identical]
//  the body is a tail-jmp (the original's absolute target is not
//  reproducible); the callee is the implemented PauseDebugStopFmvReceive
//  above.  The original returns the void state machine's result (undefined
//  EAX -- the callee leaves no defined return value), so 0 is returned.
static int PauseDebugRecv520(void *pkt, void *obj)
{
    (void)pkt;
    PauseDebugStopFmvReceive(obj);
    return 0;
}


//  PauseDebugSer520  (sub_67FA50, 0x67FA50 - 0x67FB27) -- the serialize handler
//  for the pause-debug FMV stop packet (520): build the CNetStopFMVPacket
//  from the packet-state object, then iterate the sorted 20-byte entry list
//  for the 520 id.  [NOT byte-identical] placement-dependent (relative E8
//  calls to PauseDebugSer519LowerSearch / PauseDebugSer519UpperSearch /
//  PauseDebugSharedNodeRelease / CApplicationPacketDtor / the packet-ctor call, and the
//  high-VA CNetStopFMVPacket vftable).
//
//  this = a4 = the packet-state object (the sorted 20-byte entry list at
//  +8..+0xC with the entry's first WORD holding the packet id; the +0xAC byte
//  read at the loop tail gates the "keep looping" condition); a1 = unused
//  (the placeholder leading arg); a2 = the outer object handed to the packet-
//  ctor thunk (the CNetStopFMVPacket vftable[0] call, out of scope in this
//  build); a3 = the object whose +0xAC byte gates the loop.
static void PauseDebugSer520(int a1, int a2, int a3, DWORD *a4)
{
    (void)a1;
    BYTE packet[16];
    memset(packet, 0, sizeof(packet));

    // The packet (the v10 local): the first word is the CNetStopFMVPacket
    // vftable.  (The original sub_9EDBB0 thunk originally writes
    // &CApplicationPacket::vftable; the write is immediately overwritten
    // with the StopFMV vftable, so only the StopFMV vftable matters.)
    *(DWORD *)(packet + 0) = (DWORD)g_CNetStopFMVPacketVtable;

    // The packet-filling callee (the CNetStopFMVPacket vftable[0] call,
    // nullsub_19) -- out of scope for this build.  It writes the packet
    // through the outer object's vftable slots (the CNetStopFMVPacket ctor
    // thunk); the handler is never called in this build (the packet manager
    // is 0) -- only its address is registered -- so the observable behavior
    // is unchanged.  [STUB] -- documented no-op, mirroring the 519 handler's
    // packet-filling callee.
    (void)a2;

    // The two binary searches for the 520 id (PauseDebugSer519LowerSearch --
    // the sub_651F70 lower-bound search, and PauseDebugSer519UpperSearch --
    // the sub_651F00 upper-bound search; the two helpers are packet-id-
    // agnostic and are shared with the 519 serialize handler).
    DWORD lowerSearch[2];
    DWORD upperSearch[2];
    unsigned short target = 520;
    PauseDebugSer519LowerSearch(a4, (int *)lowerSearch, &target);
    PauseDebugSer519UpperSearch(a4, (int *)upperSearch, &target);

    // Iterate the entries from the found entry (the upper-bound search's final
    // entry -- the first entry whose first word >= 520) to the first entry
    // strictly above the 520 id (the lower-bound search's final entry).  This
    // is exactly the range the original's two search calls bracket, so the
    // walk covers the entries whose first word == 520 -- the two-search-
    // bounds walk, not the +0xC list-end walk the (divergent) 519 handler
    // uses.
    DWORD foundEntry = upperSearch[1];
    DWORD endEntry = lowerSearch[1];
    if (foundEntry != endEntry)
    {
        DWORD v7 = foundEntry + 8;
        do
        {
            DWORD *holder = (DWORD *)*(DWORD **)v7;
            if (*(DWORD *)v7 != 0)
            {
                if (holder != 0 && *holder != 0)
                {
                    int v8 = *holder;
                    if (v8 != 0)
                    {
                        (*(void (__cdecl **)(char **, DWORD))(v7 + 8))(
                            (char **)packet, *(DWORD *)(v8 + 8));
                    }
                }
                else
                {
                    PauseDebugSharedNodeRelease((DWORD *)(v7 - 4));
                }
            }
            if (a3 != 0 && (*(unsigned char *)((char *)a3 + 172) & 2) == 0)
                break;
            foundEntry += 20;
            v7 += 20;
        } while (foundEntry != endEntry);
    }

    // The packet vftable reset: CApplicationPacketDtor puts the base vftable
    // back over the derived packet vftable.
    CApplicationPacketDtor(packet);
    (void)packet;
}


// PauseDebugInstanceCtor  (0x67E310 - 0x67E45C) -- construct the pause-debug
// instance in place.  [NOT byte-identical] placement-dependent (relative E8
// calls / the CRT InitializeCriticalSection / GetNetManager / the packet-
// manager helpers / the two PauseDebugRegisterPacket calls).
//
// thiscall in the original (obj in ECX); a C call cannot stage ECX, so the
// obj is passed explicitly.  Faithful port of the original control flow:
// the two -1 owner words, InitSharedSlot at +0x08 / +0x0C, the +0x10 flag,
// the +0x2C / +0x30 zeroes, the +0x34 critical section, InitSharedSlot at
// +0x4C, InitSharedSlotWide at +0x50, the +0x54..+0x5A byte flags and the
// +0x5C / +0x60 1.0f floats, the +0x68 owner chain (a 4-byte block holding
// &obj+0x68, and a 24-byte self-linked sentinel block at +0x7C), the
// +0x88 CNetPacketCallback base, the +0x98 / +0xA0 zeroes, and the two packet
// registrations (519 / 520) on the net manager's packet manager.
static void *PauseDebugInstanceCtor(void *obj)
{
    char *b = (char *)obj;
    *(DWORD *)(b + 0x00) = (DWORD)-1;                       // +0x00
    *(DWORD *)(b + 0x04) = (DWORD)-1;                       // +0x04
    InitSharedSlot((F3SharedBuffer **)(b + 0x08));          // +0x08
    InitSharedSlot((F3SharedBuffer **)(b + 0x0C));          // +0x0C
    *(DWORD *)(b + 0x10) = 1;                               // +0x10
    *(DWORD *)(b + 0x2C) = 0;                               // +0x2C
    *(DWORD *)(b + 0x30) = 0;                               // +0x30
    InitializeCriticalSection((CRITICAL_SECTION *)(b + 0x34));   // +0x34
    InitSharedSlot((F3SharedBuffer **)(b + 0x4C));          // +0x4C
    InitSharedSlotWide((F3SharedBuffer **)(b + 0x50));       // +0x50
    b[0x54] = 1;                                            // +0x54
    b[0x55] = 1;                                            // +0x55
    b[0x56] = 0;                                            // +0x56..+0x5A
    b[0x57] = 0;
    b[0x58] = 0;
    b[0x59] = 0;
    b[0x5A] = 0;
    *(float *)(b + 0x5C) = 1.0f;                            // +0x5C (dword_1AE4618)
    *(float *)(b + 0x60) = 1.0f;                            // +0x60

    // The +0x68 owner block: a 4-byte block (*block = &obj+0x68).
    DWORD *v2 = (DWORD *)(b + 0x68);
    DWORD *v3 = (DWORD *)LHAlloc(4);
    if (v3 != 0)
        *v3 = (DWORD)v2;
    else
        v3 = 0;
    *v2 = (DWORD)v3;                                        // +0x68

    // The +0x7C self-linked sentinel block (24 bytes, words 0 and 1 = self).
    DWORD *v4 = (DWORD *)LHAlloc(24);
    if (v4 != 0)
        *v4 = (DWORD)v4;
    if (v4 != (DWORD *)-4)
        v4[1] = (DWORD)v4;
    *(DWORD *)(b + 0x7C) = (DWORD)v4;                        // +0x7C
    *(DWORD *)(b + 0x80) = 0;                                // +0x80
    *(DWORD *)(b + 0x84) = 0;                                // +0x84

    // The +0x88 CNetPacketCallback DNameNode base: the CBaseObject vtable
    // store is overwritten immediately by the derived vtable, so only the
    // derived shape is stored (the netinit.cpp pattern).
    *(void **)(b + 0x88) = g_PauseDebugPacketCallbackVtable;
    *(DWORD *)(b + 0x8C) = 0;                                // +0x8C

    // +0x98 = 0.0 / +0xA0 = 0
    *(double *)(b + 0x98) = 0.0;
    b[0xA0] = 0;

    // The self back-pointer (stored before each registration, as the original).
    *(DWORD *)(b + 0x90) = (DWORD)obj;                       // +0x90

    void *nm = GetNetManager();
    void *pm = (nm != 0) ? PauseDebugPacketManager(nm) : 0;

    unsigned char lock[8];
    PauseDebugLockCtor(lock);                                // sub_77DB70
    PauseDebugRegisterPacket(pm, 519, lock, b + 0x88,
                             (void *)PauseDebugRecv519, (void *)PauseDebugSer519);

    void *nm2 = GetNetManager();
    void *pm2 = (nm2 != 0) ? PauseDebugPacketManager(nm2) : 0;
    PauseDebugLockCtor(lock);                                // sub_77DB70 (re-zeroed)
    PauseDebugRegisterPacket(pm2, 520, lock, b + 0x88,
                             (void *)PauseDebugRecv520, (void *)PauseDebugSer520);
    return obj;
}


// PauseDebugLinkedChainRelease  (sub_67F4D0, 0x67F4D0 - 0x67F50D) -- the
// +0x68 owner-chain teardown.  [NOT byte-identical] placement-dependent
// (relative E8 calls to ReleaseSharedSlotWide / LHFree).  The original is
// thiscall (obj in ECX, a pointer to the +0x68 block); a C call cannot stage
// ECX, so the obj is passed explicitly.
//
// Per the original (this == the +0x68 block): v4 = *(obj+0x14) (the +0x7C
// sentinel block); [*v4] = v4; [v4+4] = v4; [obj+0x18] = 0; and when the
// sentinel chain is non-self-linked (v4's first word != v4 -- never happens
// in this build, since the ctor always sets the self-pointer), release every
// node in the chain (ReleaseSharedSlotWide + LHFree) walking the chain.
static void PauseDebugLinkedChainRelease(void *obj)
{
    char *o = (char *)obj;
    DWORD *v4 = (DWORD *)*(DWORD *)(o + 0x14);
    DWORD *v3 = (DWORD *)*v4;
    *v4 = (DWORD)v4;
    *(DWORD *)(v4 + 1) = (DWORD)v4;
    *(DWORD *)(o + 0x18) = 0;
    if (v3 != (DWORD *)*(DWORD *)(o + 0x14))
    {
        for (;;)
        {
            DWORD *v5 = (DWORD *)*v3;
            ReleaseSharedSlotWide((F3SharedBuffer **)(v3 + 2));
            LHFree(v3);
            v3 = v5;
            if (v5 == (DWORD *)*(DWORD *)(o + 0x14))
                break;
        }
    }
}


// PauseDebugInstanceAtExit  (sub_1AC26C0, 0x1AC26C0 - 0x1AC26DA) -- the
// atexit teardown of the pause-debug instance.  [NOT byte-identical]
// placement-dependent (relative E8 calls to CNetPacketCallbackDtor /
// PauseDebugLinkedChainRelease / LHFree / ReleaseSharedSlotWide /
// ReleaseSharedSlot / the CRT DeleteCriticalSection).
//
// Tears the instance down in the original order: the +0x88 CNetPacketCallback
// (CNetPacketCallbackDtor), the +0x68 owner chain (PauseDebugLinkedChainRelease),
// the +0x7C sentinel block and the +0x68 owner block (LHFree each, the +0x7C
// slot zeroed after the first free), the +0x50 wide slot
// (ReleaseSharedSlotWide), the +0x4C slot (ReleaseSharedSlot), the +0x34
// critical section (DeleteCriticalSection), the +0x0C slot (ReleaseSharedSlot)
// and the +0x08 slot (ReleaseSharedSlot).
static void __cdecl PauseDebugInstanceAtExit(void)
{
    char *b = (char *)g_unk_1DBE300;
    CNetPacketCallbackDtor(b + 0x88);                       // +0x88
    PauseDebugLinkedChainRelease(b + 0x68);                 // +0x68 chain

    DWORD *v4 = (DWORD *)*(DWORD *)(b + 0x7C);
    LHFree(v4);                                             // the +0x7C sentinel block
    DWORD *v3 = (DWORD *)*(DWORD *)(b + 0x68);
    LHFree(v3);                                             // the +0x68 owner block
    *(DWORD *)(b + 0x7C) = 0;

    ReleaseSharedSlotWide((F3SharedBuffer **)(b + 0x50));   // +0x50
    ReleaseSharedSlot((F3SharedBuffer **)(b + 0x4C));       // +0x4C
    DeleteCriticalSection((CRITICAL_SECTION *)(b + 0x34));  // +0x34
    ReleaseSharedSlot((F3SharedBuffer **)(b + 0x0C));       // +0x0C
    ReleaseSharedSlot((F3SharedBuffer **)(b + 0x08));       // +0x08
}


// GetPauseDebugInstance  (0x67E460 - 0x67E48F) -- the one-time atexit-install
// + return of &unk_1DBE300.  [NOT byte-identical] placement-dependent
// (relative E8 calls to PauseDebugInstanceCtor / atexit / the high-VA flag
// dword_1DBE3A8).
//
// The one-time pause-debug instance install: while the flag is clear, set it
// (bit 0), construct the instance in place (PauseDebugInstanceCtor) and
// register the atexit teardown (PauseDebugInstanceAtExit, sub_1AC26C0); the
// instance is then returned (&g_unk_1DBE300).  The atexit hook fires once per
// process.
void *GetPauseDebugInstance(void)
{
    if ((g_dword_1DBE3A8 & 1) == 0)
    {
        g_dword_1DBE3A8 |= 1;
        PauseDebugInstanceCtor(g_unk_1DBE300);
        atexit(PauseDebugInstanceAtExit);
    }
    return (void *)g_unk_1DBE300;
}



// TurnOnPauseArmed  (0x67D070 - 0x67D078)  -- thiscall: sets *(this + 0x59) = a2 and
// returns a2.
static int TurnOnPauseArmed(void *obj, int a2)
{
    *(unsigned char *)((char *)obj + 0x59) = (unsigned char)a2;
    return a2;
}


// sub_6A68A0 (0x6A68A0 - 0x6A68A4) -- thiscall: returns *(this + 0x10).
static int NetManagerSlot10(void *obj)
{
    return (int)*(DWORD *)((char *)obj + 0x10);
}


// sub_687D90 (0x687D90 - 0x687DD5) -- the PauseGamePacket build + send step:
// gate on the net-state flags (byte* +0x3C && byte* +0x3E || dword* +0x94);
// when the byte at +0x169 is set, clear it; otherwise build the 6-byte
// PauseGamePacket {vftable, (BYTE)a2, (BYTE)a3} and serialize it, then reset
// the packet vftable to CApplicationPacket::`vftable'.  [NOT
// byte-identical] placement-dependent (relative E8 calls to the serializer
// chain sub_9EDBB0 / sub_686DE0 / CApplicationPacketDtor) and refs the high-VA
// PauseGamePacket vftable (0x1AEF9E0).
//
// [STUB] the packet-send chain (PacketManagerSendPacket sub_686DE0: the
// CApplicationPacketHeader vftable call, the packet vftable[0] serialize call,
// the CBinaryStreaming vftable[2] query and the send tail-call sub_685930
// (a3 = 1)) is unimplemented -- sub_686DE0's own gate + staging are real now, and
// the vftable[2] byte-count query is the real StreamDataByteCount body (0x181E270,
// its dropped result being the only thing it feeds), but the two serialize
// dispatches still go through zeroed placeholder vftables, so the send has no
// observable effect.  The two record-append paths (sub_685920 /
// sub_685A90) are implemented now (PacketManagerRecordAppend /
// PacketManagerRecordAppendByEntity), but their CBinaryStreaming reads are
// [STUB-guarded] over the zeroed vftables, so they only touch the record list
// with empty buffers.  The packet is a stack local and is
// never read by the caller, so the send has no observable effect here; the
// function's observable behavior is the gate (byte* +0x3C/+0x3E/+0x94) and
// the +0x169 byte-clear, both preserved exactly.
int SendPauseGamePacket(void *obj, int a2, int a3)
{
    if ((*(BYTE *)((char *)obj + 0x3C) != 0 && *(BYTE *)((char *)obj + 0x3E) != 0) ||
        *(DWORD *)((char *)obj + 0x94) != 0)
    {
        if (*(BYTE *)((char *)obj + 0x169) != 0)
        {
            *(BYTE *)((char *)obj + 0x169) = 0;
        }
        else
        {
            // The packet: vftable at +0, the two byte fields at +4 (a2) and
            // +5 (a3).  (The original sub_9EDBB0 thunk first writes
            // &CApplicationPacket::`vftable' into the slot and is immediately
            // overwritten below, so only the PauseGamePacket vftable matters.)
            BYTE packet[6];
            memset(packet, 0, sizeof(packet));
            *(DWORD *)(packet + 0) = (DWORD)g_PauseGamePacketVtable;
            packet[4] = (BYTE)a2;
            packet[5] = (BYTE)a3;

            // [STUB] the send chain (sub_686DE0) -- documented no-op, like the
            // PauseDebugSer519/520 packet-filling stubs.  The packet is never
            // read afterwards (its vftable is reset below).
            (void)packet;

            // CApplicationPacketDtor: the packet vftable reset (the first word
            // back to the CApplicationPacket vftable).
            CApplicationPacketDtor(packet);
        }
    }
    return 0;
}


// ------------------------------------------------------------
//  The net-session pending-send queues (the session's +0x124 and +0x140
//  containers -- the two `SendPausedState` send steps drain one each)
// ------------------------------------------------------------
//
// Both containers share one layout: their +0x00 word is the iterator handle
// every queue iterator carries (it points back at the container itself, which
// is why the _Stl_checked guards below are tautological), their +0x14 word
// points at the queue's sentinel entry and their +0x18 word is the live entry
// count.  The sentinel entry's +0 word is the first real entry, so the queue
// drains `while (entry != sentinel)`.  Each entry: {next, prev} at +0 / +4,
// the message-kind word at +0x0C, a LIONHEAD::CBuffer {data, size} at +0x20 and
// the trailing +0x30 word.


//  LIONHEAD::CBuffer::GetSize  (0x181DEB0 - 0x181DEB4, 4 B) -- thiscall:
//  returns the buffer's +4 size word.
static unsigned int LionHeadCBufferGetSize(void *buf)
{
    return *(unsigned int *)((char *)buf + 4);
}


//  LIONHEAD::CBuffer::GetData  (0x181DEE0 - 0x181DEE3, 3 B) -- thiscall:
//  returns the buffer's +0 data pointer.
static void *LionHeadCBufferGetData(void *buf)
{
    return *(void **)buf;
}


//  LionHeadBufferFreeTerm  (sub_1_C1E420, 0xC1E430 - 0xC1E466, 54 B) --
//  thiscall: the owned-buffer release (LHFree the data when set, then zero
//  the data / size words).  Static copy -- the same function is defined in
//  engine/gamemain_gui.cpp (unexported there).
static void LionHeadBufferFreeTerm(void *buf)
{
    char *b = (char *)buf;

    if (*(void **)b != 0)
        LHFree(*(void **)b);
    *(void **)b = 0;                       // CBuffer::SetData(0)
    *(unsigned int *)(b + 4) = 0;          // CBuffer::SetSize(0)
}


//  LIONHEAD::CBuffer::AssignBytes  (sub_1_C1E500, 0xC1E510 - 0xC1E57F, 111 B)
//  -- thiscall + `retn 8` (a2 = the source bytes, a3 = the byte count): the
//  owned-buffer assign (the LionHeadBufferFreeTerm release, SetSize(n),
//  LHAlloc(n), SetData and memcpy_s).  Static copy -- the same body lives in
//  engine/gamemain_gui.cpp (unexported there).
static void LionHeadBufferAssignBytes(void *buf, void *src, unsigned int size)
{
    char *b = (char *)buf;

    if (*(void **)b != 0)
        LHFree(*(void **)b);
    *(void **)b = 0;                       // CBuffer::SetData(0)
    *(unsigned int *)(b + 4) = size;       // CBuffer::SetSize(SourceSize)

    void *fresh = LHAlloc(size);
    *(void **)b = fresh;                   // CBuffer::SetData
    memcpy_s(*(void **)b, *(unsigned int *)(b + 4), src, size);
}


//  LIONHEAD::CBuffer::operator= (copy)  (sub_1_C1E5B0, 0xC1E5C0 - 0xC1E5F7,
//  55 B) -- thiscall + `retn 4` (a2 = the source CBuffer): the empty CBuffer
//  ctor, the AssignBytes deep copy of the source's { data, size } pair, then
//  the two trailing words copied verbatim.  Static copy -- engine/gamemain_gui.cpp
//  carries the same body.
static void *LionHeadBufferAssignCopy(void *buf, void *src)
{
    char *b = (char *)buf;
    char *s = (char *)src;

    *(void **)b = 0;                       // CBuffer::CBuffer()
    *(unsigned int *)(b + 4) = 0;
    LionHeadBufferAssignBytes(b, *(void **)s, *(unsigned int *)(s + 4));
    *(unsigned int *)(b + 8) = *(unsigned int *)(s + 8);
    *(unsigned int *)(b + 0xC) = *(unsigned int *)(s + 0xC);
    return buf;
}


//  CNetConnManager::SendToLink  (sub_1_C1AAA0, 0xC1AAB0 - 0xC1AB81, 211 B)
//  [STUB] -- the +0x78-critical-section-guarded handle map lookup and the
//  sub_1_C1A080 serialize-forward stay out of scope; it returns 0 ("no entry
//  for this link"), the same documented no-op the CLivePresence send cluster
//  in engine/gamemain_gui.cpp uses.  Signature: the +0x24 conn-manager in
//  ECX, then the link handle + the message buffer + the length + the three
//  trailing words on the stack (thiscall + `retn 18h`), returning al.
static char sub_1_C1AAA0_stub(int conn, int handle, int msg, int len,
                              int a5, int a6, int a7)
{
    (void)conn; (void)handle; (void)msg; (void)len;
    (void)a5; (void)a6; (void)a7;
    return 0;
}


//  NetSendQueueEraseEntry  (sub_1_69CCC0, 0x69CCD0 - 0x69CD59, 139 B) --
//  thiscall + `retn 0Ch` (the +0x124 queue container in ECX, then the 2-word
//  out slot, the iterator handle and the entry on the stack): the queue-entry
//  erase + advance.  Unlinks the entry from the container's ring, releases
//  its +0x20 CBuffer (LionHeadBufferFreeTerm), LHFree's the entry itself and
//  decrements the container's +0x18 count -- all skipped when the entry IS
//  the sentinel -- then writes the out pair {container[0] (the fresh iterator
//  handle), entry->next} and returns the out slot.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  __invalid_parameter_noinfo / LionHeadBufferFreeTerm / LHFree); the
//  original's _Stl_checked iterator guard is carried as an F3InvalidParam
//  no-op.
static void *NetSendQueueEraseEntry(void *queue, void *out, void *handle, void *entry)
{
    char *q = (char *)queue;
    void *back;
    void *prev;
    void *next;

    // the iterator's container back-pointer must not be the queue sentinel.
    back = (handle != 0) ? *(void **)handle : (void *)0;
    if (handle == 0)
        F3InvalidParam();
    if (entry == *(void **)((char *)back + 0x14))
        F3InvalidParam();

    next = *(void **)entry;                       // entry->next (read before the unlink)
    prev = *(void **)((char *)entry + 4);         // entry->prev
    if (entry != *(void **)(q + 0x14))            // not the sentinel entry
    {
        *(void **)prev = next;                    // entry->prev->next = entry->next
        *(void **)((char *)next + 4) = prev;      // entry->next->prev = entry->prev
        LionHeadBufferFreeTerm((char *)entry + 0x20);
        LHFree(entry);
        *(int *)(q + 0x18) -= 1;                  // --the live entry count
    }

    *(int *)out = 0;
    *(void **)((char *)out + 4) = next;
    *(void **)out = *(void **)q;                  // container[0]: the fresh handle
    return out;
}


//  NetSendQueueClear  (sub_1_69BBB0, 0x69BBC0 - 0x69BBFD, 61 B) --
//  thiscall (ECX = the +0x140 queue container, plain `retn`): the
//  whole-queue release.  Re-links the +0x14 sentinel onto itself (both of its
//  link words) and zeroes the +0x18 live count, then walks the detached ring
//  freeing every entry: its +0x20 CBuffer through LionHeadBufferFreeTerm and
//  the entry block itself through LHFree (the empty-queue case skips the
//  free walk entirely -- the original's `push ebx` / `pop ebx` pair lives
//  inside the loop body).  Six other call sites (sub_1_68EF60 x2 /
//  CNetMgr10Dtor x2 / sub_1_69C020 / sub_1_69CCA0).  Returns void -- the
//  original leaves LHFree's EAX in place for its caller.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  LionHeadBufferFreeTerm / LHFree).
static void NetSendQueueClear(void *queue)
{
    char *q = (char *)queue;
    void *endNode = *(void **)(q + 0x14);          // the queue's sentinel entry
    void *entry = *(void **)endNode;               // the first entry

    *(void **)endNode = endNode;                   // sentinel->next = sentinel
    *(void **)((char *)endNode + 4) = endNode;     // sentinel->prev = sentinel
    *(int *)(q + 0x18) = 0;                        // the live entry count

    while (entry != endNode)
    {
        void *next = *(void **)entry;              // entry->next (read first)
        LionHeadBufferFreeTerm((char *)entry + 0x20);
        LHFree(entry);
        entry = next;
    }
}


//  The +0x140 queue's _Stl_checked iterator guard, shared by the three guard
//  sites inside the SendPausedStateSendB walk below: the handle's container
//  back-pointer must not be the queue sentinel (F3InvalidParam otherwise).
static void NetSendQueueIterGuard(void *handle, void *entry)
{
    void *back = (handle != 0) ? *(void **)handle : (void *)0;

    if (handle == 0)
        F3InvalidParam();
    if (entry == *(void **)((char *)back + 0x14))
        F3InvalidParam();
}


// SendPausedStateSendA  (sub_6850A0, 0x6850A0 - 0x685235) -- the pause-state
// send pass: the first thiscall step inside SendPausedState (thiscall +
// `retn 4`; a2 = 1 at every one of the four call sites 0x685525 /
// sub_1_689380 / sub_1_689440 / 0x68A747).
//
// The session's pending-send queue drain: GetEngineTime() runs and its result
// is dropped (`fstp st(0)`); then the (live entry count at +0x13C != 0 ||
// a2 != 0) && the +0x9D flag gate; then, over the +0x124 queue, every entry
// up to the +0x138 sentinel is sent and erased --
//   * the entry's +0x0C message-kind word picks the send triple through the
//     154-entry byte table at 0x685244 feeding the 3-way jump table at
//     0x685238: kinds {3, 4, 156} -> channel kind 3, the forced entry +0x30
//     = 15 and send kind 43; kinds {59, 60, 62} -> send kind 11 (the value
//     the range check pre-loads into EBX); every other kind in 3..156 and
//     the out-of-range default -> send kind 43 with channel kind 2;
//   * the entry's +0x20 CBuffer size/data go to CNetConnManager::SendToLink
//     over the +0xF0 link handle and the CNetManager's +0x24 sub-object
//     (GetGameEngine / j_GetNetManager are dead ECX shuffles in that chain --
//     GetGameEngine ignores ECX and the j_GetNetManager thunk ignores its ECX
//     too, so it folds to CNetManagerGetSlot24(GetNetManager()));
//   * a zero send result leaves the queue untouched and returns; otherwise
//     the +0x108 sent-entry counter is bumped and the entry is erased and
//     advanced past (NetSendQueueEraseEntry).
// The two _Stl_checked iterator guards (the handle must be the container's
// own +0 word, and the handle's container back-pointer must not be the queue
// sentinel) are carried as F3InvalidParam no-ops.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// GetEngineTime / __invalid_parameter_noinfo / the CBuffer accessors /
// CNetManagerGetSlot24 / sub_1_C1AAA0 / NetSendQueueEraseEntry, the
// __security_cookie prologue and the two 0x685238 / 0x685244 table refs).
static void SendPausedStateSendA(void *obj, int a2)
{
    char *o = (char *)obj;

    (void)GetEngineTime();                    // the original computes and drops it

    if ((*(int *)(o + 0x13C) != 0 || (unsigned char)a2 != 0) &&
        *(unsigned char *)(o + 0x9D) != 0)
    {
        char *queue = o + 0x124;              // the pending-send queue container
        void *endNode = *(void **)(o + 0x138);        // the queue's sentinel entry
        void *entry = *(void **)endNode;              // the first entry
        void *handle = *(void **)queue;               // the iterator handle

        for (;;)
        {
            void *back;
            char *buffer;
            int messageKind;
            int sendKind;
            int channelKind;
            unsigned int size;
            void *data;
            char sent;
            void *advance[2];

            // the loop head re-reads the container's sentinel + handle words.
            endNode = *(void **)(o + 0x138);
            if (handle == 0 || handle != *(void **)queue)
                F3InvalidParam();
            if (entry == endNode)
                break;                        // the queue is drained

            // the iterator's container back-pointer must not be the sentinel.
            back = (handle != 0) ? *(void **)handle : (void *)0;
            if (handle == 0)
                F3InvalidParam();
            if (entry == *(void **)((char *)back + 0x14))
                F3InvalidParam();

            // the entry kind -> the (send kind, channel kind, forced +0x30)
            // triple; see the table note in the header above.
            messageKind = *(unsigned short *)((char *)entry + 0x0C);
            if (messageKind == 3 || messageKind == 4 || messageKind == 156)
            {
                channelKind = 3;
                *(int *)((char *)entry + 0x30) = 15;
                sendKind = 43;
            }
            else if (messageKind == 59 || messageKind == 60 || messageKind == 62)
            {
                channelKind = 2;
                sendKind = 11;
            }
            else
            {
                channelKind = 2;
                sendKind = 43;
            }

            buffer = (char *)entry + 0x20;    // the entry's LIONHEAD::CBuffer
            size = LionHeadCBufferGetSize(buffer);
            data = LionHeadCBufferGetData(buffer);

            sent = sub_1_C1AAA0_stub((int)CNetManagerGetSlot24(GetNetManager()),
                                     (int)*(void **)(o + 0xF0),
                                     (int)data, (int)size,
                                     sendKind, channelKind,
                                     *(int *)((char *)entry + 0x30));
            if (sent == 0)
                break;                        // the send failed: leave the queue

            *(int *)(o + 0x108) += 1;         // the per-session sent-entry counter

            NetSendQueueEraseEntry(queue, advance, handle, entry);
            handle = advance[0];
            entry = advance[1];
        }
    }
}


// SendPausedStateSendB  (sub_684F10, 0x684F10 - 0x685093) -- the paused-state
// send tail: the second thiscall step inside SendPausedState (thiscall +
// `retn 4`; a2 = 1 at the 0x685525 / sub_1_689380 / sub_1_689440 / 0x68A747
// sites, a2 = 0 at the sub_1_689D40 / sub_1_691300 sites).
//
// The session's second pending-send queue (+0x140) -- the *whole-queue*
// flush, as opposed to SendPausedStateSendA's erase-as-it-goes drain of the
// +0x124 queue:
//   * `stamp = (int)(GetEngineTime() * 1000.0)` (the x87 round-toward-zero
//     control-word dance around the `fistp`), then the gate
//     `(stamp > +0x5C + 50 && the +0x158 live count != 0) || a2 != 0`;
//   * under the +0x9D flag gate, every entry of the +0x140 queue up to the
//     +0x154 sentinel is *copied* (LionHeadBufferAssignCopy into a 16-byte
//     stack CBuffer) and the copy's size/data go to
//     CNetConnManager::SendToLink over the +0xF0 link handle and the
//     CNetManager's +0x24 sub-object (GetGameEngine / j_GetNetManager are dead
//     ECX shuffles in that chain), with the fixed a5 = 0 / a6 = 2 send pair and
//     the entry's own +0x30 word as a7.  The send result is dropped and the
//     walk always runs to the sentinel -- no counter bump, no erase here.
//   * then, whether the walk ran or the +0x9D gate bailed, `+0x5C = stamp`
//     and NetSendQueueClear(this + 0x140) releases the whole queue.
// The four _Stl_checked iterator guards (the loop head's "the handle must be
// the container's own +0 word", plus the three per-entry back-pointer guards)
// are carried as F3InvalidParam no-ops.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// GetEngineTime / the high-VA 1000.0 double at 0x1BF9478 / GetGameEngine /
// j_GetNetManager / CNetManagerGetSlot24 / LionHeadBufferAssignCopy /
// sub_1_C1AAA0 / the CBuffer accessors / __invalid_parameter_noinfo /
// LionHeadBufferFreeTerm / NetSendQueueClear, and the __security_cookie
// prologue).  Deviation: the original tails `return sub_1_69BBB0(...)`, i.e. it
// hands back whatever LHFree left in EAX; this build returns 0 on that path
// (the gate-false path still returns `stamp`, exactly as the original).
static int SendPausedStateSendB(void *obj, int a2)
{
    char *o = (char *)obj;
    int stamp = (int)(GetEngineTime() * 1000.0);

    if ((stamp > *(int *)(o + 0x5C) + 50 && *(int *)(o + 0x158) != 0) ||
        (unsigned char)a2 != 0)
    {
        if (*(unsigned char *)(o + 0x9D) != 0)
        {
            char *queue = o + 0x140;               // the +0x140 queue container
            void *endNode = *(void **)(o + 0x154);        // its sentinel entry
            void *entry = *(void **)endNode;              // the first entry
            void *handle = *(void **)queue;               // the iterator handle
            int conn = (int)CNetManagerGetSlot24(GetNetManager());

            for (;;)
            {
                char local[16];                    // the 16-byte CBuffer copy
                int sendKind;

                // the loop head re-reads the container's sentinel + handle words.
                endNode = *(void **)(o + 0x154);
                if (handle == 0 || handle != *(void **)queue)
                    F3InvalidParam();
                if (entry == endNode)
                    break;                        // the queue is drained

                NetSendQueueIterGuard(handle, entry);

                // send a *copy* of the entry's +0x20 CBuffer
                LionHeadBufferAssignCopy(local, (char *)entry + 0x20);

                NetSendQueueIterGuard(handle, entry);

                sendKind = *(int *)((char *)entry + 0x30);
                sub_1_C1AAA0_stub(conn,
                                  (int)*(void **)(o + 0xF0),
                                  (int)LionHeadCBufferGetData(local),
                                  (int)LionHeadCBufferGetSize(local),
                                  0, 2, sendKind);

                NetSendQueueIterGuard(handle, entry);

                entry = *(void **)entry;          // entry->next
                LionHeadBufferFreeTerm(local);
            }
        }

        *(int *)(o + 0x5C) = stamp;
        NetSendQueueClear(o + 0x140);
        return 0;
    }
    return stamp;
}


// SendPausedState (0x685520 - 0x685534) -- thiscall: the paused-state send tail-call.
// [NOT byte-identical] placement-dependent (relative E8 calls to the two send
// steps) -- the body is a naked-asm-style tail-call structure: push ESI;
// push 1 (the a2 char arg); mov ESI, ECX (preserve the this-pointer across
// the call); call SendPausedStateSendA; push 1; mov ECX, ESI; call
// SendPausedStateSendB; pop ESI; retn (plain, no stack cleanup -- the callees
// are callee-cleanup thiscalls, retn 4).  Both steps are implemented (step A
// at 0x6850A0, step B at 0x684F10); the this-pointer and the char arg 1 are
// preserved exactly.
// Non-static: gamemain_gui.cpp's NetSaveGamePublish feeds it the
// NetManagerSlot10(GetNetManager()) session.
int SendPausedState(void *obj)
{
    SendPausedStateSendA(obj, 1);
    return SendPausedStateSendB(obj, 1);
}


// GameModeSubObjectInit (sub_67F8C0, 0x67F8C0 - 0x67F932) -- the base sub-object
// installer the CGameModePauseCtor (0xE5F9D0) calls with this = the base object + 0x4
// (ECX = this; plain retn 8, so it cleans the two ignored stack args).
// Allocates the 4-byte block whose first word is the sub-object base pointer
// (stored at base+0x4 when the allocation succeeds; NULL otherwise), then the
// 0x44-byte self-referencing block: first three dwords = the block itself,
// bytes [0x28]/[0x29] = 1, stored at base+0x1C (base+0x20 is zeroed).
// [NOT byte-identical] placement-dependent (relative E8 call to LHAlloc).
// Deviation on the allocation-failure path: the original then writes zeroes
// to addresses computed from the null pointer (a latent bug that would
// corrupt memory); this keeps the observable success path identical and
// skips the failing writes, so on failure only base+0x4 = 0 and base+0x1C
// = 0 are observable (as the original does on its second-half failure).
static void *GameModeSubObjectInit(void *obj)
{
    DWORD *p = (DWORD *)obj;

    DWORD *block4 = (DWORD *)LHAlloc(4);
    if (block4 != 0)
        block4[0] = (DWORD)p;
    p[0] = (DWORD)block4;                       // base + 0x4

    DWORD *block44 = (DWORD *)LHAlloc(0x2C);   // 44 bytes
    if (block44 != 0)
    {
        block44[0] = 0;
        block44[1] = 0;
        block44[2] = 0;
        ((BYTE *)block44)[0x29] = 0;
        ((BYTE *)block44)[0x28] = 1;
        ((BYTE *)block44)[0x29] = 1;
        block44[0] = (DWORD)block44;
        block44[1] = (DWORD)block44;
        block44[2] = (DWORD)block44;
    }
    p[6] = (DWORD)block44;                     // base + 0x1C
    p[7] = 0;                                  // base + 0x20

    return obj;
}

// ================================================================
//  The 44-byte-node map + chunk-list family -- GameModePauseRecordBuild's
//  whole closure (0xC0E820 and the 0xC0EAF0 - 0xC0F8DF / 0x67E8F0 -
//  0x67EA62 / 0x6E4B70 - 0x6E66C9 cluster behind it)
// ================================================================
//
//  The 0xC0Exxx-0xC0Fxxx cluster is this binary's SECOND compilation of the
//  MSVC _Rb_tree / vector templates (engine/banktree.cpp owns the
//  24-byte-node one): a {head, count} red-black map over 44-byte nodes whose
//  values are 20-byte chunk lists -- the very container ChunkListPushBack
//  below appends through.  The two "too long" refusals name the STL types
//  outright ("map/set<T> too long" / "vector<T> too long").
//
//    map        +0x00  D -- the 4-byte self-box (box[0] == the map); the word
//                           every {D, node} pair carries
//               +0x18  the head (sentinel) node pointer
//               +0x1C  the element count
//
//    node (44)  +0x00  left child     (the head's own +0x00 = the leftmost)
//               +0x04  parent         (the head's own +0x04 = the tree root)
//               +0x08  right child    (the head's own +0x08 = the rightmost)
//               +0x0C  the int key
//               +0x10  the 20-byte chunk-list value
//               +0x28  colour byte    (0 = red, 1 = black; the head is black)
//               +0x29  sentinel byte  (1 on the head only)
//
//  Every routine below is [NOT byte-identical] placement-dependent (the
//  relative E8 call chains plus the high-VA __invalid_parameter_noinfo /
//  LHAlloc / LHFree / stdext::bad_alloc IAT slots), so each is a C++
//  reimplementation of the original body.

//  The 20-byte chunk-list view (the map node's value shape and the container
//  ChunkListPushBack writes through).  +0x04 / +0x08 are never written by any
//  routine in this family -- the original's own quirk, kept as-is.
typedef struct F3ChunkList
{
    char *desc;      // +0x00 the 4-byte self-box (box[0] == the list)
    char *pad0;      // +0x04 never written
    char *pad1;      // +0x08 never written
    char *first;     // +0x0C the buffer base / the logical begin
    char *last;      // +0x10 the write cursor / the logical end
    char *end;       // +0x14 one past the last writable slot
} F3ChunkList;

//  The map node's value record: the const key followed by the chunk list
//  (the original stages a {key, value} pair on the stack for the insert).
typedef struct F3MapPair
{
    int          key;
    F3ChunkList  value;
} F3MapPair;

//  ChunkListTooLongThrow  (sub_1_6E6630, 0x6E6640 - 0x6E66C9, 137 B) -- the
//  "vector<T> too long" refusal (the ChunkListAllocExact element ceiling).
//  The original builds the record over the CRT exception machinery
//  (F3AStringAssign / AStringAssignRange / dword_4_1DDCF88 / the vftable
//  slot-+8 dispatch / std::_Throw); a plain throw stands in (the
//  MapTreeTooLong / BankTreeThrowOutOfRange precedent).
static __declspec(noreturn) void ChunkListTooLongThrow(void)
{
    throw std::length_error("vector<T> too long");
}

//  TreeMapTooLongThrow -- the sibling "map/set<T> too long" refusal the
//  TreeMapInsertRebalance count ceiling throws; the original inlines the same
//  CRT record build at 0xC0F2C8.
static __declspec(noreturn) void TreeMapTooLongThrow(void)
{
    throw std::length_error("map/set<T> too long");
}

//  ChunkListAllocate  (sub_1_6E4B60, 0x6E4B70 - 0x6E4BDE, 110 B) -- the
//  element-buffer allocator (cdecl, one arg): stdext::bad_alloc past
//  0x3FFFFFFF elements, then LHAlloc(4 * count) (LHAlloc(0) for a null count).
static void *ChunkListAllocate(unsigned int count)
{
    if (count != 0u && 0xFFFFFFFFu / count < 4u)
        throw std::bad_alloc();
    return LHAlloc(4u * count);
}

//  ChunkListAllocExact  (sub_1_C0EFD0, 0xC0EFE0 - 0xC0F02F, 79 B) -- the
//  reserve-exact step (thiscall + retn 4): zeroes {first, last, end}, returns
//  0 for a zero count, and otherwise points all three at the ChunkListAllocate
//  buffer (end = base + 4 * count) and returns 1.
static int ChunkListAllocExact(F3ChunkList *list, unsigned int count)
{
    char *base;

    list->first = 0;
    list->last  = 0;
    list->end   = 0;
    if (count == 0u)
        return 0;
    if (count > 0x3FFFFFFFu)
        ChunkListTooLongThrow();
    base = (char *)ChunkListAllocate(count);
    list->first = base;
    list->last  = base;
    list->end   = base + 4 * (int)count;
    return 1;
}

//  ChunkListShiftRange  (sub_1_6E58A0, 0x6E58B0 - 0x6E58DF, 47 B) -- slide the
//  [src, end) element block so it starts at `dest`, returning the new end
//  (dest + the block's byte length).  cdecl, three args.
static char *ChunkListShiftRange(char *src, char *end, char *dest)
{
    char *result = dest + (end - src);
    int   delta  = (int)dest - (int)src;

    for (; src != end; src += 4)
        *(char **)(src + delta) = *(char **)src;
    return result;
}

//  ChunkListCopyRange  (sub_1_C0EF70, 0xC0EF80 - 0xC0EFAA, 42 B) -- the
//  stdcall sibling of ChunkListShiftRange: the same slide written as the STL
//  copy loop (the null-dest element store is guarded -- the original's own
//  quirk), returning the new end.
static char *ChunkListCopyRange(char *src, char *end, char *dest)
{
    char *result = dest;

    if (src != end)
    {
        int delta = (int)src - (int)dest;
        do
        {
            if (result != 0)
                *(char **)(result + delta) = *(char **)(result + delta);
            result += 4;
        } while (result + delta != end);
    }
    return result;
}

//  ChunkListCopyConstruct  (sub_1_C0F020, 0xC0F030 - 0xC0F0AD, 125 B) -- build
//  `dst` as a copy of `src` (thiscall + retn 4): the 4-byte self-box
//  (box[0] = dst, 0 on failure), ChunkListAllocExact over the source's element
//  count, the begin <= end assert (the original runs it twice) and the
//  element-for-element copy into the fresh buffer with last re-stamped.
static void *ChunkListCopyConstruct(F3ChunkList *dst, F3ChunkList *src)
{
    void *box = LHAlloc(4);

    if (box != 0)
        *(void **)box = (void *)dst;
    dst->desc = (char *)box;

    if (ChunkListAllocExact(dst, (unsigned int)(((int)src->last - (int)src->first) >> 2)) != 0)
    {
        char *s    = src->first;
        char *sEnd = src->last;
        char *d    = dst->first;
        if ((unsigned int)s > (unsigned int)sEnd)
            F3InvalidParam();
        for (; s != sEnd; s += 4)
        {
            if (d != 0)
                *(int *)d = *(int *)s;
            d += 4;
        }
        dst->last = d;
    }
    return dst;
}

//  ChunkListEraseRange  (sub_1_6E6290, 0x6E62A0 - 0x6E632E, 142 B) -- erase the
//  [pos, eraseFrom) span of the list, sliding the tail down and re-publishing
//  the {D, pos} pair through the out slot (thiscall + retn 0x14: the list in
//  ECX, the out slot / D / pos / a second D / eraseFrom on the stack).  The
//  second D argument is dead in the original body (kept to preserve the
//  stack shape).
static char *ChunkListEraseRange(F3ChunkList *list, char **out, char *desc,
                                 char *pos, char *descAgain, char *eraseFrom)
{
    (void)descAgain;

    out[0] = 0;
    if (list == 0 || (unsigned int)list->first > (unsigned int)pos ||
        (unsigned int)pos > (unsigned int)list->last)
        F3InvalidParam();
    out[0] = desc;
    out[1] = pos;
    if ((unsigned int)list->first > (unsigned int)eraseFrom ||
        (unsigned int)eraseFrom > (unsigned int)list->last)
        F3InvalidParam();
    if (out[0] == 0 || out[0] != desc)
        F3InvalidParam();

    if (pos != eraseFrom)
    {
        char *end     = list->last;
        char *newLast = pos + 4 * (((int)end - (int)eraseFrom) >> 2);
        char *src     = eraseFrom;
        if (eraseFrom != end)
        {
            int delta = (int)pos - (int)eraseFrom;
            do
            {
                *(char **)(src + delta) = *(char **)src;
                src += 4;
            } while (src != end);
        }
        list->last = newLast;
    }
    return (char *)out;
}

//  ChunkListClear  (sub_1_6E6560, 0x6E6570 - 0x6E65AF, 63 B) -- drop every
//  element (thiscall, plain retn): the first <= last assert (the original runs
//  it twice, re-reading the words between), then ChunkListEraseRange over the
//  whole live range -- which re-bases the cursor on the buffer base.
static char *ChunkListClear(F3ChunkList *list)
{
    char *out[2];

    if ((unsigned int)list->first > (unsigned int)list->last)
        F3InvalidParam();
    if ((unsigned int)list->first > (unsigned int)list->last)
        F3InvalidParam();
    return ChunkListEraseRange(list, out, list->desc, list->first, list->desc, list->last);
}

//  ChunkListAssign  (sub_1_C0F100, 0xC0F110 - 0xC0F1F7, 231 B) -- assign the
//  source list's element range into `dst` (thiscall + retn 4): the empty range
//  clears dst (ChunkListClear); a range that fits the live count is shifted
//  down onto dst's base with the cursor re-stamped; one that fits the capacity
//  is shifted in place with the tail past it copied on; otherwise the buffer is
//  freed and ChunkListAllocExact re-creates it before the copy.  The sole call
//  site is GameModePauseRecordBuild's fresh-key insert.
static void *ChunkListAssign(F3ChunkList *dst, F3ChunkList *src)
{
    int   srcCount, dstCount, cap;
    char *dstFirst, *cut;

    if (dst == src)
        return (char *)dst;

    srcCount = ((int)src->last - (int)src->first) >> 2;
    if (srcCount == 0)
    {
        ChunkListClear(dst);
        return (char *)dst;
    }

    dstFirst = dst->first;
    dstCount = ((int)dst->last - (int)dstFirst) >> 2;
    if (srcCount <= dstCount)
    {
        ChunkListShiftRange(src->first, src->last, dstFirst);
        dst->last = dstFirst + 4 * srcCount;
        return (char *)dst;
    }

    cap = (dstFirst != 0) ? (((int)dst->end - (int)dstFirst) >> 2) : 0;
    if (srcCount <= cap)
    {
        cut = src->first + 4 * dstCount;
        ChunkListShiftRange(src->first, cut, dstFirst);
        dst->last = ChunkListCopyRange(cut, src->last, dst->last);
        return (char *)dst;
    }

    if (dstFirst != 0)
        LHFree(dstFirst);
    if (ChunkListAllocExact(dst, (unsigned int)srcCount) != 0)
        dst->last = ChunkListCopyRange(src->first, src->last, dst->first);
    return (char *)dst;
}

//  TreeMapLowerBound  (sub_1_C0EE10, 0xC0EE20 - 0xC0EEC7, 167 B) -- the
//  red-black map lower-bound lookup (thiscall + retn 8: the map in ECX, the
//  {D, node} out block and the key pointer on the stack; returns the out
//  block).  A local twin of the static gamemain_gui.cpp implementation of the
//  same original (the EntityInstanceSubPtrTwin precedent); see its own comment
//  there for the node layout.  Emits {*(map), sentinel} when the key is below
//  every node or the candidate is the sentinel itself.
static char **TreeMapLowerBound(char *map, char **out, int *key)
{
    char *sentinel = *(char **)(map + 0x18);
    char *node     = *(char **)(sentinel + 4);   // the tree root
    char *last     = sentinel;                   // the lower-bound candidate
    char *header;
    char *resNode;

    while (*(unsigned char *)(node + 0x29) == 0)
    {
        if (*(int *)(node + 0x0C) >= *key)
        {
            last = node;
            node = *(char **)node;               // the left child
        }
        else
            node = *(char **)(node + 8);         // the right child
    }

    header = *(char **)map;
    if (header == 0)
        F3InvalidParam();
    resNode = (last == sentinel || *key < *(int *)(last + 0x0C)) ? sentinel : last;
    out[0] = header;
    out[1] = resNode;
    return out;
}

//  TreeMapPairSameNode  (sub_1_67E8F0, 0x67E900 - 0x67E929, 41 B) -- compare
//  the node words of two {D, node} pairs (thiscall + retn 4), asserting the
//  descriptors are one live block.
static int TreeMapPairSameNode(char **pairA, char **pairB)
{
    if (pairA[0] == 0 || pairA[0] != pairB[0])
        F3InvalidParam();
    return pairA[1] == pairB[1];
}

//  TreeMapRotateLeft  (sub_1_67E970, 0x67E980 - 0x67E9CE, 78 B) -- the MSVC
//  _Rotate(LEFT, Xx) (thiscall + retn 4: the map in ECX, the node on the
//  stack): promotes the node's right child over it, reparents the promoted
//  node and re-links the root / parent slot.  Returns the promoted node.
static char *TreeMapRotateLeft(char *map, char *node)
{
    char *head  = *(char **)(map + 0x18);
    char *right = *(char **)(node + 8);

    *(char **)(node + 8) = *(char **)right;
    if (*(unsigned char *)(*(char **)right + 0x29) == 0)
        *(char **)(*(char **)right + 4) = node;
    *(char **)(right + 4) = *(char **)(node + 4);

    if (node == *(char **)(head + 4))
        *(char **)(head + 4) = right;
    else
    {
        char *parent = *(char **)(node + 4);
        if (node == *(char **)parent)
            *(char **)parent = right;
        else
            *(char **)(parent + 8) = right;
    }
    *(char **)right = node;
    *(char **)(node + 4) = right;
    return right;
}

//  TreeMapRotateRight  (sub_1_67EA00, 0x67EA10 - 0x67EA62, 82 B) -- the
//  _Rotate(RIGHT, Xx) mirror of the above (the inner-nephew rotation of the
//  insert fix-up).
static char *TreeMapRotateRight(char *map, char *node)
{
    char *head = *(char **)(map + 0x18);
    char *left = *(char **)node;

    *(char **)node = *(char **)(left + 8);
    if (*(unsigned char *)(*(char **)(left + 8) + 0x29) == 0)
        *(char **)(*(char **)(left + 8) + 4) = node;
    *(char **)(left + 4) = *(char **)(node + 4);

    if (node == *(char **)(head + 4))
        *(char **)(head + 4) = left;
    else
    {
        char *parent = *(char **)(node + 4);
        if (node == *(char **)(parent + 8))
            *(char **)(parent + 8) = left;
        else
            *(char **)parent = left;
    }
    *(char **)(left + 8) = node;
    *(char **)(node + 4) = left;
    return left;
}

//  TreeMapIterNext  (the IDA name ChainPathSlotAssign_0, 0x67EA90 --
//  0x67EAA0 - 0x67EB03, 99 B) -- step a {D, node} iterator in place to its
//  in-order successor (thiscall, plain retn): the right subtree's leftmost
//  node, else the parent-chain climb to the first ancestor the node is not the
//  right child of.  A sentinel node is a hard invalid-parameter (no successor).
static void TreeMapIterNext(char **iter)
{
    char *node;

    if (iter[0] == 0)
        F3InvalidParam();
    node = iter[1];
    if (*(unsigned char *)(node + 0x29) != 0)
    {
        F3InvalidParam();
        return;
    }
    {
        char *right = *(char **)(node + 8);
        if (*(unsigned char *)(right + 0x29) != 0)
        {
            char *anc = *(char **)(node + 4);
            while (*(unsigned char *)(anc + 0x29) == 0)
            {
                if (iter[1] != *(char **)(anc + 8))
                    break;
                iter[1] = anc;
                anc = *(char **)(anc + 4);
            }
            iter[1] = anc;
        }
        else
        {
            char *j = *(char **)right;
            while (*(unsigned char *)(j + 0x29) == 0)
            {
                right = j;
                j = *(char **)j;
            }
            iter[1] = right;
        }
    }
}

//  TreeMapIterPrev  (sub_1_C0EAE0, 0xC0EAF0 - 0xC0EB79, 137 B) -- the mirror
//  step to the in-order predecessor (the MapIterPrev twin in banktree.cpp):
//  a sentinel node steps to the head's rightmost, a node with a real left
//  child steps to the rightmost node of that subtree, otherwise the parent
//  climb to the first ancestor the node is not the left child of.
static void TreeMapIterPrev(char **iter)
{
    char *node = iter[1];

    if (iter[0] == 0)
        F3InvalidParam();
    if (*(unsigned char *)(node + 0x29) != 0)
    {
        node = *(char **)(node + 8);             // the head's rightmost
        iter[1] = node;
        if (*(unsigned char *)(node + 0x29) == 0)
            return;
        F3InvalidParam();
        return;
    }
    {
        char *left = *(char **)node;
        if (*(unsigned char *)(left + 0x29) != 0)
        {
            char *cur = node;
            char *anc = *(char **)(node + 4);
            while (*(unsigned char *)(anc + 0x29) == 0)
            {
                if (cur != *(char **)anc)        // cur is not anc->left
                    break;
                cur = anc;
                anc = *(char **)(anc + 4);
            }
            if (*(unsigned char *)(cur + 0x29) != 0)
            {
                F3InvalidParam();
                return;
            }
            iter[1] = anc;
        }
        else
        {
            char *j = *(char **)(left + 8);
            while (*(unsigned char *)(j + 0x29) == 0)
            {
                left = j;
                j = *(char **)(j + 8);
            }
            iter[1] = left;
        }
    }
}

//  TreeMapInsertRebalance  (sub_1_C0F2A0, 0xC0F2B0 - 0xC0F50F, 607 B) -- the
//  node build + link + red-black insert fix-up (thiscall + retn 0x10: the map
//  in ECX, the {D, node} out slot, the side flag, the parent node and the
//  {key, value} pair on the stack).  The 44-byte-node twin of banktree.cpp's
//  MapInsertNode: refuses at count >= 0x9249248, LHAlloc's the 44-byte node
//  (the head as both children, the parent, the key copied out of the pair and
//  the value copy-constructed through ChunkListCopyConstruct), bumps the count,
//  links it -- as the whole tree when the parent is the head, else as the
//  parent's left (side != 0) / right (side == 0) child with the leftmost /
//  rightmost refresh -- then runs the MSVC insert fix-up (the inner-nephew
//  rotation pair or the all-red-uncle recolor + climb) and forces the root
//  black.  Writes {D, node} to the out slot.
static void *TreeMapInsertRebalance(char *map, char **out, int side, char *parent, char *pair)
{
    char *head = *(char **)(map + 0x18);
    char *node;

    if (*(int *)(map + 0x1C) >= 0x9249248)
        TreeMapTooLongThrow();                   // does not return

    node = (char *)LHAlloc(44);
    if (node != 0)
    {
        *(char **)node = head;                   // left
        *(char **)(node + 4) = parent;           // parent
        *(char **)(node + 8) = head;             // right
        *(int *)(node + 0x0C) = *(int *)pair;    // the key
        ChunkListCopyConstruct((F3ChunkList *)(node + 0x10),
                               (F3ChunkList *)(pair + 4));
        *(unsigned char *)(node + 0x28) = 0;     // red
        *(unsigned char *)(node + 0x29) = 0;     // not a sentinel
    }
    *(int *)(map + 0x1C) += 1;                   // the count bump

    head = *(char **)(map + 0x18);
    if (parent == head)
    {
        *(char **)(head + 4) = node;             // the new root
        *(char **)head = node;                   // the new leftmost
        head = *(char **)(map + 0x18);
        *(char **)(head + 8) = node;             // the new rightmost
    }
    else if (side == 0)
    {
        *(char **)(parent + 8) = node;           // the parent's right child
        head = *(char **)(map + 0x18);
        if (parent == *(char **)(head + 8))
            *(char **)(head + 8) = node;         // the new rightmost
    }
    else
    {
        *(char **)parent = node;                 // the parent's left child
        head = *(char **)(map + 0x18);
        if (parent == *(char **)head)
            *(char **)head = node;               // the new leftmost
    }

    // The MSVC insert fix-up: climb while the parent is red.  `i` tracks the
    // (possibly re-rotated) child; the original re-reads the parent slot
    // through i+4 after each rotation (the MapInsertNode precedent).
    {
        char *i = node;
        for (;;)
        {
            char *P = *(char **)(i + 4);         // the parent
            char *G, *U;
            if (*(unsigned char *)(P + 0x28) != 0)      // black (or the head)
                break;
            G = *(char **)(P + 4);                     // the grandparent
            if (P == *(char **)G)                      // P == G->left
            {
                U = *(char **)(G + 8);                 // the uncle
                if (*(unsigned char *)(U + 0x28) != 0)
                {
                    if (i == *(char **)(P + 8))        // the right-left case
                    {
                        i = P;
                        TreeMapRotateLeft(map, P);
                    }
                    *(unsigned char *)(*(char **)(i + 4) + 0x28) = 1;
                    *(unsigned char *)(*(char **)(*(char **)(i + 4) + 4) + 0x28) = 0;
                    TreeMapRotateRight(map, *(char **)(*(char **)(i + 4) + 4));
                    continue;
                }
            }
            else                                       // P == G->right
            {
                U = *(char **)G;                       // G->left = the uncle
                if (*(unsigned char *)(U + 0x28) != 0)
                {
                    if (i == *(char **)P)              // the left-right case
                    {
                        i = P;
                        TreeMapRotateRight(map, P);
                    }
                    *(unsigned char *)(*(char **)(i + 4) + 0x28) = 1;
                    *(unsigned char *)(*(char **)(*(char **)(i + 4) + 4) + 0x28) = 0;
                    TreeMapRotateLeft(map, *(char **)(*(char **)(i + 4) + 4));
                    continue;
                }
            }
            // The all-red-uncle case: recolor and climb to the grandparent.
            *(unsigned char *)(P + 0x28) = 1;
            *(unsigned char *)(U + 0x28) = 1;
            *(unsigned char *)(G + 0x28) = 0;
            i = G;
        }
        *(unsigned char *)(*(char **)(*(char **)(map + 0x18) + 4) + 0x28) = 1;  // the root black
    }

    out[1] = node;
    out[0] = *(char **)map;
    return out;
}

//  TreeMapInsertPoint  (sub_1_C0F500, 0xC0F510 - 0xC0F5E8, 216 B) -- the "where
//  does this key go" hint search (thiscall + retn 8: the map in ECX, the
//  12-byte out block and the key pointer on the stack).  Descends from the root
//  to the placement node (recording whether the key sorts below it), steps that
//  {D, node} pair back to its predecessor when it does, and either reports the
//  node the key would land against (out[0] = D, out[1] = node, out[2] = 0) or
//  the node it just inserted through TreeMapInsertRebalance (out[2] = 1).  The
//  re-insert parent is always the ORIGINAL placement node, never the stepped
//  predecessor -- the original passes the register copy.
static char *TreeMapInsertPoint(char *map, char *out, int *key)
{
    char *head     = *(char **)(map + 0x18);
    char *node     = *(char **)(head + 4);       // the tree root
    char *lastNode = node;
    char *desc     = *(char **)map;
    char *inner[3];
    char *pair[2];
    char **result  = 0;
    char **slot    = (char **)out;      // the 12-byte {D, node, flag} out block
    int   below    = 1;

    if (*(unsigned char *)(node + 0x29) == 0)
    {
        int k = *key;
        for (;;)
        {
            lastNode = node;
            below    = (k < *(int *)(node + 0x0C)) ? 1 : 0;
            node     = (k >= *(int *)(node + 0x0C)) ? *(char **)(node + 8)
                                                    : *(char **)node;
            if (*(unsigned char *)(node + 0x29) != 0)
                break;
        }
    }

    pair[0] = desc;
    pair[1] = node;
    if (below != 0)
    {
        if (desc == 0)
            F3InvalidParam();
        if (node == *(char **)(*(char **)(map + 0x18)))   // the leftmost node
        {
            result = (char **)TreeMapInsertRebalance(map, inner, 1, node, (char *)key);
            goto haveNode;
        }
        TreeMapIterPrev(pair);
        desc     = pair[0];
        node     = pair[1];
        lastNode = pair[1];
    }

    if (*(int *)(lastNode + 0x0C) >= *key)
    {
        slot[0] = desc;
        slot[1] = node;
        *(unsigned char *)((char *)out + 8) = 0;
        return out;
    }
    result = (char **)TreeMapInsertRebalance(map, inner, below, lastNode, (char *)key);

haveNode:
    slot[0] = result[0];
    slot[1] = result[1];
    *(unsigned char *)((char *)out + 8) = 1;
    return out;
}

//  TreeMapInsertNode  (sub_1_C0F5E0, 0xC0F5F0 - 0xC0F785, 405 B) -- the hinted
//  insert (thiscall + retn 0x10: the map in ECX, the {D, node} out slot, the
//  descriptor, the hint node and the key pointer on the stack).  The empty tree
//  roots the new node directly; otherwise the hint decides the placement --
//  the leftmost hint with the key below it becomes the parent, the head hint
//  falls to the rightmost comparison, and a real hint either takes its own
//  successor's slot (TreeMapIterNext + the pair compare) or its own placement
//  node.  Every path ends in TreeMapInsertRebalance or TreeMapInsertPoint, both
//  of which publish {D, node} here.
static char **TreeMapInsertNode(char *map, char **out, char *desc, char *hint, int *key)
{
    if (*(int *)(map + 0x1C) == 0)
    {
        TreeMapInsertRebalance(map, out, 1, *(char **)(map + 0x18), (char *)key);
        return out;
    }

    if (desc == 0 || desc != *(char **)map)
        F3InvalidParam();

    if (hint == *(char **)(*(char **)(map + 0x18)))     // the leftmost node
    {
        if (*key < *(int *)(hint + 0x0C))
        {
            TreeMapInsertRebalance(map, out, 1, hint, (char *)key);
            return out;
        }
        return (char **)TreeMapInsertPoint(map, (char *)out, key);
    }

    {
        char *head = *(char **)(map + 0x18);
        if (desc == 0 || desc != *(char **)map)
            F3InvalidParam();

        if (hint == head)
        {
            char *rightmost = *(char **)(head + 8);
            if (*(int *)(rightmost + 0x0C) >= *key)
                return (char **)TreeMapInsertPoint(map, (char *)out, key);
            TreeMapInsertRebalance(map, out, 0, rightmost, (char *)key);
            return out;
        }

        {
            int   below = (*(int *)(hint + 0x0C) < *key) ? 1 : 0;
            char *iterPair[2];
            char *headPair[2];

            if (*(int *)(hint + 0x0C) <= *key)
            {
                if (below == 0)
                    return (char **)TreeMapInsertPoint(map, (char *)out, key);
                iterPair[0] = desc;
                iterPair[1] = hint;
                headPair[0] = *(char **)map;
                headPair[1] = *(char **)(map + 0x18);
                TreeMapIterNext(iterPair);
                if (TreeMapPairSameNode(iterPair, headPair) == 0 && *key >= *(int *)(hint + 0x0C))
                    return (char **)TreeMapInsertPoint(map, (char *)out, key);
                if (*(unsigned char *)(*(char **)(hint + 8) + 0x29) == 0)
                {
                    TreeMapInsertRebalance(map, out, 1, hint, (char *)key);
                    return out;
                }
                TreeMapInsertRebalance(map, out, 0, hint, (char *)key);
                return out;
            }

            // hint->key > key: step the pair to the predecessor and re-test.
            // The original re-enters its LABEL_22 block here, which recomputes
            // the below flag against the same (unchanged) hint -- so the
            // `hint->key >= key` arm always collapses to the InsertPoint
            // return and the two arms below are the only survivors.
            iterPair[0] = desc;
            iterPair[1] = hint;
            TreeMapIterPrev(iterPair);
            if (*(int *)(hint + 0x0C) >= *key)
                return (char **)TreeMapInsertPoint(map, (char *)out, key);
            if (*(unsigned char *)(*(char **)(hint + 8) + 0x29) != 0)
                TreeMapInsertRebalance(map, out, 0, hint, (char *)key);
            else
                TreeMapInsertRebalance(map, out, 1, hint, (char *)key);
            return out;
        }
    }
}

//  TreeMapSlotValue  (sub_1_C0F780, 0xC0F790 - 0xC0F8DF, 335 B) -- the map's
//  find-or-create value step (thiscall + retn 4: the map in ECX, the key
//  pointer on the stack; returns the node's +0x10 chunk-list value).  Runs the
//  inlined lower-bound walk, and when the candidate is the head sentinel or the
//  key sorts below it, stages an empty chunk list + the {key, value} pair,
//  inserts through TreeMapInsertNode and re-reads the published {D, node} pair
//  (then tears the two staged lists down: the value's buffer / box, then the
//  seed's).  Both the found and the created path re-assert the descriptor and
//  the head, and return node + 0x10.
static char *TreeMapSlotValue(char *map, int *key)
{
    char *head  = *(char **)(map + 0x18);
    char *node  = *(char **)(head + 4);          // the tree root
    char *last  = head;                          // the lower-bound candidate
    char *desc  = *(char **)map;
    char *res[2];

    while (*(unsigned char *)(node + 0x29) == 0)
    {
        if (*(int *)(node + 0x0C) >= *key)
        {
            last = node;
            node = *(char **)node;
        }
        else
            node = *(char **)(node + 8);
    }

    if (desc == 0)
        F3InvalidParam();

    if (last == *(char **)(map + 0x18) || *key < *(int *)(last + 0x0C))
    {
        F3ChunkList  seed;                       // the original's v12
        F3MapPair    entry;                      // the original's {v18, v19}
        void        *box = LHAlloc(4);

        if (box != 0)
        {
            *(void **)box = (void *)&seed;
            seed.desc = (char *)box;
        }
        else
            seed.desc = 0;
        seed.first = 0;
        seed.last  = 0;
        seed.end   = 0;

        entry.key = *key;
        ChunkListCopyConstruct(&entry.value, &seed);

        res[0] = 0;
        res[1] = 0;
        {
            char **published = TreeMapInsertNode(map, res, desc, last, key);
            desc = published[0];
            last = published[1];
        }

        if (entry.value.first != 0)
            LHFree(entry.value.first);
        entry.value.first = 0;
        entry.value.last  = 0;
        entry.value.end   = 0;
        LHFree(entry.value.desc);

        if (seed.first != 0)
            LHFree(seed.first);
        seed.first = 0;
        seed.last  = 0;
        seed.end   = 0;
        LHFree(seed.desc);
    }

    {
        char *headNode;
        if (desc != 0)
            headNode = *(char **)desc;           // *D == the map itself
        else
        {
            F3InvalidParam();
            headNode = 0;
        }
        if (last == *(char **)(headNode + 0x18))
            F3InvalidParam();
    }
    return node + 0x10;
}

//  GameModePauseRecordBuild  (sub_1_C0E810, 0xC0E820 - 0xC0E921, 257 B) -- the
//  +0x14 record builder: thiscall + retn 4 (the game-mode object in ECX, the
//  map key on the stack).  The map lives at obj + 4 (the CGameModePause /
//  CGameModeUI ctors seed it through GameModeSubObjectInit: the +0x00
//  self-box, the +0x18 head sentinel and the +0x1C count), so this lower-bounds
//  the key, value-creates its empty chunk list on a miss (TreeMapSlotValue)
//  and returns the node's +0x10 chunk-list value -- the container
//  CGameModePauseCtor's five ChunkListPushBack appends (12 / 10 / 9 / 11 / 1)
//  write through.  [NOT byte-identical] placement-dependent (the __security_
//  cookie prologue + the relative E8 calls to TreeMapLowerBound /
//  TreeMapSlotValue / ChunkListAssign / LHAlloc / LHFree /
//  __invalid_parameter_noinfo).  Replaces the `GameModePauseRecordBuild` [STUB]
//  no-op in engine/gamemain_net.cpp.
static void *GameModePauseRecordBuild(void *obj, int a2)
{
    char  *map = (char *)obj + 4;
    char  *out[2];
    char  *desc;
    char  *head;
    char  *node;

    TreeMapLowerBound(map, out, &a2);
    desc = out[0];
    head = *(char **)(map + 0x18);
    if (desc == 0 || desc != *(char **)map)
        F3InvalidParam();
    node = out[1];

    if (node == head)
    {
        // The key is absent: value-create it, then re-look the key up.
        F3ChunkList tmp;
        void       *box = LHAlloc(4);

        if (box != 0)
        {
            *(void **)box = (void *)&tmp;
            tmp.desc = (char *)box;
        }
        else
            tmp.desc = 0;
        tmp.first = 0;
        tmp.last  = 0;
        tmp.end   = 0;

        node = TreeMapSlotValue(map, &a2);
        ChunkListAssign((F3ChunkList *)node, &tmp);

        {
            char **again = TreeMapLowerBound(map, out, &a2);
            desc = again[0];
            node = again[1];
        }

        if (tmp.first != 0)
            LHFree(tmp.first);
        tmp.first = 0;
        tmp.last  = 0;
        tmp.end   = 0;
        LHFree(tmp.desc);
    }

    {
        char *headNode;
        if (desc != 0)
            headNode = *(char **)desc;           // *D == the map itself
        else
        {
            F3InvalidParam();
            headNode = 0;
        }
        if (node == *(char **)(headNode + 0x18))
            F3InvalidParam();
    }
    return node + 0x10;
}

// ================================================================
//  The bounded DWORD list (the "chunk list") the record builder hands out.
//
//  sub_C0E820 (the record builder above) returns a map-entry value + 0x10;
//  that pointer is the list container, and every append in the binary goes
//  through ChunkListPushBack below:
//
//    obj+0x00  D -- the block descriptor.  ChunkListGrow requires
//                   D != 0 && D == *(obj); ChunkListRangePair then reads *D,
//                   the block header W, whose W+0x0C / W+0x10 words are the
//                   window's base and end (the range assert bounds).
//    obj+0x0C  first -- the window's base slot
//    obj+0x10  last  -- the write cursor (the next element's slot)
//    obj+0x14  end   -- one past the last writable slot
//
//  The window holds ((end - first) >> 2) DWORDs and `last` walks it forward
//  from `first`; a full window goes through the grow path.  The append
//  callers are CGameModePauseCtor (the 12 / 10 / 9 / 11 / 1 pause ids below),
//  the CGameModeUI ctor (sub_C2B4D0), the CGameModePhotoTaking ctor
//  (sub_138BCF0), the UI-object builder (sub_C2B4E0) and the two staged
//  builders sub_A14040 / sub_BFE020 -- only the pause one is implemented
//  here, so this list is the single live user.
// ================================================================

//  ChunkListReserve  (sub_1_6E69A0, 0x6E69B0 - 0x6E6BA0, 496 B) -- the window
//  grower (thiscall + retn 0x10; the descriptor, the write cursor, the element
//  count and the staged value on the stack): when the window already holds
//  room for `count` more elements it re-bases the live block in place (the
//  sub_1_6E6320 copy / sub_1_6E58D0 shift pair), otherwise it grows the
//  capacity to max(2 * count, count + n) past the 0x3FFFFFFF cap (the
//  ChunkListTooLongThrow length-error path -- now implemented, see its own
//  header above --), allocates through ChunkListAllocate, copies the
//  two element blocks with sub_1_6E6320 / sub_1_6E6090, frees the old block
//  and rewrites first / last / end.  [STUB] the body is left out -- its
//  transitive closure (sub_1_6E6320 / sub_1_6E58D0 /
//  sub_1_6E6090 / the 1-byte `retn` allocator and the unanalyzed
//  0x6E5D10 call target) is out of scope, and the grow path only ever runs
//  against the null container this build produces (see ChunkListPushBack),
//  so nothing observable is lost.
static void ChunkListReserve(void *obj, void *desc, void *write, unsigned int count, void **value)
{
    (void)obj; (void)desc; (void)write; (void)count; (void)value;
}

//  ChunkListRangePair  (sub_1_6E57B0, 0x6E57C0 - 0x6E5821, 97 B) -- publish the
//  {descriptor, position} pair (thiscall: the {D, base} pair in ECX, the count
//  and the out slot on the stack).  Asserts the descriptor is live and that
//  base + 4 * count lands inside the block window (**D -> +0x0C .. +0x10),
//  then writes {D, base + 4 * count} through the out slot and returns it.
//  A null descriptor takes the original's __invalid_parameter_noinfo path
//  (the F3InvalidParam no-op) and still asserts against the null page.
static void *ChunkListRangePair(void **pair, void **out, unsigned int count)
{
    char  *desc = (char *)pair[0];
    char  *pos  = (char *)pair[1];
    char  *hdr  = 0;

    if (desc != 0)
        hdr = *(char **)desc;
    else
        F3InvalidParam();

    pos = pos + 4 * (int)count;
    if ((unsigned int)pos > *(unsigned int *)(hdr + 0x10) ||
        (unsigned int)pos < *(unsigned int *)(hdr + 0x0C))
        F3InvalidParam();

    out[1] = (void *)pos;
    out[0] = (void *)desc;
    return out;
}

//  ChunkListGrow  (sub_1_6E6CD0, 0x6E6CE0 - 0x6E6D6E, 142 B) -- the grow path
//  of ChunkListPushBack (thiscall + retn 0x10: the out slot, the descriptor,
//  the write cursor and the staged value are the four stack args).  Reserves
//  room for one more element, re-reads the window base, re-asserts it against
//  the write cursor and publishes the {descriptor, new cursor} pair through
//  the out slot, which it also returns.  The element count handed to
//  ChunkListRangePair is only computed on the (unreachable for DWORD spans)
//  misaligned window path -- a 4-aligned window publishes count 0, exactly as
//  the original does.
static void *ChunkListGrow(void *obj, void **out, void *desc, void *write, void **value)
{
    char **p = (char **)obj;
    char  *first = p[3];                       // +0x0C
    char  *last  = p[4];                       // +0x10
    unsigned int count = 0;

    if (((unsigned int)(last - first)) & 0xFFFFFFFCu)     // (last - first) % 4 != 0
    {
        if ((unsigned int)first > (unsigned int)last)
            F3InvalidParam();
        if (desc == 0 || desc != *(void **)obj)
            F3InvalidParam();
        count = (unsigned int)(((int)write - (int)first) >> 2);
    }

    ChunkListReserve(obj, desc, write, 1u, value);

    first = p[3];                                         // re-read after the grow
    if ((unsigned int)first > (unsigned int)p[4])
        F3InvalidParam();

    {
        void *pair[2];
        pair[0] = *(void **)obj;
        pair[1] = (void *)first;
        ChunkListRangePair(pair, out, count);
    }
    return out;
}

//  ChunkListPushBack  (sub_1_6E6F50, 0x6E6F60 - 0x6E6FC8, 104 B) -- append one
//  DWORD to the bounded list (thiscall + retn 4: the container in ECX, the
//  value's address on the stack).  With room left it stores *a2 at the write
//  cursor and advances the cursor by one slot; when the window is full it
//  asserts the cursor is not behind the base and routes through
//  ChunkListGrow, returning that helper's out-slot address.
//
//  The EAX result is an artifact the callers all discard: the fast path
//  leaves `a2` there (the value pointer it just stored), or the capacity when
//  the cursor is null; the grow path returns the out slot.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  __invalid_parameter_noinfo -- the F3InvalidParam no-op here -- and to
//  ChunkListGrow).
static unsigned int ChunkListPushBack(void *obj, DWORD *a2)
{
    char **p     = (char **)obj;
    char  *first = p[3];                                 // +0x0C
    char  *last  = p[4];                                 // +0x10
    int    capacity;
    int    count;

    capacity = (first != 0) ? ((int)p[5] - (int)first) >> 2 : 0;   // +0x14
    count    = ((int)last - (int)first) >> 2;

    if ((unsigned int)count < (unsigned int)capacity)
    {
        unsigned int result = (unsigned int)capacity;
        if (last != 0)
        {
            *(DWORD *)last = *a2;
            result = (unsigned int)a2;                   // EAX = a2, as original
        }
        p[4] = last + 4;
        return result;
    }

    if ((unsigned int)first > (unsigned int)last)
        F3InvalidParam();

    {
        void *out[2];
        void *outSlot = out;                    // the original returns this scratch address
        ChunkListGrow(obj, out, *(void **)obj, last, (void **)a2);
        return (unsigned int)outSlot;
    }
}

// CGameModePauseCtor (sub_E5F9D0, 0xE5F9D0 - 0xE5FA95) -- the CGameModePause base ctor step:
// sets the CGameModeBase vftable, calls the sub-object installer (GameModeSubObjectInit),
// installs the CGameModePause vftable, zeros +0x24, allocates the +0x28
// sub-object (LHAlloc(4); the alloc's 4 bytes store &(this+0x28) on
// success, eax = 0 on failure, stored at +0x28), zeroes +0x34/+0x38/+0x3C,
// builds the +0x14 record via GameModePauseRecordBuild (sub_C0E820, now
// implemented) through the ChunkListPushBack append chain, and returns this.
// [NOT byte-identical] placement-dependent (relative E8 calls to
// GameModeSubObjectInit / LHAlloc / GameModePauseRecordBuild /
// ChunkListPushBack) and refs the high-VA vftables (0x1AEF7AC / 0x1B31D60,
// zeroed placeholders here).
static void *CGameModePauseCtor(void *obj)
{
    BYTE *p = (BYTE *)obj;

    *(DWORD *)p = (DWORD)g_CGameModeBaseVtable;

    GameModeSubObjectInit((char *)obj + 4);

    *(DWORD *)p = (DWORD)g_CGameModePauseVtable;

    *(DWORD *)(p + 0x24) = 0;

    DWORD *block = (DWORD *)LHAlloc(4);
    if (block != 0)
        block[0] = (DWORD)(p + 0x28);
    DWORD subObj = (block != 0) ? (DWORD)block : 0;

    *(DWORD *)(p + 0x28) = subObj;

    *(DWORD *)(p + 0x34) = 0;
    *(DWORD *)(p + 0x38) = 0;
    *(DWORD *)(p + 0x3C) = 0;

    void *record = GameModePauseRecordBuild(obj, 1);

    // sub_1_6E6F50 x5 -- the five pause-id appends (12 / 10 / 9 / 11 / 1)
    // through ChunkListPushBack.  The record builder now hands back the real
    // key-1 chunk list, so the appends run against a live (empty) container:
    // the first push takes ChunkListPushBack's grow path, whose window grower
    // ChunkListReserve is still a [STUB], so the five values stay unwritten
    // exactly as before -- the container words themselves are now real.
    {
        DWORD v7 = 12; ChunkListPushBack(record, &v7);
        v7 = 10;      ChunkListPushBack(record, &v7);
        v7 = 9;       ChunkListPushBack(record, &v7);
        v7 = 11;      ChunkListPushBack(record, &v7);
        v7 = 1;       ChunkListPushBack(record, &v7);
    }

    return obj;
}


// sub_6E4720 (0x6E4720 - 0x6E4739) -- the pause-debug instance ctor step:
// calls the CGameModePause base ctor (CGameModePauseCtor), leaves +0x40 / +0x41
// zeroed, installs the CGameModePauseDebug vftable, and returns this (obj).
// [NOT byte-identical] placement-dependent (relative E8 call to the
// CGameModePause base ctor) and refs the high-VA CGameModePauseDebug
// vftable (0x1AF2C00, an opaque marker placeholder here).
// Non-static: gamemain_gui.cpp externs it for NetClientWaitForPause's
// PauseDebugInstallInstance (sub_674440) install step.
extern void *PauseDebugCtor(void *obj)
{
    CGameModePauseCtor(obj);
    ((char *)obj)[0x40] = 0;
    ((char *)obj)[0x41] = 0;
    *(DWORD *)obj = (DWORD)g_CGameModePauseDebugVtable;
    return obj;
}


// [BYTE-IDENTICAL]  PauseDebugRelease  (0x61E040 - 0x61E051)  -- the thunk's
// release fn: when the SEH block's arg is non-null, dispatch the object's
// deleting destructor (vtable[0](obj, 1)).
//
// The pause-debug thunk-record writer (PauseDebugThunk) registers this as the
// SEH block's handler; the block is released by PauseDebugThunkRelease. The
// original is a cdecl 1-arg function with no absolute refs or relative calls,
// so it emits the original 17 bytes exactly.
static __declspec(naked) int PauseDebugRelease(int)
{
    __asm {
        mov    ecx, [esp+4]
        test   ecx, ecx
        jz     short f3_pd_done
        mov    eax, [ecx]
        mov    edx, [eax]
        push   1
        call   edx
    f3_pd_done:
        retn
    }
}


// sub_61FEC0 (0x61FEC0 - 0x61FF0B) -- the 12-byte thunk-record writer:
// *this = a2; when a2 != 0, allocate the {1, releaseFn, a2} block and store
// it at *(this+4); otherwise leave *(this+4) = 0.  Returns this.
extern DWORD *PauseDebugThunk(DWORD *obj, int a2)
{
    *obj = (DWORD)a2;
    if (a2 == 0)
    {
        obj[1] = 0;
        return obj;
    }
    DWORD *v3 = (DWORD *)LHAlloc(12);
    if (v3 != 0)
    {
        DWORD v4 = *obj;
        v3[0] = 1;
        v3[1] = (DWORD)(int (*)(int))PauseDebugRelease;  // PauseDebugRelease: cdecl, 1 stack arg
        v3[2] = v4;
        obj[1] = (DWORD)v3;
    }
    else
    {
        obj[1] = 0;
    }
    return obj;
}


// sub_6E4220 (0x6E4220 - 0x6E4332) -- the entity instance list-size increment.
// [NOT byte-identical] placement-dependent (relative E8 calls down the
// std::logic_error / std::length_error throw chain and the dword_1DDCFC8
// exception hook).  Thiscall + retn 4: ECX = the entity instance (this), the
// stack arg is the amount n.  If 0x1FFFFFFF - *(obj + 0x18) < n (unsigned) it
// builds and throws std::length_error("list<T> too long") (invoking the
// non-NULL callback at dword_1DDCFC8 first); otherwise *(obj + 0x18) += n and
// returns n.  The caller discards the result.
static int EntityInstanceSizeAdd(DWORD *obj, int n)
{
    unsigned *size = (unsigned *)((char *)obj + 0x18);
    if (0x1FFFFFFFu - *size < (unsigned)n)
    {
        std::length_error err("list<T> too long");
        if (g_dword_1DDCFC8 != 0)
            g_dword_1DDCFC8(&err);
        throw err;
    }
    *size += (unsigned)n;
    return n;
}


// sub_6E3E20 (0x6E3E20 - 0x6E3E60) -- the entity instance sub-object
// validator.  [NOT byte-identical] placement-dependent (relative E8 calls to
// __invalid_parameter_noinfo) so C++ reimplementation.  Thiscall + plain retn;
// ECX = the entity instance (this).  Reads *(this) as v1 (the sub-instance
// pointer) and *(this + 0x14) as v2 (the guard word slot), validates the
// chain, and returns v3 + 8 where v3 = *(v2 + 4) (the 3rd slot of the
// sub-object at v2).  The twin checks (the guard word compared against the
// *v1's +0x14 slot, then against the re-derefed v1) are preserved verbatim.
static DWORD EntityInstanceSubPtr(DWORD *obj)
{
    DWORD v1 = *(DWORD *)obj;
    if (v1 == 0)
    {
        F3InvalidParam();
        return 0;   // original: __invalid_parameter_noinfo (no return)
    }
    DWORD v2 = *(DWORD *)((char *)obj + 0x14);
    DWORD v3 = *(DWORD *)(v2 + 4);
    DWORD v4 = *(DWORD *)v1;              // ESI != 0 here (checked above)
    if (v3 == *(DWORD *)(v4 + 0x14))
        F3InvalidParam();
    v1 = *(DWORD *)v1;                    // re-deref (same value as v4)
    if (v3 == *(DWORD *)(v1 + 0x14))
        F3InvalidParam();
    return (DWORD)(v3 + 8);
}


// sub_6E4370 (0x6E4370 - 0x6E43D6) -- the entity instance release-block writer.
// [NOT byte-identical] placement-dependent (relative E8 calls to LHAlloc /
// InterlockedIncrement and the helper EntityInstanceSizeAdd) so C++
// reimplementation.  __stdcall + retn 0Ch (the caller pushes a1/a2/a3);
// ECX = the entity instance (the object whose +0x18 counter is bumped
// below): a1 = *(this) is unused, a2 = *(this + 0x14) (the guard slot) is
// the second stack arg, a3 = the caller's thunk-local is the third.  Builds
// the 16-byte release block
// {a2, old_sub_object_ptr, *a3, a3[1]}, increments the refcount of
// a3[1] (the thunk block) when non-zero, bumps the entity's list size (this
// object +0x18, via EntityInstanceSizeAdd), stores the block at *(a2 + 4)
// (overwriting the old sub-object pointer), writes the block at *(old_
// sub_object_ptr), and returns the old sub-object pointer.
static DWORD *EntityInstanceReleaseBlock(DWORD *obj, DWORD *local)
{
    DWORD a2 = obj[5];
    DWORD v3 = *(DWORD *)(a2 + 4);
    DWORD *v4 = (DWORD *)LHAlloc(16);
    if (v4 != 0)
        v4[0] = a2;
    if (v4 != (DWORD *)-4)
        v4[1] = v3;
    if (v4 != (DWORD *)-8)
    {
        v4[2] = *local;
        v4[3] = local[1];
        if (local[1] != 0)
            InterlockedIncrement((volatile LONG *)local[1]);
    }
    EntityInstanceSizeAdd(obj, 1);
    *(DWORD *)(a2 + 4) = (DWORD)v4;
    *(DWORD *)v3 = (DWORD)v4;
    return (DWORD *)v3;
}


// sub_6E32C0 (0x6E32C0 - 0x6E32FC) -- the entity-instance teardown.
// [NOT byte-identical] placement-dependent (relative E8 calls down the
// entity-instance chain) so C++ reimplementation.  Thiscall + retn 4:
// ECX = the entity instance (this), a2 = the caller's thunk-local (the
// pause-debug release record).  When *(this + 0x18) != 0, validate the
// entity chain through EntityInstanceSubPtr and tail-call the vtable slot 8
// (offset 32) of the sub-instance view at v3 (the returned sub-object pointer
// + 8): ecx = *(v3), eax = *(ecx), call *(eax + 0x20).  Then, unconditionally,
// builds the release block through EntityInstanceReleaseBlock (the guard
// slot + the refcount bump + the list-size bump), and tail-calls the
// vtable slot 5 (offset 0x14) of the thunk-local's object (local[0]) with
// local[0] as the this argument -- the return value of that dispatch is the
// function's return.  [STUB] the callers (pause-debug teardown) are dead in
// this build (the worker callback is never invoked), so this is exercised
// only when the worker setters are wired up.
extern int EntityInstanceTeardown(DWORD *obj, DWORD *local)
{
    DWORD *P = (DWORD *)obj[1];
    if (P[6] != 0)
    {
        DWORD v3 = (DWORD)EntityInstanceSubPtr(P);
        DWORD ecx = *(DWORD *)v3;
        DWORD eax = *(DWORD *)ecx;
        void (*vtable8)(DWORD) = (void (*)(DWORD))(*(DWORD *)(eax + 0x20));
        vtable8(ecx);
    }
    EntityInstanceReleaseBlock(P, local);   // result discarded by the original
    DWORD ecx2 = local[0];
    DWORD eax2 = *(DWORD *)ecx2;
    int (*vtable5)(DWORD) = (int (*)(DWORD))(*(DWORD *)(eax2 + 0x14));
    return (int)vtable5(ecx2);
}


//  PauseDebugThunkRelease  (0x61FF10 - 0x61FF4C)  -- the thunk-record release
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  InterlockedDecrement IAT slot (0x01AD52FC) and to LHFree (0x1A032C0),
//  plus the thiscall-with-ECX-param shape).
//
//  long PauseDebugThunkRelease(void **pair)  (pair = the {object, block} local;
//  thiscall, this in ECX; plain retn)
//
//  The release side of the pause-debug thunk record (PauseDebugThunk): read
//  the 12-byte block at *(this + 1); when non-null, InterlockedDecrement the
//  block's refcount; at zero, invoke the block's release fn (PauseDebugRelease:
//  cdecl, 1 stack arg, handler(arg)) and LHFree the block.  Then zero both
//  words of the local and return the decrement result (the LHFree tail-call is
//  void in this build, so the result stays the zero-decrement result, not a
//  garbage free-member return value).
extern DWORD PauseDebugThunkRelease(DWORD *obj)
{
    DWORD result;

    result = obj[1];
    if (result != 0)
    {
        result = (DWORD)InterlockedDecrement((volatile LONG *)result);
        if (result == 0)
        {
            DWORD *block = (DWORD *)obj[1];
            ((int (*)(int))block[1])(block[2]);   // PauseDebugRelease(context): vtable[0](context, 1)
            LHFree(block);   // [STUB] LHFree is void in this build; the original returns its result
        }
    }
    obj[0] = 0;
    obj[1] = 0;
    return result;
}


// j_GetNetManager_1 (0x673C30 - 0x673C38) -- thiscall thunk: returns GetNetManager().
static void *j_GetNetManager_1(void *obj) { (void)obj; return GetNetManager(); }


// ===========================================================================
//  Multi-player pause worker-callback cluster (the SECOND VM-state-driven
//  worker callback, registered on the worker at +0x260 via SetMultiplayerPauseOnVMState).
//
//  SubObjSlot4 (sub_658E40) / VmCoreSlot1C (sub_673E80) / VmCoreSlot40
//  (sub_673F80) are the 7-byte thiscall slot getters the multi-player pause
//  flow drives; SubObjSlotGetRelease (sub_6BCB80) / ListEntryGetRelease
//  (sub_BBE910) are the shared-node resolve/release helpers (both release
//  the slot's shared node via PauseDebugSharedNodeRelease when the stored
//  value is null); SubObjListMatch (sub_6B6EC0) walks the 12-byte entry list
//  and returns the first word of the entry whose resolved view matches;
//  NetHeldGate (sub_683770) is the net-manager held gate; NetManagerHeld
//  (sub_6A87A0) is its thunk; NetManagerTeardown (sub_6A66D0) is the
//  net-manager teardown/cleanup step; EntityInstanceRelease (sub_6E2F20) is
//  the entity-instance release thunk (the entity-instance record-list release
//  chain, implemented below); NetOtherPlayerUIPause (sub_684710) is the "other player looking
//  at UI" pause-send handler; NetClientWaitForPause (sub_6AEE30) is the
//  multi-player pause wait handler -- implemented in gamemain_gui.cpp as the
//  exported NetClientWaitForPause (that module owns the pause-box cluster the
//  handler drives), declared in gamemain_internal.h.
// ===========================================================================

// sub_673E80 (0x673E80 - 0x673E87) -- the +0x1C slot of the VM core's +0x0C
// sub-object (thiscall): *(*(this + 0x0C) + 0x1C).  Plain C++ (the same
// 7-byte thiscall shape as VMEntityOfCore / NetManagerSlot10 elsewhere in
// this file).
static int VmCoreSlot1C(int core)
{
    return (int)*(DWORD *)(*(DWORD *)(core + 0x0C) + 0x1C);
}


// sub_658E40 (0x658E40 - 0x658E47) -- the +4 slot of the object at (this + 4)
// (thiscall): *(*(this + 4) + 4).
static int SubObjSlot4(int obj)
{
    return (int)*(DWORD *)(*(DWORD *)(obj + 4) + 4);
}


// sub_673F80 (0x673F80 - 0x673F87) -- the +0x40 slot of the VM core's +0x0C
// sub-object (thiscall): *(*(this + 0x0C) + 0x40).
static int VmCoreSlot40(int core)
{
    return (int)*(DWORD *)(*(DWORD *)(core + 0x0C) + 0x40);
}


// sub_683770 (0x683770 - 0x68378E) -- the net-manager held gate (thiscall):
// 1 when (byte at +0x3C set AND byte at +0x3E set) OR (dword at +0x94 set),
// 0 otherwise.  [NOT byte-identical] C++ reimplementation (the original's
// three-branch CMP/JZ/JNZ byte layout is not reproduced); the project's
// established convention for this shape.
static int NetHeldGate(int obj)
{
    BYTE *b = (BYTE *)obj;
    if (b[0x3C] != 0 && b[0x3E] != 0)
        return 1;
    if (*(DWORD *)(b + 0x94) != 0)
        return 1;
    return 0;
}


// sub_6A87A0 (0x6A87A0 - 0x6A87B3) -- the net-manager held gate thunk:
// GetNetManager() -> NetManagerSlot10 -> sub_683770 (the held gate).
// [NOT byte-identical] placement-dependent (relative E8 calls throughout).
int NetManagerHeld(void)   // non-static: gamemain_gui.cpp extern
{
    void *nm = GetNetManager();
    if (nm == 0)
        return 0;
    return NetHeldGate(NetManagerSlot10(nm));
}


// sub_6A66D0 (0x6A66D0 - 0x6A67B2) -- the net-manager teardown/cleanup step
// (thiscall): the one-time teardown install (the unk_1DBE470 cluster + the
// CNetLiveSystem one-time ctor + atexit thunk -- both documented no-op
// stubs in this build), the net-manager's ~19 sub-object releases (all
// documented no-op stubs), then the *(this + 0x4C) &= sub_6A87A0() AND-mask
// and the gate result.  [NOT byte-identical] placement-dependent
// (relative E8 calls throughout) -- C++ reimplementation.
static int NetManagerTeardown(void *obj)
{
    int v = NetManagerHeld();
    if (obj != 0)
    {
        unsigned char *p = (unsigned char *)((char *)obj + 0x4C);
        *p = (unsigned char)(*p & (unsigned char)v);
    }
    return v;
}


// ===========================================================================
//  The entity-instance record list -- the erase / pop-front / by-id release
//  side of the container the entity's +4 slot points at (the same object
//  EntityInstanceSubPtr / EntityInstanceReleaseBlock / EntityInstanceTeardown
//  above drive).  It carries a circular doubly-linked list of 16-byte records
//  embedded at +0x14:
//
//      owner + 0x14 : the list sentinel (sentinel[0] = the LAST record,
//                     sentinel[4] = the FIRST record, both the sentinel itself
//                     while the list is empty)
//      owner + 0x18 : the record count (the word EntityInstanceSizeAdd bumps)
//      record       : { +0x00 prev, +0x04 next, +0x08 object,
//                       +0x0C refcount block }
//
//  EntityInstanceSubPtr (above) is the read side of this list: it returns
//  &record[0x08] of the FIRST record (sentinel[4]), which is why the +8 / +0xC
//  words of that record are the {object, refcount block} pair the thunk-record
//  helpers carry around.
// ===========================================================================


// sub_6E4030 (0x6E4030 - 0x6E40EB, 187 B) -- the entity-instance record erase.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// __invalid_parameter_noinfo / LHFree and to the InterlockedDecrement IAT
// slot) so C++ reimplementation.  Thiscall + `retn 0Ch` (three stack args):
// ECX = the list owner, a2 = the caller's 8-byte out pair, a3 = the owner's
// +0 slot, a4 = the record to detach.
//
//  Guards a3 != 0 and then a4 != *(*(a3) + 0x14) (the original's two
// __invalid_parameter_noinfo asserts, the second one reading +0x14 off a null
// a3 on the null path).  Unless a4 IS the sentinel (owner + 0x14), unlinks it
// (a4[4][0] = a4[0]; a4[0][4] = a4[4]), drops the record's refcount block
// (InterlockedDecrement; at zero the block's release fn -- cdecl, 1 stack arg,
// (block[1])(block[2]) -- then LHFree the block), zeroes the record's +0x08 /
// +0x0C words, LHFree's the record itself and decrements the owner's +0x18
// count.  Either way the out pair is written {owner[0], the record's saved +0x00
// word} (the prev pointer, read before the unlink) and the pair pointer is
// returned; both call sites discard it.
static DWORD *EntityInstanceNodeErase(DWORD *obj, DWORD *out, DWORD a3, DWORD node)
{
    DWORD prevSaved = *(DWORD *)node;

    if (a3 == 0)
    {
        F3InvalidParam();
    }
    else if (node == *(DWORD *)(*(DWORD *)a3 + 0x14))
    {
        F3InvalidParam();
    }
    if (node != obj[5])
    {
        DWORD prev = *(DWORD *)node;
        DWORD next = *(DWORD *)(node + 4);
        *(DWORD *)next = prev;              // a4[4][0] = a4[0]
        *(DWORD *)(prev + 4) = next;        // a4[0][4] = a4[4]
        if (*(DWORD *)(node + 0xC) != 0)
        {
            if (InterlockedDecrement((volatile LONG *)(*(DWORD *)(node + 0xC))) == 0)
            {
                DWORD block = *(DWORD *)(node + 0xC);
                ((int (*)(int))(*(DWORD *)(block + 4)))(*(DWORD *)(block + 8));
                LHFree((void *)block);
            }
        }
        *(DWORD *)(node + 8) = 0;
        *(DWORD *)(node + 0xC) = 0;
        LHFree((void *)node);
        --obj[6];
    }
    out[0] = 0;
    out[1] = prevSaved;
    out[0] = obj[0];
    return out;
}


// sub_6E41B0 (0x6E41B0 - 0x6E41F2, 66 B) -- the entity-instance pop-front.
// [NOT byte-identical] placement-dependent (the relative E8 calls to
// __invalid_parameter_noinfo and to EntityInstanceNodeErase) so C++
// reimplementation.  Thiscall + plain `retn`: ECX = the list owner.  Reads the
// owner's +0 slot (a3) and the sentinel's +4 word (the FIRST record, a4), runs
// the same two asserts, then erases that record through
// EntityInstanceNodeErase with a throwaway out pair (the original leaves its
// 8-byte local dead).
static void EntityInstanceFrontPop(DWORD *obj)
{
    DWORD a3 = obj[0];
    DWORD node = *(DWORD *)(obj[5] + 4);   // the FIRST record
    DWORD out[2];

    if (a3 == 0)
    {
        F3InvalidParam();
    }
    else if (node == *(DWORD *)(*(DWORD *)a3 + 0x14))
    {
        F3InvalidParam();
    }
    EntityInstanceNodeErase(obj, out, a3, node);   // out discarded by the original
}


// sub_6E2DE0 (0x6E2DE0 - 0x6E2F11, 305 B) -- the entity-instance by-id release.
// [NOT byte-identical] placement-dependent (the `__security_cookie` prologue,
// the relative E8/E9 calls down the entity-instance chain and the
// InterlockedIncrement IAT slot) so C++ reimplementation.  Thiscall + `retn 4`:
// ECX = the list owner, a2 = the id on the stack (the force/instance id the
// callers pass).
//
//  1. When the owner's +0x18 count is clear, return at once.
//  2. Read the FIRST record's {object, refcount block} pair through
//     EntityInstanceSubPtr and dispatch the object's vtable slot 1 (offset 4):
//     when the id it reports equals a2, that is the front record -- take the
//     pair again, addref its block, pop the front record
//     (EntityInstanceFrontPop), release the object through its vtable slot 8
//     (offset 0x20), and -- while the count is still non-zero -- release the
//     NEW front object through its vtable slot 5 (offset 0x14); finally drop
//     the pair through PauseDebugThunkRelease.
//  3. Otherwise walk the record list (from the sentinel's +4 word, +4 per step)
//     comparing each record's object vtable slot 1 against a2, erasing the
//     match through EntityInstanceNodeErase, and stopping (without erasing)
//     once the walk reaches the sentinel's +0 word (the LAST record).  The
//     original expands the same "record != *(*(owner+0) + 0x14)" iterator guard
//     twice per step and re-checks the owner's +0 slot before each advance; all
//     three are preserved.
static void EntityInstanceReleaseById(DWORD *obj, int a2)
{
    if (obj[6] == 0)
        return;

    DWORD slot = EntityInstanceSubPtr(obj);          // &first_record[0x08]
    DWORD object = *(DWORD *)slot;
    int (*frontId)(DWORD) = (int (*)(DWORD))(*(DWORD *)(*(DWORD *)object + 4));   // vt[1]

    if (frontId(object) == a2)
    {
        DWORD pair[2];

        slot = EntityInstanceSubPtr(obj);
        object = *(DWORD *)slot;
        pair[0] = object;
        pair[1] = *(DWORD *)(slot + 4);
        if (pair[1] != 0)
            InterlockedIncrement((volatile LONG *)pair[1]);
        EntityInstanceFrontPop(obj);
        {
            DWORD o = object;
            void (*release)(DWORD) = (void (*)(DWORD))(*(DWORD *)(*(DWORD *)o + 0x20));   // vt[8]
            release(o);
        }
        if (obj[6] != 0)
        {
            DWORD o2;
            void (*release5)(DWORD);

            o2 = *(DWORD *)EntityInstanceSubPtr(obj);
            release5 = (void (*)(DWORD))(*(DWORD *)(*(DWORD *)o2 + 0x14));               // vt[5]
            release5(o2);
        }
        PauseDebugThunkRelease(pair);
        return;
    }

    {
        DWORD cur = obj[0];                          // the owner's +0 slot (ESI)
        DWORD node = obj[5];                         // the sentinel (EBX)

        for (;;)
        {
            DWORD rec;
            int (*recId)(DWORD);
            DWORD last;

            if (cur == 0)
                F3InvalidParam();
            node = *(DWORD *)(node + 4);             // the next record (+4)
            if (cur != 0 && node == *(DWORD *)(*(DWORD *)cur + 0x14))
                F3InvalidParam();
            if (cur != 0 && node == *(DWORD *)(*(DWORD *)cur + 0x14))
                F3InvalidParam();
            rec = *(DWORD *)(node + 8);              // the record's object (+8)
            recId = (int (*)(DWORD))(*(DWORD *)(*(DWORD *)rec + 4));   // vt[1]
            if (recId(rec) == a2)
            {
                DWORD out[2];
                EntityInstanceNodeErase(obj, out, cur, node);
                return;
            }
            last = *(DWORD *)obj[5];                 // the sentinel's +0 word (the LAST record)
            if (cur == 0 || cur != obj[0])
                F3InvalidParam();
            if (node == last)
                return;                              // walked the whole list: no match
        }
    }
}


// sub_6E2F20 (0x6E2F20 - 0x6E2F28, 8 B) -- the entity-instance release thunk
// (thiscall + tail jmp): the original body is `mov ecx,[ecx+4]; jmp sub_6E2DE0`
// -- the entity's +4 slot (the record-list owner, the same object
// EntityInstanceTeardown reads as obj[1]) plus the caller's id arg, tail-fed to
// EntityInstanceReleaseById.
// [NOT byte-identical] the 8-byte body is a plain `mov` + `E9` tail jmp to the
// 0x6E2DE0 body, which is itself a placement-dependent reimplementation, so the
// thunk is expressed as a direct call instead.
// Exported to the module (gamemain_internal.h): GuiInputManagerFlush
// (sub_BB15D0, engine/gamemain_gui.cpp) runs the same thunk over the live VM
// entity with the force flag 1, and MultiplayerPauseOnVMState (this file) over
// the entity on the pause-debug release path.
void EntityInstanceRelease(void *obj, int a2)
{
    EntityInstanceReleaseById((DWORD *)((DWORD *)obj)[1], a2);
}


// sub_6BCB80 (0x6BCB80 - 0x6BCBA0) -- the +0xEC slot resolve/release
// (thiscall): v1 = *(this + 0xEC); if v1 != 0, return *v1 when the
// pointed-to block is live, else release the shared node at this + 0xE8 and
// return 0.  [NOT byte-identical] placement-dependent (the relative E8 call
// to PauseDebugSharedNodeRelease).
static int SubObjSlotGetRelease(int obj)
{
    DWORD v1 = *(DWORD *)(obj + 0xEC);
    if (v1 != 0)
    {
        if (*(DWORD *)v1 != 0)
            return *(DWORD *)v1;
        PauseDebugSharedNodeRelease((DWORD *)(obj + 0xE8));
    }
    return 0;
}


// sub_BBE910 (0xBBE910 - 0xBBE92A) -- the +0x10 slot resolve/release
// (thiscall): the same shape with the +0x10 / +0x0C pair.  [NOT
// byte-identical] placement-dependent (the relative E8 call to
// PauseDebugSharedNodeRelease).
static int ListEntryGetRelease(int obj)
{
    DWORD v1 = *(DWORD *)(obj + 0x10);
    if (v1 != 0)
    {
        if (*(DWORD *)v1 != 0)
            return *(DWORD *)v1;
        PauseDebugSharedNodeRelease((DWORD *)(obj + 0x0C));
    }
    return 0;
}


// sub_6B6EC0 (0x6B6EC0 - 0x6B6F5A) -- the shared-node list match step
// (thiscall): walk the 12-byte entries in the {*(this + 0x0C) .. *(this + 0x10)}
// list; for each entry whose resolved shared-node view (via sub_BBE910) is
// non-null, carries the +0xAC flag bit 1, and matches the compare object's
// +0x18 shape (PauseDebugCompare), write the entry's first word to *out and
// return 1.  Otherwise return 0.  [NOT byte-identical] placement-dependent
// (relative E8 calls to sub_BBE910 / PauseDebugCompare).
static int SubObjListMatch(int obj, DWORD compareObj, DWORD *out)
{
    DWORD start = *(DWORD *)(obj + 0x0C);
    DWORD end = *(DWORD *)(obj + 0x10);
    int count = (int)((end - start) / 12);
    if (count == 0)
        return 0;
    int v4 = 0;
    int i = 0;
    for (;;)
    {
        DWORD v6 = ListEntryGetRelease(*(DWORD *)(start + i + 4));
        if (v6 != 0 && (*(unsigned char *)(v6 + 172) & 2) != 0 &&
            PauseDebugCompare((const DWORD *)(v6 + 24), (const DWORD *)(compareObj + 24)))
        {
            *out = *(DWORD *)(start + 12 * v4);
            return 1;
        }
        if (++v4 >= count)
            return 0;
        i += 12;
    }
}


// ============================================================
//  sub_673ED0 / sub_658EE0 / sub_658F20 / sub_9F6DF0  -- the small thiscall
//  field readers the "other player looking at UI" teardown drives.
//  Each is a 7-byte thiscall field read (no calls, no jumps):
//  sub_673ED0 reads the +0x24 slot of the VM core's +0x0C sub-object
//  (*(*(this + 0x0C) + 0x24)); sub_658EE0 reads the +0x1C slot of the
//  sub-object at (this + 4); sub_658F20 reads the +0x24 slot of the same
//  sub-object; sub_9F6DF0 reads the +0x1364 field minus one.  [NOT
//  byte-identical] placement-dependent reimplementation.
// ============================================================
static int VmCoreSlot0x24(int core)
{
    if (core == 0) return 0;
    return (int)*(DWORD *)(*(DWORD *)(core + 0x0C) + 0x24);
}

static int SubObjSlot1C(int obj)
{
    if (obj == 0) return 0;
    return (int)*(DWORD *)(*(DWORD *)(obj + 4) + 0x1C);
}

static int SubObjSlot0x24(int obj)
{
    if (obj == 0) return 0;
    return (int)*(DWORD *)(*(DWORD *)(obj + 4) + 0x24);
}

static int PausedFieldMinusOne(int obj)
{
    if (obj == 0) return 0;
    return (int)*(DWORD *)(obj + 0x1364) - 1;
}

//  sub_9EE3E0 / sub_9EE420 (0x9EE3E0 - 0x9EE418 / 0x9EE420 - 0x9EE458) --
//  the two VM-state-driven field readers the teardown uses to fill the
//  +0x114 / +0x15C integer fields.  Both share one body shape (56 bytes):
//  read v1 = *(this + 4) (only passed to the vtable dispatch), read
//  KoreGetVMCore(), dispatch the VM core's vtable slot 6, and -- per the
//  original's `if (vt6 != 0) return sub_9EE270(...)` (sub_9EE3E0) /
//  `if (vt6 == 0) return sub_9EE270(...)` (sub_9EE420) -- either take the
//  switch-guarded path or, when the VM state byte is live, return
//  VmCoreSlot1C(KoreGetVMCore()).  Both are now implemented in
//  gamemain_gui.cpp as the exported VmCoreField1CWhenSlot6 /
//  VmCoreField1CWhenNoSlot6 (declared in gamemain_internal.h), with the
//  switch-guarded reader SwitchedVmCoreSlot1C (sub_9EE270 -- the
//  VmCoreSwitchEnter-guarded +0x1C field read) implemented there too; the
//  local combined VmCoreSlot9EE3E0Or420 copy (whose sub_9EE270 path was a
//  [STUB] -> 0) is gone -- the call sites run the exported pair directly.
//  (In this build the core is absent and the slot-6 stub is always 0, so
//  both readers resolve to the same VMStateByte-gated direct read.)

//  sub_C2B4E0 (0xC2B4E0 - 0xC2B4F1) -- the pause-debug UI-object ctor
//  (thiscall).  [STUB] the real ctor walks GameModeSubObjectInit (the base
//  sub-object installer) + GameModePauseRecordBuild (sub_C0E820, now
//  implemented) / ChunkListPushBack x4 (the per-list slot construction) --
//  only the sub-object installer is implemented here, so the record build is
//  still out of this stub's scope.  The observable effects
//  are the vftable store, the
//  zeroing of +0x24 / +0x28 / +0x2C and the +0x30 "armed" byte = 1, which
//  are reproduced verbatim.
// The placeholder vtable's slot 0 (the deleting destructor) -- a no-op so the
// PauseDebugRelease dispatch through it is harmless when the block is actually
// released (only when the VM is absent and the teardown was skipped, since the
// original's teardown path keeps the block refcount at 1 and leaks it instead).
static void __cdecl PauseDebugUIDeletingDtor(int freeIt) { (void)freeIt; }
static void *g_PauseDebugUIVtable[8] = { (void *)PauseDebugUIDeletingDtor, 0, 0, 0, 0, 0, 0, 0 };

extern DWORD PauseDebugUICtor(DWORD *obj)
{
    *obj = (DWORD)g_PauseDebugUIVtable;
    *(DWORD *)((char *)obj + 36) = 0;
    *(BYTE *)((char *)obj + 40) = 0;
    *(DWORD *)((char *)obj + 44) = 0;
    *(BYTE *)((char *)obj + 48) = 1;
    return (DWORD)obj;
}

//  sub_1_C2B080 (0xC2B090 - 0xC2B095) -- the pause-debug UI object's +0x30
//  flag clear (thiscall, 5 bytes: `mov byte ptr [ecx+30h], 0; retn`).  The
//  ctor above stamps +0x30 = 1; NetOtherPlayerUIPause's second (switch-
//  guarded) teardown block clears it on the freshly built object before
//  recording it through PauseDebugThunk.
//  [STUB-lite] the original stores through ECX unconditionally (so a null
//  LHAlloc result would write to image-low address 0x30); the null guard is
//  kept here because the object pointer is a plain DWORD in this module.
static void PauseDebugUIFlag30Clear(DWORD *obj)
{
    if (obj == 0)
        return;
    *(BYTE *)((char *)obj + 48) = 0;
}

//  sub_B73320 (0xB73320 - 0xB73353, thiscall + retn 4) -- fill the slot with the CNetLiveSystem's
//  +0x2D1 text (when the +0x3A0 dword flag is set) or the empty string.
//  [STUB-lite] the flag/text read is faithful (against the live CNetLiveSystem
//  global); the slot is stored via the implemented SetSharedSlot.
static F3SharedBuffer **LiveSystemTextSlot(F3SharedBuffer **slot)
{
    if (*(DWORD *)(g_CNetLiveSystem + 0x3A0) != 0)
        SetSharedSlot(slot, (const char *)(g_CNetLiveSystem + 0x2D1), -1);
    else
        SetSharedSlot(slot, "", -1);
    return slot;
}

//  sub_684710 (0x684710 - 0x68499E) -- the "other player looking at UI"
//  pause-send handler (thiscall + retn 4): set *(this + 0x98) = 1 and clear
//  *(this + 0x16A); when the +0x11C counter is clear, run the shared-string
//  build + pause teardown, then increment the counter.
//  [NOT byte-identical] placement-dependent (relative E8 calls + high-VA
//  refs) -- C++ reimplementation.
//
//  The teardown body (the pause-UI object build + the pause-debug thunk
//  record + the entity-instance teardown + the thunk-block release + the
//  paused-state text build + the CNetLiveSystem install + the wide-slot
//  publish + the two VM-state fields) is implemented against the real
//  helpers where they exist: PauseDebugThunk / PauseDebugThunkRelease /
//  EntityInstanceTeardown / VmCoreField2C_1 / BankMessageWideResolve
//  (sub_7D65B0) / SetSlotWide (sub_1A00310) / WideSlotReplaceAll (sub_1A00810)
//  / SharedSlotToWide / AssignSharedSlotWide / ReleaseSharedSlot(Wide) /
//  SetSharedSlot / the VmCoreSwitchGuardInit + VmCoreSwitchEnter +
//  VmCoreSwitchLeave guard (sub_9EDDA0 / sub_9EDDB0 / sub_9EDE10) /
//  PauseDebugUIFlag30Clear (sub_1_C2B080) / the CNetLiveSystem install /
//  LiveSystemTextSlot (sub_B73320).  The remaining sub-steps are documented
//  [STUB]s: the "Global Layer"/"Level Layer" teardown step sub_AB54F0 and
//  the NUI pause-box attach sub_1_BBD2E0 (both results discarded).  In this
//  build the pause handler is never invoked (the multi-player pause worker
//  callback is dead code) and the VM core is absent, so the teardown's
//  entity-instance steps are skipped via null-guards -- the observable byte
//  writes (+0x98 / +0x16A / +0x114 / +0x15C / +0x118) and the counter
//  increment are preserved.
static int NetOtherPlayerUIPause(int obj, int a2)
{
    BYTE *o = (BYTE *)obj;
    if (o == 0)
        return 0;

    *(BYTE *)(o + 0x98) = 1;
    *(BYTE *)(o + 0x16A) = 0;

    DWORD count = *(DWORD *)(o + 0x11C);
    if (count != 0)
    {
        *(DWORD *)(o + 0x11C) = count + 1;
        return 0;
    }

    // ---- the teardown body (counter == 0) ------------------------------
    //  the original's three stack slots: var_10 = the {object, release block}
    //  thunk record, var_14 = the wide out slot, var_8 = the switch-guard
    //  saved-core word (reused as the text slot once VmCoreSwitchLeave has
    //  run and before SetSharedSlot writes into it).
    DWORD thunkPair[2] = { 0, 0 };      // var_10: the {obj, release block} pair
    F3SharedBuffer *outWideSlot = 0;    // var_14: the wide out slot
    F3SharedBuffer *textSlot = 0;       // var_8:  guard word, then the text slot
    int core;

    // ---- the first, unconditional pause-debug teardown block -----------
    // the pause-debug UI-object build (sub_C2B4E0 -- the "other player looking
    // at UI" UI object whose vtable slot 5 the entity teardown dispatches).
    DWORD *ui = (DWORD *)LHAlloc(52);
    DWORD uiObj = 0;
    if (ui != 0)
        uiObj = PauseDebugUICtor(ui);

    // the thunk-record writer (sub_61FEC0): *pair = uiObj; when uiObj != 0,
    // allocate the {1, releaseFn, uiObj} block and store it at pair[1].
    PauseDebugThunk((DWORD *)thunkPair, (int)uiObj);

    // the VM-state-driven entity teardown (the entity-instance chain):
    // VmCoreField2C_1 (sub_673F70, *(*(core + 0x0C) + 0x30)) resolves the
    // entity over the VM core; the null guard stands in for the core the
    // original dereferences blindly.
    core = KoreGetVMCore();
    if (core != 0)
        EntityInstanceTeardown((DWORD *)VmCoreField2C_1(core), thunkPair);

    // the thunk-block release: the original inlines it here (it does NOT call
    // PauseDebugThunkRelease on this path).  Decrement the block's refcount;
    // on zero, invoke the release fn (block[1]) with the context (block[2])
    // and free it.
    if (thunkPair[1] != 0)
    {
        DWORD block = thunkPair[1];
        if (InterlockedDecrement((volatile LONG *)block) == 0)
        {
            DWORD *b = (DWORD *)block;
            ((int (*)(int))b[1])(b[2]);
            LHFree((void *)block);
        }
    }

    // ---- the second, switch-guarded pause-debug teardown block ----------
    // sub_9EDDA0 (VmCoreSwitchGuardInit) zeroes the guard word; sub_9EDDB0
    // (VmCoreSwitchEnter) resolves the engine's sub-core for the current core
    // and reports whether the switch ran.  On a switch the block builds a
    // second pause-debug UI object, clears its +0x30 flag (sub_1_C2B080),
    // records it through PauseDebugThunk, re-runs the entity teardown and
    // releases the record through PauseDebugThunkRelease (sub_61FF10).  The
    // VMStateByte gate is closed in this build, so the block stays dormant.
    VmCoreSwitchGuardInit((int *)&textSlot);
    if (VmCoreSwitchEnter((int *)&textSlot) != 0)
    {
        DWORD *ui2 = (DWORD *)LHAlloc(52);
        DWORD uiObj2 = 0;
        if (ui2 != 0)
            uiObj2 = PauseDebugUICtor(ui2);
        PauseDebugUIFlag30Clear((DWORD *)uiObj2);
        PauseDebugThunk((DWORD *)thunkPair, (int)uiObj2);
        core = KoreGetVMCore();
        if (core != 0)
            EntityInstanceTeardown((DWORD *)VmCoreField2C_1(core), thunkPair);
        PauseDebugThunkRelease((DWORD *)thunkPair);
    }
    (void)VmCoreSwitchLeave((int *)&textSlot);

    // the paused-state text (SetSharedSlot of the ANSI literal)
    SetSharedSlot((F3SharedBuffer **)&textSlot,
                  (a2 != 0) ? "TEXT_GUI_MULTI_PLAYER_OTHER_PLAYER_LOOKING_AT_UI"
                            : "TEXT_GUI_MULTI_PLAYER_OTHER_PLAYER_PAUSED_GAME",
                  -1);

    // the wide-text build + publish into the +0x160 wide slot: the message-key
    // wide resolver (sub_7D65B0, BankMessageWideResolve -- gamemain_gui.cpp)
    // localizes the key text into the out slot, which is then assign-copied
    // (by refcount) over the object's +0x160 wide slot.
    (void)BankMessageWideResolve(&outWideSlot, (F3SharedBuffer **)&textSlot);
    (void)AssignSharedSlotWide((F3SharedBuffer **)(o + 0x160), &outWideSlot);
    ReleaseSharedSlotWide(&outWideSlot);
    ReleaseSharedSlot(&textSlot);

    // the "%1" wide slot (sub_1A00310 -- SetSlotWide, gamemain_gui.cpp)
    (void)SetSlotWide((F3SharedBuffer **)&textSlot, L"%1", -1);

    // the CNetLiveSystem one-time install (dword_1DBE280 / byte_1DBDDA8)
    EnsureCNetLiveSystemInstalled();

    // the CNetLiveSystem text -> wide slot (sub_B73320 LiveSystemTextSlot +
    // SharedSlotToWide), then the wide-text substitution over the +0x160 slot
    // (sub_1A00810, WideSlotReplaceAll -- gamemain_gui.cpp): the live-system
    // text replaces every "%1" occurrence of the localized paused-state text.
    LiveSystemTextSlot((F3SharedBuffer **)&thunkPair[0]);
    outWideSlot = 0;
    (void)SharedSlotToWide((F3SharedBuffer **)&thunkPair[0], &outWideSlot);
    (void)WideSlotReplaceAll((F3SharedBuffer **)(o + 0x160),
                             (F3SharedBuffer **)&textSlot, &outWideSlot);

    ReleaseSharedSlotWide(&outWideSlot);
    ReleaseSharedSlot((F3SharedBuffer **)&thunkPair[0]);
    ReleaseSharedSlotWide(&textSlot);

    // the two VM-state-driven integer fields (+0x114 / +0x15C)
    core = KoreGetVMCore();
    if (core != 0)
    {
        int v16 = VmCoreSlot0x24(core);
        int v17 = VmCoreField1CWhenSlot6(v16);
        if (v17 != 0)
        {
            int v18 = SubObjSlot1C(v17);
            *(DWORD *)(o + 0x114) = PausedFieldMinusOne(v18);
        }
        else
            *(DWORD *)(o + 0x114) = 0;

        int v19 = KoreGetVMCore();
        int v20 = VmCoreSlot0x24(v19);
        int v21 = VmCoreField1CWhenNoSlot6(v20);
        if (v21 != 0)
        {
            int v22 = SubObjSlot1C(v21);
            *(DWORD *)(o + 0x15C) = PausedFieldMinusOne(v22);
        }
        else
            *(DWORD *)(o + 0x15C) = 0;

        // sub_658F20 -> sub_AB54F0 (the +0x114/15C chain is already done):
        // the "Global Layer"/"Level Layer" teardown step sub_AB54F0 is
        // [STUB] -- ~35 unimplemented callees (sub_AB5320 / sub_AB36E0 /
        // sub_AB1EF0 / sub_1A35CE0 / sub_11DD1C0 / ...) with its result
        // discarded; skipped here.
        (void)SubObjSlot0x24(VmCoreSlot1C(KoreGetVMCore()));
    }
    else
    {
        *(DWORD *)(o + 0x114) = 0;
        *(DWORD *)(o + 0x15C) = 0;
    }

    // the NUI pause-box attach over the +0x160 wide slot (the tail step, which
    // runs on both sides of the core gate): GetCGuiThisObject ->
    // *( *(cgui + 0x18) + 0x34 ) then sub_1_BBD2E0 (thiscall + retn 4).
    // [STUB] sub_1_BBD2E0 is unimplemented (LHAlloc(36) + sub_1_1017400 +
    // the 12-byte {1, NuiBoxNodeRelease, object} release block +
    // NuiBoxAttach) and the CGUI's +0x18 sub-object is null in this build, so
    // the dispatch is null-guarded and its (discarded) result is skipped.
    {
        DWORD cgui = GetCGuiThisObject();
        DWORD panel = (cgui != 0) ? *(DWORD *)(cgui + 0x18) : 0;
        if (panel != 0)
        {
            int box = *(DWORD *)(panel + 0x34);
            (void)box;   // [STUB] sub_1_BBD2E0 (the NUI pause-box attach)
        }
    }

    *(BYTE *)(o + 0x118) = 1;

    // the counter increment (always, including the guarded-out teardown)
    ++*(DWORD *)(o + 0x11C);
    return 0;
}

// sub_6AEE30 (0x6AEE30 - 0x6AF266) -- the multi-player pause wait handler
// (thiscall + retn 8): the 1078-byte "other player looking at UI / paused"
// handler, the 0x619FDC call site below.
// Implemented in gamemain_gui.cpp as the exported NetClientWaitForPause
// (declared in gamemain_internal.h): that module owns the pause-box cluster
// the handler drives (NotifyBoxSweep / PausePairDropOrRegister /
// PairBoxKeySearchGate / PauseDebugPairHasEntry / CGuiPausePlayerGate /
// ListEntryFind_0 / GuiSlotByPlayer / BankStringForId / ...) and its name
// family (NetClientSideActive, sub_6A8760) lives there too.  Its only caller
// in this build is MultiplayerPauseOnVMState below (0x619FDC).


// sub_619DE0 (0x619DE0 - 0x619FF1) -- the VM-state-driven multi-player pause
// worker callback (registered on the worker at +0x260 via SetMultiplayerPauseOnVMState).
// [NOT byte-identical] placement-dependent (relative E8 calls throughout)
// and refs the high-VA globals g_GameEngine (via GetGameEngine) +
// byte_1DBD9E1 (0x1DBD9E1, kept static here) + ~13 unimplemented engine
// callees (marked [STUB] below); it is only registered (never invoked) in
// this build, so it is dead code here -- exercised only when a multi-player
// pause event occurs with the worker pump live.
//
// The flow (the two pause callbacks PauseGameOnVMState (the +0x25C slot)
// and this one share the VM-state gate + the pause-packet / paused-state
// send path, but this one dispatches the entity sub-object step and also
// handles the multi-player pause states):
//   1. VMStateByte() != 0 gate (returns 0 otherwise).
//   2. KoreGetVMCore() -> VMEntityOfCore() -> EntitySubObject() -> the
//      entity sub-object step (vtable[1]); esi = the step result (v5).
//   3. KoreGetVMCore() -> j_GetNetManager_1() -> NetManagerTeardown()
//      (sub_6A66D0; the net-manager sub-object release pass).
//   4. result == 10: GetPauseDebugInstance() + TurnOnPauseArmed(p, 0);
//      re-read the net manager twice, SendPauseGamePacket(slot10#1, 0, 1)
//      + SendPausedState(slot10#2); return the paused-state result.
//   5. result == 2 && byte_1DBD9E1 != 0: release the previous pause-debug
//      instance (KoreGetVMCore() -> VMEntityOfCore() ->
//      EntityInstanceRelease -- the record-list by-id release thunk), clear the
//      flag, SendPauseGamePacket(slot10#1, 0, 1) + SendPausedState(slot10#2).
//   6. VM core slot6 dispatch (the [edx+0x18] thiscall call); if its result
//      is non-zero, return it.
//   7. The entity sub-object step again; if the result is 1/2/8, return it.
//   8. Net manager slot10 + 362 flag: if set, run NetOtherPlayerUIPause
//      (the multi-player "other player looking at UI" handler) and return.
//   9. Otherwise VmCoreSlot1C() -> SubObjSlot4() -> SubObjSlotGetRelease();
//      if the resolved object non-null AND its +0xAC byte carries flag bit 1,
//      VmCoreSlot40() -> SubObjListMatch() -> NetClientWaitForPause();
//      return the handler's result.
//  The fall-through (all paths) returns the raw result.
extern int MultiplayerPauseOnVMState(void)
{
    int result = VMStateByte();
    if (result == 0)
        return result;

    int core = KoreGetVMCore();
    int entity = VMEntityOfCore(core);
    int sub = EntitySubObject((void *)entity);
    int stepResult = (sub != 0)
        ? ((int (__thiscall *)(DWORD))(*(DWORD *)sub + 4))(sub) : 0;   // vtable[1]

    core = KoreGetVMCore();
    void *nm = j_GetNetManager_1((void *)core);
    NetManagerTeardown(nm);

    if (stepResult == 10)
    {
        // The pause-armed(0) + pause-packet + paused-state path.
        void *p = GetPauseDebugInstance();
        TurnOnPauseArmed(p, 0);   // sets *(p + 0x59) = 0
        core = KoreGetVMCore();
        nm = j_GetNetManager_1((void *)core);
        int v1 = (nm != 0) ? NetManagerSlot10(nm) : 0;
        SendPauseGamePacket((void *)v1, 0, 1);
        core = KoreGetVMCore();
        nm = j_GetNetManager_1((void *)core);
        int v2 = (nm != 0) ? NetManagerSlot10(nm) : 0;
        return SendPausedState((void *)v2);
    }

    if (stepResult == 2 && g_byte_1DBD9E1 != 0)
    {
        // Release the previous pause-debug instance + the pause-packet path.
        core = KoreGetVMCore();
        entity = VMEntityOfCore(core);
        EntityInstanceRelease((void *)entity, stepResult);   // the by-id record-list release
        g_byte_1DBD9E1 = 0;
        core = KoreGetVMCore();
        nm = j_GetNetManager_1((void *)core);
        int v1 = (nm != 0) ? NetManagerSlot10(nm) : 0;
        SendPauseGamePacket((void *)v1, 0, 1);
        core = KoreGetVMCore();
        nm = j_GetNetManager_1((void *)core);
        int v2 = (nm != 0) ? NetManagerSlot10(nm) : 0;
        SendPausedState((void *)v2);
    }

    // The VM core slot6 dispatch.
    core = KoreGetVMCore();
    result = (core != 0)
        ? ((int (__thiscall *)(DWORD))(*(DWORD *)core + 24))(core) : 0;   // vtable[6]
    if (result != 0)
        return result;

    // The entity sub-object step again.
    core = KoreGetVMCore();
    entity = VMEntityOfCore(core);
    sub = EntitySubObject((void *)entity);
    result = (sub != 0)
        ? ((int (__thiscall *)(DWORD))(*(DWORD *)sub + 4))(sub) : 0;   // vtable[1]

    if (result == 1 || result == 2 || result == 8)
        return result;

    core = KoreGetVMCore();
    nm = j_GetNetManager_1((void *)core);
    if (nm != 0 && *(unsigned char *)((char *)NetManagerSlot10(nm) + 362) != 0)
    {
        core = KoreGetVMCore();
        nm = j_GetNetManager_1((void *)core);
        int v1 = (nm != 0) ? NetManagerSlot10(nm) : 0;
        return NetOtherPlayerUIPause(v1, 0);
    }

    core = KoreGetVMCore();
    int obj1 = VmCoreSlot1C(core);
    int obj2 = SubObjSlot4(obj1);
    int result2 = SubObjSlotGetRelease(obj2);

    if (result2 != 0 && (*(unsigned char *)(result2 + 172) & 2) != 0)
    {
        DWORD out = 0;
        core = KoreGetVMCore();
        int obj3 = VmCoreSlot40(core);
        int r2 = SubObjListMatch(obj3, (DWORD)result2, &out);
        if (r2 != 0)
        {
            void *engine = GetGameEngine();
            void *gui = (engine != 0) ? *(void **)((char *)engine + 0xB8) : 0;
            return NetClientWaitForPause(gui, (int)out, 1);
        }
    }

    return result2;
}



// PauseGameOnVMState  (0x61A330 - 0x61A407)  -- the VM-state-driven pause
// worker callback installed on worker slot +0x25C (SetPauseGameOnVMState).
// [NOT byte-identical] placement-dependent (relative E8 calls throughout) and
// refs the high-VA VM-core global g_unk_1DBDD4C (via KoreGetVMCore) + the
// high-VA one-shot flag byte_1DBD9E1 (0x1DBD9E1, kept static in
// gamemain_mastering.cpp) -- C++ reimplementation.
//
// Gate: when VMStateByte() is non-zero, read the VM core's entity sub-object
// step (KoreGetVMCore -> VMEntityOfCore -> EntitySubObject -> the vtable[1]
// thiscall dispatch, ecx = the sub-object).  On the result-10 state: install
// the one-time debug-handler instance (GetPauseDebugInstance) and set the
// pause-armed byte (+0x59 = TurnOnPauseArmed) -- the pause path below.  On
// any other result other than 2, when the one-shot release flag byte_1DBD9E1
// is clear: release the previous pause-debug instance (LHAlloc(0x44) +
// PauseDebugCtor + PauseDebugThunk {1, releaseFn, object} + EntityInstanceTeardown
// (VMEntityOfCore -> EntityInstanceTeardown, result discarded) +
// PauseDebugThunkRelease, InterlockedDecrement-to-zero -> release-fn -> LHFree)
// and set the flag.  Results 2 / kept-flag paths return early.  Otherwise the
// shared pause sequence runs: re-read the net manager twice
// (j_GetNetManager_1 -> GetNetManager + NetManagerSlot10, +0x10) and tail-call
// SendPauseGamePacket(slot, 1, 1) + SendPausedState(slot).  The worker callback
// is stored at worker +0x25C via SetPauseGameOnVMState; it is never invoked in
// this build (the worker's pump loop does not read the slot), so the function is
// dead code here -- exercised only when the worker setters are wired up.
extern int PauseGameOnVMState(void)
{
    int result = VMStateByte();

    if (result != 0)
    {
        int core = KoreGetVMCore();
        int v2 = VMEntityOfCore(core);
        int v3 = EntitySubObject((void *)v2);

        // The vtable[1] dispatch (thiscall: ecx = v3 -- the original does
        // `mov ecx, eax; mov eax, [v3 + 4]; call eax`).  v3 is the real
        // return of EntitySubObject (*(v4 + 8));
        // keep the null guard so the dispatch stays safe when the entity
        // build/validate failed (the original would null-deref on a null v3).
        result = (v3 != 0) ? ((int (__thiscall *)(DWORD))(*(DWORD *)v3 + 4))(v3) : 0;

        if (result == 10)
        {
            void *p = GetPauseDebugInstance();
            TurnOnPauseArmed(p, 1);   // sets *(p + 0x59) = 1
        }
        else
        {
            if (result == 2)
                return result;
            if (g_byte_1DBD9E1 != 0)
                return result;

            // Release the pause-debug instance (the one GetPauseDebugInstance installed).
            int v9 = (int)(DWORD)LHAlloc(0x44);
            int v10 = (v9 != 0) ? (int)(DWORD)PauseDebugCtor((void *)v9) : 0;
            DWORD local[2];
            PauseDebugThunk(local, v10);
            int core2 = KoreGetVMCore();
            int v13a = VMEntityOfCore(core2);
            EntityInstanceTeardown((DWORD *)v13a, local);
            PauseDebugThunkRelease(local);
            g_byte_1DBD9E1 = 1;
        }

        // The pause sequence (shared by both paths).
        int vc = KoreGetVMCore();
        void *nm = j_GetNetManager_1((void *)vc);
        // [STUB] the original reads *(nm + 0x10) unconditionally (the
        // net manager is always installed in the original build); a null
        // net manager here is possible pre-start, so guard the +0x10 read.
        int v5 = (nm != 0) ? NetManagerSlot10(nm) : 0;
        SendPauseGamePacket((void *)v5, 1, 1);
        int vc2 = KoreGetVMCore();
        void *nm2 = j_GetNetManager_1((void *)vc2);
        int v8 = (nm2 != 0) ? NetManagerSlot10(nm2) : 0;
        return SendPausedState((void *)v8);
    }
    return result;
}

// HeapManagerSetArmed  (0x18FAC40 - 0x18FACB9)  -- the heap manager's audio-mixer
// "armed" level setter (thiscall, retn 4: the heap manager in ECX, the flag
// byte on the stack).  Under the manager critical section (stru_20FC8AC),
// when the byte at +0x79 differs from the flag: store it, recompute the
// mixer level (0.0f while the flag is set, the saved float at +0x7C otherwise)
// and stage the CSetGlobalMixer audio-comms command through the
// VfsAllocCacheAlloc / VfsAllocCacheFinalize pair (the CSetGlobalMixer vftable
// is the original VA 0x1B6F890, an opaque marker like the other rdata vtables;
// the staged object is a no-op in this build: g_unk_1DDC830 is zero BSS because
// InitVirtualFileSystem is never reached, exactly like the audio-comms
// wrappers above).  The identity ctor sub_145D7C0 and the null dtor nullsub_124
// are side-effect free and omitted.
// [NOT byte-identical] placement-dependent (relative E8 calls to the IAT slots)
// and refs the high-VA globals g_unk_1DDC830 (via the VfsAllocCacheAlloc /
// VfsAllocCacheFinalize pair) and g_dword_2075ED8 (via GetHeapManager).
static void HeapManagerSetArmed(void *hm, int a2)
{
    if (hm == 0)
        return;   // [STUB-guard] the original would null-deref pre-start
    EnterCriticalSection(MgrCs());
    if (*(BYTE *)((char *)hm + 0x79) != (BYTE)a2)
    {
        *(BYTE *)((char *)hm + 0x79) = (BYTE)a2;
        float level;
        if (a2 != 0)
            level = 0.0f;
        else
            level = *(float *)((char *)hm + 0x7C);
        DWORD levelBits;
        memcpy(&levelBits, &level, sizeof(levelBits));
        // sub_145D7F0 (stdcall forwarder) -> sub_14610B0: stage the
        // CSetGlobalMixer command (the +4 float slot, the +8 1000 slot, the
        // vftable at +0).
        DWORD *obj = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDC830, 1);
        if (obj != 0) {
            obj[0] = 0x1B6F890;   // [STUB] the CSetGlobalMixer vftable (original VA)
            obj[1] = levelBits;
            obj[2] = 1000;
            VfsAllocCacheFinalize(g_unk_1DDC830);
        }
    }
    LeaveCriticalSection(MgrCs());
}


//  VMPauseCoreStep (0x674660 - 0x674765) lives in engine/gamemain_gui.cpp
//  next to the VMCoreSlotCMenuCheck / CoreMenuModeActive cluster whose
//  helpers (SubObjSlot4 / VmCoreSlot1C / SubObjField8C / EntityBusyQuery /
//  IsCutsceneInEffect / FieldNodeTagQuery / EntityFieldAt / g_dword_1DBDD0C)
//  it is built from; it is declared in engine/gamemain_internal.h and called
//  below with the result discarded.


// PauseDebugArmedSet  (0x67D090 - 0x67D097)  -- thiscall: sets *(this + 0x5A) = a2 and
// returns a2.  The +0x5A-byte sibling of TurnOnPauseArmed (+0x59),
// installed on the pause-debug instance by ArmedPauseOnVMState.
static int PauseDebugArmedSet(void *obj, int a2)
{
    *(BYTE *)((char *)obj + 0x5A) = (BYTE)a2;
    return a2;
}


// ArmedPauseOnVMState  (0x6199C0 - 0x619A61)  -- the third VM-state-driven worker callback
// (registered on the worker at +0x264 via SetArmedPauseOnVMState).  The audio-armed /
// window-placement sibling of the two pause callbacks above: when the worker
// callback runs with a1 == 0, first arm the heap manager's audio-mixer level
// (silenced, via HeapManagerSetArmed) and -- while the VM reports something
// active -- run the VM-state pause step (VMPauseCoreStep, result discarded);
// then read the main window's placement (GetWindowPlacement over the manager
// vtable[8] GetWindow).  When the window is not maximized (showCmd != 2) or
// the "arm" flag is clear, install the one-time pause-debug instance and set
// its +0x5A flag to the arm flag (PauseDebugArmedSet) and return it; otherwise
// return the GetWindowPlacement result.
//
// Signature note: IDA shows `char __usercall@<al>(int a1@<edi>, char a2)` --
// the arm flag is a char stack argument (the original reads it with `mov bl,
// [esp+38h+arg_0]`) and VMPauseCoreStep is fed a freshly re-resolved VM core
// (`call KoreGetVMCore; mov ecx, eax; call VMPauseCoreStep`), never `a1`.
// This build
// keeps the project convention for the four worker callbacks (a1 = the arm flag,
// the result in EAX), and the worker callback is never invoked here, so the
// a1@<edi> argument is accepted but unused -- same as PauseGameOnVMState /
// MultiplayerPauseOnVMState / NetHeldCoopFailed.
// [NOT byte-identical] placement-dependent (relative E8 calls throughout) and
// refs the high-VA globals g_dword_2075ED8 (via GetHeapManager), g_unk_1DDC830
// (via the VfsAllocCacheAlloc / VfsAllocCacheFinalize pair in
// HeapManagerSetArmed), the pause-debug instance (GetPauseDebugInstance) and
// the manager vtable[8] dispatch -- C++ reimplementation.
extern int ArmedPauseOnVMState(int a1)
{
    void *hm = GetHeapManager();
    HeapManagerSetArmed(hm, a1 == 0);   // HeapManagerSetArmed

    if (a1 == 0 && VMStateByte() != 0)
    {
        int core = KoreGetVMCore();
        VMPauseCoreStep(core);   // VMPauseCoreStep (gamemain_gui.cpp)
    }

    WINDOWPLACEMENT wndpl;
    memset(&wndpl, 0, sizeof(wndpl));
    wndpl.length = 44;

    void *mgr   = GetManager();
    void **vt   = (void **)*(void ***)mgr;
    HWND hwnd   = (HWND)((int (*)(void *))vt[8])(mgr);
    BOOL result = GetWindowPlacement(hwnd, &wndpl);

    if (wndpl.showCmd != 2 || a1 == 0)
    {
        // GetPauseDebugInstance + PauseDebugArmedSet: install the pause-debug
        // instance and set its +0x5A flag to the arm flag.
        PauseDebugArmedSet(GetPauseDebugInstance(), a1 == 0);
        return a1 == 0;
    }
    return result;
}

// ===========================================================================
//  NetCoopFailedScreen (0x6904F0) support cluster -- the coop-failed screen
//  step's helper chain.  Each helper below was a [STUB]/unimplemented callee
//  when NetCoopFailedScreen was first documented; they are implemented here
//  (or re-exported from gamemain_gui.cpp / gamemain_package.cpp /
//  gamethread.cpp via gamemain_internal.h) so the real body can run.
// ===========================================================================

// 0x1DBE460 (.data, -1-seeded) -- the bank seed word SeedWordStore feeds to
// BankStringLookupAssign in the coop-failed %1 text build.  (IDA:
// dword_4_1DBE420 -- the IDA name digits run 0x40 under the address.)
static int g_dword_1DBE460 = -1;

// 0x1CE78E4 (.data) -- the fade-screen ramp record: +0x00 the ratio float,
// +0x04 a word pair (0x01B74A5C), +0x08..+0x0B the "from" colour bytes and
// +0x0C..+0x0F the "to" colour bytes; sub_1_B80340 reads its first four bytes
// as the CNetFadeScreenPacket colour and FadeRampScreenStep passes it to
// ColorRampStep as the retarget colour.  (IDA: unk_4_1CE78A4.)
static unsigned char g_unk_1CE78E4[16] =
{   0x00, 0x00, 0x00, 0xFF,
    0x5C, 0x4A, 0xB7, 0x01,
    0x00, 0x00, 0x00, 0x00,
    0x2E, 0x3F, 0x41, 0x56 };

// NTools::CNetFadeScreenPacket::`vftable' (0x1B182EC) -- the stack packet's
// vftable placeholder (the same unused-value convention as the other packet
// vftables in this file).
static void *g_CNetFadeScreenPacketVtable[6] = { 0 };

// 0x1AE45E8 (.rdata) -- the 1.0f ramp-settled ratio; 0x1BCEAEC (.rdata) --
// the 2.1242583e-13 minimum-duration threshold ColorRampStep compares against.
static float F3FloatFromBits(unsigned bits)
{
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}
static float g_flt_1AE45E8 = 1.0f;                       // 0x1AE45E8
static float g_flt_1BCEAEC = F3FloatFromBits(0x2A6F2B94); // 0x1BCEAEC


// sub_86BDB0 (0x86BDC0 - 0x86BDCC) -- the field-entry count pair sum
// (thiscall, plain retn): *(this + 0x468) + *(this + 0x46C).  The two dword
// count fields FieldMirrorCountSum resolves.  [NOT byte-identical] the
// project keeps the trivial getters as plain C++.
static int FieldCountPairSum(void *obj)
{
    return *(int *)((char *)obj + 0x468) + *(int *)((char *)obj + 0x46C);
}


// sub_687050 (0x687050 - 0x687148) -- the hero-field mirror count (thiscall:
// the net-state object in ECX is never read; plain retn).  Under the
// VMStateByte gate, resolve the hero entity (SubObjSlotGetRelease over
// SubObjSlot4(VmCoreSlot1C(KoreGetVMCore()))), require its +0xAC bit-1 flag
// and +0x28 bit-15 flag, then mirror-resolve the field entry: the
// +0xA8 descriptor's +0xF-indexed element of the +0x58 array, or --
// descriptor null -- the FieldArray8LowerBoundTwin key-15 lower bound over
// the +0x50 vector with the +0x5C end fallback and the *key > 15 clamp (the
// same tail FieldPublishByHash, 0x8742F0, runs) -- and return that entry's
// FieldCountPairSum.  [NOT byte-identical] placement-dependent (the relative
// E8 calls + the __security_cookie prologue).
static int FieldMirrorCountSum(void)
{
    if (VMStateByte() == 0)
        return 0;
    int entity = SubObjSlotGetRelease(SubObjSlot4(VmCoreSlot1C(KoreGetVMCore())));
    if (entity == 0)
        return 0;
    if ((*(BYTE *)(entity + 0xAC) & 2) == 0)
        return 0;
    if ((*(DWORD *)(entity + 0x28) & 0x8000) == 0)
        return 0;
    int desc = *(int *)(entity + 0xA8);
    if (desc != 0)
    {
        unsigned idx = *(BYTE *)(desc + 0xF);
        int *arr = *(int **)(entity + 0x58);
        return FieldCountPairSum((void *)*(int *)((char *)arr + idx * 8 + 4));
    }
    int out[2];
    FieldArray8LowerBoundTwin((int *)(entity + 0x50), out, 15);
    int *found = (int *)out[1];
    int *endp = *(int **)((char *)(entity + 0x50) + 0xC);
    if (found == endp || *found > 15)
        found = endp;
    return FieldCountPairSum((void *)found[1]);
}


// sub_675CA0 (0x675CA0 - 0x675CCF) -- the CNetLiveSystem global getter with
// the one-time install: the EnsureCNetLiveSystemInstalled idiom (dword_1DBE280
// bit 0 -> CNetLiveSystemCtor + atexit(CNetLiveSystemAtExit)) then the
// 0x1DBDDA8 address in EAX.  [NOT byte-identical] placement-dependent.
static void *CNetLiveSystemGet(void)
{
    EnsureCNetLiveSystemInstalled();
    return (void *)g_CNetLiveSystem;
}


// sub_B73360 (0xB73360 - 0xB73390) -- the CNetLiveSystem status-text publish
// (thiscall + retn 4: the CNetLiveSystem in ECX, the out slot on the stack):
// when the +0x0A byte is set, SetSharedSlot the out slot from the inline +0x3A4
// text; else clear it to the empty string (0x1BCE523).  Returns the out slot.
// [NOT byte-identical] placement-dependent (the relative E8 call).
static void *CNetLiveSystemStatusText(void *obj, F3SharedBuffer **out)
{
    if (*(BYTE *)((char *)obj + 0x0A) != 0)
        SetSharedSlot(out, (const char *)((char *)obj + 0x3A4), -1);
    else
        SetSharedSlot(out, "", -1);          // 0x1BCE523: the empty string
    return out;
}


// sub_C1A150 (0xC1A150 - 0xC1A172) -- the NAT-type mapping (thiscall over
// the CNetManager +0x24 slot -- the this-pointer is never read): XOnlineGetNatType
// (xlive ordinal 5324) minus one -- 1 -> 0 (open), 2 -> 1 (moderate),
// 3 -> 2 (strict), anything else -> 0.  Feeds the coop screen-key selection
// in NetCoopFailedScreen / NetSessionScreenBody.  [NOT byte-identical]
// placement-dependent (the call to the xlive IAT thunk).
static int OnlineNatTypeMapped(void *obj)
{
    (void)obj;
    int v = XOnlineGetNatType() - 1;
    if (v == 0)
        return 0;
    v -= 1;
    if (v == 0)
        return 1;
    if (v == 1)
        return 2;
    return 0;
}


// sub_ABCB80 (0xABCB90 - 0xABCBA4) -- the ColorRampStep entity gate: the
// `fld1; sub_ABCB00(entity, 1.0)` thunk.  [STUB] the deep sub_1_ABCB00 chain
// (the +0x98 vtable / NetSaveVecPair cluster) is unimplemented; the stub
// returns 1 so the gate never blocks the ramp step (the ramp record is a
// zeroed-in-practice global in this build and the step is only reached
// through the dead coop-failed callback).
static int ColorRampEntityGate(int entity)
{
    (void)entity;
    return 1;
}


// sub_B80570 (0xB80580 - 0xB806C0) -- the colour-ramp stepper (thiscall +
// retn 0Ch: the 16-byte ramp record in ECX, the target-colour pointer, the
// duration float and the entity int on the stack).  Entity gate: when the
// entity carries the +0xAC bit-1 flag and ColorRampEntityGate says 0, bail
// with 0.  Otherwise lerp each of the four channels (from + (to - from) *
// ratio, cvttss2si-truncated) over the +0x08..+0x0B / +0x0C..+0x0F byte
// pairs, store the interpolated dword at +0x08 and the *targetColor dword at
// +0x0C (the retarget); then, when all four from/target bytes now match, set
// the +0x00 ratio to 1.0f and return 0 (settled), else store the duration at
// +0x04, set the ratio to 1.0f when duration >= the 0x1BCEAEC threshold else
// 0.0f, and return 1.  [NOT byte-identical] placement-dependent (the
// four-iteration loop replaces the original's unrolled SSE blocks).
static int ColorRampStep(void *obj, float *targetColor, float duration, int entity)
{
    unsigned char *p = (unsigned char *)obj;
    if (entity != 0 && (*(BYTE *)(entity + 0xAC) & 2) != 0
        && ColorRampEntityGate(entity) == 0)
        return 0;
    float ratio = *(float *)obj;
    unsigned char packed[4];
    for (int i = 0; i < 4; i++)
    {
        float from = (float)p[8 + i];
        float to   = (float)p[12 + i];
        packed[i]  = (unsigned char)(int)((to - from) * ratio + from);
    }
    memcpy(p + 8, packed, 4);
    memcpy(p + 12, targetColor, 4);          // the retarget: +0x0C := *targetColor
    if (p[0x0A] == p[0x0E] && p[0x09] == p[0x0D]
        && p[0x08] == p[0x0C] && p[0x0B] == p[0x0F])
    {
        *(float *)obj = g_flt_1AE45E8;       // settled: ratio := 1.0f
        return 0;
    }
    *(float *)(p + 4) = duration;
    *(float *)obj = (duration >= g_flt_1BCEAEC) ? g_flt_1AE45E8 : 0.0f;
    return 1;
}


// sub_B80340 (0xB80350 - 0xB8040E) -- the CNetFadeScreenPacket build + send
// (thiscall with an unused this + retn 10h: the colour source, the duration
// float, the flag byte and the entity int on the stack).  Builds the 0x21-byte
// stack packet: the CApplicationPacket base ctor + the
// CNetFadeScreenPacket::`vftable' (0x1B182EC) overwrite, the +0x04 duration
// float (0.0f initially), the +0x08..+0x0B colour quad (from the source
// bytes: [1],[2],[0],[3]), the embedded 16-byte CNetEntityUniqueID at +0x10
// (constructed; entity-set only when the entity carries the +0xAC bit-1
// flag), the +0x20 flag byte -- then NetManagerSendPacket + CApplicationPacketDtor.
// [NOT byte-identical] placement-dependent (the relative E8 calls + the
// __security_cookie prologue).
static void CNetFadeScreenSend(void *colors, float duration, char flag, int entity)
{
    struct
    {
        void *vtable;                 // +0x00 CNetFadeScreenPacket::`vftable'
        float duration;               // +0x04
        unsigned char quad[4];        // +0x08..+0x0B the colour bytes
        void *uid[4];                 // +0x10 the 16-byte CNetEntityUniqueID
        unsigned char flag;           // +0x20
    } pkt;
    const unsigned char *c = (const unsigned char *)colors;

    CApplicationPacketCtor((int)&pkt);
    pkt.vtable   = (void *)g_CNetFadeScreenPacketVtable;
    pkt.duration = 0.0f;
    pkt.quad[0] = pkt.quad[1] = pkt.quad[2] = pkt.quad[3] = 0;
    NetEntityUniqueIDCtor((void *)pkt.uid);
    pkt.quad[0] = c[1];
    pkt.quad[1] = c[2];
    pkt.quad[2] = c[0];
    pkt.quad[3] = c[3];
    pkt.duration = duration;
    pkt.flag = (unsigned char)flag;
    if (entity != 0 && (*(BYTE *)(entity + 0xAC) & 2) != 0)
        NetEntityUniqueIDSetEntity((void *)pkt.uid, entity);
    NetManagerSendPacket((int)&pkt);
    CApplicationPacketDtor(&pkt);
}


// sub_B80A00 (0xB80A00 - 0xB80A53) -- the fade-ramp screen step (thiscall +
// retn 0Ch: the fade object in ECX -- its +0x54 byte is cleared --, the
// duration float, the flag byte and the entity int on the stack).  On the
// flagged path, when the VM core's vtable slot 6 reports 0, send the
// CNetFadeScreenPacket over g_unk_1CE78E4; then always run ColorRampStep on
// the fade object retargeting g_unk_1CE78E4.  Returns ColorRampStep's
// result.  [NOT byte-identical] placement-dependent (the relative E8 calls).
static int FadeRampScreenStep(void *obj, float duration, char flag, int entity)
{
    *(BYTE *)((char *)obj + 0x54) = 0;
    if (flag != 0)
    {
        int core = KoreGetVMCore();
        int *vt = *(int **)core;
        if (((int (*)(int))vt[6])(core) == 0)
            CNetFadeScreenSend(g_unk_1CE78E4, duration, 0, entity);
    }
    return ColorRampStep(obj, (float *)g_unk_1CE78E4, duration, entity);
}


// sub_6743A0 (0x6743A0 - 0x6743A3) -- the tail thunk `mov ecx,[ecx+0Ch];
// jmp QuitToFrontEnd`: the quit-to-frontend transition over the VM core's
// +0xC engine object with the pending name slot.  [NOT byte-identical]
// placement-dependent (the E9 tail jmp -> direct call).
static int VMCoreQuitStep(int core, F3SharedBuffer **nameSlot)
{
    return QuitToFrontEnd(*(int *)(core + 0xC), nameSlot);
}


// sub_761110 (0x761110 - 0x761113) -- the tail thunk `add ecx, 60h;
// jmp CGameVersionCopyFrom`: copy the version into the engine version
// table's +0x60 local-version slot.  [NOT byte-identical] placement-
// dependent (the E9 tail jmp -> direct call).
static void VersionTableCopyLocalFrom(void *table, void *version)
{
    CGameVersionCopyFrom((char *)table + 0x60, version);
}


// sub_68EF60 (0x68EF70 - 0x68F524) -- the net-state full resume body
// (thiscall + retn 8: the net-state object in ECX, two ints on the stack).
// The big +0x9C-latch resume: the +0x9C one-shot (the +0x8C/+0x88 range
// re-check, the CNetLiveSystem installs, sub_B76900 / sub_B85FD0 /
// sub_6840B0), the +0xA0..+0x9D flag clears, the sub_683A50 resume, the
// VM-core switch-guarded hero/field re-resolves (sub_658E70 / sub_AA6350 /
// sub_6BC7D0 pairs under VmCoreSwitchGuard), the CGUI input-manager flush,
// the sub_6B7310 / sub_687890 / sub_6ACD60 / sub_68A800 / sub_6BD070
// cluster, the pause-pair menu close (sub_683B40 / sub_683630(8)), the
// CNetManager slot-24 / sub_C1A6A0 / sub_C19ED0 / NetSendQueueClear
// (sub_69BBB0) / sub_69CBE0 teardowns, the NetSessionResumeStep re-arm, the
// pause-debug instance
// flush (sub_C26270 / sub_C26550), the NetManagerSlot10 session reset
// (sub_B8C770 / sub_B8D630 / sub_B8F750), the sub_683D20(1) else arm, the
// +0x3F/+0x99/+0x9D byte clears, the 163/165 event posts (sub_658ED0 /
// EventQueuePostNamed x2 per switch round) and the EngineLockDeadline tail.
// [STUB] the ~20 VM-internal callees (sub_B76900 / sub_B85FD0 / sub_6840B0 /
// sub_683A50 / sub_658E70 / sub_AA6350 / sub_6BC7D0 / sub_6AD9F0 /
// sub_68ED20 / sub_6B7310 / sub_687890 / sub_6ACD60 / sub_68A800 /
// sub_6BD070 / sub_683B40 / sub_683630 / sub_C1A6A0 / sub_C19ED0 /
// sub_69CBE0 / sub_C26270 / sub_C26550 / sub_B8C770 /
// sub_B8D630 / sub_B8F750 / sub_B761B0 / sub_C26140 / sub_D4A100) are not
// implemented in this build (sub_69BBB0 is the now-implemented
// `NetSendQueueClear` above), so the whole body is documented as a no-op here
// (it is only reachable through the dead coop-failed worker callback).
static void NetCoreFullResume(void *obj, int a2, int a3)
{
    (void)obj; (void)a2; (void)a3;
}


// sub_68F6B0 (0x68F6B0 - 0x68F6F1) -- the net-state resume-with-count step
// (thiscall, plain retn): v = the +0x88 count when it equals the +0x8C
// count, else the +0x88 count bounds-checked against +0x8C
// (__invalid_parameter_noinfo on +0x88 > +0x8C), then NetCoreFullResume
// over the +0x7C object with v.  [NOT byte-identical] placement-dependent.
static int NetStateResumeWithCount(void *obj)
{
    int lo = *(int *)((char *)obj + 0x88);
    int hi = *(int *)((char *)obj + 0x8C);
    int v;
    if (lo == hi)
        v = lo;
    else
    {
        v = lo;
        if (lo > hi)
            _invalid_parameter_noinfo();
    }
    NetCoreFullResume((void *)*(int *)((char *)obj + 0x7C), v, 0);
    return 0;
}


// sub_623280 (0x623280 - 0x6232C5) -- the CGameVersion section free (thiscall,
// plain retn): for each of the three list sections (+0x40, +0x24, +0x08 in
// that order), F3EntryArrayDtor the section then LHFree its +0 back-ref node.
// [NOT byte-identical] placement-dependent (the relative E8 calls).
static void CGameVersionSectionsFree(void *obj)
{
    F3EntryArrayDtor((char *)obj + 0x40);
    LHFree(*(void **)((char *)obj + 0x40));
    F3EntryArrayDtor((char *)obj + 0x24);
    LHFree(*(void **)((char *)obj + 0x24));
    F3EntryArrayDtor((char *)obj + 0x08);
    LHFree(*(void **)((char *)obj + 0x08));
}


// sub_683E00 (0x683E10 - 0x683E48) -- the net-core resume check (thiscall,
// plain retn): under the VMStateByte gate, 1 when the current hero entity
// (SubObjSlotGetRelease over SubObjSlot4(VmCoreSlot1C(KoreGetVMCore())))
// is live and carries its +0xAC bit-1 flag AND the net-state object's
// +0x3C/+0x3E byte pair is set; 0 otherwise.  [NOT byte-identical]
// placement-dependent (the relative E8 calls).
static int NetCoreResumeCheck(void *obj)
{
    if (VMStateByte() == 0)
        return 0;
    int entity = SubObjSlotGetRelease(SubObjSlot4(VmCoreSlot1C(KoreGetVMCore())));
    if (entity == 0 || (*(BYTE *)(entity + 0xAC) & 2) == 0)
        return 0;
    BYTE *b = (BYTE *)obj;
    return (b[0x3C] != 0 && b[0x3E] != 0) ? 1 : 0;
}


// sub_753790 (0x7537A0 - 0x7539DC) -- the script-handle-manager reset
// (thiscall, plain retn: the SetSaveGamePath clears, the +0x20 / +0x1A4 /
// +0x1C4 / +0x284 / +0x2A8 list resets, the busy-flag byte writes and the
// sub_6273C0 / OwnerTreeFreeAll cluster).  [STUB] the deep list-reset chain
// is unimplemented; the no-op keeps the reset observable-free in this build
// (the manager object is never constructed here).
static int ScriptHandleManagerReset(void *obj)
{
    (void)obj;
    return 0;
}


// sub_ED0D50 (0xED0D10 - 0xED0D59) -- the script-detail flag store (thiscall,
// plain retn): under the critical section at (obj + 8), when the +4 target
// object is live, set its +0xD60 dword to 3.  [NOT byte-identical]
// placement-dependent (the CsGuard E8 calls + the __security_cookie
// prologue).
static void ScriptManagerDetailFlagSet(void *obj)
{
    F3CsGuard guard;
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)((char *)obj + 8), 0);
    int target = *(int *)((char *)obj + 4);
    if (target != 0)
        *(int *)(target + 0xD60) = 3;
    CsGuardRelease(&guard);
}


// sub_71C480 (0x71C490 - 0x71C4B8) -- the startup-component script reset
// (thiscall, plain retn): clear the +0xC implementation object's +0x6C byte,
// run the script-handle-manager reset over EngineScriptHandleManager_0
// (GetGameEngine()), and -- when the implementation's +0x48 detail object is
// live -- ScriptManagerDetailFlagSet it.  Returns the reset result.  [NOT
// byte-identical] placement-dependent (the relative E8 calls).
static int StartupComponentScriptReset(void *obj)
{
    int impl = *(int *)((char *)obj + 0xC);
    *(BYTE *)(impl + 0x6C) = 0;
    void *mgr = EngineScriptHandleManager_0(GetGameEngine());
    int result = ScriptHandleManagerReset(mgr);
    int detail = *(int *)(impl + 0x48);
    if (detail != 0)
        ScriptManagerDetailFlagSet((void *)detail);
    return result;
}


// sub_68F700 (0x68F700 - 0x68F942) -- the net-session screen body (thiscall
// + retn 0Ch: the net-state object in ECX, two ints and the a4 flag on the
// stack).  v5 = the +0x3C/+0x3E byte gate; v26 = NetCoreResumeCheck; then
// NetCoreFullResume(a2, a3) and the stack CGameVersion built + copied into
// the engine version table's +0x60 slot.  On the v5 path with a live VM and
// no C-menu: a4 != 0 runs CoreCloseStep(core); otherwise resolve the
// session entity's mode (the EntitySubObject vtable[1] over
// VmCoreField2C_1(core)) -- modes 4/5/10 pass the lock check, else the
// EngineSlot28(core+8) LockGuardedFlag decides -- pick the screen key
// (the +0xA1 latch -> "GUI_SCREEN_COOP_KICKED"; v26 -> the
// CoreNetSaveGame/sub_74A620 DISCONNECTED / DISCONNECTED_NOSAVE pair; else
// the OnlineNatTypeMapped MODERATE / STRICT / FAILED triple) into a fresh
// shared slot and dispatch it (locked -> VMCoreQuitStep, else
// GuiMessageScreenFlush(key, 1, 0)); the VM-down or C-menu arm of v5 (and
// the VM-down gate miss) falls into the StartupComponentGateByte
// GetStartupComponent / StartupComponentScriptReset / NetSessionResumeStep
// arm.  The non-v5 path with a live VM runs VmCoreSlot58 +
// TutorialStoppedThunk(core, 0x178, 0, 0).  The tail clears the +0xA1 latch
// and frees the three version sections.  [NOT byte-identical]
// placement-dependent (the relative E8 calls + the __security_cookie
// prologue).
static void NetSessionScreenBody(void *obj, int a2, int a3, int a4)
{
    BYTE *b = (BYTE *)obj;
    int gate = (b[0x3C] != 0 && b[0x3E] != 0);
    int v26 = NetCoreResumeCheck((void *)obj);

    NetCoreFullResume((void *)obj, a2, a3);              // [STUB] no-op in this build

    DWORD version[23];                           // the 0x5C-byte CGameVersion
    CGameVersionCtor(version);
    VersionTableCopyLocalFrom(GetGameEngineVersionTable(GetGameEngine()), version);

    int vmState = VMStateByte();
    if (gate != 0)
    {
        int handled = 0;
        if (vmState != 0 && VMCoreSlotCMenuCheck(KoreGetVMCore()) == 0)
        {
            handled = 1;
            int core = KoreGetVMCore();
            if (a4 != 0)
            {
                CoreCloseStep(core);
            }
            else
            {
                int entity = EntitySubObject((void *)VmCoreField2C_1(core));
                int *vt = *(int **)entity;
                int mode = ((int (*)(int))vt[1])((int)entity);
                int locked = 1;
                if (mode != 4 && mode != 5 && mode != 10)
                {
                    if (!LockGuardedFlag(EngineSlot28(*(int *)(core + 8))))
                        locked = 0;
                }
                F3SharedBuffer *keySlot = 0;
                InitSharedSlot(&keySlot);
                if (b[0xA1] != 0)
                {
                    SetSaveGamePath(&keySlot, "GUI_SCREEN_COOP_KICKED");
                }
                else if (v26 != 0)
                {
                    int save = CoreNetSaveGame(KoreGetVMCore());
                    if (sub_74A620(save) != 0)
                        SetSaveGamePath(&keySlot, "GUI_SCREEN_COOP_DISCONNECTED");
                    else
                        SetSaveGamePath(&keySlot, "GUI_SCREEN_COOP_DISCONNECTED_NOSAVE");
                }
                else
                {
                    int nat = OnlineNatTypeMapped(CNetManagerGetSlot24(GetNetManager()));
                    if (nat - 1 == 0)
                        SetSaveGamePath(&keySlot, "GUI_SCREEN_COOP_FAILED_MODERATE");
                    else if (nat - 1 == 1)
                        SetSaveGamePath(&keySlot, "GUI_SCREEN_COOP_FAILED_STRICT");
                    else
                        SetSaveGamePath(&keySlot, "GUI_SCREEN_COOP_FAILED");
                }
                if (locked)
                    VMCoreQuitStep(KoreGetVMCore(), &keySlot);
                else
                    GuiMessageScreenFlush((int)&keySlot, 1, 0);
                ReleaseSharedSlot(&keySlot);
            }
        }
        if (handled == 0)
        {
            // the VM-down / C-menu arm of the v5 gate
            if (StartupComponentGateByte() != 0)
            {
                int sc = GetStartupComponent();
                StartupComponentScriptReset((void *)sc);
                NetSessionResumeStep((void *)obj);
            }
        }
    }
    else if (vmState != 0)
    {
        (void)VmCoreSlot58(KoreGetVMCore());
        TutorialStoppedThunk(KoreGetVMCore(), 0x178, 0, 0);
    }

    b[0xA1] = 0;
    CGameVersionSectionsFree(version);
}


// sub_6904F0 (0x6904F0 - 0x690819) -- the "GUI_SCREEN_COOP_FAILED" screen step
// (thiscall + retn 4), hung off the net-held worker callback (the only caller
// is NetHeldCoopFailed, below).  On the +0x3C/+0x3E/+0x94 held gate: compute
// FieldMirrorCountSum() - *(this + 0xE0); when it exceeds 1 and the
// +0x3C/+0x3E bytes and the baseline are all set/positive, rebuild the
// +0xE4 shared wide slot's "%1"/%2 template (SeedWordStore over the
// 0x1DBE460 seed -> BankStringLookupAssign -> AssignSharedSlotWide, then
// SetSlotWide/WideSlotFormatInt/WideSlotReplaceAll for %1 and
// CNetLiveSystemGet/CNetLiveSystemStatusText/SharedSlotToWide for %2), then
// the +0x88/+0x8C bounds guard (__invalid_parameter_noinfo) and the
// NetSessionScreenBody(*(this + 0x7C), count, a2) dispatch.  Otherwise (the
// coop-failed branch): the +0x9D latch / CNetLiveSystem +6 / +0x498 byte
// gates into the +0x3F/+0x99 latch clears, the "GUI_SCREEN_COOP_FAILED"
// key (downgraded to _MODERATE / _STRICT by the OnlineNatTypeMapped
// CNetManagerGetSlot24 chain), the VMStateByte / VMCoreSlotCMenuCheck
// dispatch (StartupComponentGateByte -> GuiMessageScreenFlush(key, 0, 0),
// or the FadeRampScreenStep over *(CGUI + 0x38) + VMCoreQuitStep screen
// path), the stack CGameVersion built + copied into the engine version
// table, NetStateResumeWithCount and the section free.  Both arms end in
// the one-time CNetLiveSystem install + the +0x498 byte clear.
// [NOT byte-identical] placement-dependent (relative E8 calls throughout) and
// refs the high-VA globals (g_dword_1DBE460, g_unk_1CE78E4) -- C++
// reimplementation.
static void NetCoopFailedScreen(int obj, int a2)
{
    BYTE *b = (BYTE *)obj;

    if ((b[0x3C] != 0 && b[0x3E] != 0) || *(DWORD *)(b + 0x94) != 0)
    {
        int baseline = *(int *)(b + 0xE0);
        int delta = FieldMirrorCountSum() - baseline;
        if (delta > 1 && b[0x3C] != 0 && b[0x3E] != 0 && baseline > 0)
        {
            int pauseMgr = VmCorePauseManager_1(KoreGetVMCore());
            int seedWord = 0;                       // the original's stack word (var_68)
            SeedWordStore(&seedWord, g_dword_1DBE460);
            F3SharedBuffer *textSlot = 0;
            BankStringLookupAssign((void *)pauseMgr, &textSlot, &seedWord);
            AssignSharedSlotWide((F3SharedBuffer **)(b + 0xE4), &textSlot);
            ReleaseSharedSlotWide(&textSlot);
            SetSlotWide(&textSlot, L"%1", -1);
            F3SharedBuffer *numSlot = 0;
            WideSlotFormatInt(&numSlot, delta);
            WideSlotReplaceAll((F3SharedBuffer **)(b + 0xE4), &textSlot, &numSlot);
            ReleaseSharedSlotWide(&numSlot);
            ReleaseSharedSlotWide(&textSlot);
            SetSlotWide(&textSlot, L"%2", -1);
            // the original reuses the same stack word as the seed slot: from
            // here on it is the CNetLiveSystem status-text slot.
            F3SharedBuffer *statusSlot = (F3SharedBuffer *)(size_t)seedWord;
            CNetLiveSystemStatusText(CNetLiveSystemGet(), &statusSlot);
            F3SharedBuffer *wideSlot = 0;
            SharedSlotToWide(&statusSlot, &wideSlot);
            WideSlotReplaceAll((F3SharedBuffer **)(b + 0xE4), &textSlot, &wideSlot);
            ReleaseSharedSlotWide(&wideSlot);
            ReleaseSharedSlot(&statusSlot);
            ReleaseSharedSlotWide(&textSlot);
        }
        int count = *(int *)(b + 0x88);
        if (count > *(int *)(b + 0x8C))
            _invalid_parameter_noinfo();
        NetSessionScreenBody((void *)obj, *(int *)(b + 0x7C), count, a2);
    }
    else
    {
        int doScreen = 0;
        if (b[0x9D] != 0)
        {
            EnsureCNetLiveSystemInstalled();
            if (g_CNetLiveSystem[6] != 0)
                doScreen = 1;
        }
        if (doScreen == 0)
        {
            EnsureCNetLiveSystemInstalled();
            if (g_CNetLiveSystem[0x498] != 0)
                doScreen = 1;
        }
        if (doScreen != 0)
        {
            b[0x3F] = 0;
            b[0x99] = 0;
            EnsureCNetLiveSystemInstalled();
            g_CNetLiveSystem[6] = 0;

            F3SharedBuffer *keySlot = 0;
            SetSharedSlot(&keySlot, "GUI_SCREEN_COOP_FAILED", -1);
            GetGameEngine();                     // dead call (the original's shape)
            int nat = OnlineNatTypeMapped(CNetManagerGetSlot24(GetNetManager())) - 1;
            if (nat == 0)
                SetSaveGamePath(&keySlot, "GUI_SCREEN_COOP_FAILED_MODERATE");
            else if (nat == 1)
                SetSaveGamePath(&keySlot, "GUI_SCREEN_COOP_FAILED_STRICT");
            // else: keep the plain "GUI_SCREEN_COOP_FAILED" key

            if (VMStateByte() == 0 || VMCoreSlotCMenuCheck(KoreGetVMCore()) != 0)
            {
                if (StartupComponentGateByte() != 0)
                    GuiMessageScreenFlush((int)&keySlot, 0, 0);
            }
            else
            {
                DWORD gui = GetCGuiThisObject();
                FadeRampScreenStep((void *)(*(DWORD *)(gui + 0x38)), 0.0f, 0, 0);
                VMCoreQuitStep(KoreGetVMCore(), &keySlot);
            }

            DWORD version[23];                   // the 0x5C-byte CGameVersion
            CGameVersionCtor(version);
            VersionTableCopyLocalFrom(GetGameEngineVersionTable(GetGameEngine()), version);
            NetStateResumeWithCount((void *)obj);
            CGameVersionSectionsFree(version);
            ReleaseSharedSlot(&keySlot);
        }
    }

    EnsureCNetLiveSystemInstalled();
    g_CNetLiveSystem[0x498] = 0;
}


// sub_619A70 (0x619A70 - 0x619A8F) -- the net-held-gate worker callback
// (registered on the worker at +0x268 via SetNetHeldCoopFailed): when the net-manager
// held gate (NetManagerHeld -- the +0x10 slot's +0x3C/+0x3E/+0x94 gate) fires,
// resolve the net manager's +0x10 slot (NetManagerSlot10, the same object the
// gate checks) and kick the coop-failed screen step (NetCoopFailedScreen,
// sub_6904F0 -- implemented, see its comment) with a2 = 0.  The original's
// stack-arg idiom (push 0 before the GetNetManager call; sub_6904F0 returns
// via retn 4, popping the pushed 0) is simply the a2 = 0 stack argument.
// [NOT byte-identical] placement-dependent (relative E8 calls throughout) --
// C++ reimplementation; the gate thunk above already carries the same shape.
extern int NetHeldCoopFailed(void)
{
    int result = NetManagerHeld();
    if (result != 0)
    {
        void *nm = GetNetManager();
        NetCoopFailedScreen(NetManagerSlot10(nm), 0);
    }
    return result;
}


// Worker callback setters (thiscall, worker in ECX + one function pointer).
// The +0x25C setter is the byte-identical SetPauseGameOnVMState, the +0x260
// setter is the byte-identical SetMultiplayerPauseOnVMState, the +0x264
// setter is the byte-identical SetArmedPauseOnVMState and the +0x268 setter is
// the byte-identical SetNetHeldCoopFailed (worker.cpp).

//  FinalizeModelHeaders  (0x18013B0 - 0x18013C6)  -- forwards the 28-byte
//  "globals_model_headers" SSO string to the file-subsystem validation chain
//  (sub_1811F50 / sub_1819080 / sub_181B6E0) and returns the string.
//  [NOT byte-identical] placement-dependent (the E8 call to sub_1811F50).
//
//  Faithful call sequence (the original's bytes at 0x18013B0 - 0x18013C6):
//    eax = param2 (&string); esi = param2; push eax; push esi;
//    call sub_1811F50 (this=ecx, param1=param2=&string); eax = esi; return esi.
//  The callee chain (sub_1819080 / sub_181B6E0 / sub_181AF00 / sub_724E10 /
//  sub_6F9AE0 / __invalid_parameter_noinfo) is NOT implemented in this project.
//  Established from the callee's bytes (0x1811F50 - 0x1811F81 + 0x1819080):
//  in the normal case (vtable set + the string's len != 0) sub_1819080 always
//  returns 0, so sub_1811F50 takes its else branch and WRITES the string's
//  first dword to 0 before returning it.  That side effect is reproduced here;
//  the caller then stores the zeroed first dword into the engine's +0x7C slot.
//  The a1 (out-holder) parameter is ignored, exactly as the original does.
extern void *FinalizeModelHeaders(void *obj, void *a, void *b)
{
    (void)obj;       // the file-subsystem object (this, passed through)
    (void)b;         // the out-holder (a1) -- ignored by the callee
    *(void **)a = 0; // sub_1811F50's else branch (the normal case)
    return a;
}

// 0x18E8CD0 - 0x18E8D31 -- SetEngineService
// [NOT byte-identical] placement-dependent (relative calls to the impl
// builder / pair teardown and the LHAlloc / InterlockedDecrement /
// InitializeCriticalSection IAT slots).
//
// Installs the engine-service object + SEH cleanup pair (dword_20FD1AC /
// dword_20FD1B0):
//   12-byte object { vtable (&off_1BE7424), impl, sehBlock } built by
//   BuildEngineServiceObject (sub_18E8C60): the 136-byte impl object via
//   EngineServiceInitImpl (sub_57AEC0 + sub_57E260), and the impl's own
//   12-byte SEH block { refcount = 1, handler = DisposeEngineServiceImpl
//   (sub_57CC30), arg = the impl }.
//   The pair block is 12 bytes { refcount = 1, handler = DisposeEngineService
//   (sub_57CC50), arg = the object }.
//
// The old pair is released first (ReleaseEngineServicePair -- sub_57FDF0:
// decrement the old block's refcount; on zero dispatch the old handler with
// the old arg, then LHFree the block; both globals are cleared). The new
// object is stored in g_engineServiceObject, and -- when non-null and the SEH
// block allocation succeeds -- the fresh block is stored in
// g_engineServiceSehBlock. The return value is the sub_57FDF0 result (or the
// fresh block pointer) -- both callers discard it, exactly as the original.
static void *g_engineServiceObject = 0;    // dword_20FD1AC

static void *g_engineServiceSehBlock = 0;  // dword_20FD1B0

static void *g_engineServiceVtable[2] = { (void *)F3StubRelease, 0 };


// The 136-byte engine-service impl object (sub_57AEC0 / sub_57E260).
// [NOT byte-identical] placement-dependent (relative calls to LHAlloc and
// InitializeCriticalSection); documented deviations: the 48-byte head's zero
// stores are unconditional when the allocation succeeds (the original's
// lea-vs-zero guards are only reachable when v1 == 0, where the original
// would crash on the [v1+2C] store -- it is treated as a fatal alloc failure
// here and the head is simply left 0), and no fields other than the
// documented ones are zeroed.
static void *EngineServiceInitImpl(void *impl)
{
    char *p = (char *)impl;
    p[0] = 0;
    *(DWORD *)(p + 0x30) = 0;
    *(DWORD *)(p + 0x34) = 0;
    *(DWORD *)(p + 0x38) = 0;
    *(DWORD *)(p + 0x44) = 0;
    *(DWORD *)(p + 0x48) = 0;
    *(DWORD *)(p + 0x4C) = 0;
    // the self-linked 48-byte list head (sub_57E260): [0]/[4]/[8] = head,
    // byte 0x2C = 1 (0x2D = 1 follows in the original's TailCall idiom)
    void *head = LHAlloc(48);
    if (head != 0)
    {
        *(DWORD *)((char *)head + 0x00) = (DWORD)head;
        *(DWORD *)((char *)head + 0x04) = (DWORD)head;
        *(DWORD *)((char *)head + 0x08) = (DWORD)head;
        ((BYTE *)head)[0x2C] = 1;
        ((BYTE *)head)[0x2D] = 1;
    }
    *(void **)(p + 0x18) = head;
    *(DWORD *)(p + 0x1C) = 0;
    // the +0x50 4-byte back-pointer block (the original allocates it even
    // on failure; the back-pointer content is only written on success)
    void *block = LHAlloc(4);
    if (block != 0)
        *(void **)block = (void *)(p + 0x50);
    *(void **)(p + 0x50) = block;
    InitializeCriticalSection((LPCRITICAL_SECTION)(p + 112));
    return impl;
}


// The impl-object destructor (sub_57CC30): the deep impl teardown (sub_57DAF0,
// the +0x44/+0x48 and +0x30/+0x34 sub-pair lists + the sub_57C3F0 / sub_580DA0
// release chain) is a documented no-op here -- the lists are empty in this
// build and the impl is never released (the service-stop step is a stub), so
// nothing observable runs beyond the critical-section release.
static int DisposeEngineServiceImpl(int arg)
{
    if (arg == 0)
        return 0;
    DeleteCriticalSection((LPCRITICAL_SECTION)((char *)arg + 112));
    LHFree((void *)arg);
    return 0;
}


// The deleting-destructor dispatcher for the 12-byte object (sub_57CC50):
// obj->vtable[0](obj, 1).
static int DisposeEngineService(int arg)
{
    if (arg == 0)
        return 0;
    void **vt = *(void ***)(void *)arg;
    return ((int (*)(void *, int))vt[0])((void *)arg, 1);
}


// The 12-byte object builder (sub_18E8C60) -- returns the (new) 12-byte object.
static void *BuildEngineServiceObject(void *obj)
{
    *(void **)obj = g_engineServiceVtable;
    void *impl = LHAlloc(136);
    if (impl != 0)
        impl = EngineServiceInitImpl(impl);
    *(void **)((char *)obj + 4) = impl;
    if (impl != 0)
    {
        void *block = LHAlloc(12);
        if (block != 0)
        {
            *(DWORD *)block = 1;                              // refcount
            *(void **)((char *)block + 4) = (void *)DisposeEngineServiceImpl;
            *(DWORD *)((char *)block + 8) = (DWORD)impl;
            *(void **)((char *)obj + 8) = block;
        }
        else
        {
            *(void **)((char *)obj + 8) = 0;
        }
    }
    else
    {
        *(void **)((char *)obj + 8) = 0;
    }
    return obj;
}


// The pair teardown (sub_57FDF0) -- decrement the old block's refcount; on
// zero dispatch its handler with its arg, then LHFree the block. Both globals
// are cleared. Returns the decrement result (0 when there is no block or the
// refcount reached zero -- the original returns the heap-free return value in
// the zero case, which no caller reads).
static int ReleaseEngineServicePair(void)
{
    void *block = g_engineServiceSehBlock;
    int result = 0;
    if (block != 0)
    {
        result = InterlockedDecrement((volatile LONG *)block);
        if (result == 0)
        {
            ((int (*)(int))*(void **)((char *)block + 4))((int)*(DWORD *)((char *)block + 8));
            LHFree(block);
        }
    }
    g_engineServiceObject = 0;
    g_engineServiceSehBlock = 0;
    return result;
}


// The pair installer (sub_18E8CD0).
extern int SetEngineService(void)
{
    void *obj = LHAlloc(12);
    if (obj != 0)
        obj = BuildEngineServiceObject(obj);
    else
        obj = 0;
    int result = ReleaseEngineServicePair();
    g_engineServiceObject = obj;
    if (obj != 0)
    {
        void *block = LHAlloc(12);
        if (block != 0)
        {
            *(DWORD *)block = 1;                              // refcount
            *(void **)((char *)block + 4) = (void *)DisposeEngineService;
            *(DWORD *)((char *)block + 8) = (DWORD)obj;
            g_engineServiceSehBlock = block;
            return (int)block;
        }
        g_engineServiceSehBlock = 0;
        return 0;
    }
    return result;
}

//  GetEngineService  (0x18E8960 - 0x18E8966)  -- return the current engine-service object
//  [NOT byte-identical] placement-independent but references the high-VA
//  global dword_20FD1AC (0x020FD1AC) not present in this build.
//  A tiny getter (mov eax, dword_20FD1AC; retn) used pervasively by the
//  engine to reach the current engine-service object.
extern void *GetEngineService(void)
{
    return g_engineServiceObject;
}

//  ForwardEngineServiceImpl  (0x18E8D50 - 0x18E8D58)  -- engine-service object
//  tail-call thunk: load the +4 impl and tail-jump to the impl worker
//  (RecordArrayInsertAbsent, 0x57B160 -- implemented in gamemain_gui.cpp
//  beside the record-array family), forwarding the two stack args (the
//  registry key and the listener) exactly as the original's E9 jmp does.
//  [NOT byte-identical] the original is an 8-byte tail-call
//  (mov ecx, [ecx+4]; jmp sub_57B160) whose E9 displacement is
//  placement-dependent, so it is implemented in C++ with a direct call
//  instead of the inline tail jump.
extern void ForwardEngineServiceImpl(void *obj, int key, void *listener)
{
    // mov ecx, [ecx+4]
    void *impl = *(void **)((char *)obj + 4);
    RecordArrayInsertAbsent(impl, key, listener);   // tail call: forward to the worker
}

//  SetEngineStartedFlag  (0x18E7180 - 0x18E7188)  -- 8-byte thunk: set the
//  engine-started flag (byte_2075F2B) to 1.  [NOT byte-identical] the original
//  stores to the high-VA global 0x2075F2B not present in this build, so it is
//  implemented in C++ over a static global.
extern void SetEngineStartedFlag(void) { g_byte_2075F2B = 1; }

//  TextureStreamerCs  -- lazy-init the Texture Streamer critical section
//  (stru_20FD1B4).  The original relies on stru_20FD1B4 being initialized at
//  startup; here we InitializeCriticalSection on first use (the same
//  lazy-init pattern as MgrCs above).
static CRITICAL_SECTION *TextureStreamerCs(void)
{
    if (!g_cs_20FD1B4Init) { InitializeCriticalSection(&g_cs_20FD1B4); g_cs_20FD1B4Init = 1; }
    return &g_cs_20FD1B4;
}

// ============================================================
//  The texture-streamer request objects, the four streamer
//  red-black trees and TextureStreamerWork (0x18E7FC0).
// ============================================================
//
// The streamer owns four 32-byte red-black-tree objects (the same
// {wrapper, pad, end-node, count} shape as engine/banktree.h's bank tree and
// gamemain.h's F3OptionMap) plus two 16-byte ref slots:
//
//   0x20FD1CC  g_texTreePending   -- the queued requests (the work list the
//                                    streamer drains, at most 16 per pass)
//   0x20FD1EC  g_texTreeResident  -- the loaded / resident requests
//   0x20FD20C  g_texTreeLoad      -- the requests re-queued for loading
//   0x20FD22C  g_texTreeHold      -- the requests parked behind the +0x88 gate
//   0x20FD270  g_texCurrent       -- the {key0,key1,key2,req} slot of the
//                                    request the streamer is serving right now
//   0x20FD280  g_texSecond        -- the same slot for the resident request
//                                    the retire phase works on
//
// Every tree node is a 32-byte block: {left +0x00, parent +0x04, right +0x08,
// key +0x0C..+0x17, req +0x18, colour +0x1C, end-flag +0x1D} -- colour 0 =
// red, 1 = black; the end node carries end-flag 1 and points at itself.  The
// 12-byte key compares lexicographically (key0, key1, key2 -- all unsigned)
// and the 16-byte node payload (key + req) is what the ref helpers copy.
//
// The request object (the tree value and the ref target) is F3TexRequest: a
// CIVCountedPointeeBase (vtable +0x00, ref count +0x04, Release = vt[1],
// AddRef = vt[2] through the project's F3_VT idiom) that keeps its own copy of
// the key at +0x0C..+0x14, the async-load handle at +0x74, the priority at
// +0x78 (3 = finished), the ordering key at +0x7C, the two flag bytes at +0x80
// / +0x88 and its construction sequence number at +0x8C.  g_dword_2075F34 is
// the shared construction counter that stamps +0x8C, so a *smaller* stamp
// means a *newer* request -- the ordering both pick loops use.

//  The streamer request object (0x90 bytes).  Field names follow the only
//  offsets the ported code actually reads / writes; the gaps are padding.
typedef struct F3TexRequest
{
    void   *vtable;              // +0x00  CIVCountedPointeeBase
    volatile LONG refCount;      // +0x04  (LONG so the Interlocked* overload resolves)
    DWORD   pad08;               // +0x08
    DWORD   key0;                // +0x0C  the 12-byte tree key
    DWORD   key1;                // +0x10
    DWORD   key2;                // +0x14
    DWORD   typeTag;             // +0x18  0xABCBBBF3 selects the indexed path
    DWORD   kind;                // +0x1C  4 on the indexed path
    DWORD   span;                // +0x20
    BYTE    pad24[4];            // +0x24
    BYTE    subFlags;            // +0x28  (& 0x11 gates the indexed path)
    BYTE    pad29[27];           // +0x29 .. +0x43
    int    *offsets;             // +0x44  the indexed offset table
    BYTE    pad48[44];           // +0x48 .. +0x73
    void   *handle;              // +0x74  the async-load handle object
    int     priority;            // +0x78  3 = finished
    DWORD   order;               // +0x7C  tie-break (smaller wins)
    BYTE    flags;               // +0x80  bit 0: re-queue for loading
    BYTE    pad81[3];            // +0x81
    DWORD   index;               // +0x84  the indexed-path index
    BYTE    ready;               // +0x88  set by TextureRequestPump
    BYTE    pad89[3];            // +0x89
    DWORD   stamp;               // +0x8C  construction sequence (smaller = newer)
} F3TexRequest;                  // 0x90 bytes

//  The 16-byte node payload / ref slot: the 12-byte key plus the refcounted
//  request.  This is the block the ref helpers below copy and the block
//  TexTreeInsert takes as its key argument.
typedef struct F3TexRefPtr
{
    DWORD         key0;          // +0x00
    DWORD         key1;          // +0x04
    DWORD         key2;          // +0x08
    F3TexRequest *req;           // +0x0C  {vtable, refCount} object
} F3TexRefPtr;                   // 16 bytes

//  One 32-byte red-black-tree node (see the layout note above).
typedef struct F3TexNode
{
    F3TexNode    *left;          // +0x00
    F3TexNode    *parent;        // +0x04
    F3TexNode    *right;         // +0x08
    DWORD         key0;          // +0x0C
    DWORD         key1;          // +0x10
    DWORD         key2;          // +0x14
    F3TexRequest *req;           // +0x18
    BYTE          color;         // +0x1C  0 = red, 1 = black
    BYTE          isEnd;         // +0x1D  1 on the sentinel node
    BYTE          pad1E[2];      // +0x1E
} F3TexNode;                     // 32 bytes

//  The 32-byte tree object (the bank-tree / option-map shape).
typedef struct F3TexTree
{
    void        **wrapper;       // +0x00  the 4-byte heap block { &tree }
    DWORD         pad04[5];      // +0x04 .. +0x17 (untouched by the port)
    F3TexNode    *end;           // +0x18  the sentinel / end node
    DWORD         count;         // +0x1C
} F3TexTree;                     // 32 bytes

//  The 8-byte {tree-wrapper, node} iterator pair the tree helpers thread
//  through (the caller passes the address of its two stack slots).
typedef struct F3TexTreePair
{
    void        **tree;          // +0x00  the tree's wrapper block
    F3TexNode    *node;          // +0x04
} F3TexTreePair;                 // 8 bytes

//  The 12-byte insert result (the pair plus the inserted flag).
typedef struct F3TexInsertResult
{
    void        **tree;          // +0x00
    F3TexNode    *node;          // +0x04
    BYTE          inserted;      // +0x08  1 = a fresh node was built
} F3TexInsertResult;             // 12 bytes

static F3TexTree g_texTreePending;    // 0x20FD1CC -- the queued requests
static F3TexTree g_texTreeResident;   // 0x20FD1EC -- the loaded requests
static F3TexTree g_texTreeLoad;       // 0x20FD20C -- re-queued for loading
static F3TexTree g_texTreeHold;       // 0x20FD22C -- parked behind +0x88
static F3TexRefPtr g_texCurrent;      // 0x20FD270 -- the request being served
static F3TexRefPtr g_texSecond;       // 0x20FD280 -- the retire-phase request
static DWORD g_dword_2075F34 = 0;     // 0x2075F34 -- the request stamp counter

//  The two globals the mip-pool flush (sub_1_18EED50) walks: the list head at
//  0x20FD254 (a {wrapper} block, initialised by sub_1_5839A0) and the 32-byte
//  self-linked end node at 0x20FD268.  Both belong to the mip-pool module; the
//  statics here keep the port local (the same idiom gamethread.cpp uses for
//  the collection sentinels).
static void **g_dword_20FD254 = 0;    // 0x20FD254 -- the mip-pool list wrapper
static void  *g_dword_20FD268 = 0;    // 0x20FD268 -- the mip-pool end node

// ---- the ref-pointer helpers -----------------------------------------------

//  TextureRefPtrRelease  (sub_1_583840, 0x583850 - 0x5838A2) -- drop the ref
//  in `p` (Release through vt[1] when the count hits 0) and null the slot.
//  The original is `retn` with the pointer in ESI; declared object-first per
//  the project convention.  [NOT byte-identical] placement-dependent.
static void TextureRefPtrRelease(F3TexRefPtr *p)
{
    F3TexRequest *r = p->req;
    if (r != 0) {
        if (InterlockedDecrement(&r->refCount) == 0)
            ((void (WINAPI *)(void *))F3_VT(r)[1])(r);
        p->req = 0;
    }
}

//  TextureRefPtrReleaseDup  (sub_1_583930, 0x583940 - 0x583992) -- the
//  byte-for-byte twin of TextureRefPtrRelease (the original carries two
//  copies; this is the one sub_1_583AF0 and the streamer's insert paths call).
static void TextureRefPtrReleaseDup(F3TexRefPtr *p)
{
    F3TexRequest *r = p->req;
    if (r != 0) {
        if (InterlockedDecrement(&r->refCount) == 0)
            ((void (WINAPI *)(void *))F3_VT(r)[1])(r);
        p->req = 0;
    }
}

//  TextureRefPtrAssign  (sub_1_5838A0, 0x5838B0 - 0x583940) -- `dst = src`:
//  copy the 12 key bytes, then swap the ref (Release the old one when it
//  differs, AddRef the new one).  Returns dst (the original returns ESI).
static F3TexRefPtr *TextureRefPtrAssign(F3TexRefPtr *dst, const F3TexRefPtr *src)
{
    dst->key0 = src->key0;
    dst->key1 = src->key1;
    dst->key2 = src->key2;
    if (dst->req != src->req) {
        if (dst->req != 0) {
            if (InterlockedDecrement(&dst->req->refCount) == 0)
                ((void (WINAPI *)(void *))F3_VT(dst->req)[1])(dst->req);
            dst->req = 0;
        }
        dst->req = src->req;
        if (dst->req != 0)
            InterlockedIncrement(&dst->req->refCount);
    }
    return dst;
}

//  TextureRefPtrCopyAddRef  (sub_1_5854D0, 0x5854E0 - 0x585534) -- copy the
//  whole 16-byte slot from `src` into `dst` and AddRef the copied request
//  (the old dst ref is *not* released -- the caller does that separately with
//  TextureRefPtrReleaseDup).  `retn 4` in the original (one stack arg).
static F3TexRefPtr *TextureRefPtrCopyAddRef(F3TexRefPtr *dst, const F3TexRefPtr *src)
{
    dst->key0 = src->key0;
    dst->key1 = src->key1;
    dst->key2 = src->key2;
    dst->req = src->req;
    if (dst->req != 0)
        InterlockedIncrement(&dst->req->refCount);
    return dst;
}

//  TextureRefPtrCopyAddRefDup  (sub_1_585470, 0x585480 - 0x5854D4) -- the
//  identical twin of TextureRefPtrCopyAddRef (the second copy the original
//  carries; the retire phase's second-phase copy goes through it).
static F3TexRefPtr *TextureRefPtrCopyAddRefDup(F3TexRefPtr *dst, const F3TexRefPtr *src)
{
    dst->key0 = src->key0;
    dst->key1 = src->key1;
    dst->key2 = src->key2;
    dst->req = src->req;
    if (dst->req != 0)
        InterlockedIncrement(&dst->req->refCount);
    return dst;
}

//  TextureNodePayloadCopy  (sub_1_585380, 0x585390 - 0x5853E3) -- the same
//  copy-and-AddRef used to seed a freshly allocated tree node's payload.
static F3TexRefPtr *TextureNodePayloadCopy(F3TexRefPtr *dst, const F3TexRefPtr *src)
{
    return TextureRefPtrCopyAddRef(dst, src);
}

//  TextureRefPtrCopyTail  (sub_1_584230, 0x584240 - 0x584293) -- copy the 12
//  key bytes from `src` into `dst` but take `dst->req` from the separate ref
//  slot `reqSlot` (AddRef when non-null).  Only TextureRefPtrReset uses it.
static F3TexRefPtr *TextureRefPtrCopyTail(F3TexRefPtr *dst, const F3TexRefPtr *src,
                                          F3TexRequest **reqSlot)
{
    dst->key0 = src->key0;
    dst->key1 = src->key1;
    dst->key2 = src->key2;
    dst->req = *reqSlot;
    if (dst->req != 0)
        InterlockedIncrement(&dst->req->refCount);
    return dst;
}

//  TextureRefPtrReset  (sub_1_18E7770, 0x18E7780 - 0x18E77F3) -- clear a ref
//  slot through a scratch copy: zero the scratch, copy it into `p` (picking
//  the ref out of the scratch's own req slot), release the scratch's ref and
//  return `p`.  The streamer uses it to empty g_texCurrent / g_texSecond.
//  [NOT byte-identical] the original is a `__usercall` (the pointer in ESI,
//  returned in EAX).
static F3TexRefPtr *TextureRefPtrReset(F3TexRefPtr *p)
{
    F3TexRefPtr scratch;
    scratch.key0 = 0;
    scratch.key1 = 0;
    scratch.key2 = 0;
    scratch.req = 0;
    TextureRefPtrCopyTail(p, &scratch, &scratch.req);
    if (scratch.req != 0 && InterlockedDecrement(&scratch.req->refCount) == 0)
        ((void (WINAPI *)(void *))F3_VT(scratch.req)[1])(scratch.req);
    return p;
}

// ---- the red-black-tree helpers --------------------------------------------

//  TextureTreeInit -- the stand-in for sub_1_1A5A0D0's static tree init (the
//  wrapper LHAlloc(4) block holding { &tree } plus the 32-byte self-linked
//  end node with colour 1 / end-flag 1 and the zeroed count).  The original
//  runs it once at module init; here each tree is initialised on first use
//  (the lazy-init idiom TextureStreamerCs above uses), so the trees are
//  usable before anything else has run.
static void TextureTreeInit(F3TexTree *t)
{
    if (t->end != 0)
        return;
    t->end = (F3TexNode *)LHAlloc(32u);
    if (t->end == 0)
        return;
    {
        void **w = (void **)LHAlloc(4u);
        if (w != 0)
            *w = (void *)t;
        t->wrapper = w;
    }
    t->end->left = t->end;
    t->end->parent = t->end;
    t->end->right = t->end;
    t->end->key0 = 0;
    t->end->key1 = 0;
    t->end->key2 = 0;
    t->end->req = 0;
    t->end->color = 1;
    t->end->isEnd = 1;
    t->count = 0;
}

//  TextureTreeIterNext  (sub_1_585180, 0x585190 - 0x5851F1) -- advance an
//  in-order {tree, node} iterator in place.  The wrapper word is validated
//  non-null and the node must not be the end node (F3InvalidParam otherwise),
//  then the successor is the leftmost node of the right subtree or the first
//  ancestor the iterator is not the right child of.
static void TextureTreeIterNext(F3TexTreePair *it)
{
    F3TexNode *node;
    F3TexNode *right;

    if (it->tree == 0)
        F3InvalidParam();
    node = it->node;
    if (node->isEnd != 0) {
        F3InvalidParam();
        return;
    }
    right = node->right;
    if (right->isEnd != 0) {
        F3TexNode *up = node->parent;
        while (up->isEnd == 0) {
            if (it->node != up->right)
                break;
            it->node = up;
            up = up->parent;
        }
        it->node = up;
    } else {
        F3TexNode *cur = right;
        F3TexNode *nxt = cur->left;
        while (nxt->isEnd == 0) {
            cur = nxt;
            nxt = cur->left;
        }
        it->node = cur;
    }
}

//  TextureTreeIterPrev  (sub_1_5852D0, 0x5852E0 - 0x585357) -- the mirror
//  image of TextureTreeIterNext (same wrapper / end-node validation).
static void TextureTreeIterPrev(F3TexTreePair *it)
{
    F3TexNode *node;
    F3TexNode *left;

    if (it->tree == 0)
        F3InvalidParam();
    node = it->node;
    if (node->isEnd != 0) {
        F3TexNode *prev = node->right;
        it->node = prev;
        if (prev->isEnd == 0)
            return;
        F3InvalidParam();
        return;
    }
    left = node->left;
    if (left->isEnd != 0) {
        F3TexNode *up = node->parent;
        while (up->isEnd == 0) {
            if (it->node != up->left)
                break;
            it->node = up;
            up = up->parent;
        }
        if (it->node->isEnd != 0) {
            F3InvalidParam();
            return;
        }
        it->node = up;
    } else {
        F3TexNode *cur = left;
        F3TexNode *nxt = cur->right;
        while (nxt->isEnd == 0) {
            cur = nxt;
            nxt = cur->right;
        }
        it->node = cur;
    }
}

//  TextureTreeRotateLeft  (sub_1_584B40, 0x584B50 - 0x584B9C) -- promote
//  `n->right` over `n` (thiscall + `retn 4`: the node in ECX, the tree on the
//  stack).  Re-links the sentinel's root / leftmost / rightmost words when
//  `n` was the root or an end-edge child.
static void TextureTreeRotateLeft(F3TexNode *n, F3TexTree *tree)
{
    F3TexNode *r = n->right;
    F3TexNode *end;
    F3TexNode *p;

    n->right = r->left;
    if (r->left->isEnd == 0)
        r->left->parent = n;
    r->parent = n->parent;
    end = tree->end;
    if (n == end->parent) {
        end->parent = r;
        r->left = n;
        n->parent = r;
        return;
    }
    p = n->parent;
    if (n == p->left)
        p->left = r;
    else
        p->right = r;
    r->left = n;
    n->parent = r;
}

//  TextureTreeRotateRight  (sub_1_584BF0, 0x584C00 - 0x584C50) -- the mirror
//  image (promote `n->left`).
static void TextureTreeRotateRight(F3TexNode *n, F3TexTree *tree)
{
    F3TexNode *r = n->left;
    F3TexNode *end;
    F3TexNode *p;

    n->left = r->right;
    if (r->right->isEnd == 0)
        r->right->parent = n;
    r->parent = n->parent;
    end = tree->end;
    if (n == end->parent) {
        end->parent = r;
        r->right = n;
        n->parent = r;
        return;
    }
    p = n->parent;
    if (n == p->right)
        p->right = r;
    else
        p->left = r;
    r->right = n;
    n->parent = r;
}

//  TextureTreeRightmost  (sub_1_584B90, 0x584BA0 - 0x584BC8) -- walk the
//  right spine from `n` and return the last real (non-end) node.
static F3TexNode *TextureTreeRightmost(F3TexNode *n)
{
    while (n->right->isEnd == 0)
        n = n->right;
    return n;
}

//  TextureTreeInsertNode  (sub_1_5848F0, 0x584900 - 0x584A66 + the fix-up)
//  -- allocate a 32-byte node, seed its payload with `src` (copy + AddRef),
//  colour it red, link it under `parent` (as the left child when `isLeft`)
//  and run the MSVC _Rb_tree insert fix-up.  `count >= 0xFFFFFFFE` throws
//  std::length_error("map/set<T> too long").  Writes the {wrapper, node}
//  pair to `out` and returns it.
//
//  Original: the parent in EAX, the tree in EDI, three stack args (out, the
//  isLeft flag, the payload) and `retn 0xC`; declared here in that order.
static F3TexInsertResult *TextureTreeInsertNode(F3TexNode *parent, F3TexTree *tree,
                                                F3TexInsertResult *out, int isLeft,
                                                const F3TexRefPtr *src)
{
    F3TexNode *end = tree->end;
    F3TexNode *n;
    F3TexNode *walker;

    if (tree->count >= 0xFFFFFFFEu)
        throw std::length_error("map/set<T> too long");
    n = (F3TexNode *)LHAlloc(32u);
    if (n != 0) {
        n->left = end;
        n->parent = parent;
        n->right = end;
        TextureNodePayloadCopy((F3TexRefPtr *)((char *)n + 0x0C), src);
        n->color = 0;
        n->isEnd = 0;
    }
    tree->count += 1;
    if (parent == end) {
        end->parent = n;
        end->left = n;
        end->right = n;
    } else if (isLeft) {
        parent->left = n;
        if (parent == end->left)
            end->left = n;
    } else {
        parent->right = n;
        if (parent == end->right)
            end->right = n;
    }
    // ---- the insert fix-up (the original's 0x584A5A .. 0x584B19 loop) ----
    walker = n;
    while (walker->parent->color == 0) {
        F3TexNode *g = walker->parent;      // the grandparent
        F3TexNode *p = g->parent;
        F3TexNode *u;
        if (g == p->left) {
            u = p->right;
            if (u->color != 0) {            // the uncle is red
                if (walker == g->right) {
                    walker = g;
                    TextureTreeRotateLeft(walker, tree);
                }
                g->parent->color = 1;
                g->parent->parent->color = 0;
                walker = g->parent;
                TextureTreeRotateRight(walker, tree);
            } else {                        // the uncle is black
                g->color = 1;
                p->color = 1;
                g->parent->color = 0;
                walker = g->parent;
                TextureTreeRotateLeft(walker, tree);
            }
        } else {
            u = p->left;
            if (u->color != 0) {            // the uncle is red
                if (walker == g->left) {
                    walker = g;
                    TextureTreeRotateRight(walker, tree);
                }
                g->parent->color = 1;
                g->parent->parent->color = 0;
                walker = g->parent;
                TextureTreeRotateLeft(walker, tree);
            } else {                        // the uncle is black
                g->color = 1;
                u->color = 1;
                g->parent->color = 0;
                walker = g->parent;
                TextureTreeRotateRight(walker, tree);
            }
        }
    }
    end->parent->color = 1;                 // the root goes black
    out->tree = tree->wrapper;
    out->node = n;
    return out;
}

//  TextureTreeInsert  (sub_1_583C60, 0x583C70 - 0x583DA0) -- find-or-insert:
//  thiscall + `retn 8` (the 16-byte key/payload in ECX, the tree object and
//  the 12-byte out struct on the stack, the callee pops both).  Descends the
//  tree to the key's position; when the slot is empty (or the key sorts
//  before the located node) it builds the node through TextureTreeInsertNode
//  and reports inserted = 1, otherwise it reports the located node with
//  inserted = 0.  The out struct is {tree-wrapper, node, inserted}.
static F3TexInsertResult *TextureTreeInsert(const F3TexRefPtr *key, F3TexTree *tree,
                                            F3TexInsertResult *out)
{
    F3TexNode *end = tree->end;
    F3TexNode *node;
    F3TexNode *last;
    F3TexNode *descent;          // the position the descent stopped at
    int less = 1;
    F3TexTreePair it;
    F3TexInsertResult scratch;

    node = end->parent;                     // the root
    last = end;
    if (node->isEnd == 0) {
        for (;;) {
            last = node;
            if (key->key0 < node->key0)      less = 1;
            else if (key->key0 > node->key0) less = 0;
            else if (key->key1 < node->key1) less = 1;
            else if (key->key1 > node->key1) less = 0;
            else                             less = (key->key2 < node->key2);
            node = less ? node->left : node->right;
            if (node->isEnd != 0)
                break;
        }
    }
    descent = node;
    it.tree = tree->wrapper;
    it.node = node;
    if (less != 0) {
        // the key sorts before everything currently in the tree
        if (tree->wrapper == 0)
            F3InvalidParam();
        if (last == end->left) {
            TextureTreeInsertNode(descent, tree, &scratch, 1, key);
            out->tree = scratch.tree;
            out->node = scratch.node;
            out->inserted = 1;
            return out;
        }
        TextureTreeIterPrev(&it);           // step back to the predecessor
        node = it.node;                     // the comparison node moves back;
        last = it.node;                     // `descent` stays the insert point
    }
    if (node->key0 < key->key0)
        goto build;
    if (node->key0 > key->key0)
        goto found;
    if (node->key1 < key->key1)
        goto build;
    if (node->key1 > key->key1)
        goto found;
    if (node->key2 >= key->key2)
        goto found;
build:
    TextureTreeInsertNode(descent, tree, &scratch, less, key);
    out->tree = scratch.tree;
    out->node = scratch.node;
    out->inserted = 1;
    return out;
found:
    (void)last;
    out->tree = it.tree;
    out->node = node;
    out->inserted = 0;
    return out;
}

//  TextureTreeErase  (sub_1_583DA0, 0x583DB0 - 0x584129) -- unlink and free
//  one node.  Four stack args (the tree object, the {tree, node} out pair, the
//  iterator's wrapper word and the node) and `retn 0x10` in the original;
//  `iterTree`/`node` double as the {wrapper, node} iterator pair the original
//  feeds to TextureTreeIterNext (its result is dropped).  The erased node's
//  own ref is dropped and the block freed through the 0x2075B24 allocator
//  table's slot 4; the tree's count is decremented and the out pair written
//  with {tree->wrapper, node}.
static F3TexTreePair *TextureTreeErase(F3TexTree *tree, F3TexTreePair *out,
                                       void **iterTree, F3TexNode *node)
{
    F3TexNode *end = tree->end;
    F3TexNode *sub;                 // the node spliced in for `node`
    F3TexNode *parent;              // the parent walker
    F3TexTreePair iter;

    if (node->isEnd != 0)
        throw std::out_of_range("invalid map/set<T> iterator");

    iter.tree = iterTree;
    iter.node = node;
    TextureTreeIterNext(&iter);

    // ---- pick the splice-in node ----------------------------------------
    if (node->left->isEnd != 0) {
        sub = node->right;
    } else if (node->right->isEnd != 0) {
        sub = node->left;
    } else {
        // two real children: the in-order successor is the leftmost node of
        // the right subtree, which for this shape is node->left->right.
        sub = node->left->right;
        if (node->left != node) {
            // the in-order successor splice (the original's 0x583F5D block):
            // lift node->left over the erased node, hand the colour down and
            // re-point the splice-in node at node->right.
            F3TexNode *lift = node->left;
            F3TexNode *keep;
            sub->parent = lift;
            sub->left = lift;
            if (sub == node->right)
                keep = sub;
            else if (sub->isEnd != 0)
                keep = sub;
            else
                keep = sub->parent;
            sub->parent = keep;
            keep->left = sub;
            sub = node->right;
            sub->parent = lift;
            if (end->parent == node)
                end->parent = lift;
            else if (node->parent->left == node)
                node->parent->left = lift;
            else
                node->parent->right = lift;
            lift->parent = node->parent;
            if (lift != node) {
                BYTE c = lift->color;
                lift->color = node->color;
                node->color = c;
            }
        }
    }
    parent = node->parent;
    if (sub->isEnd == 0)
        sub->parent = parent;
    if (end->parent == node)
        end->parent = sub;
    else if (parent->left == node)
        parent->left = sub;
    else
        parent->right = sub;
    if (end->left == node) {
        F3TexNode *newLeft;
        if (sub->isEnd != 0)
            newLeft = parent;
        else {
            newLeft = sub;
            while (newLeft->left->isEnd == 0)
                newLeft = newLeft->left;
        }
        end->left = newLeft;
    }
    if (end->right == node) {
        if (sub->isEnd != 0)
            end->right = parent;
        else
            end->right = TextureTreeRightmost(sub);
    }
    // ---- the erase fix-up (the original's 0x583FBA .. 0x5840C9 loop) -----
    //
    // `sub` walks down towards the root while `parent` tracks its parent; each
    // round recolours / rotates through the sibling until `sub` is the root or
    // turns black, then the pair advances one level (the original's 0x584083
    // block) and the test repeats.
    if (node->color == 1) {
        for (;;) {
            F3TexNode *sib;
            if (sub == end->parent)
                break;
            if (sub->color != 1)
                break;
            if (sub == parent->left) {
                sib = parent->right;
                if (sib->color == 0) {
                    sib->color = 1;
                    parent->color = 0;
                    TextureTreeRotateLeft(parent, tree);
                    sib = parent->right;
                }
                if (sib->isEnd == 0
                    && !(sib->left->color == 1 && sib->right->color == 1)) {
                    if (sib->right->color != 1)
                        sib->left->color = 1;
                    sib->color = 0;
                    TextureTreeRotateRight(sib, tree);
                    sib = parent->right;
                    sib->color = parent->color;
                    parent->color = 1;
                    sib->right->color = 1;
                    TextureTreeRotateLeft(parent, tree);
                    break;
                }
                if (sib->isEnd == 0)
                    sib->color = 0;
            } else {
                sib = parent->right;
                if (sib->color == 0) {
                    sib->color = 1;
                    parent->color = 0;
                    TextureTreeRotateRight(parent, tree);
                    sib = parent->left;
                }
                if (sib->isEnd == 0
                    && !(sib->right->color == 1 && sib->left->color == 1)) {
                    if (sib->left->color == 1)
                        sib->right->color = 1;
                    sib->color = 0;
                    TextureTreeRotateLeft(sib, tree);
                    sib = parent->left;
                    sib->color = parent->color;
                    parent->color = 1;
                    sib->left->color = 1;
                    TextureTreeRotateRight(parent, tree);
                    break;
                }
                if (sib->isEnd == 0)
                    sib->color = 0;
            }
            {
                F3TexNode *child = sub;
                sub = parent;
                parent = parent->parent;
                if (child == end->parent)
                    break;
            }
        }
        sub->color = 1;
    }
    // ---- free the erased node -------------------------------------------
    //
    // The original frees through the 0x2075B24 heap table's +16 free slot;
    // common.cpp backs that slot with free(), so this calls LHFreeCore.
    TextureRefPtrRelease((F3TexRefPtr *)((char *)node + 0x0C));
    LHFreeCore(node);
    if (tree->count != 0)
        tree->count -= 1;
    out->tree = tree->wrapper;
    out->node = node;
    return out;
}

// ---- the streamer's request / pick helpers ---------------------------------

//  TextureRequestIsOlder  (sub_1_5836A0, 0x5836B0 - 0x5836EB) -- compare two
//  requests by (priority desc, order asc, stamp desc): returns true when
//  `other` sorts *after* `a`, i.e. when `other` is the newer / better pick.
//  thiscall on `a`.
static int TextureRequestIsOlder(const F3TexRequest *a, const F3TexRequest *other)
{
    if (other->priority != a->priority)
        return other->priority > a->priority;
    if (other->order != a->order)
        return other->order < a->order;
    return (g_dword_2075F34 - a->stamp) < (g_dword_2075F34 - other->stamp);
}

//  TexStreamLoad  (sub_1_180AE00, 0x180AE10 - 0x180AEAC)  -- [STUB] the
//  stream-open + read helper TextureRequestPump drives (it formats the key
//  through the 0x1DDCF64 tool table then runs sub_1_180AD00).  Not yet
//  ported: it reports "nothing loaded" so the pump never arms +0x88 and never
//  installs a handle.
//
//  char TexStreamLoad(void *keyp, int lo, int hi, int mode, void **out, int flag)
static char TexStreamLoad(void *keyp, int lo, int hi, int mode, void **out, int flag)
{
    (void)keyp; (void)lo; (void)hi; (void)mode; (void)flag;
    if (out != 0)
        *out = 0;
    return 0;
}

//  TextureRequestPump  (sub_1_18E7180, 0x18E7190 - 0x18E72B1) -- issue the
//  async load for the request the streamer is serving (thiscall over the
//  g_texCurrent.req slot at 0x20FD27C).  Two paths: the indexed one
//  (typeTag == 0xABCBBBF3 && kind == 4 && (subFlags & 0x11)) derives the
//  range from req->offsets[index] / offsets[0] + span, the general one from
//  key1 / key2; both map priority {0,1,2} to mode {0,2,1}.  When the load
//  reports success the request's +0x88 ready byte is set and the returned
//  handle is swapped in behind +0x74 (the old handle released).
static void TextureRequestPump(F3TexRequest **reqSlot)
{
    F3TexRequest *req = *reqSlot;
    void *handle = 0;
    char ok;
    int mode;

    switch (req->priority) {
    case 0:  mode = 0; break;
    case 1:  mode = 2; break;
    case 2:  mode = 1; break;
    default: mode = 0; break;
    }
    if (req->typeTag == 0xABCBBBF3u && req->kind == 4 && (req->subFlags & 0x11)) {
        int lo = req->offsets[(int)req->index];
        int hi = (int)req->span + req->offsets[0] - lo;
        ok = TexStreamLoad(&req->key0, lo, hi, mode, &handle, 1);
    } else {
        ok = TexStreamLoad(&req->key0, (int)req->key1, (int)req->key2, mode, &handle, 1);
    }
    if (ok) {
        req->ready = 1;
        if (handle != 0)
            ((void (WINAPI *)(void *))F3_VT(handle)[1])(handle);
        if (req->handle != 0)
            ((void (WINAPI *)(void *))F3_VT(req->handle)[2])(req->handle);
        req->handle = handle;
        if (handle != 0)
            ((void (WINAPI *)(void *))F3_VT(handle)[2])(handle);
    }
    if (handle != 0)
        ((void (WINAPI *)(void *))F3_VT(handle)[2])(handle);
}

//  TexturePickPendingRequest  (sub_1_18E7470, 0x18E7480 - 0x18E7626) -- walk
//  g_texTreePending in order and report the best queued request as a
//  {tree-wrapper, node} pair (a request whose +0x78 priority is 3 wins
//  immediately; otherwise "higher priority, lower order, newer stamp" wins).
//  The returned pair AddRefs the winning request; an empty tree reports
//  {wrapper, end}.  [NOT byte-identical] the original is a cdecl one-arg
//  helper writing an 8-byte pair through a stack pointer.
static void TexturePickPendingRequest(F3TexTreePair *out)
{
    void **wrapper = g_texTreePending.wrapper;
    F3TexNode *end = g_texTreePending.end;
    F3TexNode *node;
    F3TexTreePair best;
    F3TexRequest *bestReq = 0;

    TextureTreeInit(&g_texTreePending);
    wrapper = g_texTreePending.wrapper;
    end = g_texTreePending.end;
    best.tree = wrapper;
    best.node = end;
    node = end->left;                 // sentinel->left == begin()
    for (;;) {
        F3TexRequest *req;
        if (wrapper == 0 || wrapper != g_texTreePending.wrapper)
            F3InvalidParam();
        if (node == end)
            break;
        if (node == ((F3TexTree *)*wrapper)->end)
            F3InvalidParam();
        req = node->req;
        if (req->priority == 3) {
            out->tree = wrapper;
            out->node = node;
            if (bestReq != 0 && InterlockedDecrement(&bestReq->refCount) == 0)
                ((void (WINAPI *)(void *))F3_VT(bestReq)[1])(bestReq);
            return;
        }
        if (bestReq == 0
            || (req->priority > bestReq->priority)
            || (req->priority == bestReq->priority && req->order < bestReq->order)
            || (req->priority == bestReq->priority && req->order == bestReq->order
                && (g_dword_2075F34 - req->stamp) > (g_dword_2075F34 - bestReq->stamp))) {
            if (bestReq != req) {
                if (bestReq != 0 && InterlockedDecrement(&bestReq->refCount) == 0)
                    ((void (WINAPI *)(void *))F3_VT(bestReq)[1])(bestReq);
                bestReq = req;
                if (bestReq != 0)
                    InterlockedIncrement(&bestReq->refCount);
            }
            best.tree = wrapper;
            best.node = node;
        }
        {
            F3TexTreePair it;
            it.tree = wrapper;
            it.node = node;
            TextureTreeIterNext(&it);
            node = it.node;
        }
    }
    out->tree = best.tree;
    out->node = best.node;
    if (bestReq != 0 && InterlockedDecrement(&bestReq->refCount) == 0)
        ((void (WINAPI *)(void *))F3_VT(bestReq)[1])(bestReq);
}

//  TexturePickResidentRequest  (sub_1_18E72D0, 0x18E72E0 - 0x18E7471) -- the
//  same walk over g_texTreeResident for the retire phase: a request whose
//  +0x78 priority is 3 wins immediately, otherwise a request whose handle
//  reports vt[3]() == 1 *and* is newer than the current best wins.
static void TexturePickResidentRequest(F3TexTreePair *out)
{
    void **wrapper;
    F3TexNode *end;
    F3TexNode *node;
    F3TexTreePair best;
    F3TexRequest *bestReq = 0;

    TextureTreeInit(&g_texTreeResident);
    wrapper = g_texTreeResident.wrapper;
    end = g_texTreeResident.end;
    best.tree = wrapper;
    best.node = end;
    node = end->left;
    for (;;) {
        F3TexRequest *req;
        if (wrapper == 0 || wrapper != g_texTreeResident.wrapper)
            F3InvalidParam();
        if (node == end)
            break;
        if (node == ((F3TexTree *)*wrapper)->end)
            F3InvalidParam();
        req = node->req;
        if (req->priority == 3) {
            out->tree = wrapper;
            out->node = node;
            if (bestReq != 0 && InterlockedDecrement(&bestReq->refCount) == 0)
                ((void (WINAPI *)(void *))F3_VT(bestReq)[1])(bestReq);
            return;
        }
        if (req->handle != 0
            && ((int (__cdecl *)(void *))((int **)req->handle)[0][3])(req->handle) == 1
            && (bestReq == 0 || TextureRequestIsOlder(bestReq, req) != 0)) {
            if (bestReq != req) {
                if (bestReq != 0 && InterlockedDecrement(&bestReq->refCount) == 0)
                    ((void (WINAPI *)(void *))F3_VT(bestReq)[1])(bestReq);
                bestReq = req;
                if (bestReq != 0)
                    InterlockedIncrement(&bestReq->refCount);
            }
            best.tree = wrapper;
            best.node = node;
        }
        {
            F3TexTreePair it;
            it.tree = wrapper;
            it.node = node;
            TextureTreeIterNext(&it);
            node = it.node;
        }
    }
    out->tree = best.tree;
    out->node = best.node;
    if (bestReq != 0 && InterlockedDecrement(&bestReq->refCount) == 0)
        ((void (WINAPI *)(void *))F3_VT(bestReq)[1])(bestReq);
}

//  TexMipChainRefresh  (sub_1_18EE100, 0x18EE110 - 0x18EE35A)  -- [STUB] the
//  598-byte mip-chain refresh the pool flush drives (it resolves the two
//  CIVCountedPointee refs, walks the mip rows through RefreshCsurfaceSlot /
//  sub_1_18D1C10).  Not yet ported.
static char TexMipChainRefresh(void *entry) { (void)entry; return 1; }

//  TexListReset  (sub_1_569B50, 0x569B60 - 0x569BB1)  -- [STUB] re-loop the
//  mip-pool list head and free its entries through sub_1_18EE400.  Not yet
//  ported.
static void *TexListReset(void *head) { (void)head; return head; }

//  TextureMipPoolFlush  (sub_1_18EED50, 0x18EED60 - 0x18EEDD9) -- walk the
//  mip-pool list at 0x20FD254 (whose end node is 0x20FD268), refresh every
//  entry through TexMipChainRefresh and reset the list head.  Each entry is
//  validated against the wrapper block's own back-pointer first.
static void TextureMipPoolFlush(void)
{
    void **wrapper = g_dword_20FD254;
    void *entry;
    void *head = g_dword_20FD268;

    if (head == 0)
        return;
    entry = *(void **)head;
    for (;;) {
        if (wrapper == 0 || wrapper != g_dword_20FD254)
            F3InvalidParam();
        if (entry == head)
            break;
        if (wrapper == 0)
            F3InvalidParam();
        else if (entry == *(void **)((char *)*wrapper + 0x14))
            F3InvalidParam();
        TexMipChainRefresh((char *)entry + 8);
        if (wrapper == 0)
            F3InvalidParam();
        else if (entry == *(void **)((char *)*wrapper + 0x14))
            F3InvalidParam();
        entry = *(void **)entry;
    }
    TexListReset(g_dword_20FD254);
}

//  TextureStreamerWork  (0x18E7FC0 - 0x18E8460)  -- one pass of the texture
//  streamer's work loop, called by TextureStreamerThread while it returns 1.
//  [NOT byte-identical] placement-dependent, and it refs the high-VA globals
//  (stru_20FD1B4, byte_2075F39, the four tree objects, the two ref slots) and
//  the Enter / LeaveCriticalSection IAT slots.
//
//  int TextureStreamerWork(void)
//
//  Under the streamer critical section: when the stop-arm flag (0x2075F39) is
//  set there is no work at all (return 0).  Otherwise drain up to 16 queued
//  requests -- for each one, publish it in g_texCurrent, erase it from
//  g_texTreePending, drop the CS while TextureRequestPump issues its async
//  load, re-take the CS and re-queue it into g_texTreeResident (the +0x80
//  flag bit 0 set), g_texTreeLoad (that bit clear) or g_texTreeHold (the +0x88
//  ready byte still clear, where the request is also parked with its own
//  AddRef'd key block in g_texTreeHold) before clearing g_texCurrent.  Then a
//  retire phase: flush the mip pool, pick the best resident request, publish
//  it in g_texSecond, drive its handle (vt[3] / vt[4]) and -- when the handle
//  is done -- erase it from g_texTreeResident and, once vt[3]() reports 1,
//  re-park it in g_texTreeHold and empty g_texSecond.  Returns 1 when a pass
//  ran.
static int TextureStreamerWork(void)
{
    BYTE  csHeld;
    int   pass;
    F3TexTreePair pick;
    F3TexTreePair pick2;
    F3TexTreePair outPair;
    F3TexInsertResult res;
    F3TexRefPtr  payload;
    F3TexRefPtr  copy;
    F3TexRefPtr  scratch;
    F3TexNode   *node;
    void      **wrapper;
    F3TexRequest *req;

    EnterCriticalSection(&g_cs_20FD1B4);
    csHeld = 1;
    if (g_byte_2075F39 != 0) {
        LeaveCriticalSection(&g_cs_20FD1B4);
        return 0;
    }
    TextureTreeInit(&g_texTreePending);
    TextureTreeInit(&g_texTreeResident);
    TextureTreeInit(&g_texTreeLoad);
    TextureTreeInit(&g_texTreeHold);

    pass = 0;
    TexturePickPendingRequest(&pick);

  workLoop:
    for (;;) {
        wrapper = pick.tree;
        node = pick.node;
        if (wrapper != 0 && wrapper != g_texTreePending.wrapper)
            F3InvalidParam();
        if (node == g_texTreePending.end)
            break;
        if (wrapper == 0) {
            F3InvalidParam();
        } else if (node == ((F3TexTree *)*wrapper)->end) {
            F3InvalidParam();
        }

        // ---- publish the pick and erase it from the pending tree --------
        req = node->req;
        payload.key0 = node->key0;
        payload.key1 = node->key1;
        payload.key2 = node->key2;
        payload.req = req;
        if (payload.req != 0)
            InterlockedIncrement(&payload.req->refCount);
        TextureRefPtrAssign(&g_texCurrent, &payload);
        if (payload.req != 0 && InterlockedDecrement(&payload.req->refCount) == 0)
            ((void (WINAPI *)(void *))F3_VT(payload.req)[1])(payload.req);
        payload.req = 0;
        TextureTreeErase(&g_texTreePending, &outPair, wrapper, node);

        // ---- pump the request with the CS dropped -----------------------
        if (csHeld != 0) {
            LeaveCriticalSection(&g_cs_20FD1B4);
            csHeld = 0;
        }
        TextureRequestPump(&g_texCurrent.req);
        if (csHeld == 0) {
            EnterCriticalSection(&g_cs_20FD1B4);
            csHeld = 1;
        }

        // ---- re-queue it -------------------------------------------------
        req = g_texCurrent.req;
        if (req != 0 && req->ready != 0) {
            TextureRefPtrCopyAddRef(&copy, &g_texCurrent);
            if ((req->flags & 1) != 0)
                TextureTreeInsert(&copy, &g_texTreeResident, &res);
            else
                TextureTreeInsert(&copy, &g_texTreeLoad, &res);
            TextureRefPtrReleaseDup(&copy);
        } else if (req != 0) {
            payload.key0 = g_texCurrent.key0;
            payload.key1 = g_texCurrent.key1;
            payload.key2 = g_texCurrent.key2;
            payload.req = req;
            if (payload.req != 0)
                InterlockedIncrement(&payload.req->refCount);
            TextureTreeInsert(&payload, &g_texTreeHold, &res);
            if (payload.req != 0 && InterlockedDecrement(&payload.req->refCount) == 0)
                ((void (WINAPI *)(void *))F3_VT(payload.req)[1])(payload.req);
            payload.req = 0;
        }
        // empty g_texCurrent (the original's scratch slot + its always-null
        // second release are folded into the reset + release pair)
        TextureRefPtrReset(&scratch);
        TextureRefPtrAssign(&g_texCurrent, &scratch);
        TextureRefPtrRelease(&scratch);

        if (++pass >= 16) {
            wrapper = g_texTreePending.wrapper;
            node = g_texTreePending.end;
            pick.tree = wrapper;
            pick.node = node;
            goto workLoop;
        }
        TexturePickPendingRequest(&pick);
    }

    // ---- the retire phase -------------------------------------------------
    TextureMipPoolFlush();
    TexturePickResidentRequest(&pick2);
    wrapper = pick2.tree;
    node = pick2.node;
    if (wrapper != 0 && wrapper != g_texTreeResident.wrapper)
        F3InvalidParam();
    if (node != g_texTreeResident.end) {
        TextureRefPtrCopyAddRefDup(&copy, (const F3TexRefPtr *)((char *)node + 0x0C));
        TextureRefPtrAssign(&g_texSecond, &copy);
        TextureRefPtrReleaseDup(&copy);
        req = g_texSecond.req;
        if (req != 0 && req->handle != 0) {
            int (*vt3)(void *) = (int (*)(void *))((int **)req->handle)[0][3];
            void (*vt4)(void *) = (void (*)(void *))((int **)req->handle)[0][4];
            vt4(req->handle);
            if (vt3(req->handle) != 0) {
                TextureTreeErase(&g_texTreeResident, &outPair, wrapper, node);
                if (vt3(req->handle) == 1) {
                    TextureRefPtrCopyAddRef(&copy, &g_texSecond);
                    TextureTreeInsert(&copy, &g_texTreeHold, &res);
                    TextureRefPtrReleaseDup(&copy);
                    TextureRefPtrReset(&scratch);
                    TextureRefPtrAssign(&g_texSecond, &scratch);
                    TextureRefPtrRelease(&scratch);
                }
            }
        }
    }

    if (csHeld != 0) {
        LeaveCriticalSection(&g_cs_20FD1B4);
        csHeld = 0;
    }
    return 1;
}

//  TextureStreamerThread  (0x18E8460 - 0x18E84BF)  -- the "Texture Streamer"
//  thread entry (started by StartTextureStreamer with no argument):
//  announce the thread name, mark the streamer running under the critical
//  section, then spin while the streamer has pending work, sleeping 1 ms per
//  pass; on exit, clear the stop-arm flag and the running flag.
//  [NOT byte-identical] refs the high-VA globals stru_20FD1B4 / byte_2075F38 /
//  byte_2075F39 and the SetThreadName / Enter / LeaveCriticalSection / Sleep
//  IAT slots.
static void TextureStreamerThread(void *arg)
{
    (void)arg;
    SetThreadName("Texture Streamer");
    CRITICAL_SECTION *cs = TextureStreamerCs();
    EnterCriticalSection(cs);
    g_byte_2075F38 = 1;
    LeaveCriticalSection(cs);
    while (TextureStreamerWork() != 0)
        Sleep(1u);
    g_byte_2075F39 = 0;
    g_byte_2075F38 = 0;
}

//  StartTextureStreamer  (0x18E84C0 - 0x18E84F4)  -- the guarded thread
//  spawner: under the Texture Streamer critical section, read the running
//  flag; when it is 0, spawn the "Texture Streamer" thread
//  (TextureStreamerThread) with no argument.
//  [NOT byte-identical] refs the high-VA globals stru_20FD1B4 /
//  byte_2075F38 and the Enter / LeaveCriticalSection / _beginthread IAT
//  slots.
extern void StartTextureStreamer(void)
{
    CRITICAL_SECTION *cs = TextureStreamerCs();
    EnterCriticalSection(cs);
    BYTE running = g_byte_2075F38;
    LeaveCriticalSection(cs);
    if (running == 0)
        _beginthread(TextureStreamerThread, 0u, NULL);
}

//  CHeroUniqueIDCtor  (0xC1E6A0 - 0xC1E6CB)  -- the CHeroUniqueID member ctor
//  [NOT byte-identical] placement-dependent (relative E8 calls to
//  InitSharedSlotWide).
//
//  void *CHeroUniqueIDCtor(void *obj)
//
//  Construct the CHeroUniqueID sub-object embedded at CLoadingScreen +0x18
//  (this = the member base): store the (placeholder) vtable, zero the four
//  dwords at +8 / +0xC / +0x10 / +0x14, zero the 8-byte quad word at +0x18
//  (the original xorps'd xmm0 over [esi+18h]), and run InitSharedSlotWide
//  on the wide-string slot at +0x20 (the wide-shared-slot null-ctor). The
//  original is thiscall (obj in ECX, plain retn); declared here as a plain
//  free function per the project convention.
void *CHeroUniqueIDCtor(void *obj)
{
    DWORD *m = (DWORD *)obj;
    *(void **)obj = g_CHeroUniqueIDVtable;
    m[2] = 0;
    m[3] = 0;
    m[4] = 0;
    m[5] = 0;
    m[6] = 0;
    m[7] = 0;
    InitSharedSlotWide((F3SharedBuffer **)((char *)obj + 0x20));
    return obj;
}

//  CLoadingScreenCtor  (0x7330F0 - 0x733158)  -- the NUI::CLoadingScreen ctor
//  [NOT byte-identical] placement-dependent (relative E8 calls to
//  CBaseClassNonCopyableCtor / LHAlloc / InitializeCriticalSection /
//  InitSharedSlot / CHeroUniqueIDCtor / sub_18A88B0 / srand).
//
//  void *CLoadingScreenCtor(void *obj)
//
//  Construct the 88-byte NUI::CLoadingScreen object: run the
//  CBaseClassNonCopyableCtor (base vtable, overwritten below), store the
//  (placeholder) vtable, zero +4, allocate a 24-byte critical section via
//  LHAlloc(24) and InitializeCriticalSection it in place (stored at +8;
//  NULL on allocation failure), zero the +0xC flag byte, InitSharedSlot the
//  +0x10 shared slot, zero +0x14, run the CHeroUniqueID member ctor at
//  +0x18, zero +0x40..+0x50, and seed the RNG from the low word of the
//  QueryPerformanceCounter (the original pushes EAX -- the LowPart -- as
//  srand's Seed). Then return obj. The original is thiscall (obj in ECX,
//  plain retn); declared here as a plain free function per the project
//  convention.
extern void *CLoadingScreenCtor(void *obj)
{
    F3BaseClassNonCopyableCtor(obj);
    *(void **)obj = g_CLoadingScreenVtable;
    *(void **)((char *)obj + 4) = 0;
    CRITICAL_SECTION *cs = (CRITICAL_SECTION *)LHAlloc(24u);
    if (cs != 0)
        InitializeCriticalSection(cs);
    *(void **)((char *)obj + 8) = cs;
    *(unsigned char *)((char *)obj + 12) = 0;
    InitSharedSlot((F3SharedBuffer **)((char *)obj + 16));
    *(void **)((char *)obj + 20) = 0;
    CHeroUniqueIDCtor((char *)obj + 24);
    *(void **)((char *)obj + 64) = 0;
    *(void **)((char *)obj + 68) = 0;
    *(void **)((char *)obj + 72) = 0;
    *(void **)((char *)obj + 76) = 0;
    *(void **)((char *)obj + 80) = 0;
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    srand((int)q.LowPart);
    return obj;
}

//  CGameRendererInnerCtor  (sub_731330, 0x731330 - 0x731484)  -- the 776-byte
//  CGameRenderer inner-state constructor.
//  [NOT byte-identical] placement-dependent (relative calls to
//  InitializeCriticalSection / EventObjCtor / LHAlloc / InitIntOptionMap /
//  InitFloatOptionMap / InitDetailOptionMap / InitVideoOptionsDefaults).
//
//  void *CGameRendererInnerCtor(void *obj)
//
//  Constructs the 776-byte inner state of a CGameRenderer (passed by the
//  CGameRendererCtor at CGameEngine +0x9C):
//    +0x00 / +0x18 / +0x30  the three 24-byte critical sections
//    +0x48 / +0x50 / +0x60 / +0x68  the 8-byte zeroed qword quad
//    +0x58  the DWORD zero
//    +0x70 .. +0x80  the five -1 (0xFFFFFFFF) DWORDs
//    +0x84  the DWORD zero
//    +0x88  the 0 flag byte (the flag the 0x72F8E0 getter reads)
//    +0x8C  the DWORD zero
//    +0x90  the 0 flag byte (the byte the 0x72F7E0 flush writes 1 to)
//    +0x98 / +0xA0 / +0xB0  the 8-byte zeroed qword triple
//    +0xA8  the 1 flag byte
//    +0xB8  the DWORD zero
//    +0xBC / +0xBD  the two 0 flag bytes
//    +0xC0 / +0x144 / +0x1C8  the three 0x84-byte Win32-event wrappers
//    +0x24C  the DWORD zero
//    +0x250  the -1.0f float
//    +0x254  the 0 flag byte
//    +0x258  the DWORD zero
//    +0x25C  a self-referencing 4-byte heap block (LHAlloc(4)): the block
//           contains the address of +0x25C itself, and +0x25C holds the block
//           pointer
//    +0x268 / +0x26C / +0x270  the three DWORD zeros
//    +0x274 / +0x294 / +0x2B4  the three 32-byte option maps (Int / Float /
//           Detail)
//    +0x2D4  the 52-byte video-options record (1280x720 defaults)
//  Returns obj.
static void *CGameRendererInnerCtor(void *obj)
{
    char *b = (char *)obj;
    memset(b, 0, 776u);
    // NOTE: byte offsets, not CRITICAL_SECTION* arithmetic -- the three 24-byte
    // sections sit at b+0x00 / b+0x18 / b+0x30.  (The old `(CRITICAL_SECTION *)b
    // + 0x18` form scaled by sizeof(CRITICAL_SECTION)=24, putting the second
    // section at b+0x240 and the third at b+0x480 -- past the 776-byte block,
    // so InitializeCriticalSection wrote into the adjacent heap and faulted
    // whenever that page was not committed: crash #21, release-build-only.)
    InitializeCriticalSection((CRITICAL_SECTION *)(b + 0x00));
    InitializeCriticalSection((CRITICAL_SECTION *)(b + 0x18));
    InitializeCriticalSection((CRITICAL_SECTION *)(b + 0x30));
    *(DWORD *)(b + 0x58) = 0;
    *(DWORD *)(b + 0x70) = 0xFFFFFFFFu;
    *(DWORD *)(b + 0x74) = 0xFFFFFFFFu;
    *(DWORD *)(b + 0x78) = 0xFFFFFFFFu;
    *(DWORD *)(b + 0x7C) = 0xFFFFFFFFu;
    *(DWORD *)(b + 0x80) = 0xFFFFFFFFu;
    *(DWORD *)(b + 0x84) = 0;
    *(BYTE *)(b + 0x88) = 0;
    *(DWORD *)(b + 0x8C) = 0;
    *(BYTE *)(b + 0x90) = 0;
    *(BYTE *)(b + 0xA8) = 1;
    *(DWORD *)(b + 0xB8) = 0;
    *(BYTE *)(b + 0xBC) = 0;
    *(BYTE *)(b + 0xBD) = 0;
    EventObjCtor(b + 0xC0, 0, 0);            // 0x18C46E0
    EventObjCtor(b + 0x144, 0, 0);           // 0x18C46E0
    EventObjCtor(b + 0x1C8, 0, 0);           // 0x18C46E0
    *(DWORD *)(b + 0x24C) = 0;
    *(float *)(b + 0x250) = -1.0f;
    *(BYTE *)(b + 0x254) = 0;
    *(DWORD *)(b + 0x258) = 0;
    void **wrapper = (void **)LHAlloc(4u);
    if (wrapper != 0)
        *wrapper = (void *)(b + 0x25C);
    *(void **)(b + 0x25C) = wrapper;
    *(DWORD *)(b + 0x268) = 0;
    *(DWORD *)(b + 0x26C) = 0;
    *(DWORD *)(b + 0x270) = 0;
    InitIntOptionMap((F3OptionMap *)(b + 0x274), 0, 0);      // sub_40E6D0
    InitFloatOptionMap((F3OptionMap *)(b + 0x294), 0, 0);   // sub_40E780
    InitDetailOptionMap((F3OptionMap *)(b + 0x2B4), 0, 0);  // sub_40E830
    InitVideoOptionsDefaults((F3VideoOptions *)(b + 0x2D4));   // sub_19E1380
    return obj;
}


//  CGameRendererCtor  (sub_72FB30, 0x72FB30 - 0x72FB85)  -- the CGameRenderer
//  ctor (the CGameEngine +0x9C object, RunFrontEnd's +0x9C slot).
//  [NOT byte-identical] placement-dependent (relative E8 calls to
//  CBaseClassNonCopyableCtor / LHAlloc / CGameRendererInnerCtor).
//
//  void *CGameRendererCtor(void *obj)
//
//  Constructs the CGameRenderer object RunFrontEnd allocates at CGameEngine
//  +0x9C (stored as the +0x9C slot after the old object's vtable-slot-0
//  release): run the base ctor, overwrite the vtable with the placeholder
//  one, clear the +4 impl slot, allocate the 776-byte inner state via
//  LHAlloc(776) and construct it (CGameRendererInnerCtor), then store the
//  new inner pointer at +4 and return obj. The original reads the +4 slot
//  after allocating and, when it was non-zero, would delete the old inner
//  state through the inner destructor (sub_7312A0) + LHFree -- [obj+4] is
//  always 0 at that point (the slot was just assigned 0 and is not reassigned
//  before the check), so that branch is dead for every input and the inner
//  destructor is not invoked in this build.
extern void *CGameRendererCtor(void *obj)
{
    F3BaseClassNonCopyableCtor(obj);
    *(void **)obj = g_CGameRendererVtable;
    *(void **)((char *)obj + 4) = 0;
    void *inner = LHAlloc(776u);
    void *v3 = 0;
    if (inner != 0)
        v3 = CGameRendererInnerCtor(inner);
    // Dead branch: the original reads [obj+4] here and, when non-zero,
    // deletes the old inner state (sub_7312A0 + LHFree). [obj+4] is always 0
    // here, so this branch is never taken.
    if (*(void **)((char *)obj + 4) != 0)
    {
        /* sub_7312A0(old inner state) + LHFree -- never taken */
    }
    *(void **)((char *)obj + 4) = v3;
    return obj;
}

// 0x1DD4024 / 0x1DD4028 (dword_4_1DD3FE4 / dword_4_1DD3FE8): the two startup
// string-hash globals -- the FNV-1a hashes (basis 0x811C9DC5, prime 0x01000193)
// of the GUI orphanage-limit family names, computed by sub_1_1A75F00 /
// sub_1_1A75F30 (not implemented in this build).  The .data file value is
// 0xFFFFFFFF; the renderer-apply context copies them into its +0x24 / +0x28
// fields (never read back in this build), so they live as module statics at
// their file value.
static DWORD g_dword_1DD3FE4 = 0xFFFFFFFFu;
static DWORD g_dword_1DD3FE8 = 0xFFFFFFFFu;

// 0x1DBE290 / 0x1DBE294 (dword_4_1DBE250 / dword_4_1DBE254): the two startup
// path shared slots -- dword_1DBE250 holds "Data\\" (written by the startup
// init chain, sub_1_1A5CFE0 -- no in-database callers, not implemented here)
// and dword_1DBE254 the sibling resource-path slot.  The .data file value is
// 0xFFFFFFFF; as shared slots they are modelled null (the CopySharedSlot
// reads below would otherwise dereference the -1 marker), matching the
// g_unk_1DBE2CC / g_dword_20FD138 convention in gamemain_banks.cpp /
// gamemain_gui.cpp.
static F3SharedBuffer *g_dword_1DBE250 = 0;
static F3SharedBuffer *g_dword_1DBE254 = 0;

// 0x20B6468 (dword_4_20B6468): the 1-byte marker block the video-apply
// publish (F3VideoApplyCtxPublish below) swaps in each time it runs -- the old
// marker is freed through the heap table's free slot.  Modelled null (the
// free(NULL) no-op), matching the g_Addend / g_unk_1DBE2CC convention.
static void *g_dword_20B6468 = 0;

// ??_7CFable2ParticleSystemEngineCallback@@6B@ (0x1AF4FC8): the particle-
// system engine-callback vftable.  Placeholder: the 4-byte block's only
// consumer is the JmpLHFree4 SEH handler below, which frees it directly and
// never dispatches the vftable.
static void *g_CFable2ParticleSystemEngineCallbackVtable[1] = { 0 };


//  JmpLHFree4  (j_LHFree_4, 0x72FBB0 - 0x72FBB5)  -- 5-byte `jmp LHFree`
//  thunk, stored as the particle-callback SEH block's handler (a local copy
//  of gamethread.cpp's JmpLHFree at 0x615870 -- the two thunks are identical
//  modulo the rebased jmp target).
//  [NOT byte-identical] placement-dependent: the near `jmp LHFree` is rebased
//  to this build's LHFree.
//
//  A raw tail jump with no arg handling of its own: the SEH release code
//  pushes the object pointer and calls the handler, so LHFree receives that
//  pointer as its own (cdecl) parameter and frees the block via the game heap.
static int __declspec(naked) JmpLHFree4(int)
{
    __asm { jmp LHFree }
}


//  F3SetObjectSehPair  (sub_1_730000, 0x730010 - 0x73007E)  -- install the
//  "object + SEH cleanup block" pair into a 2-word F3ObjReg: release the
//  previous SEH block (F3ReleaseSehRef), store the object, and -- when the
//  object is non-null -- allocate the fresh 12-byte block { refcount = 1,
//  handler = JmpLHFree4, arg = the object } via LHAlloc(12) (nulling the
//  block field on an allocation failure).  Returns the new block (or the
//  object / null -- unobservable at the renderer-apply call site).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  heap free / alloc and F3ReleaseSehRef).
//
//  void *F3SetObjectSehPair(F3ObjReg *reg, void *obj)
static void *F3SetObjectSehPair(F3ObjReg *reg, void *obj)
{
    F3ReleaseSehRef(reg->sehBlock);
    reg->sehBlock = 0;
    reg->object = obj;
    if (obj == 0)
        return 0;
    F3SehBlock *sb = (F3SehBlock *)LHAlloc(12);
    if (sb == 0)
        return 0;                       // the original returns null on alloc failure
    sb->refcount = 1;
    sb->handler = (int (*)(int))JmpLHFree4;
    sb->arg = (int)obj;
    reg->sehBlock = sb;
    return sb;
}


//  EngineSlot7C  (sub_1_61A260, 0x61A260 - 0x61A27C)  -- the engine's +0x7C
//  slot getter: store the slot value (the model-headers file object
//  RunFrontEnd publishes there) into *out, release the read value through its
//  vtable slot 1 and return out.  The sibling EngineSlotA0 (sub_61A280, the
//  +0xA0 getter) is the plain slot read; this one adds the vtable-slot-1
//  release.  thiscall + retn 4 in the original (the out pointer on the stack).
//  [NOT byte-identical] placement-dependent (the relative E8 call).
//
//  void *EngineSlot7C(void *engine, void **out)
static void *EngineSlot7C(void *engine, void **out)
{
    void *v = *(void **)((char *)engine + 0x7C);
    *out = v;
    if (v != 0)
        ((void (__cdecl *)(void *))F3_VT(v)[1])(v);
    return out;
}


//  EngineVideoOptionsApply  (sub_1_19D4FB0, 0x19D4FC0)  -- [STUB] the one-shot
//  engine-side apply of the video-apply context: the ~2 KB body behind the
//  byte_2075C73 guard builds the 224-byte engine-apply state (sub_1_197ECF0),
//  publishes the near/far-plane globals, re-stamps the model-headers / pair
//  globals from the context, and runs the renderer-layer / bank / state
//  registrations, the display-mode + graphics-surface reset and the worker-
//  thread spawn.  Not reimplemented in this build -- the context's observable
//  effects (the slot / map / pair releases in F3VideoApplyCtxDtor) do not
//  depend on it.
static void EngineVideoOptionsApply(void *ctx) { (void)ctx; }


//  F3VideoApplyCtxPublish  (sub_1_19E2050, 0x19E2060 - 0x19E208F)  -- publish
//  the video-apply context: run the engine apply (EngineVideoOptionsApply,
//  [STUB]), then swap the global 1-byte marker block (g_dword_20B6468): free
//  the old marker through the heap table's free slot ([dword_2075AE4 + 0x10],
//  modelled as LHFreeCore) and store the fresh LHAlloc(1) block.  The free
//  slot's result is returned in the original but unobservable at the call
//  site (the renderer-apply worker discards it).
//  [NOT byte-identical] placement-dependent (the relative E8 calls).
//
//  int F3VideoApplyCtxPublish(void *ctx)
static int F3VideoApplyCtxPublish(void *ctx)
{
    EngineVideoOptionsApply(ctx);
    void *fresh = LHAlloc(1);
    LHFreeCore(g_dword_20B6468);        // the [dword_2075AE4 + 0x10] free slot
    g_dword_20B6468 = fresh;
    return 0;
}


//  InitOptionMapTriple  (sub_1_40E160, 0x40E170 - 0x40E21A)  -- construct the
//  three contiguous option maps (Int / Float / Detail): for each map the 4-byte
//  {&map} wrapper block (LHAlloc(4)) + the 24-byte self-linked sentinel node
//  -- exactly the InitIntOptionMap / InitFloatOptionMap / InitDetailOptionMap
//  sequence (sub_40E6D0 / sub_40E780 / sub_40E830), so the three existing
//  ctors are called in order.  [NOT byte-identical] placement-dependent.
//
//  void InitOptionMapTriple(F3OptionMap *maps)
static void InitOptionMapTriple(F3OptionMap *maps)
{
    InitIntOptionMap(maps, 0, 0);
    InitFloatOptionMap(maps + 1, 0, 0);
    InitDetailOptionMap(maps + 2, 0, 0);
}


//  F3VideoApplyCtxCtor  (sub_1_19E1D40, 0x19E1D50 - 0x19E1E5C)  -- construct
//  the 216-byte video-apply context (the CGameRendererApplySavedOptionsImpl
//  stack local):
//    +0x04 / +0x08 / +0x0C  the three asset-path shared slots (InitSharedSlot)
//    +0x14 / +0x18 / +0x1C / +0x20  four more shared slots (InitSharedSlot)
//    +0x24 / +0x28 / +0x2C  the three DWORD zeros (hash stamps / model-headers)
//    +0x30                  the option-map triple (InitOptionMapTriple)
//    +0x90                  the DWORD zero
//    +0x94 / +0x98          the 1280 / 720 resolution defaults
//    +0x9C                  the 1 flag byte
//    +0xA0 .. +0xBC         the eight 2 (0x00000002) DWORD detail defaults
//    +0xC0 / +0xC1          the 1 / 0 flag bytes (the record's vsync / pad area)
//    +0xC4 / +0xC8 / +0xCC  the 1119092736 / 1120403456 / 1101004800 DWORDs
//    +0xD0 / +0xD4          the two DWORD zeros (the object / SEH pair)
//    +0x00 / +0x10          the two trailing DWORD zeros
//  Returns the context.  [NOT byte-identical] placement-dependent.
//
//  void *F3VideoApplyCtxCtor(void *ctx)
static void *F3VideoApplyCtxCtor(char *c)
{
    InitSharedSlot((F3SharedBuffer **)(c + 0x04));
    InitSharedSlot((F3SharedBuffer **)(c + 0x08));
    InitSharedSlot((F3SharedBuffer **)(c + 0x0C));
    InitSharedSlot((F3SharedBuffer **)(c + 0x14));
    InitSharedSlot((F3SharedBuffer **)(c + 0x18));
    InitSharedSlot((F3SharedBuffer **)(c + 0x1C));
    InitSharedSlot((F3SharedBuffer **)(c + 0x20));
    *(DWORD *)(c + 0x24) = 0;
    *(DWORD *)(c + 0x28) = 0;
    *(DWORD *)(c + 0x2C) = 0;
    InitOptionMapTriple((F3OptionMap *)(c + 0x30));
    *(DWORD *)(c + 0x90) = 0;
    *(BYTE *)(c + 0xC1) = 0;
    *(DWORD *)(c + 0x94) = 1280;
    *(DWORD *)(c + 0x98) = 720;
    *(BYTE *)(c + 0x9C) = 1;
    *(BYTE *)(c + 0xC0) = 1;
    *(DWORD *)(c + 0xA0) = 2;
    *(DWORD *)(c + 0xA4) = 2;
    *(DWORD *)(c + 0xA8) = 2;
    *(DWORD *)(c + 0xAC) = 2;
    *(DWORD *)(c + 0xB0) = 2;
    *(DWORD *)(c + 0xB4) = 2;
    *(DWORD *)(c + 0xB8) = 2;
    *(DWORD *)(c + 0xBC) = 2;
    *(DWORD *)(c + 0xD0) = 0;
    *(DWORD *)(c + 0xD4) = 0;
    *(DWORD *)(c + 0xC4) = 1119092736;
    *(DWORD *)(c + 0xC8) = 1120403456;
    *(DWORD *)(c + 0x00) = 0;
    *(DWORD *)(c + 0x10) = 0;
    *(DWORD *)(c + 0xCC) = 1101004800;
    return c;
}


//  F3VideoApplyCtxDtor  (sub_1_7311F0, 0x731200 - 0x731298)  -- destruct the
//  video-apply context: release the +0xD0 object / SEH pair (F3ReleaseSehRef
//  on the +0xD4 block, then zero both fields), destroy the +0x30 option-map
//  triple (DestroyOptionMaps), release the +0x2C model-headers object through
//  its vtable slot 2, and release the seven shared slots (+0x20 down to
//  +0x04, descending); return the last ReleaseSharedSlot result (the new
//  live-slot count).  [NOT byte-identical] placement-dependent.
//
//  long F3VideoApplyCtxDtor(void *ctx)
static long F3VideoApplyCtxDtor(char *c)
{
    F3ReleaseSehRef(*(void **)(c + 0xD4));
    *(void **)(c + 0xD0) = 0;
    *(void **)(c + 0xD4) = 0;
    DestroyOptionMaps(c + 0x30);
    void *mh = *(void **)(c + 0x2C);
    if (mh != 0)
        ((void (__cdecl *)(void *))F3_VT(mh)[2])(mh);
    ReleaseSharedSlot((F3SharedBuffer **)(c + 0x20));
    ReleaseSharedSlot((F3SharedBuffer **)(c + 0x1C));
    ReleaseSharedSlot((F3SharedBuffer **)(c + 0x18));
    ReleaseSharedSlot((F3SharedBuffer **)(c + 0x14));
    ReleaseSharedSlot((F3SharedBuffer **)(c + 0x0C));
    ReleaseSharedSlot((F3SharedBuffer **)(c + 0x08));
    return ReleaseSharedSlot((F3SharedBuffer **)(c + 0x04));
}


//  CGameRendererApplySavedOptionsImpl  (sub_731490, 0x731490 - 0x731634)  --
//  the CGameRenderer impl worker that the CGameRendererApplySavedOptions
//  tail-call thunk (0x72FB10) forwards to (thiscall + retn 0x10: the impl's
//  `this` = the renderer's +4 inner-state pointer, the four stack arguments
//  pushed by the thunk).  RunFrontEnd calls the thunk at 0x61D5EA right after
//  CGameRendererCtor:  CGameRendererApplySavedOptions(v58, obj, v108, str103)
//  (gamemain.cpp:2131) -- the renderer object, the engine (the 356-byte
//  ArgList block), the loaded video-options map triple (v108) and the 52-byte
//  saved video-options record (str103).
//
//  int CGameRendererApplySavedOptionsImpl(void *inner, void *renderer,
//                                         void *engine, void *optionMaps,
//                                         const F3VideoOptions *saved)
//
//  1.  inner+0x24C = the renderer object; inner+0x84 = the engine's +0x98
//      proxy slot (sub_61A210 / EngineGetProxy, inlined); the 52-byte saved
//      record -> inner+0x2D4; the saved option maps -> the inner map triple
//      at inner+0x274 (CopyOptionMaps, sub_487050).
//  2.  Build the 216-byte apply context (F3VideoApplyCtxCtor) on the stack,
//      null its +0x00 field and set its +0x10 tag to 8; set the three
//      asset-path slots (ShadersRelease.sbk / TextureThumbnails.thmb /
//      AlphaTextureThumbnails.thmb via SetSaveGamePath); copy the two startup
//      hash globals (g_dword_1DD3FE4 / g_dword_1DD3FE8) into +0x24 / +0x28.
//  3.  Acquire the engine's +0x7C model-headers object (EngineSlot7C + the
//      vtable-slot-1 release), release the context's (always-null) previous
//      +0x2C holder through vtable slot 2, store the object at +0x2C and
//      release the acquired value through vtable slot 2.
//  4.  SetSaveGamePath(+0x14, "SourceAssets"); CopySharedSlot the two startup
//      path slots (g_dword_1DBE250 / g_dword_1DBE254) into +0x18 / +0x20.
//  5.  LHAlloc(4) the CFable2ParticleSystemEngineCallback block and install it
//      at the context's +0xD0 object / SEH pair (F3SetObjectSehPair, the
//      JmpLHFree4 handler).
//  6.  CopyOptionMaps the inner map triple (inner+0x274) into the context's
//      +0x30 triple; copy inner+0x2D4 (the saved record) over the context's
//      +0xA0 record area; publish (F3VideoApplyCtxPublish).
//  7.  Destruct the context (F3VideoApplyCtxDtor) and return its result.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  sub_61A210 / CopyOptionMaps / F3VideoApplyCtxCtor / SetSaveGamePath /
//  EngineSlot7C / CopySharedSlot / LHAlloc / F3SetObjectSehPair /
//  F3VideoApplyCtxPublish / F3VideoApplyCtxDtor) and the two 52-byte
//  rep movsd copies are modelled as memcpy.
static int CGameRendererApplySavedOptionsImpl(void *inner, void *renderer,
                                              void *engine, void *optionMaps,
                                              const F3VideoOptions *saved)
{
    char *b = (char *)inner;

    //  1. The renderer object, the engine proxy slot and the saved records.
    *(void **)(b + 0x24C) = renderer;
    *(void **)(b + 0x084) = *(void **)((char *)engine + 0x98);   // sub_61A210 (EngineGetProxy)
    memcpy(b + 0x2D4, saved, sizeof(F3VideoOptions));            // the 52-byte saved record
    CopyOptionMaps((F3OptionMap *)(b + 0x274), (const F3OptionMap *)optionMaps);

    //  2. The 216-byte apply context + the asset-path slots.
    DWORD ctxBuf[54];
    char *c = (char *)ctxBuf;
    F3VideoApplyCtxCtor(c);
    *(DWORD *)(c + 0x00) = 0;
    *(DWORD *)(c + 0x10) = 8;
    SetSaveGamePath((F3SharedBuffer **)(c + 0x04), "Data\\Shaders\\ShadersRelease.sbk");
    SetSaveGamePath((F3SharedBuffer **)(c + 0x08), "Data\\Globals\\TextureThumbnails.thmb");
    SetSaveGamePath((F3SharedBuffer **)(c + 0x0C), "Data\\Globals\\AlphaTextureThumbnails.thmb");
    *(DWORD *)(c + 0x28) = g_dword_1DD3FE8;
    *(DWORD *)(c + 0x24) = g_dword_1DD3FE4;

    //  3. The engine +0x7C model-headers object (the addref / release dance).
    void *modelHeaders = 0;
    EngineSlot7C(engine, &modelHeaders);                 // engine[0x7C] + vtbl[1] release
    if (modelHeaders != 0)
        ((void (__cdecl *)(void *))F3_VT(modelHeaders)[1])(modelHeaders);
    if (*(void **)(c + 0x2C) != 0)                       // always 0 (the ctor) -- dead branch
        ((void (__cdecl *)(void *))F3_VT(*(void **)(c + 0x2C))[2])(*(void **)(c + 0x2C));
    *(void **)(c + 0x2C) = modelHeaders;
    if (modelHeaders != 0)
        ((void (__cdecl *)(void *))F3_VT(modelHeaders)[2])(modelHeaders);

    //  4. The SourceAssets slot + the two startup path-slot copies.
    SetSaveGamePath((F3SharedBuffer **)(c + 0x14), "SourceAssets");
    CopySharedSlot((F3SharedBuffer **)(c + 0x18), &g_dword_1DBE250);
    CopySharedSlot((F3SharedBuffer **)(c + 0x20), &g_dword_1DBE254);

    //  5. The particle-callback block + the +0xD0 object / SEH pair.
    void *cbBlock = LHAlloc(4);
    if (cbBlock != 0)
        *(void **)cbBlock = g_CFable2ParticleSystemEngineCallbackVtable;
    F3SetObjectSehPair((F3ObjReg *)(c + 0xD0), cbBlock);

    //  6. The context option maps + the record apply + the publish.
    CopyOptionMaps((F3OptionMap *)(c + 0x30), (const F3OptionMap *)(b + 0x274));
    memcpy(c + 0xA0, b + 0x2D4, sizeof(F3VideoOptions));  // the saved record -> the ctx record area
    F3VideoApplyCtxPublish(c);

    //  7. Destruct the context.
    return (int)F3VideoApplyCtxDtor(c);
}

//  CGameRendererApplySavedOptions  (sub_72FB10, 0x72FB10 - 0x72FB2B)  -- the
//  CGameRenderer tail-call thunk: push the renderer's +4 impl pointer as the
//  impl's `this`, pass the outer renderer / engine / video-options records
//  along as the impl's arguments, and tail-call the impl worker
//  (CGameRendererApplySavedOptionsImpl, sub_731490).
//  [NOT byte-identical] placement-dependent (the single relative E8 call into
//  CGameRendererApplySavedOptionsImpl).
//
//  int CGameRendererApplySavedOptions(void *obj, void *argList, void *a, void *b)
extern int CGameRendererApplySavedOptions(void *obj, void *argList, void *a, void *b)
{
    void *inner = *(void **)((char *)obj + 4);      // mov ecx, [ecx+4]
    return CGameRendererApplySavedOptionsImpl(inner, obj, argList, a, (const F3VideoOptions *)b);
}

// =============================================================
//  The "3D Engine" worker-thread family (the StartEngineThread starter
//  behind the StartWorkerThread thunk).
// =============================================================

// 0x1E2ED2C: the worker-thread ownership stamp (-1 = released; a claiming
// thread stores its id here and WorkerThreadMarkerHandoff below waits for the
// -1 release).  0x1E2ED30: the worker-thread marker (the current thread id,
// -1 when clear; stamped by SetCurrentThreadId / ClearCurrentThreadId).
// 0x1E2E78C: the worker-thread handle slot written by `notification` below.
// All three are high-VA .data globals (0xFFFFFFFF at start) not present in
// this build, so they live as module statics initialized to -1.
static long g_dword_1E2ED2C = -1;
static long g_dword_1E2ED30 = -1;
static long g_dword_1E2E78C = -1;

// 0x20FC930: the thread-marker critical section (zeroed in a fresh process;
// lazily initialized before the first Enter -- the same convention as
// luavm.cpp's g_cs_20FC930).
static CRITICAL_SECTION g_cs_20FC930;
static int g_cs_20FC930Init = 0;
static void F3EnterThreadMarkerCs(void)
{
    if (g_cs_20FC930Init == 0)
    {
        InitializeCriticalSection(&g_cs_20FC930);
        g_cs_20FC930Init = 1;
    }
    EnterCriticalSection(&g_cs_20FC930);
}

//  SetCurrentThreadId  (sub_1_18F0160, 0x18F0170 - 0x18F017C)  -- stamp the
//  worker-thread marker (dword_1E2ED30) with the current thread id and return
//  it.  The setter sibling of ClearCurrentThreadId (0x18F0180).
//  [NOT byte-identical] refs the high-VA global 0x1E2ED30 and the
//  GetCurrentThreadId IAT slot at their original VAs.
static DWORD SetCurrentThreadId(void)
{
    g_dword_1E2ED30 = (long)GetCurrentThreadId();
    return (DWORD)g_dword_1E2ED30;
}

//  WorkerThreadMarkerHandoff  (sub_1_18F1980, 0x18F1990 - 0x18F1A32)  -- the
//  thread-marker ownership handoff, all under the 0x20FC930 lock: when the
//  ownership stamp (dword_1E2ED2C) is held by another thread, clear this
//  thread's marker if it owns one, spin (Leave / Enter / SwitchToThread) until
//  the owner releases (stamp == -1), then restore the marker.  When the stamp
//  is free or owned by this thread it is a plain lock/unlock.
//  [NOT byte-identical] placement-dependent (the relative E8 calls) and refs
//  the high-VA globals + IAT slots.
static void WorkerThreadMarkerHandoff(void)
{
    F3EnterThreadMarkerCs();
    if (g_dword_1E2ED2C != -1)
    {
        long tid = (long)GetCurrentThreadId();
        if (g_dword_1E2ED2C != tid)
        {
            int wasMarker = (g_dword_1E2ED30 == tid);
            if (wasMarker != 0)
                g_dword_1E2ED30 = -1;
            for (;;)
            {
                LeaveCriticalSection(&g_cs_20FC930);
                EnterCriticalSection(&g_cs_20FC930);
                if (g_dword_1E2ED2C == -1)
                    break;
                SwitchToThread();
            }
            if (wasMarker != 0)
                g_dword_1E2ED30 = (long)GetCurrentThreadId();
        }
    }
    LeaveCriticalSection(&g_cs_20FC930);
}

//  notification  (0x19E2100 - 0x19E2113)  -- the thread-registration
//  notification: WorkerWaitAndFlush(), store the new worker-thread handle into
//  dword_1E2E78C, then tail-jump WorkerCommit (its result is dropped).
//  [NOT byte-identical] placement-dependent (the E8 / E9 chain) and refs the
//  high-VA global 0x1E2E78C.
static void notification(int handle)
{
    WorkerWaitAndFlush();
    g_dword_1E2E78C = handle;
    (void)WorkerCommit();
}

//  sub_1_72FDD0  (0x72FDE0 - 0x72FFF1)  -- the engine worker-frame pump.
//  [STUB] not reimplemented in this build: the 529-byte body (the +0x1DC48BC
//  frame counter / SleepEx throttle, the CsGuardAcquire guard, the
//  WorkerThreadMarkerHandoff + BeginFrame / GetTickRate /
//  GetInterpolatedFrameTime / sub_72F4F0 / sub_19E2B40 / sub_72F5B0 timing
//  chain, the engine-service inserts, GetGameEngine / EngineSlot28 /
//  EngineLockDelayArmed, the +0x1B4 sub-object chain through sub_733800 /
//  sub_71C530 / GetPauseDebugInstance / sub_67D550, the IsDeviceLost /
//  XLiveRender / sub_18E0610 / sub_18E05E0 device block, EndFrame /
//  FlushRenderFrame / the worker-join block, and sub_72F670) has callees that
//  are unimplemented, so the StartAddress loop below runs it as a documented
//  no-op (the loop's own flags / manager dispatch are still exercised).
static void sub_1_72FDD0(void *obj) { (void)obj; }

//  StartAddress  (0x7303B0 - 0x7304D6)  -- the "3D Engine" worker-thread body
//  (the CreateThread lpStartAddress of StartEngineThread below).  Announces
//  the thread name, takes the inner state's critical section, runs the thread
//  marker handoff + SetCurrentThreadId, stamps the +0x8C current-thread-id
//  slot and forwards (1, 1) to the engine service, then loops: under the
//  guard, the +0xBC request flag triggers the ClearCurrentThreadId /
//  +0xBD=1 / SetFrontendEvent(+0xC0) / WaitForEvent(+0x144) / re-stamp /
//  +0xBD=0 / SetFrontendEvent(+0x1C8) handshake; then the frame pump
//  (sub_1_72FDD0, stubbed); when the +0x90 stop flag is clear the guard is
//  dropped and the manager's vtable slot 3 (CManagerBase_WaitForExit) runs.
//  On exit it clears the +0x88 started flag, the +0x8C thread-id slot and the
//  +0x90 stop flag, clears the thread marker and releases the guard, returning
//  0.  [NOT byte-identical] placement-dependent (the relative E8 calls) and
//  refs the high-VA string "3D Engine" (0x1AF4FC).
//
//  DWORD __stdcall StartAddress(void *lpThreadParameter)   -- retn 4 in the
//  original (one stack arg, callee-cleaned); __stdcall matches here.
static DWORD __stdcall StartAddress(void *lpThreadParameter)
{
    char *cs = (char *)lpThreadParameter;
    F3CsGuard guard;

    SetThreadName("3D Engine");
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)cs, 0);
    WorkerThreadMarkerHandoff();
    (void)SetCurrentThreadId();
    *(int *)(cs + 0x8C) = (int)GetCurrentThreadId();
    ForwardEngineServiceImpl(GetEngineService(), 1, (void *)1);
    CsGuardLeave(&guard);
    for (;;)
    {
        CsGuardEnter(&guard);
        if (*(unsigned char *)(cs + 0xBC) != 0)
        {
            ClearCurrentThreadId();
            *(unsigned char *)(cs + 0xBC) = 0;
            *(unsigned char *)(cs + 0xBD) = 1;
            SetFrontendEvent(cs + 0xC0);
            CsGuardLeave(&guard);
            WaitForEvent(cs + 0x144, -1, 0);
            CsGuardEnter(&guard);
            (void)SetCurrentThreadId();
            *(unsigned char *)(cs + 0xBD) = 0;
            SetFrontendEvent(cs + 0x1C8);
        }
        sub_1_72FDD0(cs);                        // the frame pump (stubbed)
        if (*(unsigned char *)(cs + 0x90) != 0)
            break;
        CsGuardLeave(&guard);
        void *mgr = GetManager();
        // The original dereferences the manager unconditionally; the null / slot
        // guards keep this long-lived worker thread safe against a disposed
        // manager (vtable reset to 0) in this build.
        void **vt = (mgr != 0) ? *(void ***)mgr : 0;
        if (vt != 0 && vt[3] != 0)
            ((void (*)(void *))vt[3])(mgr);      // slot 3 = CManagerBase_WaitForExit
    }
    *(unsigned char *)(cs + 0x88) = 0;           // the started flag
    *(int *)(cs + 0x8C) = 0;                     // the thread-id slot
    *(unsigned char *)(cs + 0x90) = 0;           // the stop flag
    ClearCurrentThreadId();
    CsGuardRelease(&guard);
    return 0;
}

//  StartEngineThread  (sub_1_730690, 0x7306A0 - 0x730706)  -- the
//  worker-thread starter behind the StartWorkerThread thunk: under the inner
//  state's critical section, when the +0x88 (136) "thread already started"
//  flag is still 0, spawn the "3D Engine" thread (CreateThread: StartAddress,
//  0x20000 stack, lpParameter = the critical section); then set the flag and
//  run the thread-registration notification.  On the already-started path the
//  original feeds notification whatever EAX held out of CsGuardAcquire -- its
//  return value, the guard pointer -- which is modelled here explicitly.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  CsGuardAcquire / CreateThread / notification) and refs the CreateThread
//  IAT slot at its original high VA.
//
//  void StartEngineThread(void *cs)   -- thiscall in the original (ECX = cs)
static void StartEngineThread(void *cs)
{
    F3CsGuard guard;
    void *note;                                  // the EAX fed to notification

    CsGuardAcquire(&guard, (CRITICAL_SECTION *)cs, 0);
    if (*(unsigned char *)((char *)cs + 0x88) == 0)
        note = CreateThread(NULL, 0x20000,
                            (LPTHREAD_START_ROUTINE)StartAddress, cs, 0, NULL);
    else
        note = &guard;                           // eax = CsGuardAcquire's this
    *(unsigned char *)((char *)cs + 0x88) = 1;
    notification((int)note);
    CsGuardRelease(&guard);
}


//  StartWorkerThread  (0x72FAE0 - 0x72FAE8)  -- the
//  CGameRenderer / context-proxy tail-call thunk: load the object's +4
//  inner-state (critical-section-bearing) pointer and tail-call the
//  worker-thread starter (StartEngineThread, 0x7306A0) with it.
//  [NOT byte-identical] placement-dependent (the E9 tail call).
//
//  void StartWorkerThread(void *obj)
extern void StartWorkerThread(void *obj)
{
    void *inner = *(void **)((char *)obj + 4);      // mov ecx, [ecx+4]
    StartEngineThread(inner);                        // jmp sub_7306A0 (tail call)
}

// MountVideoFile (0x61BFE0, the video-slot mount over the +0x30 sub-object)
// is now implemented above (the MountPermanentBanks block).
//  ===============================================================
//  InitParticleSystem  (sub_61A5E0, 0x61A5E0 - 0x61A7B6)
//  [NOT byte-identical] placement-dependent (relative E8 calls to LHAlloc /
//  LHFree / InterlockedIncrement / InterlockedDecrement and the high-VA
//  factory / global slots).
//
//  This is the engine's particle-system front-end initializer:
//    1. builds the three 4-byte light-primitive vftable-holder blocks
//       (CFable2SpotLightPrimitiveFactory / CFable2PointLightPrimitiveFactory /
//       CFable2RenderPrimitiveFactory) and feeds them to the factory
//       registration chain (sub_1926130 -- a documented stub, see below);
//    2. constructs the 52-byte CFable2MeshVolumeQuery object at [obj+0x88]
//       together with a fresh 12-byte refcount block {1, ReleaseVtableSlot0,
//       meshQuery} and stashes the (value, block) pair into the persistent
//       engine-wide slot (dword_20FC2D0 / dword_20FC2D4), releasing the old
//       slot pair;
//    3. constructs the CHeightFieldCollider (4 bytes) at [obj+0x90] together
//       with a fresh 12-byte refcount block {1, ReleaseVtableSlot0, collider},
//       swapping the pair in via the sub_61FD20 pair-swap and stashing the
//       (value, block) pair into the persistent slot (dword_20FC294 /
//       dword_20FC298), releasing the old slot pair;
//    4. attempts the particle-thread spawn (sub_1926160: CreateThread over
//       sub_1921430) -- NOT performed in this build (the worker loop is dead),
//       so the thread globals stay 0 and the return value is 0.
//  The factory registration's globals (dword_1E2ED48/-4C/-3C/-40/-44/-2C/-30/-34/
//  -38/-B0/-EC0) live in the dead registration chain and are not reproduced.
// ===============================================================

//  the persistent particle-system slot globals (the original's high-VA slots)
extern DWORD g_dword_20FC2D0 = 0;   // 0x20FC2D0  the mesh volume query pair -- the value
