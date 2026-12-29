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


// PauseDebugA1FE30 (0xA1FE30) -- [STUB] the packet-table-entry shift callee
// (depends on sub_A1FB40 / sub_A1CA90 -- both unimplemented).  Out of scope
// for this build (the packet manager is 0, so the +0x44 table is never
// reached); the arguments are accepted and ignored, matching the observable
// behavior (the original would route through a dead slot).
static DWORD PauseDebugA1FE30(DWORD *pm, DWORD holder)
{
    (void)pm; (void)holder;
    return 0;
}


// PauseDebugA1A530 (0xA1A530) -- [STUB] the one-shot (fast-path) registration
// (depends on ~8 unimplemented VM-ish callees: sub_A1D9A0 / sub_A1F330 /
// sub_A1E140 / sub_A20E50 / sub_A1C720 / sub_A1FED0 / sub_A1DA40 /
// sub_A20700 -- all out of scope).  Out of scope for this build (the packet
// manager is 0, so no packets are ever delivered); the arguments are
// accepted and ignored, preserving the observable behavior.
static void PauseDebugA1A530(void *pm, unsigned int id, DWORD *lock, DWORD *obj1)
{
    (void)pm; (void)id; (void)lock; (void)obj1;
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
        PauseDebugA1FE30((DWORD *)((char *)pm + 0x44), (DWORD)holder38);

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


// SendPausedStateSendA (sub_6850A0, 0x6850A0 - 0x685235) -- the pause-state send pass: the first
// thiscall step inside SendPausedState (a2 = 1).  [STUB] unimplemented -- the
// full send chain (the +0x138 object double-deref / +0x124 object walk, the
// +0x9D byte gate, GetEngineTime, the word-mode switch on +0x0C, the +0x30
// counter write, the +0xF0 buffer read, the CBuffer size/data reads, the
// CNetManagerGetSlot24 + sub_C1AAB0 serialize call, the +0x42 increment and
// the sub_69CCD0 list advance) is out of scope for this build.  Documented
// no-op, like the packet-send chain inside SendPauseGamePacket.
static void SendPausedStateSendA(void *obj) { (void)obj; }


// SendPausedStateSendB (sub_684F10, 0x684F10 - 0x685093) -- the paused-state send tail: the second
// thiscall step inside SendPausedState (a2 = 1).  [STUB] unimplemented -- the
// full send chain (GetEngineTime math vs the +0x5C + 50 gate, the +0x9D byte
// gate, the +0x154 double-deref / +0x140 object walk, the sub_C1E5C0 buffer
// stage, the CBuffer size/data reads, the CNetManagerGetSlot24 + sub_C1AAB0
// serialize, the +0x5C timer write and the sub_C1E430 / sub_69BBC0 release) is
// out of scope for this build.  Documented no-op, like the packet-send chain
// inside SendPauseGamePacket.
static int SendPausedStateSendB(void *obj) { (void)obj; return 0; }


// SendPausedState (0x685520 - 0x685534) -- thiscall: the paused-state send tail-call.
// [NOT byte-identical] placement-dependent (relative E8 calls to the two send
// steps) -- the body is a naked-asm-style tail-call structure: push ESI;
// push 1 (the a2 char arg); mov ESI, ECX (preserve the this-pointer across
// the call); call SendPausedStateSendA; push 1; mov ECX, ESI; call
// SendPausedStateSendB; pop ESI; retn (plain, no stack cleanup -- the callees
// are callee-cleanup thiscalls, retn 4).  Both steps are documented no-op
// stubs, so the observable behavior is: run step A, return step B's result
// (0); the this-pointer and the char arg 1 are preserved exactly.  Non-static:
// gamemain_gui.cpp's NetSaveGamePublish feeds it the
// NetManagerSlot10(GetNetManager()) session.
int SendPausedState(void *obj)
{
    SendPausedStateSendA(obj);
    return SendPausedStateSendB(obj);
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

// sub_C0E820 (0xC0E820 - 0xC0EB29) -- the +0x14 record builder.  [STUB] the
// full body (the sub_C0EE20 slot parse, the 4-byte/0x30-byte sub-object
// build, the LHFree/LHAlloc pair and the v5 + 4 record) is unimplemented
// here -- the transitive callees (sub_C0EE20 / sub_C0F790 / sub_C0F110) are
// out of scope.  The result (the record pointer) is unused by every caller
// in this build, so the documented no-op is preserved.
static void *GameModePauseRecordBuild(void *obj, int a2)
{
    (void)obj; (void)a2;
    return 0;
}

// sub_6E6F60 (0x6E6F60 - 0x6E6FA0) -- the per-slot list writer (thiscall +
// retn 4).  [STUB] the body walks the +0x10 list and the sub_6E6CE0 helper
// (which depends on sub_6E69B0 / sub_6E57C0, all unimplemented here) -- the
// arguments are accepted and ignored.
static unsigned int GameModePauseListSlot(void *obj, DWORD *a2)
{
    (void)obj; (void)a2;
    return 0;
}

// CGameModePauseCtor (sub_E5F9D0, 0xE5F9D0 - 0xE5FA95) -- the CGameModePause base ctor step:
// sets the CGameModeBase vftable, calls the sub-object installer (GameModeSubObjectInit),
// installs the CGameModePause vftable, zeros +0x24, allocates the +0x28
// sub-object (LHAlloc(4); the alloc's 4 bytes store &(this+0x28) on
// success, eax = 0 on failure, stored at +0x28), zeroes +0x34/+0x38/+0x3C,
// builds the +0x14 record via sub_C0E820 through the sub_6E6F60 setter
// chain, and returns this.  [NOT byte-identical] placement-dependent
// (relative E8 calls to GameModeSubObjectInit / LHAlloc / sub_C0E820 / sub_6E6F60) and
// refs the high-VA vftables (0x1AEF7AC / 0x1B31D60, zeroed placeholders here).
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

    void *record = GameModePauseRecordBuild(obj, 1);   // sub_C0E820 [STUB]

    // sub_6E6F60 x5 -- the per-slot writes through the record setter
    // (12 / 10 / 9 / 11 / 1).  [STUB] documenting no-op; the record is 0.
    {
        DWORD v7 = 12; GameModePauseListSlot(record, &v7);
        v7 = 10;      GameModePauseListSlot(record, &v7);
        v7 = 9;       GameModePauseListSlot(record, &v7);
        v7 = 11;      GameModePauseListSlot(record, &v7);
        v7 = 1;       GameModePauseListSlot(record, &v7);
    }

    return obj;
}


// sub_6E4720 (0x6E4720 - 0x6E4739) -- the pause-debug instance ctor step:
// calls the CGameModePause base ctor (CGameModePauseCtor), leaves +0x40 / +0x41
// zeroed, installs the CGameModePauseDebug vftable, and returns this (obj).
// [NOT byte-identical] placement-dependent (relative E8 call to the
// CGameModePause base ctor) and refs the high-VA CGameModePauseDebug
// vftable (0x1AF2C00, an opaque marker placeholder here).
static void *PauseDebugCtor(void *obj)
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
//  the entity-instance release thunk (the entity-instance chain, documented
//  no-op); NetOtherPlayerUIPause (sub_684710) is the "other player looking
//  at UI" pause-send handler; NetClientWaitForPause (sub_6AEE30) is the
//  multi-player pause wait handler (both documented no-op stubs).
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


// sub_6E2F20 (0x6E2F20 - 0x6E2F28) -- the entity-instance release thunk
// (thiscall): the +4 slot of the entity (the sub-object) + the caller's
// flag arg.  [STUB] the entity-instance chain behind it (sub_6E2DE0's ~8
// unimplemented callees: EntityInstanceSubPtr (implemented), sub_6E41B0 /
// sub_6E4030 / the vtable dispatches) is out of scope -- the arguments are
// accepted and ignored, matching the observable behavior of the no-op stub
// it replaces (the pause release is never exercised in this build).
// Exported to the module (gamemain_internal.h): GuiInputManagerFlush
// (sub_BB15D0, engine/gamemain_gui.cpp) runs the same thunk over the live VM
// entity with the force flag 1.
void EntityInstanceRelease(void *obj, int a2)
{
    (void)obj; (void)a2;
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
//  sub-object installer) + sub_C0E820 / sub_6E6F60 x4 (the per-list slot
//  construction) -- only the sub-object installer is implemented here; the
//  record builder / per-slot writer are out of scope.  The observable effects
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

//  sub_1A00310 (0x1A00310 - 0x1A00373) -- the wide-slot ctor (thiscall).
//  [STUB-lite] reproduces the observable effects: null the slot, bump the
//  wide live-slot counter (g_WideSlotCount), and -- when the wide string is
//  non-empty -- store a fresh wide block built from the string (the -1
//  auto-count case, SharedBlockFromWide).  The old-block-release branch of
//  the original (the `*this != 0` test after the null-store) is dead at this
//  point -- the slot is always 0.
static F3SharedBuffer **WideSlotCtor(F3SharedBuffer **slot, const WCHAR *wide)
{
    *slot = 0;
    InterlockedIncrement(&g_WideSlotCount);
    if (wide != 0 && wide[0] != 0)
        *slot = SharedBlockFromWide(wide, -1);
    return slot;
}

//  sub_B73320 (0xB73320 - 0xB73353) -- fill the slot with the CNetLiveSystem's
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
//  EntityInstanceTeardown / SharedSlotToWide / AssignSharedSlotWide /
//  ReleaseSharedSlot(Wide) / SharedBlockFromWide / SetSharedSlot / the
//  CNetLiveSystem install.  The remaining sub-steps are documented [STUB]s
//  (the shared-string format step sub_7D65B0, the UI-rearm step sub_9EDDB0,
//  the VM-sub-object step sub_9EDE10, the wide-text substitution step
//  sub_1A00810, the "Global Layer"/"Level Layer" teardown step sub_AB54F0,
//  the CNetLiveSystem-registration step sub_BBD2E0 (result discarded), the
//  dword_1DC2558 read step GetCGuiThisObject (result discarded)).  In this build the
//  pause handler is never invoked (the multi-player pause worker callback is
//  dead code) and the VM core is absent, so the teardown's entity-instance /
//  text-substitution steps are skipped via null-guards -- the observable byte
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
    DWORD thunkPair[2] = { 0, 0 };      // the thunk-local {obj, release block} pair
    F3SharedBuffer *outWideSlot = 0;     // the wide-slot out (the original var_14)
    F3SharedBuffer *textSlot = 0;        // the ANSI text slot (the original SubStr)
    DWORD uiObj = 0;

    // the pause-debug UI-object build (sub_C2B4E0 -- the "other player looking
    // at UI" UI object whose vtable slot 5 the entity teardown dispatches).
    DWORD *ui = (DWORD *)LHAlloc(52);
    if (ui != 0)
        uiObj = PauseDebugUICtor(ui);
    else
        uiObj = 0;

    // the thunk-record writer (sub_61FEC0): *pair = uiObj; when uiObj != 0,
    // allocate the {1, releaseFn, uiObj} block and store it at pair[1].
    PauseDebugThunk((DWORD *)thunkPair, (int)uiObj);

    // the VM-state-driven entity teardown (the entity-instance chain).
    int core = KoreGetVMCore();
    if (core != 0)
    {
        int entity = VMEntityOfCore(core);
        if (entity != 0 && ((DWORD *)entity)[1] != 0)
            EntityInstanceTeardown((DWORD *)entity, thunkPair);
    }

    // the thunk-block release: decrement the block's refcount; on zero,
    // invoke the release fn (block[1]) with the context (block[2]) and free it.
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

    // the pause-UI re-arm step (sub_9EDDB0 [STUB] -> 0 -- the VM-state gate is
    // not live in this build; the slot stays clear and the second teardown
    // block is never entered).  sub_9EDE10 (the VM sub-object step) is a
    // documented [STUB] -- its result is discarded.
    textSlot = 0;   // [STUB] sub_9EDDB0/sub_9EDE10 -- no effect

    // the paused-state text (SetSharedSlot of the ANSI literal)
    SetSharedSlot((F3SharedBuffer **)&textSlot,
                  (a2 != 0) ? "TEXT_GUI_MULTI_PLAYER_OTHER_PLAYER_LOOKING_AT_UI"
                            : "TEXT_GUI_MULTI_PLAYER_OTHER_PLAYER_PAUSED_GAME",
                  -1);

    // the wide-text build + publish into the +0x160 wide slot.
    // sub_7D65B0 [STUB] -- the shared-format step is not implemented; the
    // out slot is left empty, so the assignment drops any old block at
    // +0x160 and leaves it 0 (the original assigns the localized text; the
    // text content is lost here, documented).
    outWideSlot = 0;
    AssignSharedSlotWide((F3SharedBuffer **)(o + 0x160), &outWideSlot);
    ReleaseSharedSlotWide(&outWideSlot);
    ReleaseSharedSlot(&textSlot);

    // the "%1" wide slot (sub_1A00310 -- the wide-slot ctor)
    WideSlotCtor((F3SharedBuffer **)&textSlot, L"%1");

    // the CNetLiveSystem one-time install (dword_1DBE280 / byte_1DBDDA8)
    EnsureCNetLiveSystemInstalled();

    // the CNetLiveSystem text -> wide slot (sub_B73320 + SharedSlotToWide).
    // The slot is filled from the live CNetLiveSystem global (or the empty
    // string when its flag is clear); the text is converted into the wide
    // out slot.
    LiveSystemTextSlot((F3SharedBuffer **)&thunkPair[0]);
    outWideSlot = 0;
    SharedSlotToWide((F3SharedBuffer **)&thunkPair[0], &outWideSlot);

    // the wide-text substitution over the +0x160 slot (sub_1A00810) -- [STUB]
    // (the "%1" substitution dance + the wide-slot block juggling is not
    // implemented; the wide slot at +0x160 was assigned above and is left
    // alone).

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
        // GetCGuiThisObject / sub_BBD2E0 -- both results discarded; [STUB] no-ops.
    }
    else
    {
        *(DWORD *)(o + 0x114) = 0;
        *(DWORD *)(o + 0x15C) = 0;
    }

    *(BYTE *)(o + 0x118) = 1;

    // the counter increment (always, including the guarded-out teardown)
    ++*(DWORD *)(o + 0x11C);
    return 0;
}

// sub_6AEE30 (0x6AEE30 - 0x6AF266) -- the multi-player pause wait handler
// (thiscall + retn 8): the 1078-byte "other player looking at UI / paused"
// handler.  [STUB] ~30 unimplemented VM-internal callees (sub_7D4660 /
// sub_6AE490 / sub_673E80 / sub_659200 / NetClientSideActive (sub_6A8760,
// implemented) / sub_674450 / sub_6AE420 / sub_BBD360 / sub_6AC780 /
// sub_BBE8D0 / sub_BBD860 / sub_BB0FA0 / sub_BB2000 ...) -- the arguments are
// accepted and ignored.  Returns 0 (the original returns the handler's result,
// which is a documented no-op here).
static int NetClientWaitForPause(void *obj, DWORD out, int a3)
{
    (void)obj; (void)out; (void)a3;
    return 0;
}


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
//      EntityInstanceRelease -- the documented no-op thunk), clear the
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
        EntityInstanceRelease((void *)entity, stepResult);   // the documented no-op thunk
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
            return NetClientWaitForPause(gui, out, 1);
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


// VMPauseCoreStep  (0x674660 - 0x674764)  -- the VM-state pause step: resolve the
// VM core's sub-object release (SubObjSlot4 over *(*(core + 0x0C) + 0x1C),
// SubObjSlotGetRelease over the resolved object), test its +0xAC flag bit 1
// and +0x2C 0x20 mask, then -- on the pass -- read the +0xA8 dword (or
// binary-search the +0x50 list via sub_640AC0), resolve the VM core's +0x1C
// / +0x40 slots (sub_659200 over *(*(dword_1DBDD4C + 0x0C) + 0x1C)), run the
// sub_AADAB0 / sub_91A200 / sub_9134F0(28) / sub_9134F0(7) gate chain,
// dispatch sub_BFC490(v4), tail-call sub_9155A0(v6, a2) and return
// sub_914610(1).  [STUB] the ~8 unimplemented VM-internal callees
// (sub_640AC0 / sub_659200 / sub_AADAB0 / sub_91A200 -- the recursive
// sub-object walk -- sub_9134F0 / sub_BFC490 / sub_9155A0 / sub_914610) are
// not implemented in this build, so the whole step -- the 2 implemented
// slot-read/release primitives (SubObjSlot4 / SubObjSlotGetRelease) included
// -- is documented as a no-op here (it is also only reached through a state
// that never occurs in this build, the VM being uncreated).  The result is
// discarded by ArmedPauseOnVMState, the only caller.  The argument is accepted
// and ignored.
static int VMPauseCoreStep(int core)
{
    (void)core;
    return 0;
}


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
// [esp+38h+arg_0]`) and the int `a1@<edi>` is passed onward to VMPauseCoreStep
// (its second arg, which the VMPauseCoreStep stub never reads).  This build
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
        VMPauseCoreStep(core);   // VMPauseCoreStep -- [STUB]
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

// sub_6904F0 (0x6904F0 - 0x690817) -- the "GUI_SCREEN_COOP_FAILED" screen step
// (thiscall + retn 4): the coop-failed screen dispatch body hung off the
// net-held worker callback -- the gate's +0x3C/+0x3E/+0x94 branch (the
// STRICT path: KoreGetVMCore -> sub_673BB0 -> unknown_libname_451 ->
// sub_720310 -> AssignSharedSlotWide -> ReleaseSharedSlotWide -> sub_1A00310
// -> sub_5C1740 -> sub_1A00810 -> ReleaseSharedSlotWide/ sub_1A00310 ->
// sub_675CA0 -> sub_B73360 -> SharedSlotToWide -> sub_1A00810 ->
// ReleaseSharedSlotWide/ ReleaseSharedSlot/ ReleaseSharedSlotWide), then the
// slot-136/140 guard + sub_68F700, then the coop-failed branch (the one-time
// CNetLiveSystem install + SetSharedSlot("GUI_SCREEN_COOP_FAILED") + the
// Slot24 / sub_C1A150 / SetSaveGamePath chain + the VMStateByte / sub_6743D0 /
// StartupComponentGateByte / GuiMessageScreenFlush (sub_7D6E60) / GetCGuiThisObject / sub_B80A00 / sub_6743A0 screen
// dispatch + the CGameVersionCtor / GetGameEngine / sub_761110 / sub_68F6B0 /
// sub_623280 tail + the final one-time CNetLiveSystem install).  [STUB] the
// ~35 unimplemented VM-internal callees (sub_687050, KoreGetVMCore,
// sub_673BB0, unknown_libname_451, sub_720310, AssignSharedSlotWide,
// ReleaseSharedSlotWide, sub_1A00310, sub_5C1740, sub_1A00810, sub_675CA0,
// sub_B73360, SharedSlotToWide, ReleaseSharedSlot, sub_68F700,
// CNetLiveSystemCtor, CNetLiveSystemAtExit, SetSharedSlot,
// CNetManagerGetSlot24, sub_C1A150, SetSaveGamePath, VMStateByte,
// sub_6743D0, StartupComponentGateByte, GuiMessageScreenFlush (sub_7D6E60), GetCGuiThisObject, sub_B80A00, sub_6743A0,
// CGameVersionCtor, GetGameEngine, GetGameEngineVersionTable, sub_761110,
// sub_68F6B0, sub_623280, ReleaseSharedSlot, _invalid_parameter_noinfo) are
// not implemented in this build -- the whole body is documented as a no-op
// here.  The arguments are accepted and ignored; the only caller
// (NetHeldCoopFailed, below) is itself a worker callback that is never
// invoked in this build.
static void NetCoopFailedScreen(int obj, int a2)
{
    (void)obj; (void)a2;
}


// sub_619A70 (0x619A70 - 0x619A8F) -- the net-held-gate worker callback
// (registered on the worker at +0x268 via SetNetHeldCoopFailed): when the net-manager
// held gate (NetManagerHeld -- the +0x10 slot's +0x3C/+0x3E/+0x94 gate) fires,
// resolve the net manager's +0x10 slot (NetManagerSlot10, the same object the
// gate checks) and kick the coop-failed screen step (NetCoopFailedScreen,
// sub_6904F0 -- [STUB], see its comment) with a2 = 0.  The original's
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

//  sub_57B160  (0x57B160 - 0x57B255)  -- the engine-service impl worker
//  [STUB] still unimplemented: a 245-byte __thiscall body (the impl's
//  +0x70 critical section, the +0x28 sub-object build (sub_57CEC0), the
//  +0x34 pointer check, the +0x28 teardown (sub_57CE70) and its
//  sub_57EDF0 / sub_57CF60 / sub_5807D0 callees) is not reimplemented here.
//  ForwardEngineServiceImpl (the tail-call thunk below) forwards the impl
//  here, exactly as the original's E9 jmp does.
static void sub_57B160(void *impl)
{
    (void)impl;
}

//  ForwardEngineServiceImpl  (0x18E8D50 - 0x18E8D58)  -- engine-service object
//  tail-call thunk: load the +4 impl and tail-jump to the impl worker
//  (sub_57B160). [NOT byte-identical] the original is an 8-byte tail-call
//  (mov ecx, [ecx+4]; jmp sub_57B160) whose E9 displacement is
//  placement-dependent, so it is implemented in C++ with a direct call
//  instead of the inline tail jump.
extern void ForwardEngineServiceImpl(void *obj)
{
    // mov ecx, [ecx+4]
    void *impl = *(void **)((char *)obj + 4);
    sub_57B160(impl);      // tail call: forward the impl to the worker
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

//  TextureStreamerWork  (0x18E7FC0 - 0x18E8460)  -- the streamer work loop
//  body (0x1184 bytes) is NOT implemented in this build.  [STUB] reports no
//  pending work (0), so the thread's while loop exits immediately.
static int TextureStreamerWork(void) { return 0; }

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

//  sub_731490  (0x731490 - 0x731634)  -- the CGameRenderer impl worker that the
//  tail-call thunk below forwards to.
//  [STUB] not reimplemented in this build -- the 420-byte body (the +0x24C
//  renderer-object slot, the +0x84 engine-service pointer via sub_61A220, the
//  52-byte saved-options record copy into this+0xB5, the option-map finalizer
//  (sub_487050), the thumbnail / asset-path setup via SetSaveGamePath for the
//  Shaders / TextureThumbnails / AlphaTextureThumbnails / SourceAssets slots,
//  the CopySharedSlot / LHAlloc(4) particle-callback alloc and the
//  sub_731200 finalizer) is not reimplemented here.
static int sub_731490(void *obj, int a2, void *a3, int a4, const void *a5)
{
    (void)obj; (void)a2; (void)a3; (void)a4; (void)a5;
    return 0;
}

//  CGameRendererApplySavedOptions  (sub_72FB10, 0x72FB10 - 0x72FB2B)  -- the
//  CGameRenderer tail-call thunk: push the renderer's +4 impl pointer as the
//  impl's `this`, pass the outer renderer / engine / video-options records
//  along as the impl's arguments, and tail-call the impl worker (sub_731490).
//  [NOT byte-identical] placement-dependent (the single relative E8 call into
//  sub_731490).
//
//  int CGameRendererApplySavedOptions(void *obj, void *argList, void *a, void *b)
extern int CGameRendererApplySavedOptions(void *obj, void *argList, void *a, void *b)
{
    void *inner = *(void **)((char *)obj + 4);      // mov ecx, [ecx+4]
    return sub_731490(inner, (int)(DWORD)obj, argList, (int)(DWORD)a, b);
}

//  sub_7306A0  (0x7306A0 - 0x730706)  -- the worker-thread starter behind the
//  thunk: under the renderer inner state's critical section, when the +0x88
//  (136) "thread already started" flag is still 0, spawn the "3D Engine"
//  thread (CreateThread: StartAddress, 0x20000 stack, lpParameter = the
//  critical section), set the flag, and run the thread-registration
//  notification (sub_19E2100).
//  [STUB] not reimplemented in this build: the faithful body needs its two
//  callees -- StartAddress (0x7303B0, the 294-byte engine worker loop whose
//  own callees (sub_1A22440 / sub_1A22420 / sub_72FDE0 / sub_18F1990 /
//  sub_18F0170 / SetThreadName / WaitForEvent / GetManager / ...) are
//  unimplemented -- and sub_19E2100 (0x19E2100, the thread-registration
//  notification pair: dword_1E2E7CC store + WorkerCommit, both unimplemented).
//  Spawning the real thread in this build would run the full engine worker
//  loop against a dead consumer, so the flag-check + CreateThread step stays
//  a documented no-op here (the flag is also never set, so the renderer's
//  +0x88 flag byte -- which sub_72F8E0 reads -- stays 0 as well).
static void sub_7306A0(void *cs) { (void)cs; }


//  StartWorkerThread  (0x72FAE0 - 0x72FAE8)  -- the
//  CGameRenderer / context-proxy tail-call thunk: load the object's +4
//  inner-state (critical-section-bearing) pointer and tail-call the
//  worker-thread starter (sub_7306A0) with it.  [NOT byte-identical]
//  placement-dependent (the E9 tail call into sub_7306A0).
//
//  void StartWorkerThread(void *obj)
extern void StartWorkerThread(void *obj)
{
    void *inner = *(void **)((char *)obj + 4);      // mov ecx, [ecx+4]
    sub_7306A0(inner);                                // jmp sub_7306A0 (tail call)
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
