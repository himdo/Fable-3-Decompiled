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


typedef struct F3VideoOptions F3VideoOptions;

extern F3VideoOptions *InitVideoOptionsDefaults(F3VideoOptions *obj);


// ================================================================
//  The NUI::CGUI vtable (??_7CGUI@NUI@@6B@, 0x1AF2058) -- the five real
//  slot functions behind InitGuiObject's vtable.
//
//    slot 0: CGuiRelease     (sub_6B6970) -- the release dispatcher:
//      the teardown helper (sub_6AFB80, CGuiTeardown) then LHFree(obj)
//      when free-it & 1; returns the this object.
//    slot 1: CGuiActivate    (sub_6AE100) -- the activate dispatch
//      RebuildGuiObject tail-calls: the +0x96 gate, then the three
//      pause-debug registrations over the 8-byte _ReaderWriterLock,
//      returning the third registration's result.
//    slot 2: CGuiFrameUpdate (sub_6AF3F0) -- the big frame update
//      (~90-call VM / packet-callback chain) [remaining stub].
//    slot 3: CGuiTick        (sub_6ADF50) -- the per-frame tick/update
//      (the pair store, the engine-time math, the VMStateByte-gated chain
//      [remaining stubs], and the +0xE4 container-walk tail).
//    slot 4: CGuiShutdown    (sub_6AFC90) -- the shutdown dispatch
//      RebuildGuiObject runs on the old object (the +0x44/+0x40/+0x10
//      / +0x1C/+0x18/+0x08 chains + the +0x58 InterlockedDecrement release,
//      then the sub_6ADDF0 tail-call).
//
//  The helpers (CGuiTeardown / CGuiSlotBlockFree / CGuiSelfRefBlockRelease /
//  CGuiContainerWalk) are faithful C++ reimplementations; every deep chain
//  sub-call is a documented [remaining stub] with its IDA address.
// ================================================================

//  The trivial getters StartupComponentGateByte / ReleaseGateByte / GetCGuiThisObject --
//  the original returns byte_1DC286C (when dword_1DC2868 != 0), byte_1C8B33F,
//  and dword_1DC2558 (the this-object store, set by InitGuiObject).  Implemented
//  as static globals + tiny wrappers.
static DWORD g_dword_1DC2558 = 0;   // 0x1DC2558 -- the this-object store (set by InitGuiObject)
static DWORD g_dword_1DC2868 = 0;   // 0x1DC2868
static BYTE  g_byte_1DC286C = 0;     // 0x1DC286C
static BYTE  g_byte_1C8B33F = 0;     // 0x1C8B33F
static double g_dbl_1C94068 = 1.0;   // 0x1C94068 -- the sub_673C70 time-scale constant ([remaining stub] unknown original value)
static BYTE  g_byte_1DBDBD0 = 0;     // 0x1DBDBD0
static BYTE  g_byte_1C9B959 = 0;     // 0x1C9B959 -- the shared pause-debug byte read by PauseDebugRecvGate (0x6AD1E0) and SendFullPauseMenuStatusPacket (0x6AC9C0)
static DWORD g_dword_1DC257C = (DWORD)-1;  // 0x1DC257C -- the +0x130 video-query-box owner-name id ([remaining stub] unknown original value)
static DWORD g_dword_1DC2578 = (DWORD)-1;  // 0x1DC2578 -- the +0x130 video-query-box text-name id ([remaining stub] unknown original value)
static double g_dbl_1C9D838 = 15.0;        // 0x1C9D838 -- the +0x130 engine-time delta (the raw double stored at 0x1C9D838)
static F3SharedBuffer *g_unk_1DC2580 = 0;  // 0x1DC2580 -- the "VideoQueryBox" key slot (sub_1A5DAC0's startup SetSharedSlot is a [remaining stub]; the original's .data holds -1 -- modelled null here: RefSharedSlot then yields a null key block and NuiBoxAttach's key compare takes the same no-match branch as the original's "VideoQueryBox" vs "PauseLite" mismatch)
static int *g_dword_1DD3060 = (int *)(-1); // 0x1DD3060 -- the "PauseLite" key slot (sub_1A6DD30's startup SetSharedSlot is a [remaining stub]; NuiBoxAttach's key compare never dereferences it -- the null key block short-circuits first)
static F3SharedBuffer *g_unk_1DD35D4 = 0;  // 0x1DD35D4 -- the pause-debug pair's name-key slot (PausePairDropOrRegister's key; the original's .data holds the -1 / -1 word pair, modelled here as null so GetSlotString yields the empty string)
static float g_f32_1AE4618 = 1.0f;    // 0x1AE4618 -- the CGuiGateCheck float threshold (dword_1AE4618)
static BYTE  g_byte_1DD2D94 = 0xFF;   // 0x1DD2D94 -- the CGuiGateCheck byte constant (unk_1DD2D94, dword low byte)
static BYTE  g_byte_1DD2D95 = 0xFF;   // 0x1DD2D95 -- the CGuiGateCheck byte constant (unk_1DD2D95, dword high byte)
static BYTE  g_byte_1DD2D96 = 0xFF;   // 0x1DD2D96 -- the CGuiGateCheck byte constant (byte_1DD2D96)
static BYTE  g_byte_1DD2D97 = 0xFF;   // 0x1DD2D97 -- the CGuiGateCheck byte constant (byte_1DD2D97)
static DWORD g_dword_1DC9798 = (DWORD)-1;  // 0x1DC9798 -- the pause-debug publish arg (PauseDebugSubUpdate)
static DWORD g_unk_1DCA538 = (DWORD)-1;    // 0x1DCA538 -- the flag-B-off publish slot key
static DWORD g_unk_1DCA53C = (DWORD)-1;    // 0x1DCA53C -- the flag-A-on publish slot key
static BYTE  g_byte_1DBDBEC = 0;           // 0x1DBDBEC -- the sub_7D5410 gate byte (PauseDebugSubUpdate)
static int   g_dword_1DD3728 = (int)-1;    // 0x1DD3728 -- the BankStringForId default tag-string id (HeroIdEnsureTagString; .data init -1)
static BYTE  g_byte_1C86BD6 = 1;           // 0x1C86BD6 -- the VmCoreSwitchEnter gate byte (.data init 1)
static int   g_dword_1DBDD4C = 0;          // 0x1DBDD4C -- the current Kore VM core object (the SetCurrentVmCore target; the luavm.cpp copy)

//  ReleaseGateByte  (0x6321F0 - 0x6321F6)  -- returns the release-gate flag
//  byte (byte_1C8B33F).  [NOT byte-identical] placement-dependent (refs the
//  high-VA global byte_1C8B33F, declared as a static module global).
static BYTE ReleaseGateByte(void)
{
    return g_byte_1C8B33F;
}

//  StartupComponentGateByte  (0x71C410 - 0x71C420)  -- returns the gate byte
//  (byte_1DC286C) when the currently published CStartupComponent (dword_1DC2868)
//  is set, else 0.  [NOT byte-identical] placement-dependent (refs the
//  high-VA globals dword_1DC2868 / byte_1DC286C, declared as static module
//  globals).  Faithful C++ reimplementation of the neg/sbb/and sequence.
static BYTE StartupComponentGateByte(void)
{
    return (g_dword_1DC2868 != 0) ? g_byte_1DC286C : 0;
}

//  GetCGuiThisObject  (0x7D4090 - 0x7D4096)  -- the this-object store getter:
//  mov eax, dword_1DC2558; retn (returns the published NUI::CGUI this-object
//  store, set by InitGuiObject).  [NOT byte-identical] placement-dependent
//  (refs the high-VA global dword_1DC2558, declared as a static module global).
static DWORD GetCGuiThisObject(void)
{
    return g_dword_1DC2558;
}

//  CGuiQueueDeferredRelease  (sub_6AE200, 0x6AE200 - 0x6AE229, 41 B)  -- the
//  CGUI deferred-release queue push (thiscall: the NUI::CGUI object in ECX,
//  the handle on the stack, callee-cleanup `retn 4`).
//
//  void *CGuiQueueDeferredRelease(void *obj, int handle)
//
//  Queues one handle onto the CGUI's embedded 12-byte-node release list -- the
//  list whose head block is *(obj + 0xE4) and whose element count is the
//  obj + 0xE8 word (InitGuiObject builds the head block self-referencing and
//  zeroes the count).  That is the same list CGuiContainerWalk (sub_6ADDF0,
//  the tail of CGuiTick / CGuiShutdown) drains -- releasing each queued value
//  through CGuiMaybeReleaseStep(value, 1) and re-writing the head as a
//  self-reference -- and the list CGuiSelfRefBlockRelease (sub_664860) frees
//  during the teardown.  handle == -1 is the "already released" sentinel: the
//  original's `mov eax, ecx` runs before the conditional jump, so nothing is
//  queued and the object itself comes back.
//
//  The push is the callee sub_66D4F0 -- a duplicate instantiation of
//  engine/gamethread.cpp's ListPushFront (0x624BF0) over the same 12-byte node
//  {prev, next, value} shape, its count step being sub_66BE40 (the duplicate
//  of ListCountInc, 0x624360; the "list<T> too long" length_error at
//  0x3FFFFFFF).  The original also passes the +0xD0 owner block as the dead
//  first argument, which is dropped here.  The new node links
//  {node.prev = the head block, node.next = the old first, node.value =
//  handle}, the count bumps, the head's first becomes the new node and the old
//  first's prev points back at it (when the list is empty the old first is the
//  head block itself, so head[0] picks up the new node); the old first node is
//  returned and every caller drops it.
//  [NOT byte-identical] placement-dependent (the E8 call to LHAlloc).
static void *CGuiQueueDeferredRelease(void *obj, int handle)
{
    char  *o    = (char *)obj;
    DWORD *head = *(DWORD **)(o + 0xE4);   // the list's head block
    (void)*(DWORD *)(o + 0xD0);            // the dead owner argument (sub_66D4F0's a1)

    DWORD first = head[1];                 // the old first node (the head block when empty)
    DWORD *node = (DWORD *)LHAlloc(12);
    if (node != 0)
    {
        node[0] = (DWORD)head;             // the new node's prev = the head block
        node[1] = first;                   // the new node's next = the old first
        node[2] = (DWORD)handle;           // the queued value
    }

    DWORD *count = (DWORD *)(o + 0xE8);    // the list element count (sub_66BE40)
    if (0x3FFFFFFFu - *count < 1u)
        throw std::length_error("list<T> too long");
    *count += 1u;

    head[1] = (DWORD)node;                 // the head's first = the new node
    *(DWORD *)first = (DWORD)node;         // the old first's prev = the new node
    return (void *)first;                  // the old first node (dropped by callers)
}

//  CGuiMaybeReleaseHandle  (0xD9AFA0 - 0xD9AFAD)  -- the guarded handle
//  release for the +0x40 slot (sub_D9AFA0): reads the +3 slot handle, and
//  when it is not already -1 (the double-free guard), keeps the original
//  value, queues it on the published this-object's deferred-release list
//  (CGuiQueueDeferredRelease over GetCGuiThisObject()), then publishes -1
//  back into the +3 slot.  Returns the queue push's result (the old first
//  node) on the release path, else the pre-dispatch handle; the callers drop
//  it.  [NOT byte-identical] placement-dependent (the GetCGuiThisObject /
//  CGuiQueueDeferredRelease calls + the slot arithmetic).
static DWORD CGuiMaybeReleaseHandle(DWORD obj)
{
    int result = *(DWORD *)(obj + 0x0C);
    if (result != -1)
    {
        int v3 = *(DWORD *)(obj + 0x0C);
        result = (int)CGuiQueueDeferredRelease((void *)GetCGuiThisObject(), v3);
        *(DWORD *)(obj + 0x0C) = -1;
    }
    return (DWORD)result;
}

//  GetStartupComponent  (sub_71C3F0, 0x71C3F0 - 0x71C3F6)  -- returns the
//  published CStartupComponent wrapper (dword_1DC2868 -- set by
//  CStartupComponentCtor and cleared by its dtor; the gamethread.cpp copy
//  g_startupComponent).  [NOT byte-identical] placement-dependent (refs the
//  high-VA global dword_1DC2868, declared as a static module global).
//  IDA: sub_71C3F0 -> GetStartupComponent.
static int GetStartupComponent(void)
{
    return (int)g_dword_1DC2868;
}

//  StartupWorldFrame  (sub_71C520, 0x71C520 - 0x71C527)  -- thiscall:
//  *(*(this + 0x0C) + 4).  Reads the +0x0C CStartupComponentImplementation
//  pointer of the published wrapper and returns the impl's +4 frame counter:
//  the startup world frame, incremented once per CStartupComponentUpdate tick
//  by sub_71EA00 (the 60-fps pacing counter) and published as the Lua
//  "GetWorldFrame" / "GetCurrentWorldFrame" value through CGuiMaybeCoreValue.
//  BYTE-IDENTICAL via naked asm (no calls, no globals -- pure ECX-relative
//  reads: mov eax,[ecx+0Ch] / mov eax,[eax+4] / retn).  The C++ call sites
//  reach the ECX-argument getter through the StartupWorldFrameFn cast.
//  IDA: sub_71C520 -> StartupWorldFrame.
typedef int (__thiscall *StartupWorldFrameFn)(int);
static __declspec(naked) int StartupWorldFrame(void)
{
    __asm
    {
        mov     eax, [ecx + 0Ch]
        mov     eax, [eax + 4]
        ret
    }
}

//  CGuiMaybeCoreValue  (0x659320 - 0x659339)  -- the VM-core gate value
//  (sub_659320): when the VM is live (VMStateByte() != 0), reads the +0x1C
//  slot of the VM core's +0x0C sub-object, then the DWORD at (+4) of the
//  returned pointer, then the DWORD at (that + 256).  Otherwise, when the
//  startup component gate is open, runs the GetStartupComponent ->
//  StartupWorldFrame chain over the gate chain.  Returns 0 when the gate is
//  closed.  [NOT byte-identical] placement-dependent (the KoreGetVMCore /
//  inline +0x0C/+0x1C slot-getter chain).
static int CGuiMaybeCoreValue(void)
{
    if (VMStateByte() != 0)
    {
        int core = KoreGetVMCore();
        int slot = (int)*(DWORD *)(*(DWORD *)(core + 0x0C) + 0x1C);   // VmCoreSlot1C
        return (int)*(DWORD *)(*(DWORD *)(slot + 4) + 256);
    }
    if (StartupComponentGateByte() != 0)
        return ((StartupWorldFrameFn)StartupWorldFrame)(GetStartupComponent());
    return 0;
}

//  The remaining deep-chain release helpers (sub_D73BC0 / sub_84AD90 /
//  sub_6B6190 / sub_D9B560 / sub_D9DA50 / sub_84A390 / sub_D701B0 / sub_6ACBE0 /
//  sub_84A4C0 / sub_18FB200 / sub_D6FD80 / sub_D2F740 / sub_BB1420 /
//  sub_7D5330 / nullsub_3625 -- all
//  [remaining stubs]; the bodies are dozens of unimplemented helpers.  The
//  outer call shapes are preserved; the bodies are no-ops.  (sub_7D5650 was
//  lifted out of this list -- it is now the implemented PauseLabelRefresh.)
static DWORD CGuiMaybeReleaseAny(DWORD obj)
{
    (void)obj;
    return 0;
}

//  CGuiMaybeReleaseStep  (sub_19E2430, 0x19E2430 - 0x19E248B) -- the release step for the +0xE4
//  container walk.  cdecl (int a1, int a2) -- void in the original (the a2 <= 0
//  path tail-jumps into WorkerCommit and its EAX result is dropped).  When
//  a2 > 0 the usercall WorkerChannelPostRelease runs (the slot index in edi,
//  a2 on the stack) -- the deferred form: it posts the worker command 4 onto
//  the a2-th worker channel instead of running the release inline (engine/
//  luavm.cpp, formerly the `sub_19D0C00_stub` no-op).  Otherwise:
//  WorkerWaitAndFlush() (the wait/flush step, the 0x20B68B0 critical section),
//  then the 4-slot dword_20B685C walk (a1 in [0, count), the slot non-null,
//  and the element non-null), the vtable[0] thiscall dispatch (this = the slot
//  element, arg 1), and WorkerCommit() (the commit).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  WorkerWaitAndFlush / WorkerCommit + the high-VA globals).
static DWORD CGuiMaybeReleaseStep(DWORD obj, int a2)
{
    if (a2 > 0)
    {
        WorkerChannelPostRelease((int)obj, a2);   // the a2>0 path -- command 4
        return obj;                               // the original leaves EAX undefined here
    }
    WorkerWaitAndFlush();
    int count = (g_unk_20B6860 - g_unk_20B685C) >> 2;
    if ((int)obj >= 0 && (int)obj < count)
    {
        DWORD elt = *(DWORD *)(g_unk_20B685C + 4 * (int)obj);
        if (elt != 0)
        {
            typedef void (__thiscall *fn_thiscall_2)(DWORD thisObj, int arg);
            fn_thiscall_2 fn = (fn_thiscall_2)*(DWORD *)*(DWORD *)elt;
            fn(elt, 1);
        }
    }
    return WorkerCommit();
}

//  CGuiGateCheck  forward declaration (the +0x38 gate helper -- the defined
//  shape, implemented below the slot functions).
static int CGuiGateCheck(void *obj);

//  CGuiContainerWalk  forward declaration (the slot-3/4 tail-call helper,
//  implemented below the slot functions).
static DWORD *CGuiContainerWalk(char *o);

//  CGuiTeardown  forward declaration (used by CGuiRelease below).
static void CGuiTeardown(void *obj);

//  CGuiSelfRefBlockRelease  forward declaration (used by CGuiTeardown below).
static void CGuiSelfRefBlockRelease(DWORD *slot);

//  CGuiSlotBlockFree  forward declaration (used by CGuiTeardown below).
static void CGuiSlotBlockFree(DWORD *slot);

//  ================== slot 0: CGuiRelease (sub_6B6970) ==================

//  CGuiRelease  (sub_6B6970, 0x6B6970 - 0x6B698C) -- slot 0, the release
//  dispatcher (thiscall: the teardown helper, then LHFree(obj) when free-it
//  & 1).  Returns the this object.  cdecl + cdecl dispatch cast (crash #27):
//  the original is thiscall, but MSVC 2008 rejects __thiscall on free
//  functions, so RebuildGuiObject dispatches every slot through a plain
//  cdecl cast (the object pushed as the first argument) to match these bodies.
static void *CGuiRelease(void *obj, int freeIt)
{
    CGuiTeardown(obj);
    if (freeIt & 1)
        LHFree(obj);
    return obj;
}

//  ================== slot 1: CGuiActivate (sub_6AE100) ==================

//  SendFullPauseMenuStatusPacket  (0x6AC9C0 - 0x6ACA44) -- forward declaration
//  (the full-pause-menu status-packet send; defined below the
//  CGUIFullPauseMenuStatusPacket vftable placeholder).
static void SendFullPauseMenuStatusPacket(char *obj);

//  PauseDebugRecvGate  (0x6AD1E0 - 0x6AD232)  -- the pause-debug
//  receive-gate body: the this object in ECX (esi), the packet pointer as the
//  single stack arg (a2).  VMStateByte() != 0 runs the KoreGetVMCore VM-core
//  vt[6] thiscall dispatch (*(vtable + 0x18)); if it returns 0 -- or the
//  shared pause-debug byte (byte_1C9B959) is set -- the gate opens and the
//  packet is applied: when the packet's byte[6] is set the full-pause-menu
//  status-packet send runs (SendFullPauseMenuStatusPacket) and 0 is
//  returned (the original leaves eax unspecified); otherwise the packet's
//  bytes [4]/[5] are stored into this+270/271 and the packet pointer is
//  returned.  Otherwise the return is the VM dispatch result (0 when the VM
//  is not live).  [NOT byte-identical] placement-dependent (the E8 calls + the
//  high-VA globals).
static int PauseDebugRecvGate(char *obj, const unsigned char *packet)
{
    int result = VMStateByte();
    bool gate = false;
    if (result != 0)
    {
        int VMCore = KoreGetVMCore();
        int dispatch = (int)(*(int (__thiscall **)(int))(*(DWORD *)VMCore + 0x18))(VMCore);
        if (dispatch == 0)
            gate = true;
        else
            result = dispatch;
    }
    if (!gate)
        gate = (g_byte_1C9B959 != 0);
    if (!gate)
        return result;

    //  the else branch: apply the packet.
    if (packet[6] != 0)
    {
        SendFullPauseMenuStatusPacket((char *)obj);
        return 0;
    }
    *(BYTE *)(obj + 0x10E) = packet[4];
    *(BYTE *)(obj + 0x10F) = packet[5];
    return (int)packet;
}

//  CGuiPauseDebugRecv1  (0x6B1F90 - 0x6B1F9F)  -- cdecl
//  int(int p1, int p2): the pause-debug receive thunk for the +0x1C2-registered
//  packet.  Pushes the first arg (the packet pointer p1), sets ECX = the
//  second arg (p2 = the this object), and calls PauseDebugRecvGate.
//  [NOT byte-identical] placement-dependent (the E8 call + the high-VA globals).
static int CGuiPauseDebugRecv1(int p1, int p2)
{
    return PauseDebugRecvGate((char *)p2, (const unsigned char *)p1);
}

//  Placeholder for the CGUIFullPauseMenuStatusPacket vftable (original VA
//  0x1AF1F90, slot 0 = sub_6AC410).  Written into the packet's +0x00 by
//  CGuiPauseDebugSer1 before the packet-constructor thunk call; zeroed like the
//  other placeholder vtables in this build.
static void *g_CGUIFullPauseMenuStatusPacketVtable[16] = { 0 };

//  Forward declarations for the packet send-chain helpers (defined further
//  down this module, next to the other packet thunks).
static DWORD *sub_9EDBB0(void *pkt);
static void sub_9EDB40(void *pkt);
static int sub_6A8690_stub(int pkt);

//  SendFullPauseMenuStatusPacket  (sub_6AC9C0, 0x6AC9C0 - 0x6ACA44) -- the
//  full-pause-menu status-packet send (thiscall; the CGUI object in ECX).
//  Reached from PauseDebugRecvGate (0x6AD1E0, the packet's byte[6] set branch)
//  and from sub_6ACC40 (the status-change tail).  Gate: (VMStateByte() != 0 AND
//  the current Kore VM core's vt[6] thiscall dispatch returns 0) OR the shared
//  pause-debug byte (byte_1C9B959) is set.  When the gate opens: build the
//  7-byte CGUIFullPauseMenuStatusPacket on the stack -- sub_9EDBB0 installs the
//  CApplicationPacket vftable, then the vftable is overwritten with the
//  CGUIFullPauseMenuStatusPacket vftable (0x1AF1F90), +4 = this+0x10C (the
//  player-1 pause status byte), +5 = this+0x10D (the player-2 pause status
//  byte), +6 = 0 -- send it through sub_6A8690 (the net-manager packet send,
//  [remaining stub] chain) and reset the vftable through sub_9EDB40.
//  [NOT byte-identical] placement-dependent (the relative E8 calls,
//  the __security_cookie stack guard, and the high-VA CGUIFullPauseMenuStatusPacket
//  vftable at 0x1AF1F90).
static void SendFullPauseMenuStatusPacket(char *obj)
{
    int gate = 0;
    int state = VMStateByte();
    if (state != 0)
    {
        int core = KoreGetVMCore();
        int dispatch = (int)(*(unsigned __int8 (__thiscall **)(int))(*(DWORD *)core + 0x18))(core);
        if (dispatch == 0)
            gate = 1;
    }
    if (!gate)
        gate = (g_byte_1C9B959 != 0);
    if (!gate)
        return;

    unsigned char packet[7];
    sub_9EDBB0((void *)packet);                        // the packet ctor (the CApplicationPacket vftable)
    packet[4] = (unsigned char)obj[0x10C];             // the player-1 pause-status byte
    packet[5] = (unsigned char)obj[0x10D];             // the player-2 pause-status byte
    *(DWORD *)packet = (DWORD)g_CGUIFullPauseMenuStatusPacketVtable;
    packet[6] = 0;
    (void)sub_6A8690_stub((int)packet);                // the net-manager packet send
    sub_9EDB40((void *)packet);                        // the vftable reset
}

//  Placeholder for the CNetGUIPlaySoundPacket vftable (original VA
//  0x1AF1F80-ish, slot 0 = the packet-constructor thunk).  Written into the
//  packet's +0x00 by CGuiPauseDebugSer2 before the packet-constructor thunk
//  call; zeroed like the other placeholder vtables in this build.
static void *g_CNetGUIPlaySoundPacketVtable[16] = { 0 };

//  Placeholder for the CNetRefreshGamerTags vftable (original VA
//  0x1AF1FC0, slot 0 = the packet-constructor thiscall thunk).  Written into
//  the packet's +0x00 by CGuiPauseDebugSer3 before the packet-constructor
//  thunk call; zeroed like the other placeholder vtables in this build.
static void *g_CNetRefreshGamerTagsVtable[16] = { 0 };

//  CGuiPauseDebugSer1  (sub_6B3690, 0x6B3690 - 0x6B3777) -- the serialize handler
//  for the +0x1C2-registered pause-debug menu-status packet (450 / 0x1C2): build the
//  CGUIFullPauseMenuStatusPacket on the stack, then iterate the sorted 20-byte entry
//  list for the 450 id over the two binary searches.
//  [NOT byte-identical] placement-dependent (relative E8 calls to
//  sub_651F70 / sub_651F00 / PauseDebugSharedNodeRelease / sub_9EDB40 / the packet vftable
//  call, plus the high-VA CGUIFullPauseMenuStatusPacket vftable).
//
//  a1 = unused (the placeholder leading arg); a2 = the outer object handed to the
//  packet-constructor thunk (the CGUIFullPauseMenuStatusPacket vftable[0] call,
//  sub_6AC410); a3 = the object whose +0xAC byte gates the loop; a4 = the
//  packet-state object (the sorted 20-byte entry list at +8..+0xC, the entry's first
//  WORD holding the packet id, the +0xAC byte read by the loop tail).
static void CGuiPauseDebugSer1(int a1, int a2, int a3, int *a4)
{
    (void)a1;
    BYTE packet[16];
    memset(packet, 0, sizeof(packet));

    // The packet (the v10 local): the first word is the CGUIFullPauseMenuStatusPacket
    // vftable.  (The original sub_9EDBB0 thunk first writes &CApplicationPacket::vftable,
    // which is immediately overwritten with the CGUIFullPauseMenuStatusPacket vftable --
    // only the packet vftable matters, mirroring the 519 handler.)
    *(DWORD *)(packet + 0) = (DWORD)g_CGUIFullPauseMenuStatusPacketVtable;

    // +0x04..+0x06: the three zero bytes (v11 / v12 / v13) -- the memset already
    // zeroed them.
    //
    // The packet-filling callee (the CGUIFullPauseMenuStatusPacket vftable[0] call,
    // sub_6AC410): reads the outer object's vftable[16] and calls it three times with
    // the packet+6 / packet+4 / packet+5 arguments (returning the third call's result,
    // which the original discards).  The outer object is a2.  The handler is never
    // called in this build (the packet manager is 0) -- only its address is registered --
    // so the observable behavior is unchanged.
    // [STUB] -- documented no-op, mirroring PauseDebugSer519 / FmvPacketStateLoad.
    (void)a2;

    // The two binary searches for the 450 id (sub_651F70 lower-bound +
    // sub_651F00 upper-bound -- together bracketed over the sorted entry list).
    DWORD lowerSearch[2];
    DWORD upperSearch[2];
    unsigned short target = 450;
    PauseDebugSer519LowerSearch((DWORD *)a4, (int *)lowerSearch, &target);
    PauseDebugSer519UpperSearch((DWORD *)a4, (int *)upperSearch, &target);

    // Iterate the entries from the upper-bound entry to the lower-bound entry.
    DWORD foundEntry = upperSearch[1];
    DWORD endEntry = lowerSearch[1];
    if (foundEntry != endEntry)
    {
        DWORD v6 = foundEntry + 8;
        DWORD v4 = foundEntry;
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
            v4 += 20;
            v6 += 20;
        } while (v4 != endEntry);
    }

    // The packet vftable reset (sub_9EDB40: the first word back to the
    // CApplicationPacket vftable).
    *(DWORD *)(packet + 0) = (DWORD)g_CApplicationPacketVtable;
}

// ============================================================
//  PauseDebugPlaySound  (0x6AD7C0 - 0x6AD88A, 202 bytes)  -- the inner
//  pause-debug sound worker (thiscall, the CGui object in ECX, `retn 0Ch`)
//
//  int PauseDebugPlaySound(void *obj, int *buffer,
//                          F3SharedBuffer **srcSlot, F3SharedBuffer **nameSlot)
//
//  Builds the 72-byte kind-3 PauseDebugStatusRecord (PauseDebugRecordInit /
//  PauseDebugRecordFill / PauseDebugRecordSetKind --
//  engine/gamemain_manager.cpp), FNV-32 hashes the name slot's C string
//  (seed 0x811C9DC5, prime 0x1000193), gates the queue flag (1 unless
//  VMStateByte() != 0, in which case KoreGetVMCore()'s vftable slot 6 != 0)
//  and dispatches through SoundPlayerDispatch (sub_18FA0F0) on the CGUI's
//  +0xC8 NSound::CSoundPlayer, then releases the record (sub_145FD90) and
//  returns the caller's 8-byte output buffer ({status record, dispatch
//  handle}).  a2 = the record source slot (copied + uppercased-hashed into
//  the record), a3 = the name slot whose string becomes the dispatch hash.
//  Callers: CGuiPauseDebugRecv2 (the +0x21D packet), the Lua PlaySound /
//  PlaySoundWithCategory builtins (sub_A10970 / sub_EB9720), the pause-menu
//  tick (sub_BEFD20) and the sub_6AD930 / sub_6AD9D0 workers.  Replaces the
//  sub_6AD7C0_stub.  [NOT byte-identical] placement-dependent (the relative
//  E8 calls + the __security_cookie prologue).
// ============================================================
static int PauseDebugPlaySound(void *obj, int *buffer,
                               F3SharedBuffer **srcSlot, F3SharedBuffer **nameSlot)
{
    PauseDebugStatusRecord record;
    PauseDebugRecordInit(&record);
    PauseDebugRecordFill(&record, srcSlot);
    PauseDebugRecordSetKind(&record, 3);

    int flag = 1;
    if (VMStateByte() != 0)
    {
        int VMCore = KoreGetVMCore();
        typedef int (__thiscall *fn_vmReady)(int);
        flag = ((fn_vmReady)(*(DWORD *)VMCore + 0x18))(VMCore) != 0;
    }

    unsigned int hash = 0x811C9DC5u;
    const char *s = GetSlotString(nameSlot);
    while (*s != 0)
    {
        hash = hash * 0x1000193u;
        hash ^= (unsigned char)*s;
        ++s;
    }

    int player = (int)*(DWORD *)((char *)obj + 0xC8);
    SoundPlayerDispatch((void *)player, buffer, &record, hash, flag);
    PauseDebugRecordRelease(&record);
    return (int)buffer;
}

//  CGuiPauseDebugRecv2  (0x6B2770 - 0x6B27A0, 48 bytes)  -- cdecl
//  int(int a1, int a2): the pause-debug receive thunk for the +0x21D-
//  registered packet (0x21D = 541).  a1 = the packet, a2 = the GUI object
//  (the original loads it into ECX -- `mov ecx,[esp+14h]` -- as the
//  sub_6AD7C0 thiscall's obj; Hex-Rays hides the load).  Allocates an
//  8-byte stack buffer, pushes the a1+4 / a1+8 arguments, calls
//  PauseDebugPlaySound (sub_6AD7C0), then reads the second word: when
//  non-zero it thiscalls vftable[1](v3) (the vftable entry at offset 4, obj
//  in ECX) and returns that result; otherwise it returns the buffer pointer
//  -- the worker's return value.  [NOT byte-identical] the body has the
//  relative E8 call + the 8-byte stack buffer + the thiscall dispatch.
static int CGuiPauseDebugRecv2(int a1, int a2)
{
    int buffer[2];
    int result = PauseDebugPlaySound((void *)a2, buffer,
                                     (F3SharedBuffer **)(a1 + 4),
                                     (F3SharedBuffer **)(a1 + 8));
    if (buffer[1] != 0)
        return (*(int (__thiscall **)(int))(*(DWORD *)buffer[1] + 4))(buffer[1]);
    return result;
}

//  CGuiPauseDebugSer2  (sub_6B3780, 0x6B3780 - 0x6B3881) -- the serialize handler
//  for the +0x21D-registered pause-debug menu-status packet (541 / 0x21D): build the
//  CNetGUIPlaySoundPacket on the stack (the first word the packet vftable; two
//  shared slots), then iterate the sorted 20-byte entry list for the 541 id over
//  the two binary searches.  [NOT byte-identical] placement-dependent (relative
//  E8 calls to sub_651F70 / sub_651F00 / PauseDebugSharedNodeRelease / sub_9EDB40 /
//  InitSharedSlot / ReleaseSharedSlot / the packet vftable call, plus the high-VA
//  CNetGUIPlaySoundPacket vftable).
//
//  a1 = unused (the placeholder leading arg); a2 = the outer object handed to the
//  packet-constructor thunk (the CNetGUIPlaySoundPacket vftable[0] call); a3 = the
//  object whose +0xAC byte gates the loop; a4 = the packet-state object (the
//  sorted 20-byte entry list at +8..+0xC, the entry's first WORD holding the
//  packet id, the +0xAC byte read by the loop tail).
static void CGuiPauseDebugSer2(int a1, int a2, int a3, int *a4)
{
    (void)a1;
    BYTE packet[16];
    memset(packet, 0, sizeof(packet));

    // The packet (the v10 local): the first word is the CNetGUIPlaySoundPacket
    // vftable.  (The original sub_9EDBB0 thunk first writes &CApplicationPacket::vftable,
    // which is immediately overwritten with the CNetGUIPlaySoundPacket vftable --
    // only the packet vftable matters, mirroring the 519 / Ser1 handlers.)
    *(DWORD *)(packet + 0) = (DWORD)g_CNetGUIPlaySoundPacketVtable;

    // The two shared slots (v11 / v12) -- the null-ctor pair at fixed locals.
    F3SharedBuffer *slot1 = (F3SharedBuffer *)0;
    F3SharedBuffer *slot2 = (F3SharedBuffer *)0;
    InitSharedSlot(&slot1);
    InitSharedSlot(&slot2);

    // The packet-filling callee (the CNetGUIPlaySoundPacket vftable[0] call,
    // thiscall: the packet pointer in ECX, outer object a2 on the stack -- the
    // thunk reads the outer object's vftable and calls it with the packet
    // arguments).  [STUB] -- documented no-op, mirroring CGuiPauseDebugSer1 /
    // PauseDebugSer519: the handler is never called in this build (the packet
    // manager is 0) -- only its address is registered -- so the observable
    // behavior is unchanged.
    (void)a2;

    // The two binary searches for the 541 id (sub_651F70 lower-bound +
    // sub_651F00 upper-bound -- together bracketed over the sorted entry list).
    DWORD lowerSearch[2];
    DWORD upperSearch[2];
    unsigned short target = 541;
    PauseDebugSer519LowerSearch((DWORD *)a4, (int *)lowerSearch, &target);
    PauseDebugSer519UpperSearch((DWORD *)a4, (int *)upperSearch, &target);

    // Iterate the entries from the upper-bound entry to the lower-bound entry.
    DWORD foundEntry = upperSearch[1];
    DWORD endEntry = lowerSearch[1];
    if (foundEntry != endEntry)
    {
        DWORD v6 = foundEntry + 8;
        DWORD v4 = foundEntry;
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
            v4 += 20;
            v6 += 20;
        } while (v4 != endEntry);
    }

    // The shared-slot destructors (slot2 released first, then slot1 -- the
    // original's release order in the epilogue).
    ReleaseSharedSlot(&slot2);
    ReleaseSharedSlot(&slot1);

    // The packet vftable reset (sub_9EDB40: the first word back to the
    // CApplicationPacket vftable).
    *(DWORD *)(packet + 0) = (DWORD)g_CApplicationPacketVtable;
}

//  The Recv3 worker chain's forward declarations (the helpers live in the
//  slot-2 / CornerBoxUpdate sections below; the project convention keeps each
//  section's helpers next to its users).
static int VmCoreSlot1C(int core);
static int SubObjSlot4(int obj);
static int SharedSlotValueOf(int slot);
//  BankStringForId (sub_7D40C0) is defined further down this module and is
//  exported through engine/gamemain_internal.h (200+ original call sites).
F3SharedBuffer **BankStringForId(F3SharedBuffer **out, int id);
static int sub_61ABB0_stub(int self, int a2);

//  sub_D63530  (0xD63530 - 0xD635FF)  -- the keyed-map entry resolver: walks
//  the qword-keyed tree at (owner + 0xA8) for the key word (sub_D5A5B0's
//  predecessor descent), find-or-inserts the entry through the sub_D62A80
//  insert chain, and returns the entry's +24 string slot.  [remaining stub]:
//  the sub_D5A5B0 / sub_D62A80 / sub_D5FC00 / sub_D61740 tree families are
//  unimplemented, so this returns 0 (the KeyedEntrySetString null guard below
//  carries the deviation; the handler is never called in this build anyway --
//  the packet manager is 0).
static int sub_D63530_stub(int map, int key)
{
    (void)map; (void)key;
    return 0;
}

//  SetCurrentVmCore  (sub_673E50, 0x673E50 - 0x673E5C)  -- the current-Kore-VM-core
//  setter: dword_1DBDD4C = a1; returns a1.  [NOT byte-identical] placement-
//  dependent; writes the module's static copy of 0x1DBDD4C (per-module copies
//  are the project convention, so the switch is visible only within this
//  module's reads -- the luavm.cpp KoreGetVMCore keeps its own copy).
static int SetCurrentVmCore(int core)
{
    g_dword_1DBDD4C = core;
    return core;
}

//  CoreStateByteOf  (sub_673E00, 0x673E00 - 0x673E0A)  -- the VM state byte of
//  an arbitrary core object (thiscall): byte[*(core + 0x0C) + 0xC2] -- the
//  same read VMStateByte performs over the published core.  [NOT byte-identical]
//  placement-dependent (kept as the plain C++ slot read per module convention).
static int CoreStateByteOf(int core)
{
    return (int)*(unsigned char *)(*(DWORD *)(core + 0x0C) + 0xC2);
}

//  VmCoreSwitchEnter  (sub_9EDDB0, 0x9EDDB0 - 0x9EDE0C)  -- the VM-core switch
//  guard's acquire half (thiscall over the saved-core out word; ~100 callers
//  binary-wide -- the shared "run under the resolved sub-core" wrapper): when
//  the gate byte (byte_1C86BD6) is set and the VM is live, resolves the
//  engine's sub-core for the current core (sub_61ABB0 [remaining stub]),
//  requires its state byte (CoreStateByteOf), saves the current core into the
//  out word when still empty, and switches dword_1DBDD4C to the sub-core;
//  returns 1 on the switch, 0 otherwise.  [NOT byte-identical]
//  placement-dependent; sub_61ABB0 is a [remaining stub] returning 0, so the
//  switch never runs in this build.
static char VmCoreSwitchEnter(int *saved)
{
    if (g_byte_1C86BD6 == 0)
        return 0;
    if (VMStateByte() == 0)
        return 0;
    int core = KoreGetVMCore();
    int subCore = sub_61ABB0_stub((int)GetGameEngine(), core);
    if (subCore == 0)
        return 0;
    if (CoreStateByteOf(subCore) == 0)
        return 0;
    if (*saved == 0)
        *saved = core;
    (void)KoreGetVMCore();          // the original's dead re-read before the switch
    SetCurrentVmCore(subCore);
    return 1;
}

//  VmCoreSwitchLeave  (sub_9EDE10, 0x9EDE10 - 0x9EDE24)  -- the VM-core switch
//  guard's release half (thiscall over the saved-core out word): when the out
//  word holds a saved core, switches dword_1DBDD4C back to it; returns the out
//  word either way.  [NOT byte-identical] placement-dependent.
static int VmCoreSwitchLeave(int *saved)
{
    int v = *saved;
    if (v != 0)
    {
        (void)KoreGetVMCore();      // the original's dead re-read
        return SetCurrentVmCore(v);
    }
    return v;
}

//  ScriptObjAssignHeroUniqueID  (sub_6BC790, 0x6BC790 - 0x6BC7D3)  -- the
//  CHeroUniqueID record writer into a script object (thiscall + 1 stack arg):
//  copies the record's +8..+0x17 dword quad, its +0x18 double and its +0x20
//  wide string slot into the object's +0x100..+0x11F block (the same block
//  CGuiMaybeCoreValue reads at +0x100).  [NOT byte-identical] placement-
//  dependent (the relative E8 call to AssignSharedSlotWide).
static void ScriptObjAssignHeroUniqueID(int obj, int record)
{
    *(DWORD *)(obj + 0x100) = *(DWORD *)(record + 0x08);
    *(DWORD *)(obj + 0x104) = *(DWORD *)(record + 0x0C);
    *(DWORD *)(obj + 0x108) = *(DWORD *)(record + 0x10);
    *(DWORD *)(obj + 0x10C) = *(DWORD *)(record + 0x14);
    *(double *)(obj + 0x110) = *(double *)(record + 0x18);
    AssignSharedSlotWide((F3SharedBuffer **)(obj + 0x118),
                         (F3SharedBuffer **)(record + 0x20));
}

//  HeroIdEnsureTagString  (sub_C1E7C0, 0xC1E7C0 - 0xC1E7F9)  -- the CHeroUniqueID
//  record's +0x20 wide-string slot ensure (thiscall over the record): when the
//  slot's value is empty, builds the default string through BankStringForId
//  (sub_7D40C0) over the dword_1DD3728 id and assigns the returned slot into
//  the record's slot; returns the slot.
//  [NOT byte-identical] placement-dependent.  The original feeds
//  sub_7D40C0's return (its first argument) straight into
//  AssignSharedSlotWide; BankStringForId now returns that same out pointer, so
//  the chain is faithful -- the string itself stays empty because sub_720310
//  (the bank-string lookup behind it) is a [remaining stub].
static F3SharedBuffer **HeroIdEnsureTagString(int record)
{
    F3SharedBuffer **slot = (F3SharedBuffer **)(record + 0x20);
    if (SharedSlotValueOf((int)slot) == 0)
    {
        F3SharedBuffer *built = 0;
        AssignSharedSlotWide(slot, BankStringForId(&built, g_dword_1DD3728));
        ReleaseSharedSlotWide(&built);
    }
    return slot;
}

//  NetManagerSlot18  (sub_6A68E0, 0x6A68E0 - 0x6A68E4)  -- the CNetManager +0x18
//  field getter (thiscall): *(nm + 0x18).  20 callers binary-wide.
static int NetManagerSlot18(int nm)
{
    return *(DWORD *)(nm + 0x18);
}

//  KeyedEntrySetString  (sub_D56C80, 0xD56C80 - 0xD56C9D)  -- the keyed-entry
//  string store (thiscall + stdcall-2 hybrid, retn 8): resolves the entry slot
//  through sub_D63530 over the (owner + 0xA8) qword-keyed map with the key word
//  and copy-assigns the source slot into it (CopySharedSlot).  [NOT byte-
//  identical] placement-dependent; sub_D63530 is a [remaining stub] returning
//  0, so the null guard below is the documented stub deviation (the original
//  always yields a live entry slot).
static F3SharedBuffer **KeyedEntrySetString(int owner, int keyObj, F3SharedBuffer **srcSlot)
{
    int entry = sub_D63530_stub(owner + 0xA8, keyObj);
    if (entry == 0)
        return srcSlot;
    return CopySharedSlot((F3SharedBuffer **)entry, srcSlot);
}

//  PauseDebugRecv3Worker  (sub_6AC8F0, 0x6AC8F0 - 0x6AC9BF, 0xcf bytes)  -- the
//  inner pause-debug receive-packet worker behind CGuiPauseDebugRecv3
//  (sub_6B0E70): a stdcall (one stack arg, retn 4) body over the received
//  packet record.  Gates on VMStateByte(); when the VM is live it assigns the
//  packet's +8 CHeroUniqueID record into the current VM core's script object
//  (the KoreGetVMCore / VmCoreSlot1C / SubObjSlot4 chain ->
//  ScriptObjAssignHeroUniqueID), and -- when the record's +0x18 key qword is
//  non-zero -- ensures the record's tag string (HeroIdEnsureTagString),
//  converts it wide->ANSI (AnsiFromWideSlot) and stores it into the net
//  manager's keyed-entry map (NetManagerSlot18(GetNetManager()) ->
//  KeyedEntrySetString -> CopySharedSlot, then ReleaseSharedSlot).  Then the
//  VM-core switch guard (the sub_9EDDA0 zero-init + VmCoreSwitchEnter + the
//  second ScriptObjAssignHeroUniqueID under the switched core + VmCoreSwitchLeave)
//  and returns the leave's result; the VM-not-live path returns the state byte
//  verbatim (0 in this build).
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the high-VA
//  globals); sub_D63530 / sub_61ABB0 remain [remaining stubs] (and
//  BankStringForId's sub_720310 bank-string lookup is one too).
static int PauseDebugRecv3Worker(int packet)
{
    int state = VMStateByte();
    if (state == 0)
        return state;

    int record = packet + 8;   // the CHeroUniqueID record member at packet + 8
    ScriptObjAssignHeroUniqueID(SubObjSlot4(VmCoreSlot1C(KoreGetVMCore())), record);

    if (*(DWORD *)(packet + 0x18) != 0 || *(DWORD *)(packet + 0x1C) != 0)
    {
        F3SharedBuffer **tagSlot = HeroIdEnsureTagString(record);
        F3SharedBuffer *ansiBlock = 0;
        AnsiFromWideSlot(tagSlot, &ansiBlock);
        (void)KoreGetVMCore();    // the original's dead re-read in the GetNetManager chain
        KeyedEntrySetString(NetManagerSlot18((int)GetNetManager()), packet + 0x18, &ansiBlock);
        ReleaseSharedSlot(&ansiBlock);
    }

    //  The guard init (sub_9EDDA0, unknown_libname_874: the saved-core word = 0).
    int savedCore = 0;
    if (VmCoreSwitchEnter(&savedCore) != 0)
    {
        ScriptObjAssignHeroUniqueID(SubObjSlot4(VmCoreSlot1C(KoreGetVMCore())), record);
    }
    return VmCoreSwitchLeave(&savedCore);
}

//  CGuiPauseDebugRecv3  (0x6B0E70 - 0x6B0E7F, 15 bytes)  -- cdecl
//  int(int a1, int a2): the pause-debug receive thunk for the +0x1ED-registered
//  packet (0x1ED = 493).  Pushes the first arg (the packet pointer a1), sets
//  ECX = the second arg (a2 -- the original sets it, but the callee chain never
//  reads ECX, so it is documented dead code), and calls the inner worker
//  (PauseDebugRecv3Worker).  Returns the worker's result.
//  [NOT byte-identical] placement-dependent (the relative E8 call + the high-VA
//  VM globals).
static int CGuiPauseDebugRecv3(int a1, int a2)
{
    (void)a2;
    return PauseDebugRecv3Worker(a1);
}

//  CGuiPauseDebugSer3  (sub_6B3890, 0x6B3890 - 0x6B3971) -- the serialize handler
//  for the +0x1ED-registered pause-debug menu-status packet (493 / 0x1ED): build the
//  CNetRefreshGamerTags on the stack (the first word the packet vftable; the CHeroUniqueID
//  member; a dead local whose only effect is the wide-string slot ctor), then
//  iterate the sorted 20-byte entry list for the 493 id over the two binary
//  searches.  [NOT byte-identical] placement-dependent (relative E8 calls to
//  sub_651F70 / sub_651F00 / PauseDebugSharedNodeRelease / CHeroUniqueIDCtor /
//  ReleaseSharedSlotWide / sub_9EDB40 / the packet vftable call, plus the high-VA
//  CNetRefreshGamerTags vftable).
//
//  a1 = unused (the placeholder leading arg); a2 = the outer object handed to the
//  packet-constructor thunk (the CNetRefreshGamerTags vftable[0] call, thiscall);
//  a3 = the object whose +0xAC byte gates the loop; a4 = the packet-state object
//  (the sorted 20-byte entry list at +8..+0xC, the entry's first WORD holding the
//  packet id, the +0xAC byte read by the loop tail).
static void CGuiPauseDebugSer3(int a1, int a2, int a3, int *a4)
{
    (void)a1;

    // The packet (the v12 local): the first word is the CNetRefreshGamerTags
    // vftable.  (The original sub_9EDBB0 thunk first writes &CApplicationPacket::vftable,
    // which is immediately overwritten with the CNetRefreshGamerTags vftable --
    // only the packet vftable matters, mirroring the Ser1 / Ser2 handlers.)
    BYTE packet[8];
    memset(packet, 0, sizeof(packet));
    *(DWORD *)(packet + 0) = (DWORD)g_CNetRefreshGamerTagsVtable;

    // The CHeroUniqueID member (the v13 local): constructed and then never read
    // (the dead local), but it runs the wide-string slot null-ctor at +0x20
    // (InitSharedSlotWide), which registers the slot in the wide live-slot
    // counter -- the counter is dropped by ReleaseSharedSlotWide in the epilogue.
    DWORD heroId[9];
    memset(heroId, 0, sizeof(heroId));
    CHeroUniqueIDCtor(heroId);

    // The packet-filling callee (the CNetRefreshGamerTags vftable[0] thiscall
    // thunk: obj = the packet in ECX, outer object a2 on the stack -- the
    // thunk reads the outer object's vftable and calls it with the packet
    // arguments).  [STUB] -- documented no-op, mirroring CGuiPauseDebugSer1 /
    // CGuiPauseDebugSer2 / PauseDebugSer519: the handler is never called in
    // this build (the packet manager is 0) -- only its address is registered --
    // so the observable behavior is unchanged.
    (void)a2;

    // The two binary searches for the 493 id (sub_651F70 lower-bound +
    // sub_651F00 upper-bound -- together bracketed over the sorted entry list).
    DWORD lowerSearch[2];
    DWORD upperSearch[2];
    unsigned short target = 493;
    PauseDebugSer519LowerSearch((DWORD *)a4, (int *)lowerSearch, &target);
    PauseDebugSer519UpperSearch((DWORD *)a4, (int *)upperSearch, &target);

    // Iterate the entries from the upper-bound entry to the lower-bound entry.
    DWORD foundEntry = upperSearch[1];
    DWORD endEntry = lowerSearch[1];
    if (foundEntry != endEntry)
    {
        DWORD v6 = foundEntry + 8;
        DWORD v4 = foundEntry;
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
            v4 += 20;
            v6 += 20;
        } while (v4 != endEntry);
    }

    // The CHeroUniqueID wide-string slot destructor (the wide counterpart of the
    // ReleaseSharedSlot slot release in CGuiPauseDebugSer2): returns the wide
    // live-slot counter.
    ReleaseSharedSlotWide((F3SharedBuffer **)(heroId + 8));

    // The packet vftable reset (sub_9EDB40: the first word back to the
    // CApplicationPacket vftable).
    *(DWORD *)(packet + 0) = (DWORD)g_CApplicationPacketVtable;
}

//  The 8-byte _ReaderWriterLock ctor (sub_77DB70, 0x77DB70 - 0x77DB78) --
//  zero both words; zero the passed buffer inline (identical result).
static void CGuiReaderWriterLockCtor(void *lock)
{
    DWORD *dw = (DWORD *)lock;
    dw[0] = 0;
    dw[1] = 0;
}

//  CNetManagerGetPacketManager (sub_6A6820, 0x6A6820 - 0x6A6824) -- the CNetManager
//  +0x04 (the packet manager) getter: mov eax, [ecx+4]; retn (static copy,
//  the same one-liner as gamethread.cpp / gamemain_net.cpp).  NULL net manager
//  -> NULL packet manager (the real game reads it unconditionally; a null
//  manager here is possible, so the NULL is carried through).
static void *CGuiPacketManager(void *nm)
{
    return (nm != 0) ? (void *)*(DWORD *)((char *)nm + 4) : 0;
}

//  CGuiActivate  (sub_6AE100, 0x6AE100 - 0x6AE1F3) -- slot 1, the activate
//  dispatch (thiscall: the this-object in ECX).  The +0x96 gate: when set, the
//  teardown path runs (sub_B6CAD0 / sub_B6D4E0 / GetCGuiThisObject / sub_B9FB50 --
//  [remaining stubs]); otherwise the flag is set and the three pause-debug
//  registrations run over the 8-byte _ReaderWriterLock, returning the third
//  registration's result.
//  [NOT byte-identical] placement-dependent (the E8 calls + the LHHeap addrs).
//  cdecl + cdecl dispatch cast (crash #27): the original is thiscall, but the
//  thiscall dispatch cast fed this cdecl body the caller's stack slot instead
//  of the object (a .text address, 0x44AE0F, whose +0x96 write faulted on
//  read-only .text); RebuildGuiObject now pushes the object per the project
//  convention (plain free function + matching cdecl cast).
static int *CGuiActivate(void *obj)
{
    char *o = (char *)obj;

    if (*(BYTE *)(o + 0x96) != 0)
    {
        int v12 = *(DWORD *)(o + 0x14);
        if (CGuiMaybeReleaseAny((DWORD)v12) != 0)   // sub_B6CAD0 [remaining stub]
            CGuiMaybeReleaseAny((DWORD)v12);        // sub_B6D4E0 [remaining stub]
        (void)GetCGuiThisObject();                  // GetCGuiThisObject (implemented)
        return 0;                                   // sub_B9FB50 -- [remaining stub]
    }

    *(BYTE *)(o + 0x96) = 1;
    CGuiMaybeReleaseAny(0);                          // sub_D9DA50 [remaining stub]
    CGuiMaybeReleaseAny(*(DWORD *)(o + 0x1C));       // sub_84A390 [remaining stub]
    CGuiMaybeReleaseAny(*(DWORD *)(o + 0x44));       // sub_D701B0 [remaining stub]
    CGuiMaybeReleaseAny(0);                          // sub_6ACBE0 [remaining stub]
    CGuiMaybeReleaseAny(*(DWORD *)(o + 0x1C));       // sub_84A4C0 [remaining stub]

    void *nm = GetNetManager();
    void *pm = CGuiPacketManager(nm);

    unsigned char lock[8];

    *(DWORD *)(o + 0x174) = (DWORD)obj;               // *(this + 0x174) = this
    CGuiReaderWriterLockCtor(lock);
    (void)PauseDebugRegisterPacket(pm, 0x1C2, lock, o + 0x16C,
                                   (void *)CGuiPauseDebugRecv1, (void *)CGuiPauseDebugSer1);

    nm = GetNetManager();
    pm = CGuiPacketManager(nm);

    *(DWORD *)(o + 0x174) = (DWORD)obj;               // *(this + 0x174) = this (re-store)
    CGuiReaderWriterLockCtor(lock);
    (void)PauseDebugRegisterPacket(pm, 0x21D, lock, o + 0x16C,
                                   (void *)CGuiPauseDebugRecv2, (void *)CGuiPauseDebugSer2);

    nm = GetNetManager();
    pm = CGuiPacketManager(nm);

    *(DWORD *)(o + 0x174) = (DWORD)obj;               // *(this + 0x174) = this (re-store)
    CGuiReaderWriterLockCtor(lock);
    return (int *)(DWORD)PauseDebugRegisterPacket(pm, 0x1ED, lock, o + 0x16C,
                                                  (void *)CGuiPauseDebugRecv3, (void *)CGuiPauseDebugSer3);
}

//  ================== slot 2: CGuiFrameUpdate (sub_6AF3F0) ==================

//  The inlined one-liners this module runs (the trivial thiscall slot reads
//  the original performs through its own calls).  [NOT byte-identical]
//  placement-dependent (the E8 calls are not reproduced; the bodies are the
//  plain slot reads).

//  VmCoreSlot1C  (sub_673E80, 0x673E80 - 0x673E87)  -- the +0x1C slot of the
//  VM core's +0x0C sub-object (thiscall): *(*(core + 0x0C) + 0x1C).
static int VmCoreSlot1C(int core)
{
    return (int)*(DWORD *)(*(DWORD *)(core + 0x0C) + 0x1C);
}

//  SubObjSlot4  (sub_658E40, 0x658E40 - 0x658E47)  -- the +4 slot of the
//  object at (this + 4) (thiscall): *(*(this + 4) + 4).
static int SubObjSlot4(int obj)
{
    return (int)*(DWORD *)(*(DWORD *)(obj + 4) + 4);
}

//  SubObjSlotGetRelease  (sub_6BCB80, 0x6BCB80 - 0x6BCBA0)  -- the +0xEC
//  slot resolve/release (thiscall): v1 = *(this + 0xEC); if v1 != 0, return
//  *v1 when the pointed-to block is live, else release the shared node at
//  this + 0xE8 and return 0.  PauseDebugSharedNodeRelease is exported from
//  gamemain_net.cpp.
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

//  sub_658EE0  (0x658EE0 - 0x658EE6)  -- thiscall: *(*(this + 4) + 0x1C).
static int sub_658EE0(int obj)
{
    return (int)*(DWORD *)(*(DWORD *)(obj + 4) + 0x1C);
}

//  sub_658E80  (0x658E80 - 0x658E86)  -- thiscall: *(*(this + 4) + 0x0C).
static int sub_658E80(int obj)
{
    return (int)*(DWORD *)(*(DWORD *)(obj + 4) + 0x0C);
}

//  sub_71C4C0  (0x71C4C0 - 0x71C4C9)  -- thiscall: *(*(this + 12) + 0x8C).
static int sub_71C4C0(int obj)
{
    return (int)*(DWORD *)(*(DWORD *)(obj + 12) + 0x8C);
}

//  NetManagerSlot10  (sub_6A68A0, 0x6A68A0 - 0x6A68A4)  -- thiscall: *(this + 0x10).
static int NetManagerSlot10(void *obj)
{
    return (int)*(DWORD *)((char *)obj + 0x10);
}

//  sub_6835B0  (0x6835B0 - 0x6835B3)  -- thiscall: returns this + 0x3C.
static BYTE *sub_6835B0(int obj)
{
    return (BYTE *)obj + 0x3C;
}

//  sub_9F6DF0  (0x9F6DF0 - 0x9F6DF7)  -- thiscall: *(this + 0x1364) - 1.
static int sub_9F6DF0(int obj)
{
    return (int)*(DWORD *)(obj + 0x1364) - 1;
}

//  sub_6B2040  (0x6B2040 - 0x6B2059)  -- the +0x30 slot resolve/release
//  (thiscall): v1 = *(this + 12 words); if v1 != 0, return *v1 when the
//  pointed-to block is live, else release the shared node at this + 11
//  words; else 0.
static int sub_6B2040(int obj)
{
    int v1 = *(DWORD *)(obj + 0x30);
    DWORD *v2 = (DWORD *)(obj + 0x2C);
    if (v1 != 0)
    {
        if (*(DWORD *)v1 != 0)
            return *(DWORD *)v1;
        PauseDebugSharedNodeRelease(v2);
    }
    return 0;
}

//  sub_640AC0  (0x640AC0 - 0x640B19)  -- thiscall (this, a2, a3) -- the
//  +0x08/+0x0C slot walk: the 8-byte {key, object} array's lower_bound half,
//  byte-for-byte the same algorithm as FieldArray8LowerBound (sub_69BE50)
//  below, which is the twin the CGuiPauseStatusGate field lookups go through.
//  [NOT byte-identical] placement-dependent; the disassembly is the
//  authoritative source for the exact arithmetic.
static DWORD *sub_640AC0(DWORD *obj, DWORD *a2, DWORD *a3)
{
    int v3 = obj[2];
    int v5 = (obj[3] - v3) >> 3;
    a2[0] = 0;
    a2[1] = (DWORD)v3;
    while (v5 > 0)
    {
        int v6 = 8 * (v5 >> 1);
        a2[1] = a2[1] + (DWORD)v6;
        DWORD *v7 = (DWORD *)a2[1];
        if (*v7 >= *a3)
        {
            a2[1] = a2[1] - (DWORD)v6;
            v5 = v5 >> 1;
        }
        else
        {
            a2[1] = a2[1] + 8;
            v5 = v5 + (~(DWORD)a2[1]) - (v5 >> 1);
        }
    }
    return a2;
}

//  sub_6ACB40  (0x6ACB40 - 0x6ACB84)  -- the engine-time delta helper:
//  if byte[this+0x97] == 0, sets it to 1, stores GetEngineTime() at
//  [this+0xA0] and [this+0xA8], returns 0; else returns
//  (int)((GetEngineTime() - [this+0xA0]) * 1000.0).
static int sub_6ACB40(char *this_)
{
    if (this_[0x97] == 0)
    {
        this_[0x97] = 1;
        *(double *)(this_ + 0xA0) = GetEngineTime();
        *(double *)(this_ + 0xA8) = GetEngineTime();
        return 0;
    }
    return (int)((GetEngineTime() - *(double *)(this_ + 0xA0)) * 1000.0);
}

//  sub_6ACAD0  (0x6ACAD0 - 0x6ACB39)  -- the +0xB0 release-block helper:
//  when the VM is live, dispatch the VM entity's sub-object vt[4]; when the
//  value is 1 or 8, zero [this+0xB0]; otherwise, when [this+0xB0] < 10.0,
//  accumulate GetEngineTime() - [this+0xA8] + [this+0xB0].
static void sub_6ACAD0(char *this_)
{
    if (VMStateByte() != 0)
    {
        int core = KoreGetVMCore();
        int entity = VMEntityOfCore(core);
        int subObj = EntitySubObject((void *)entity);
        int v5 = (int)(*(int (__thiscall **)(int))(*(DWORD *)subObj + 4))(subObj);
        if (v5 == 1 || v5 == 8)
        {
            *(double *)(this_ + 0xB0) = 0.0;
        }
        else if (*(double *)(this_ + 0xB0) < 10.0)
        {
            *(double *)(this_ + 0xB0) =
                GetEngineTime() - *(double *)(this_ + 0xA8) + *(double *)(this_ + 0xB0);
        }
    }
}

// ================================================================
//  sub_7D67F0 -- CGuiPauseStatusGate: the per-player full-pause-menu
//  status gate, plus the entity field-array lookup helpers its six
//  field reads run.
//
//  The gate is a cdecl 7-argument chain over the published NUI::CGUI
//  object (the player index + five "skip this gate" flags).  It returns 1
//  when any gate in the chain closes; the caller sub_6ACC40 stores the
//  negation as the +0x10C / +0x10D per-player status bytes that the
//  CGUIFullPauseMenuStatusPacket carries.
//  [NOT byte-identical] placement-dependent (the ~40 relative E8 calls +
//  the high-VA globals dword_1DBD020 / dword_1DC2558 / dword_1AE4618 /
//  dword_1BCEB1C / unk_1DD2D94-0x1DD2D97, all static module globals).
// ================================================================

//  Forward declarations of the module's other documented [remaining stubs]
//  (defined below sub_6ACC40).
static int PauseDebugPairHasEntry(int obj);
static int FlagWordGate(int obj, int query, int mask);
static int IsCutsceneInEffect(int obj);
static int sub_BBE490_stub(int obj);
static int sub_6743D0(int core);

//  dword_1DBD020  (0x1DBD020, .data, initialised to -1) -- the game-state /
//  screen-mode enum the gate chain compares against 21 here (and 0 / 1 / 2 /
//  9 / 0xA / 0xC / 0x14 at the other ~60 sites); written by 0x615D84 /
//  0x68FDA8 / 0xE63917 / 0xE68018.
static int g_dword_1DBD020 = -1;

//  byte_1DBD018  (0x1DBD018, .data, initialised to 0xFF) -- the publish-gate
//  byte sub_616310 (0x616310 - 0x616316) returns: the third term of the
//  NetSaveGameBusyRelease publish flag (a clear byte suppresses the publish).
//  Adjacent to the game-state dword_1DBD020.
static BYTE g_byte_1DBD018 = 0xFF;

//  dword_1BCEB1C  (0x1BCEB1C) -- the 1e-4f float that sub_B80300 subtracts
//  from dword_1AE4618 (1.0f) before its comiss compare.
static float g_f32_1BCEB1C = 1.0e-4f;

//  VmCoreSlot40  (sub_673F80, 0x673F80 - 0x673F87) -- the +0x40 slot of the
//  VM core's +0x0C sub-object (thiscall): *(*(core + 0x0C) + 0x40).
static int VmCoreSlot40(int core)
{
    return (int)*(DWORD *)(*(DWORD *)(core + 0x0C) + 0x40);
}

//  ListEntryGetRelease  (sub_BBE910, 0xBBE910 - 0xBBE92A) -- the +0x10 slot
//  resolve/release (thiscall): v1 = *(obj + 0x10); when v1 != 0 return *v1
//  when the pointed-to block is live, else release the shared node at
//  obj + 0x0C and return 0.  (The gamemain_net.cpp copy of the same one-line
//  helper; duplicated here the way this module duplicates the other slot
//  getters.)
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

//  FieldArray12LowerBound  (sub_6BA3D0, 0x6BA3D0 - 0x6B412B) -- the 12-byte
//  entry array's lower_bound half (thiscall: the array in ECX, the out struct
//  and the key on the stack).  arr = {+0, +4, begin(+8), end(+0xC)}; writes
//  out = {0, begin} then runs the standard MSVC binary search over the
//  ((end - begin) / 12) 12-byte slots, keeping the first slot whose +0 key is
//  >= the search key.  [NOT byte-identical] placement-dependent.
static void FieldArray12LowerBound(DWORD *arr, DWORD *out, int key)
{
    DWORD begin = arr[2];
    int count = (int)((arr[3] - begin) / 12);
    out[0] = 0;
    out[1] = begin;
    while (count > 0)
    {
        int step = 12 * (count >> 1);
        out[1] += step;
        DWORD *mid = (DWORD *)out[1];
        if ((int)*mid >= key)
            out[1] -= step;
        else
        {
            out[1] += 12;
            count = count - 1 - (count >> 1);
        }
    }
}

//  FieldArray8LowerBound  (sub_69BE50, 0x69BE50 - 0x69BE8C) -- the 8-byte
//  {key, object} array's lower_bound half: the same search as
//  FieldArray12LowerBound over the ((end - begin) >> 3) 8-byte slots.  This
//  is the helper the original inlines the entity field lookups through (its
//  twin at 0x640AC0 is the same body under the sub_640AC0 name).
//  [NOT byte-identical] placement-dependent.
static void FieldArray8LowerBound(DWORD *arr, DWORD *out, int key)
{
    DWORD begin = arr[2];
    int count = (int)((arr[3] - begin) >> 3);
    out[0] = 0;
    out[1] = begin;
    while (count > 0)
    {
        int step = 8 * (count >> 1);
        out[1] += step;
        DWORD *mid = (DWORD *)out[1];
        if ((int)*mid >= key)
            out[1] -= step;
        else
        {
            out[1] += 8;
            count = count - 1 - (count >> 1);
        }
    }
}

//  ListEntryFind  (sub_6B7290, 0x6B7290 - 0x6B7304) -- the 12-byte list
//  lookup (thiscall: the list in ECX, the key on the stack, retn 4).
//  Lower-bounds the [(list + 4) begin, (list + 4) end) span for `key` and
//  returns the found entry's +4 word when the entry exists and its +0 key is
//  <= the search key; 0 when the search runs off the end.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  __security_cookie prologue).
static DWORD ListEntryFind(int listObj, int key)
{
    DWORD out[2];
    FieldArray12LowerBound((DWORD *)(listObj + 4), out, key);
    DWORD *end = (DWORD *)*(DWORD *)(listObj + 0x10);
    DWORD *it = (DWORD *)out[1];
    if (it == end)
        return 0;
    if (key < (int)*it)
        it = end;
    if (it == end)
        return 0;
    return it[1];
}

//  GetPlayerEntity  (sub_6AC7B0, 0x6AC7B0 - 0x6AC7E9) -- the per-player VM
//  entity getter (stdcall, one stack arg, retn 4): when the VM is live, take
//  the VM core's +0x40 list, find its entry for (playerIndex == 0 ? 2 : 1)
//  through ListEntryFind, and resolve the entry's +0x10 shared node through
//  ListEntryGetRelease; 0 when the VM is down or the entry is missing.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  __security_cookie prologue).
static int GetPlayerEntity(int playerIndex)
{
    if (VMStateByte() != 0)
    {
        int core = KoreGetVMCore();
        int entry = (int)ListEntryFind(VmCoreSlot40(core),
                                       (playerIndex == 0) ? 2 : 1);
        if (entry != 0)
            return ListEntryGetRelease(entry);
    }
    return 0;
}

//  EntityFieldAt -- the entity's field object for `key`: the lookup the
//  original inlines six times over sub_69BE50 / sub_640AC0.  When the
//  entity's +0xA8 descriptor block is present, index the entity's +0x58 slot
//  array by the descriptor byte at (descriptor + key) and return that slot's
//  +4 word; otherwise binary search the 8-byte {key, object} array at
//  entity + 0x50 and return the found slot's +4 word (the end slot's +4 word
//  when nothing in the array sorts after the key).
//  [NOT byte-identical] placement-dependent (the loop + the calls).
static DWORD EntityFieldAt(char *entity, int key)
{
    DWORD descriptor = *(DWORD *)(entity + 0xA8);
    if (descriptor != 0)
    {
        int index = (int)*(unsigned char *)(descriptor + key);
        return *(DWORD *)(*(DWORD *)(*(DWORD *)(entity + 0x58)) + 8 * index + 4);
    }
    {
        DWORD out[2];
        FieldArray8LowerBound((DWORD *)(entity + 0x50), out, key);
        DWORD *end = (DWORD *)*(DWORD *)(entity + 0x5C);
        DWORD *it = (DWORD *)out[1];
        DWORD *slot = ((it == end) || ((int)*it > key)) ? end : it;
        return slot[1];
    }
}

//  GetCGuiPauseDebugSub  (sub_7D4650, 0x7D4650 - 0x7D4659) -- the published
//  NUI::CGUI's +0x1C sub-object.
static int GetCGuiPauseDebugSub(void)
{
    return (int)*(DWORD *)(g_dword_1DC2558 + 0x1C);
}

//  CGuiGateCheckFull  (sub_B80300, 0xB80300 - 0xB80347) -- the
//  CGuiGateCheck (sub_B802C0) sibling gate: 1 when the float at +0 is at
//  least (dword_1AE4618 - dword_1BCEB1C) AND all four bytes at +0xC / +0xD /
//  +0xE / +0xF equal unk_1DD2D94 / unk_1DD2D95 / byte_1DD2D96 /
//  byte_1DD2D97; 0 otherwise.  [NOT byte-identical] placement-dependent (the
//  movss/subss/comiss pair over the high-VA float globals).
static int CGuiGateCheckFull(void *obj)
{
    const unsigned char *p = (const unsigned char *)obj;
    if (!(*(const float *)obj >= g_f32_1AE4618 - g_f32_1BCEB1C))
        return 0;
    if (p[0xE] != g_byte_1DD2D96)
        return 0;
    if (p[0xD] != g_byte_1DD2D95)
        return 0;
    if (p[0xC] != g_byte_1DD2D94)
        return 0;
    if (p[0xF] != g_byte_1DD2D97)
        return 0;
    return 1;
}

//  sub_732230  (0x732230 - 0x732272) -- the lock-guarded flag read
//  (thiscall): enter the critical section at (this + 8) under an 8-byte
//  F3CsGuard, read the dword at +4, release, return (value != 0).
//  [NOT byte-identical] placement-dependent (the CsGuard E8 calls).
static int LockGuardedFlag(int obj)
{
    F3CsGuard guard;
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)(obj + 8), 0);
    int v2 = (int)*(DWORD *)(obj + 4);
    CsGuardRelease(&guard);
    return v2 != 0;
}

//  sub_D7EB60  (0xD7EB60 - 0xD7EB7A) -- the pause-debug sub-object gate
//  (thiscall): 1 when the byte at +0x0C is set OR the float at +4 is above
//  dword_1AE32A8 (0.0f); 0 otherwise.  [NOT byte-identical] placement-
//  dependent (the movss/comiss + the high-VA float global).
static int PauseDebugSubGate(int obj)
{
    if (*(unsigned char *)(obj + 0x0C) != 0)
        return 1;
    return (*(const float *)(obj + 4) > 0.0f) ? 1 : 0;
}

//  PauseSubHasCurrent  (sub_DA5D90, 0xDA5D90 - 0xDA5D99) -- the name-keyed
//  pause-debug container's "current entry" test (thiscall over the 0x30-byte
//  container): 1 when the +0x20 cached "current" entry object is non-null,
//  else 0.  Fourteen call sites, all the first term of the pair-gate family
//  (sub_BBD3E0 / sub_BBD3F0 / sub_BBD600 / sub_BBD630 / sub_BBD6E0 /
//  sub_BBD780).  [NOT byte-identical] the original is the 9-byte
//  `xor eax,eax / cmp [ecx+20h],eax / setnz al / retn` -- a naked body would
//  need an extra `mov ecx,[esp+4]` to fetch the argument, so the project keeps
//  the trivial getters as plain C++ (the same convention as Slot8 /
//  EngineSlotA0).
static int PauseSubHasCurrent(int obj)
{
    return (*(DWORD *)(obj + 0x20) != 0) ? 1 : 0;
}

//  PauseSubIsEmpty  (sub_DA5D50, 0xDA5D50 - 0xDA5D62) -- the same container's
//  emptiness test (thiscall): 1 when BOTH the +0x20 "current" entry object and
//  the +0x1C live-entry count are zero, else 0.  Ten call sites (the
//  sub_BBD3A0 / sub_BBD3C0 / sub_BBD600 / sub_BBD630 / sub_BBD6E0 / sub_BBD780
//  gate family).  Same [NOT byte-identical] convention as PauseSubHasCurrent.
static int PauseSubIsEmpty(int obj)
{
    return (*(DWORD *)(obj + 0x20) == 0 && *(DWORD *)(obj + 0x1C) == 0) ? 1 : 0;
}

//  sub_BBD3A0  (0xBBD3A0 - 0xBBD3B2) -- the pause-debug pair gate (thiscall):
//  the negated PauseSubIsEmpty over (obj + 4), i.e. 1 when the pair's name-key
//  container holds anything at all, else 0.  (The original is `add ecx,4 /
//  call sub_DA5D50 / xor ecx,ecx / test al,al / setz cl / mov al,cl / retn` --
//  the `setz` inverts the emptiness test; the body below used to drop that
//  negation and is corrected here now that sub_DA5D50 is implemented.)
//  [NOT byte-identical] placement-dependent (the relative E8 call).
static int PauseDebugPairGate(int obj)
{
    return PauseSubIsEmpty(obj + 4) ? 0 : 1;
}

//  GuiSlotByPlayer  (sub_B9C660, 0xB9C660 - 0xB9C671) -- the per-player slot
//  read (stdcall, one stack arg, retn 4): thiscall over the CGUI +8 block --
//  *(block + 0x0C) when player == 1, else *(block + 0x10).
static int GuiSlotByPlayer(char *block, int player)
{
    return (int)*(DWORD *)((player == 1) ? (char *)block + 0x0C
                                        : (char *)block + 0x10);
}

//  sub_B9ABC0  (0xB9ABC0 - 0xB9ABC4) -- thiscall: *(this + 8).
static int Slot8(int obj)
{
    return (int)*(DWORD *)(obj + 8);
}

//  sub_101F240  (0x101F240 - 0x101F244) -- thiscall: the byte at +0x49.
static int FieldFlag49(int obj)
{
    return (int)*(unsigned char *)(obj + 0x49);
}

//  sub_9E3A90  (0x9E3A90 - 0x9E3A94) -- thiscall: the byte at +0x70.
static int FieldFlag112(int obj)
{
    return (int)*(unsigned char *)(obj + 0x70);
}

//  sub_BF9E00  (0xBF9E00 - 0xBF9E0E) -- the bit-28 flag of *(obj + 0x34)
//  (the shr 28 / and 1 sequence).
static int Bit28Flag(int obj)
{
    return (int)((*(DWORD *)(obj + 0x34) >> 28) & 1);
}

//  sub_7A4C30  (0x7A4C30 - 0x7A4C39) -- thiscall: *(this + 0x1C) == 0.
//  sub_913750  (0x913750 - 0x913765) -- thiscall: the negation of sub_7A4C30
//  over (this + 0x108), i.e. *(this + 0x124) == 0.  The original's
//  `add ecx, 108h` + `cmp [ecx+1Ch]` pair is a plain field read, not a
//  dereference.
static int Field264Empty(int obj)
{
    return *(DWORD *)(obj + 0x124) == 0;
}

//  sub_E312A0  (0xE312A0 - 0xE312B5) -- the +0x18/+0x1C pair out-writer
//  (thiscall + retn 4): out[0] = *(a2 + 0x18); out[1] = *(a2 + 0x1C); and
//  returns out.
static DWORD *EntityPairOut(DWORD *out, int a2)
{
    out[0] = *(DWORD *)(a2 + 0x18);
    out[1] = *(DWORD *)(a2 + 0x1C);
    return out;
}

//  VtSlot8  -- the vt[8] (offset 8) thiscall dispatch, the shape the gate
//  chain uses four times (the 9/30 pair, the 14 check and the vm-entity flag).
static int VtSlot8(int obj)
{
    int (__thiscall *slot)(int) = (int (__thiscall *)(int))*(DWORD *)(*(DWORD *)obj + 8);
    return slot(obj);
}

//  sub_7B3430  (0x7B3430 - 0x7B3450) -- the type-3 gate (thiscall + retn 4):
//  0 when the object's vt[1] (offset 4) is not 3; otherwise writes the object
//  into the out slot and returns 1.
static int Type3OutGate(int obj, DWORD *out)
{
    int (__thiscall *slot)(int) = (int (__thiscall *)(int))*(DWORD *)(*(DWORD *)obj + 4);
    if (slot(obj) != 3)
        return 0;
    if (out != 0)
        *out = (DWORD)obj;
    return 1;
}

//  sub_101B0B0  (0x101B0B0 - 0x101B0E4) -- the vector copy-out (thiscall +
//  retn 4): returns the count at (this + 0x8C); when that count is <= 1 it
//  first copies the 16 bytes at +0x90 / +0x98 into the out slot.
static int VectorCopyOut(int obj, DWORD *out)
{
    int count = (int)*(DWORD *)(obj + 0x8C);
    if (count > 1)
        return count;
    out[0] = *(DWORD *)(obj + 0x90);
    out[1] = *(DWORD *)(obj + 0x94);
    out[2] = *(DWORD *)(obj + 0x98);
    out[3] = *(DWORD *)(obj + 0x9C);
    return count;
}

//  NetManagerSlot48  (sub_6A6860, 0x6A6860 - 0x6A6864) -- thiscall:
//  *(this + 0x48).
static int NetManagerSlot48(void *obj)
{
    return (int)*(DWORD *)((char *)obj + 0x48);
}

//  sub_BBE5B0  (0xBBE5B0 - 0xBBE5D2) -- the VM entity's sub-object vt[2]
//  (offset 8) flag: the VM-core entity's sub-object answers non-zero.
static int VmEntitySubFlag(void)
{
    int entity = VMEntityOfCore(KoreGetVMCore());
    int subObj = EntitySubObject((void *)entity);
    return VtSlot8(subObj) != 0;
}

//  sub_913510  (0x913510 - 0x913531) -- the +0x14 slot's release view:
//  0 when the slot is empty or VmEntitySubFlag() is clear, else
//  sub_BBE490(*(this + 0x14)) ([remaining stub]).
static int EntityReleaseView(int obj)
{
    int v = (int)*(DWORD *)(obj + 0x14);
    if (v != 0 && VmEntitySubFlag() != 0)
        return sub_BBE490_stub(v);
    return 0;
}

//  sub_C13F60  (0xC13F60 - 0xC13F93) -- the CGUI +0x1C sub-object's +0x4C
//  gate; [remaining stub]: sub_C13C60 (the +0x14/+0x18 sub-object-list
//  last-element walk) is unimplemented.
static int sub_C13F60_stub(int obj)
{
    (void)obj;
    return 0;
}

//  sub_BA83B0  (0xBA83B0 - 0xBA83D5) -- the CGUI +0x1C sub-object's +0x18
//  gate; [remaining stub]: sub_132F250 (byte_1D5C531) is unimplemented.
static int sub_BA83B0_stub(int obj)
{
    (void)obj;
    return 0;
}

//  sub_BB3610  (0xBB3610 - 0xBB36B4) -- the +0x44 GUI-map red-black-tree
//  lower_bound (thiscall + retn 8): the tree object is {+0x00 = comparator /
//  head tag, +0x18 = header sentinel}; each node is {+0x00 = left, +0x04 =
//  value, +0x08 = right, +0x0C = key, +0x19 = colour (non-zero == the black
//  header sentinel)}.  Walks from the header's leftmost child (header + 4),
//  descending left while node.key >= *key (remembering the node as the
//  lower-bound candidate) and right otherwise, stopping at the sentinel.
//  Writes the {comparator, node} pair to *out -- the node being the candidate
//  (or the header sentinel when the key sorts before every entry) -- and
//  returns out.  [NOT byte-identical] placement-dependent (the __security_cookie
//  prologue + the relative E8 to __invalid_parameter_noinfo).
static int *MapLowerBound(int *tree, int *out, int *key)
{
    int *header = (int *)tree[6];       // *(tree + 0x18)
    int *node   = (int *)header[1];     // header + 4 == the leftmost child
    int *parent = header;
    while (*(unsigned char *)((char *)node + 0x19) == 0)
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

//  sub_BB3EE0  (0xBB3EE0 - 0xBB3FD1) -- the +0x44 GUI-map find-or-insert
//  (thiscall + retn 8): lower-bounds *a2, and when the key is absent inserts
//  a fresh node (via sub_BB3CF0, the _Tree insert/rebalance -- [remaining
//  stub]) then returns the found/inserted node's value slot (node + 4).
//  [remaining stub]: the sub_BB3CF0 / sub_BB38D0 / sub_BB3BB0 / sub_BB2FC0 /
//  sub_6B0DC0 / sub_6B0C60 insert-rebalance cluster is unimplemented; the map
//  stays empty in this build (nothing seeds the +0x44 tree), so the
//  found/insert branch is dormant and this returns the tree so the caller's
//  deref stays safe.
static int *GuiMapFindOrInsert(int *tree, int *key)
{
    (void)tree; (void)key;
    return tree;
}

//  sub_BB1420  (0xBB1420 - 0xBB1496) -- the +0x44 GUI-map value lookup
//  (thiscall + retn 4, a2 = the int key): lower-bounds the key in the +0x44
//  tree (obj + 0x44), validates the {comparator, node} pair against the tree
//  head, and returns 0 when the lower_bound lands on the header sentinel (the
//  key is absent) else the stored value pointer via GuiMapFindOrInsert
//  (sub_BB3EE0).  The map is empty in this build, so this always returns 0.
//  Replaces the old sub_BB1420_stub.
static int GuiMapLookup(int obj, int a2)
{
    int *tree = (int *)(obj + 0x44);
    int out[2];
    MapLowerBound(tree, out, &a2);
    if (out[0] == 0 || out[0] != tree[0])
        F3InvalidParam();
    if (out[1] == tree[6])
        return 0;
    return *(int *)GuiMapFindOrInsert(tree, &a2);
}

//  sub_BBE490  (0xBBE490 - 0xBBCD) -- the VM entity's +0x10 word's release
//  view; [remaining stub]: sub_6E2C50 / sub_6E27B0 / sub_BFDBB0 are
//  unimplemented.
static int sub_BBE490_stub(int obj)
{
    (void)obj;
    return 0;
}

//  sub_7D5FA0  (0x7D5FA0 - 0x7D5FEB) -- the "either player's field-37 object
//  answers sub_918500" gate; [remaining stub]: sub_7D5AF0 / sub_918500 /
//  sub_1141CA0 are unimplemented.
static int sub_7D5FA0_stub(void)
{
    return 0;
}

//  sub_7033E0  (0x7033E0 - 0x703480) -- the +0x4E8 slot-table find;
//  [remaining stub]: the sub_E312C0 / PauseDebugCompare chain is
//  unimplemented.
static int sub_7033E0_stub(void *obj, int a2, DWORD *a3, int a4)
{
    (void)obj; (void)a2; (void)a3; (void)a4;
    return 0;
}

//  sub_8AF220  (0x8AF220 - 0x8AF318) -- the +0x17 field gate;
//  [remaining stub]: sub_F32D20 / sub_F32C20 / the sub_69BE50 lookup are
//  unimplemented.
static int sub_8AF220_stub(int obj)
{
    (void)obj;
    return 0;
}

//  sub_8606A0  (0x8606A0 - 0x8606DD) -- the +0x14/+0x28 field-presence
//  check; [remaining stub]: sub_860370 is unimplemented.
static int sub_8606A0_stub(int obj, int a2)
{
    (void)obj; (void)a2;
    return 0;
}

//  sub_D49520  (0xD49520 - 0xD497A3) -- the net-manager name-map walk over
//  dword_1DD41E0; [remaining stub]: the SpeechBankStrCompare /
//  PauseDebugSharedNodeRelease chain is unimplemented.
static int sub_D49520_stub(int obj)
{
    (void)obj;
    return 0;
}

//  sub_B9AC50  (0xB9AC50 - 0xB9ACAB) -- the release-gate object check
//  (thiscall): 1 when ReleaseGateByte() is set AND the VM-core flag gate is
//  clear AND *(sub_7D4650() + 4) differs from that flag AND *(this + 8) is
//  set; 0 otherwise.
static int ReleaseGateObjectCheck(int obj)
{
    int flag = 0;
    if (VMStateByte() != 0)
        flag = FlagWordGate(sub_658E80(VmCoreSlot1C(KoreGetVMCore())), 0, 0x8000000);
    if (ReleaseGateByte() == 0)
        return 0;
    if (flag != 0)
        return 0;
    if (*(DWORD *)(GetCGuiPauseDebugSub() + 4) == (DWORD)flag)
        return 0;
    if (*(DWORD *)(obj + 8) == 0)
        return 0;
    return 1;
}

//  CGuiPauseStatusGate  (sub_7D67F0, 0x7D67F0 - 0x7D6E53) -- the per-player
//  full-pause-menu status gate.  cdecl (int player, int skipPauseMenuBlock,
//  int skipNetStringGate, int skipOtherPlayerGate, int skipField264Gate,
//  int skipVmCoreGate, int skipRecursiveGate) -> 1 when a gate closes.
//  The chain, in the original's order:
//    1.  the VM core's vt[6] (offset 0x18) flag (skipped by skipVmCoreGate);
//    2.  the CGUI +0x38 CGuiGateCheckFull (sub_B80300) ratio gate;
//    3.  the game engine's +0x28 sub-object lock-guarded flag (sub_732230);
//    4/5. the CGUI +0x1C sub-object's +0x4C / +0x18 gates (sub_C13F60 /
//         sub_BA83B0 -- [remaining stubs]);
//    6.  the CGUI +0x44 pause-debug block's player-entity field-37 +0x2A8
//        byte (skipped by skipPauseMenuBlock);
//    7.  the CGUI +0x18 sub-object's +0x38 PauseDebugSubGate (sub_D7EB60);
//    8/9/10. the +0x34 pause-debug object's PauseDebugPairHasEntry (sub_BBD6E0)
//        / PauseDebugPairGate (sub_BBD3A0) pair and the sub_BB1420(slot 6)
//        result's +0x18 byte;
//    11. the CGUI +8 block's per-player slot: the release-gate object check
//        plus the release view's vt[8] 9/30 test;
//    12. sub_7D5FA0 (either player's field-37 object -- skipped by
//        skipOtherPlayerGate);
//    then the player entity's own gates: the field-160 +0x49 flag, the
//    sub_AA1510(entity, 4) flag gate, the sub_7033E0 find + the sub_BF9E00
//    bit-28 gate, the field-37 (+0x378 / +0x241 / sub_913750 / sub_91A200 /
//    the release view's vt[8] 14) block, the field-24 +0x19 byte, the
//    field-135 +0x70 byte, the field-177 sub_8AF220 gate, the +0x98 object's
//    vt[29] / type-3 / vector-copy-out chain, the field-25 sub_8606A0
//    quad-check, and finally the net-manager name-map tail
//    (sub_D49520(*(GetNetManager() + 0x48))) guarded by the dword_1DBD020
//    != 21 early-out (skipped by skipNetStringGate).
//  [NOT byte-identical] placement-dependent (the ~40 relative E8 calls, the
//  __security_cookie prologue, and the high-VA globals).
static int CGuiPauseStatusGate(int player, int skipPauseMenuBlock,
                               int skipNetStringGate, int skipOtherPlayerGate,
                               int skipField264Gate, int skipVmCoreGate,
                               int skipRecursiveGate)
{
    char *o = (char *)g_dword_1DC2558;

    //  1.  the VM-core vt[6] state flag.
    if (skipVmCoreGate == 0)
    {
        int core = KoreGetVMCore();
        if ((int)(*(unsigned __int8 (__thiscall **)(int))(*(DWORD *)core + 0x18))(core) != 0)
            return 1;
    }

    //  2.  the CGUI +0x38 ratio gate.
    if (CGuiGateCheckFull((void *)*(DWORD *)(o + 0x38)) == 0)
        return 1;

    //  3.  the game engine's +0x28 sub-object lock-guarded flag.
    if (LockGuardedFlag((int)*(DWORD *)((char *)GetGameEngine() + 0x28)) != 0)
        return 1;

    //  4 / 5.  the CGUI +0x1C sub-object's two gates.
    int sub1C = GetCGuiPauseDebugSub();
    if (sub_C13F60_stub((int)*(DWORD *)(sub1C + 0x4C)) != 0)
        return 1;
    if (sub_BA83B0_stub((int)*(DWORD *)(sub1C + 0x18)) != 0)
        return 1;

    //  6.  the CGUI +0x44 pause-debug block's entity field-37 gate.
    int pauseBlock = (int)*(DWORD *)(o + 0x44);
    if (*(unsigned char *)(pauseBlock + 4) != 0 && *(DWORD *)pauseBlock != 0
        && skipPauseMenuBlock == 0)
    {
        char *blockEntity = (char *)GetPlayerEntity(player == 1 ? 1 : 0);
        if (blockEntity != 0
            && (*(unsigned char *)(blockEntity + 0xAC) & 2) != 0
            && (*(DWORD *)(blockEntity + 0x2C) & 0x20) != 0
            && *(unsigned char *)(EntityFieldAt(blockEntity, 37) + 0x2A8) == 0)
            return 1;
    }

    //  7 / 8 / 9 / 10.  the CGUI +0x18 sub-object's pause-debug chain.
    int sub18 = (int)*(DWORD *)(o + 0x18);
    if (PauseDebugSubGate((int)*(DWORD *)(sub18 + 0x38)) != 0)
        return 1;
    int pauseObj = (int)*(DWORD *)(sub18 + 0x34);
    if (PauseDebugPairHasEntry(pauseObj) != 0)
        return 1;
    if (PauseDebugPairGate(pauseObj) != 0)
        return 1;
    int slot6 = GuiMapLookup(sub18, 6);
    if (slot6 != 0 && *(unsigned char *)(slot6 + 0x18) != 0)
        return 1;

    //  11.  the CGUI +8 block's per-player slot release view.
    if (ReleaseGateObjectCheck(GuiSlotByPlayer(o + 8, player)) != 0)
    {
        int view = sub_BBE490_stub(Slot8(GuiSlotByPlayer(o + 8, player)));
        if (view != 0)
        {
            //  the original dispatches vt[8] twice (once per compare); the
            //  short-circuiting `||` reproduces that exactly (the second
            //  dispatch only runs when the first is not 9).
            int (__thiscall *vt8)(int) =
                (int (__thiscall *)(int))*(DWORD *)(*(DWORD *)view + 8);
            if (vt8(view) == 9 || vt8(view) == 30)
                return 1;
        }
    }

    //  12.  the other player's field-37 object gate.
    if (skipOtherPlayerGate == 0 && sub_7D5FA0_stub() != 0)
        return 1;

    //  the player entity's own gates.
    char *entity = (char *)GetPlayerEntity(player == 1 ? 1 : 0);
    if (entity == 0 || (*(unsigned char *)(entity + 0xAC) & 2) == 0)
        return (player == 1) ? 1 : 0;

    //  the +0x3C bit-0 flag: the field-160 object's +0x49 byte feeds the
    //  field-25 / +0x14 check further down.
    int menuFlag = 0;
    if ((*(unsigned char *)(entity + 0x3C) & 1) != 0)
    {
        if (FieldFlag49((int)EntityFieldAt(entity, 160)) != 0)
            menuFlag = 1;
    }

    //  the FlagWordGate(entity, 4) flag gate over the VM's flag word.
    if (FlagWordGate(sub_658E80(VmCoreSlot1C(KoreGetVMCore())),
                     (int)entity, 4) != 0)
        return 1;

    //  the +0x18/+0x1C pair's slot-table find + the bit-28 gate.
    DWORD pairOut[2];
    (void)EntityPairOut(pairOut, (int)entity);
    if (sub_7033E0_stub((char *)sub_658EE0(VmCoreSlot1C(KoreGetVMCore())),
                        44, pairOut, 0) != 0)
        return 1;
    if (Bit28Flag((int)entity) != 0)
        return 1;

    //  the field-37 block.
    if ((*(DWORD *)(entity + 0x2C) & 0x20) != 0)
    {
        int v36 = (int)EntityFieldAt(entity, 37);
        int blocked = 0;
        if (*(int *)(v36 + 0x378) > 0)
            blocked = 1;
        else if (*(unsigned char *)(v36 + 0x241) != 0)
            blocked = 1;
        else if (skipField264Gate == 0 && Field264Empty(v36) != 0)
            blocked = 1;
        else if (skipRecursiveGate == 0 && IsCutsceneInEffect(v36) != 0)
            blocked = 1;
        else if (menuFlag == 0)
        {
            int v38 = EntityReleaseView(v36);
            if (v38 != 0 && VtSlot8(v38) == 14)
                blocked = 1;
        }
        if (blocked != 0)
            return 1;
    }

    //  the field-24 +0x19 byte gate.
    if ((*(unsigned char *)(entity + 0x2B) & 1) != 0)
    {
        if (*(unsigned char *)(EntityFieldAt(entity, 24) + 0x19) != 0)
            return 1;
    }

    //  the field-135 +0x70 byte gate.
    if ((*(DWORD *)(entity + 0x38) & 0x80) != 0)
    {
        if (FieldFlag112((int)EntityFieldAt(entity, 135)) != 0)
            return 1;
    }

    //  the field-177 sub_8AF220 gate.
    if ((*(DWORD *)(entity + 0x3C) & 0x20000) != 0)
    {
        if (sub_8AF220_stub((int)EntityFieldAt(entity, 177)) != 0)
            return 1;
    }

    //  the +0x98 object's vt[29] / type-3 / vector-copy-out chain: when the
    //  whole chain succeeds the gate closes; otherwise it falls through to
    //  the field-25 / net-manager tail below.
    {
        int obj98 = (int)*(DWORD *)(entity + 0x98);
        int (__thiscall *vt29)(int) =
            (int (__thiscall *)(int))*(DWORD *)(*(DWORD *)obj98 + 0x74);
        int chainHit = 0;
        int r = vt29(obj98);
        if (r != 0)
        {
            DWORD outObj = 0;
            if (Type3OutGate(r, &outObj) != 0)
            {
                int v = (int)*(DWORD *)(outObj + 0x40);
                if (v != 0)
                {
                    DWORD vecOut[4];
                    if (VectorCopyOut(v, vecOut) == 1)
                        chainHit = 1;
                }
            }
        }
        if (chainHit != 0)
            return 1;
    }

    //  the field-25 sub_8606A0 quad-check.
    if ((*(DWORD *)(entity + 0x28) & 0x2000000) != 0)
    {
        int v48 = (int)EntityFieldAt(entity, 25);
        if (sub_8606A0_stub(v48, 8) != 0
            || sub_8606A0_stub(v48, 9) != 0
            || sub_8606A0_stub(v48, 32) != 0
            || (sub_8606A0_stub(v48, 20) != 0 && menuFlag == 0))
            return 1;
    }

    //  the net-manager name-map tail.
    if (skipNetStringGate == 0 && g_dword_1DBD020 == 21)
        return 1;
    return sub_D49520_stub(NetManagerSlot48(GetNetManager())) != 0;
}

//  sub_6ACC40  (0x6ACC40 - 0x6ACD1F)  -- the VM-core-gate helper: when the
//  VM is live, compute the two per-player status flags (the vt[0x18] core-gate
//  check OR the CGuiPauseStatusGate pair over players 1 and 2), compare them
//  against [this+0x10C]/[this+0x10D], store them back, and -- when they
//  differ -- run SendFullPauseMenuStatusPacket (sub_6AC9C0).
static int sub_6ACC40(char *this_, int a2)
{
    int result = VMStateByte();
    if (result == 0)
        return result;
    int core = KoreGetVMCore();
    char v5 = (int)(*(unsigned __int8 (__thiscall **)(int))(*(DWORD *)core + 0x18))(core) != 0;
    if (v5 == 0)
    {
        v5 = (CGuiPauseStatusGate(1, 0, 0, 0, 0, 1, 0) == 0 &&
              CGuiPauseStatusGate(2, 0, 0, 0, 0, 1, 0) == 0) ? 1 : 0;
    }
    core = KoreGetVMCore();
    char v7 = (int)(*(unsigned __int8 (__thiscall **)(int))(*(DWORD *)core + 0x18))(core) != 0;
    if (v7 == 0)
    {
        v7 = (CGuiPauseStatusGate(1, 1, 0, 0, 0, 1, 0) == 0 &&
              CGuiPauseStatusGate(2, 1, 0, 0, 0, 1, 0) == 0) ? 1 : 0;
    }
    result = (v5 != (char)this_[0x10C] || v7 != (char)this_[0x10D] || a2 != 0) ? 1 : 0;
    this_[0x10C] = (BYTE)v5;
    this_[0x10D] = (BYTE)v7;
    if (result != 0)
        SendFullPauseMenuStatusPacket(this_);
    return result;
}

//  sub_D87380  (0xD87380 - 0xD8738E, 14 B)  -- thiscall: runs sub_D86F90,
//  then byte[this+0x1C] = 1.  [remaining stub]: sub_D86F90 is unimplemented,
//  so the flag store is skipped.
static int sub_D87380_stub(void *obj)
{
    (void)obj;
    return 0;
}

//  sub_C14180  (0xC14180 - 0xC141D0, 80 B)  -- thiscall: runs sub_C13A60 over
//  the [this+0x50, this+0x54) entry span; when the +0 / +1 bytes are both
//  clear it resets +0x10 = 1008981770 and byte+2 = 0, then adds 10.0 to the
//  +0x10 float.  [remaining stub]: sub_C13A60 is unimplemented.
static int sub_C14180_stub(void *obj)
{
    (void)obj;
    return 0;
}

//  sub_C28C00  (0xC28C00 - 0xC28D20, 288 B)  -- thiscall: frees the
//  [this+8, this+0xC) entry list (sub_C27800), walks the +0x4C bank tree
//  against the +0x34 key node (the sub_C28020 republish per bank), frees the
//  [this+0x5C, this+0x60) counter list (the NetHostSideActive + sub_C27790 +
//  CounterEntryRepublish chain), and latches byte+0x89 -> byte+0x8A = 1.
//  [remaining stub]: the sub_C27800 / sub_C28020 / sub_C27790 chains are
//  unimplemented.
static int sub_C28C00_stub(void *obj)
{
    (void)obj;
    return 0;
}

//  sub_C7BDA0  (0xC7BDA0 - 0xC7BEDF, 303 B)  -- thiscall: the +0x10 tree
//  lookup of the **(this+0x24) key node, then the per-node +0x18 descriptor
//  chain (the +0x30 / +0xA8 flag gates and the sub_640AC0 field lookups).
//  [remaining stub]: the deep chain is unimplemented.
static int sub_C7BDA0_stub(void *obj)
{
    (void)obj;
    return 0;
}

//  sub_D827F0  (0xD827F0 - 0xD828C5, 213 B)  -- thiscall: sets the object's
//  +0x20 = 3 / +0x24 = dword_1D1512C, publishes the "UI" /
//  "SE_CONTEXT_SENSITIVE_DPAD_CLOSE" shared-slot pair (SetSharedSlot +
//  sub_7D59E0 + ReleaseSharedSlot), then runs the VM-core step (sub_674030)
//  plus the script-slot 212 / 211 close pair (the sub_BD9480 check + the
//  sub_BDA140 release).  [remaining stub]: the sub_7D59E0 / sub_674030 /
//  sub_BD9480 / sub_BDA140 chain is unimplemented.
static int sub_D827F0_stub(void *obj)
{
    (void)obj;
    return 0;
}

//  sub_D82670  (0xD82670 - 0xD827AC, 312 B)  -- thiscall + retn 4: stores
//  [this+0x38] = a2, picks the byte[this+0x35]-gated key-slot pair
//  (unk_1DD4594 / unk_1DD4598), and for a2 == 1 / 2 FNV-hashes the slot
//  string through the GetCGuiPauseDebugSub +0x24 vector capacity guard.
//  [remaining stub]: the deep chain is unimplemented.
static int sub_D82670_stub(void *obj, int a2)
{
    (void)obj; (void)a2;
    return 0;
}

static int sub_849D10_stub(int obj, int a2, int a3);
static int sub_D82AC0_stub(int obj, int a2);

//  GuiDeferredFlush  (sub_6ACF00, 0x6ACF00 - 0x6ACFAB, 171 B)  -- the deferred
//  GUI flush: runs when the CGUI +0x118 countdown expires (CGuiFrameUpdate's
//  counter-decrement path; the original's other caller sub_6AE990 is not yet
//  ported).  Flushes the pending GUI state into the CGUI +0x1C sub-manager
//  (the same NUI::CGUI object PauseDebugSubUpdate / GuiSetDisplayMode drive):
//  the +0x48 flag setter (sub_D87380), the +0x4C entry-span walk + the +0x10
//  10.0 timer bump (sub_C14180), the +0x58 bank / counter free-and-republish
//  (sub_C28C00) and the +0x1C map walk (sub_C7BDA0); then, for each player
//  slot resolved through sub_849D10 (player 1 -> +0x30; player 2 -> +0x34
//  under the sub_6A8A90 local-player gate), resets the player object: the
//  +0x20 / +0x24 slot publish (sub_D827F0), the +0x30 flag set + sub_D82A80
//  (sub_D82AC0) and the +0x38 counter clear (sub_D82670).  The original folds
//  the sub_D82AC0 / sub_D82670 stack arguments into the sub_849D10 retn-8 push
//  sequence (the callee cleanup pops only 8 of the 12 pushed bytes).  All
//  eight callees stay documented [remaining stubs] except sub_849D10
//  (implemented); the original's return (the last sub_D82670 result) is
//  ignored by both callers.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls).  Replaces the sub_6ACF00_stub in engine/gamemain_gui.cpp.
//  IDA renamed sub_6ACF00 -> GuiDeferredFlush.
static void GuiDeferredFlush(void *obj)
{
    char *o = (char *)obj;
    int mgr = *(int *)(o + 0x1C);

    sub_D87380_stub((void *)(*(int *)(mgr + 0x48)));
    sub_C14180_stub((void *)(*(int *)(mgr + 0x4C)));
    sub_C28C00_stub((void *)(*(int *)(mgr + 0x58)));
    sub_C7BDA0_stub((void *)(*(int *)(mgr + 0x1C)));

    sub_D827F0_stub((void *)sub_849D10_stub(mgr, 1, 0));
    sub_D827F0_stub((void *)sub_849D10_stub(mgr, 2, 0));
    sub_D82AC0_stub(sub_849D10_stub(mgr, 1, 0), 1);
    sub_D82AC0_stub(sub_849D10_stub(mgr, 2, 0), 1);
    sub_D82670_stub((void *)sub_849D10_stub(mgr, 1, 0), 0);
    sub_D82670_stub((void *)sub_849D10_stub(mgr, 2, 0), 0);
}

//  PauseDebugPairHasEntry  (sub_BBD6E0, 0xBBD6E0 - 0xBBD702) -- the pause-debug
//  pair's "live named entry" gate (thiscall over the [CGui+0x18]+0x34 pair
//  object): 1 when the pair's +0x04 name-key container both holds a current
//  entry (PauseSubHasCurrent, the +0x20 cached entry object) and is not empty
//  (the negated PauseSubIsEmpty over +0x20 / +0x1C).  The second term is
//  redundant given the first -- a non-null +0x20 already implies
//  !PauseSubIsEmpty -- but the original dispatches both helpers, so the body
//  keeps the same two-call shape.  Sibling of sub_BBD3E0 (the bare
//  PauseSubHasCurrent forwarder) and of PauseDebugPairGate (sub_BBD3A0).
//  47 call sites binary-wide: CGuiTick / CGuiFrameUpdate /
//  NetClientWaitForPause / InteractionMenuUpdate / CGuiPauseStatusGate /
//  sub_684B00 / sub_9EFC10 / sub_A10510 ... all as the "is the pause-debug
//  pair carrying an active named entry" flag.
//  [NOT byte-identical] placement-dependent (the two relative E8 calls).
static int PauseDebugPairHasEntry(int obj)
{
    int container = obj + 4;
    return (PauseSubHasCurrent(container) != 0 && PauseSubIsEmpty(container) == 0)
               ? 1
               : 0;
}

//  EngineSlotA0  (sub_61A280, 0x61A280 - 0x61A287) -- the engine's +0xA0 slot
//  getter: thiscall `mov eax,[ecx+0A0h]; retn`.  The PDB types the 356-byte
//  CGameEngine as Concurrency::details::InternalContextBase and names the slot
//  UNSAFE_CurrentVirtualProcessor, but the +0xA0/+0xA4 word pair is the
//  engine's bank-container slot pair -- MountPermanentBanks (0x61C320) builds
//  the 240-byte InitBankContainer object, wraps it in the 12-byte
//  { refcount, ReleaseBankObject, obj } block and publishes both words here
//  through SlotPairSet -- so this reads the live bank container.  44 callers
//  binary-wide.  Sibling of EngineNetSaveGame (sub_61A2D0, +0xA8) and
//  EngineSlot28 (sub_61A240, +0x28), both defined further down this module.
//  [NOT byte-identical] the project keeps the trivial getters as plain C++.
static int EngineSlotA0(int obj)
{
    return *(DWORD *)(obj + 0xA0);
}

//  sub_720310  (0x720310 - 0x7206C6, 950 B)  -- the bank-string lookup and
//  assign over the 240-byte bank container (thiscall + retn 8: the container in
//  ECX, the out shared slot and the seed word on the stack).  It takes the
//  container's +0xB4 critical section, FNV-1a-hashes the container's
//  replace-mode salt -- off_1CAA6C8 "_PC_REPLACE_ALWAYS", or off_1CAA6CC
//  "_PC_REPLACE_CONDITIONAL" when the container's +0xEC flag is set -- starting
//  from the seed word, searches the +0x1C bank string collection
//  (InitBankStringCollection) for that key, and on either branch builds the
//  entry's text (sub_72D4B0 / sub_72D8F0 / sub_724FA0 + SpeechBankWideAssign /
//  sub_435A10) and assigns it into the out shared slot (sub_1A00310), with the
//  MSVC debug-iterator guards preserved as F3InvalidParam.
//  [remaining stub]: the whole chain (sub_727170 -> sub_725D80, sub_72D4B0 ->
//  sub_72D290, sub_72D8F0, sub_724FA0, sub_1A00310) is unimplemented, so the
//  out slot is left untouched.
static int sub_720310_stub(void *container, F3SharedBuffer **out, int *seed)
{
    (void)container; (void)out; (void)seed;
    return 0;
}

//  BankStringForId  (sub_7D40C0, 0x7D40C0 - 0x7D410C, 76 B)  -- the engine-level
//  bank-string build (cdecl; returns its first argument, the out pointer).  It
//  boxes the id into a seed word (the original's unknown_libname_451 thiscall
//  setter at 0x71F540: *(&seed) = a2), resolves the current engine's +0xA0
//  bank-container slot (GetGameEngine -> EngineSlotA0, the PDB's
//  UNSAFE_CurrentVirtualProcessor) and forwards to sub_720310, which fills the
//  out shared slot from the bank string collection.
//  The 200+ call sites pass the game's name-id slots -- the FNV-1a interns of
//  the ANSI names (sub_1A5D9D0-style: sub_71F550 over an F3AString), all
//  .data-initialised to -1 -- e.g. dword_1DC2574 ("GUI_SCREEN_PAUSE_ICS").
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  unknown_libname_451 / GetGameEngine / UNSAFE_CurrentVirtualProcessor /
//  sub_720310 + the __security_cookie prologue), and sub_720310 is a
//  [remaining stub], so the out slot stays empty in this build.
//  IDA renamed sub_7D40C0 -> BankStringForId / sub_61A280 -> EngineSlotA0.
extern F3SharedBuffer **BankStringForId(F3SharedBuffer **out, int id)
{
    int seed = id;
    sub_720310_stub((void *)EngineSlotA0((int)GetGameEngine()), out, &seed);
    return out;
}

//  ================== sub_BBD2F0: the +0x130 video-query-box build ==================

//  NuiBoxTypeQuery  (sub_10197F0, 0x10197F0 - 0x10197F6, 6 B)  -- the NUI box
//  type-tag vftable slot (vftable +0x28; the this object in ECX, no stack
//  args): returns 2 for the NUI::CQueryBox / NUI::CQueryBoxWithCountdown-
//  Timer family (the tag NuiBoxAttach's 6 / 7 / 8 / 30 gates test against).
static int NuiBoxTypeQuery(void *obj)
{
    (void)obj;
    return 2;
}

//  The three NUI box vftables (the original .rdata tables; the placeholder
//  zeroed slots per this build's convention).  Only the two slots this module
//  dispatches through carry real entries in the CQueryBoxWithCountdownTimer
//  table -- slot 0 (VideoQueryBoxRelease) and slot 10 (NuiBoxTypeQuery); the
//  CDisplayBoxBase / CQueryBox tables are write-only intermediate vftables
//  (the ctor overwrites them before anything can dispatch), so they stay
//  fully zeroed.
static void *g_CDisplayBoxBaseVtable[14] = { 0 };   // 0x1B1BD44 ??_7CDisplayBoxBase@NUI@@6B@
static void *g_CQueryBoxVtable[14] = { 0 };         // 0x1B43D98 ??_7CQueryBox@NUI@@6B@

//  VideoQueryBoxRelease  (sub_1019B40, 0x1019B40 - 0x1019B87, 71 B)  -- the
//  NUI::CQueryBoxWithCountdownTimer releasing destructor (vftable slot 0;
//  thiscall + retn 4: the object in ECX, the free-it flag on the stack;
//  reached through NuiBoxNodeRelease): releases the +0x38 wide owner slot,
//  the +0x2C / +0x28 shared slots, the +8 wide text slot and the +4 key
//  slot, resets the vftable to the NUI::CDisplayBoxBase table, and LHFree()
//  s the object when free-it & 1.  Returns the this object.
static void *VideoQueryBoxRelease(char *obj, int freeIt)
{
    (void)ReleaseSharedSlotWide((F3SharedBuffer **)(obj + 0x38));
    (void)ReleaseSharedSlot((F3SharedBuffer **)(obj + 0x2C));
    (void)ReleaseSharedSlot((F3SharedBuffer **)(obj + 0x28));
    *(void **)obj = g_CDisplayBoxBaseVtable;
    (void)ReleaseSharedSlotWide((F3SharedBuffer **)(obj + 0x08));
    (void)ReleaseSharedSlot((F3SharedBuffer **)(obj + 0x04));
    if (freeIt & 1)
        LHFree(obj);
    return obj;
}

static void *g_CQueryBoxWithCountdownTimerVtable[14] =  // 0x1B43E34 ??_7CQueryBoxWithCountdownTimer@NUI@@6B@
{
    (void *)VideoQueryBoxRelease,   // slot 0  (sub_1019B40) -- the releasing dtor
    0, 0, 0, 0, 0, 0, 0, 0, 0,
    (void *)NuiBoxTypeQuery,        // slot 10 (sub_10197F0) -- the type tag (2)
    0, 0, 0
};

//  DisplayBoxBaseCtor  (sub_1359B80, 0x1359B80 - 0x1359BC3, 67 B)  -- the
//  NUI::CDisplayBoxBase constructor (thiscall; the object in ECX, the key
//  shared slot and the wide text slot on the stack): installs the
//  CDisplayBoxBase vftable, ref-copies the key slot into +4 (RefSharedSlot)
//  and the wide text slot into +8 (CopySharedSlotWide), clears the +12 /
//  +20 / +21 flag bytes, zeroes +0x10 and sets +0x18 to -1.  37 callers
//  binary-wide (the whole NUI box family).
//  [NOT byte-identical] placement-dependent (the relative E8 calls).
static void *DisplayBoxBaseCtor(char *obj, F3SharedBuffer **keySlot, F3SharedBuffer **textWide)
{
    *(void **)obj = g_CDisplayBoxBaseVtable;
    RefSharedSlot((F3SharedBuffer **)(obj + 0x04), keySlot);
    CopySharedSlotWide((F3SharedBuffer **)(obj + 0x08), textWide);
    *(BYTE *)(obj + 12) = 0;
    *(BYTE *)(obj + 20) = 0;
    *(BYTE *)(obj + 21) = 0;
    *(DWORD *)(obj + 0x10) = 0;
    *(DWORD *)(obj + 0x18) = (DWORD)-1;
    return obj;
}

//  VideoQueryBoxCtor  (sub_1017530, 0x1017530 - 0x101759C, 108 B)  -- the
//  NUI::CQueryBoxWithCountdownTimer constructor (thiscall + retn 0x10; the
//  64-byte object in ECX and the key slot / wide text slot / deadline double
//  / wide owner slot on the stack): runs DisplayBoxBaseCtor, installs the
//  CQueryBox vftable, sets the +0x1C query word to -1, zeroes +0x20 and the
//  +0x24 / +0x25 flag bytes, seeds the +0x28 / +0x2C shared slots empty
//  (SetSharedSlot(slot, "", -1)), then installs the CQueryBoxWithCountdown-
//  Timer vftable, stores the deadline double at +0x30 and wide-copies the
//  owner slot into +0x38.  Returns the object.  Sole caller: AttachVideo-
//  QueryBox.  [NOT byte-identical] placement-dependent (the relative E8
//  calls to DisplayBoxBaseCtor / SetSharedSlot / CopySharedSlotWide).
static void *VideoQueryBoxCtor(char *obj, F3SharedBuffer **keySlot, F3SharedBuffer **textWide,
                               double *deadline, F3SharedBuffer **ownerWide)
{
    DisplayBoxBaseCtor(obj, keySlot, textWide);
    *(void **)obj = g_CQueryBoxVtable;
    *(DWORD *)(obj + 0x1C) = (DWORD)-1;
    *(DWORD *)(obj + 0x20) = 0;
    *(BYTE *)(obj + 0x24) = 0;
    *(BYTE *)(obj + 0x25) = 0;
    SetSharedSlot((F3SharedBuffer **)(obj + 0x28), "", -1);
    SetSharedSlot((F3SharedBuffer **)(obj + 0x2C), "", -1);
    *(void **)obj = g_CQueryBoxWithCountdownTimerVtable;
    *(double *)(obj + 0x30) = *deadline;
    CopySharedSlotWide((F3SharedBuffer **)(obj + 0x38), ownerWide);
    return obj;
}

//  NuiBoxNodeRelease  (sub_693AF0, 0x693AF0 - 0x693B01, 17 B)  -- the
//  12-byte ref-node release hook (cdecl; the object pointer on the stack):
//  when the object is non-null, runs its vftable slot 0 with the free-it
//  flag 1 (the releasing destructor).  Stored as node[1] by the whole
//  sub_BBD2F0 / sub_BBD230 / sub_BBD0C0 / ... create-and-attach family;
//  called by NuiBoxAttach when the node's refcount drops to zero.
//  [NOT byte-identical] placement-dependent (the E8-free body still refs
//  the vt[0] dispatch the project keeps as C++).
static void NuiBoxNodeRelease(void *obj)
{
    if (obj != 0)
    {
        int (*release)(void *, int) = *(int (**)(void *, int))(*(int **)obj);
        release(obj, 1);
    }
}

//  NuiNodeListSizeAdd  (sub_DA8390, 0xDA8390 - 0xDA84A2, 274 B)  -- the
//  intrusive node-list size guard / bump (userpurge: the list header in ECX,
//  the delta pushed): the MSVC std::list capacity check -- when
//  0x1FFFFFFF - list[+0x18] < delta, throw std::length_error("list<T> too
//  long") (the original builds the logic_error record over F3AStringAssign /
//  sub_401BD0 / std::_Throw); otherwise add delta to the +0x18 count and
//  return it.  A duplicate instantiation of gamethread.cpp's ListCountInc
//  (0x624360) for this module's node-list family.
//  [NOT byte-identical] placement-dependent (the throw record build).
static unsigned int NuiNodeListSizeAdd(char *list, unsigned int delta)
{
    if (0x1FFFFFFF - *(unsigned int *)(list + 0x18) < delta)
        throw std::length_error("list<T> too long");
    *(unsigned int *)(list + 0x18) += delta;
    return delta;
}

//  NuiNodeListPushFront  (sub_DA84B0, 0xDA84B0 - 0xDA8519, 105 B)  -- the
//  intrusive node-list front push (stdcall, retn 0Ch: a1 = the list's size
//  header, a2 = the list head block, a3 = the {value, ref-block} pair):
//  LHAlloc(16) a node {head, old-first, value, ref-block}, Interlocked-
//  Increment the ref-block, bump the size header's count (NuiNodeListSizeAdd
//  1), link the node in as the new first (head[+4] := node; old-first[0] :=
//  node) and return the old first.  The original's MSVC null-offset guards
//  (the `test node+4 / node+8` writes) are kept as the pointer-arithmetic
//  tests.  A duplicate instantiation of gamethread.cpp's ListPushFront
//  (0x624BF0) over this module's 16-byte node shape.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  LHAlloc / InterlockedIncrement / NuiNodeListSizeAdd).
static int *NuiNodeListPushFront(int *sizeHeader, int *head, int **valueAndRef)
{
    int *oldFirst = *(int **)((char *)head + 4);
    int **node = (int **)LHAlloc(16);
    if (node != 0)
        node[0] = head;
    if ((char *)node + 4 != 0)
        node[1] = oldFirst;
    if ((char *)node + 8 != 0)
    {
        node[2] = valueAndRef[0];
        node[3] = valueAndRef[1];
        if (node[3] != 0)
            InterlockedIncrement((volatile LONG *)node[3]);
    }
    NuiNodeListSizeAdd((char *)sizeHeader, 1);
    *(int **)((char *)head + 4) = (int *)node;
    int *result = node[1];
    *result = (int)node;
    return result;
}

//  NuiBoxKeySearch  (sub_DA60B0, 0xDA60B0 - 0xDA620F, 351 B)  -- [remaining
//  stub] the NUI box key search (thiscall; the container in ECX, the key
//  shared block on the stack): the +8 block's key compare (identity or
//  length + SpeechBankStrCompare) plus the +4 / +24 iterator-walk search
//  over the child entries with the MSVC debug-iterator guards.  Only the
//  type-6/7/8 boxes reach it from NuiBoxAttach (the CQueryBox family's type
//  tag 2 short-circuits the gate), and no implemented constructor produces
//  those yet, so the stub's 0 return stands in for the whole search.
static int NuiBoxKeySearch_stub(char *container, F3SharedBuffer **keyBlock)
{
    (void)container; (void)keyBlock;
    return 0;
}

//  NuiBoxAttach  (sub_DA6840, 0xDA6840 - 0xDA694F, 271 B)  -- the NUI box
//  container attach (thiscall + retn 8: the container entry in ECX, the box
//  object and the 12-byte {refcount, release, object} node on the stack;
//  ~20 callers -- the whole sub_BBDEF0 / sub_BBD0C0 / sub_BBD230 / ...
//  create-and-attach family):
//    * type-gate: the box's vt[10] type tag (NuiBoxTypeQuery's family); the
//      6/7/8 boxes are dropped unless the key search (NuiBoxKeySearch) also
//      accepts them;
//    * key match: type 30, or the box's +4 key block identical to / equal to
//      (length + SpeechBankStrCompare) the g_dword_1DD3060 ("PauseLite")
//      block, replaces the container's current +0x20 entry -- when that
//      entry is live and its +12 flag is set, its {value, +0x24 ref} node is
//      pushed onto the *(entry+4) head list first (NuiNodeListPushFront) and
//      its vftable slot 2 runs -- and the *(entry+0x18) head block's first
//      node (double deref) becomes the insertion point;
//    * no match: the *(entry+0x18) slot itself is the insertion point;
//    * the {object, node} pair is pushed onto the *(entry+4) head list
//      (NuiNodeListPushFront -- the node's refcount bumps to 2);
//    * the caller's node is released: InterlockedDecrement; at zero the
//      node's release hook runs (NuiBoxNodeRelease -- the box's releasing
//      dtor with free-it 1, which frees the box) and the node is LHFree'd.
//  Returns the node pointer (or the decrement result on the zero-count path;
//  every caller ignores it).  [NOT byte-identical] placement-dependent (the
//  relative E8 calls, the vt[10] / vt[2] dispatches, the Interlocked-
//  Decrement IAT slot and the high-VA g_dword_1DD3060).  The original re-
//  reads vt[10] per comparison; the constant type is cached instead
//  (observationally identical).
static volatile LONG *NuiBoxAttach(char *entry, char *obj, int *node)
{
    int type = (*(int (__thiscall **)(char *))(*(char **)obj + 0x28))(obj);
    if ((type != 6 && type != 7 && type != 8)
        || NuiBoxKeySearch_stub(entry, (F3SharedBuffer **)(obj + 4)) == 0)
    {
        int match = (type == 30);
        if (!match)
        {
            int *keyBlock = *(int **)(obj + 4);
            int *cur = g_dword_1DD3060;
            match = (keyBlock == cur)
                 || (keyBlock != 0 && cur != 0
                     && *(unsigned int *)(keyBlock + 4) == *(unsigned int *)(cur + 4)
                     && SpeechBankStrCompare(*(char **)keyBlock, *(char **)cur) == 0);
        }
        int *head = *(int **)(entry + 4);
        int *holder = *(int **)(entry + 0x18);
        int *insertAt;
        if (match)
        {
            int *current = *(int **)(entry + 0x20);
            if (current != 0 && *(unsigned char *)(current + 12) != 0)
            {
                NuiNodeListPushFront(*(int **)(entry + 4), (int *)*holder,
                                     (int **)(entry + 0x20));
                (*(int (__thiscall **)(int *))(*(int **)current + 0x08))(current);
            }
            insertAt = (int *)*holder;
        }
        else
            insertAt = holder;
        {
            int *pair[2];
            pair[0] = (int *)obj;
            pair[1] = node;
            NuiNodeListPushFront(head, insertAt, pair);
        }
    }
    volatile LONG *result = (volatile LONG *)node;
    if (node != 0)
    {
        result = (volatile LONG *)InterlockedDecrement((volatile LONG *)node);
        if (result == 0)
        {
            NuiBoxNodeRelease((void *)(int)node[2]);
            LHFree((void *)node);    // the original returns LHFree's eax (unspecified)
        }
    }
    return result;
}

//  AttachVideoQueryBox  (sub_BBD2F0, 0xBBD2F0 - 0xBBD2F8 + the 0xDA75E0 -
//  0xDA766D tail chunk)  -- the +0x130 video-query-box build (the caller
//  CGuiFrameUpdate's +0x120 countdown block): the 8-byte entry is the
//  `add ecx, 4; jmp` thunk over the 0xDA75E0 body -- ECX = the GUI
//  sub-object's +0x34 box-container host (the entry is host+4), the stack
//  args are the "VideoQueryBox" key slot, the wide text slot (the
//  BankStringForId(dword_1DC2578) result), the deadline double (the
//  GetEngineTime + dbl_1C9D838 value stored at this+0x130) and the wide
//  owner slot (the BankStringForId(dword_1DC257C) result).  LHAlloc(64) a
//  NUI::CQueryBoxWithCountdownTimer, run VideoQueryBoxCtor over it, wrap it
//  in the 12-byte {refcount 1, NuiBoxNodeRelease, object} node and hand the
//  pair to NuiBoxAttach (the alloc-failure paths attach the null object /
//  null node like the original -- the null-object path dereferences the
//  null vftable there too).  Returns NuiBoxAttach's result.
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  high-VA globals).
static volatile LONG *AttachVideoQueryBox(char *boxHost, F3SharedBuffer **keySlot,
                                          F3SharedBuffer **textWide, double *deadline,
                                          F3SharedBuffer **ownerWide)
{
    char *entry = boxHost + 4;    // the thunk's `add ecx, 4`
    char *obj = 0;
    void *block = LHAlloc(64);
    if (block != 0)
        obj = (char *)VideoQueryBoxCtor((char *)block, keySlot, textWide, deadline, ownerWide);
    if (obj == 0)
        return NuiBoxAttach(entry, 0, 0);
    int *node = (int *)LHAlloc(12);
    if (node == 0)
        return NuiBoxAttach(entry, obj, 0);
    node[0] = 1;
    node[1] = (int)NuiBoxNodeRelease;
    node[2] = (int)obj;
    return NuiBoxAttach(entry, obj, node);
}

//  GuiIsWidescreen  (sub_18F1120, 0x18F1120 - 0x18F1131)  -- the widescreen
//  aspect-ratio gate: true when the current display resolution is wider than
//  14:9 (1.5555556).  [NOT byte-identical] refs the high-VA resolution globals
//  g_qword_20FC928 (0x020FC928 {w, h}); the 20 original callers are all
//  [remaining stubs], so this module-local clone is the only live user.
static int GuiIsWidescreen(void)
{
    return ((float)g_qword_20FC928[0] / (float)g_qword_20FC928[1]) > 1.5555556f;
}

//  sub_D9AC80  (0xD9AC80 - 0xD9ADxx)  -- the +0x24 contract-entry clear: walks
//  the [a1+4 .. a1+0x1C] iterator pair and zeroes the +0x28 / +0x24 fields of
//  every entry whose vt[4] type is 2.  [remaining stub]: the sub_8526C0
//  iterator advance is unimplemented, so the walk is skipped.
static void sub_D9AC80_stub(int a1)
{
    (void)a1;
}

//  The widescreen display-mode slot / key globals, set at init by
//  sub_1A63CF0 / sub_1A63D30 / sub_1A63E30 / sub_1A63E50 / sub_1A63E70 (all
//  [remaining stubs], so these keep their init-time values here).  The two
//  "GUI:SetToDisplay..." method slots, their paired "setWidescreenMode" /
//  "setWidescreenModeOff" name keys, and the "UIContract" name slot.
static F3SharedBuffer *g_dword_1DCA530 = 0;   // 0x01DCA530 "GUI:SetToDisplayNotInWidescreen()"
static F3SharedBuffer *g_dword_1DCA52C = 0;   // 0x01DCA52C "GUI:SetToDisplayInWidescreen()"
static F3SharedBuffer *g_dword_1DCA534 = 0;   // 0x01DCA534 "UIContract"
static int g_dword_1DCA51C = 249394539;       // 0x01DCA51C hash("setWidescreenModeOff") & 0x7FFFFFFF
static int g_dword_1DCA518 = 119707620;       // 0x01DCA518 hash("setWidescreenMode") & 0x7FFFFFFF

//  forward declarations (defined below in this module)
static int sub_10146D0_stub(void *a1, int a2);
static int sub_10152C0(int a1);
static int sub_1015300_stub(F3SharedBuffer *slot, int prefix, int ownerId);

//  GuiSetDisplayMode  (sub_849E30, 0x849E30 - 0x849F58)  -- the +0x1C GUI
//  display-mode / UI-contract publish (thiscall, a2 = the force flag):
//    * picks the "GUI:SetToDisplayInWidescreen()" / "...NotInWidescreen()"
//      method slot (GuiIsWidescreen) and its paired key, and publishes it on
//      *this through sub_10146D0 (the named-method invoke);
//    * resolves the "UIContract" name (sub_10152C0 + sub_1015300) and sends it
//      through the object's vt[6] (the contract send);
//    * repeats the publish + contract send on the CGui +0x44 paired object;
//    * and -- when a2 -- runs the pause-debug-sub +0x24 vector capacity guard
//      over sub_D9AC80.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  RefSharedSlot / CopySharedSlot / sub_10146D0 / sub_10152C0 / sub_1015300 /
//  the vt[6] dispatches / sub_D9AC80, the __security_cookie prologue, and the
//  high-VA display-mode slot globals).
static int GuiSetDisplayMode(int **obj, int a2)
{
    F3SharedBuffer *slot;
    RefSharedSlot(&slot, &g_dword_1DCA530);
    int key = g_dword_1DCA51C;
    if (GuiIsWidescreen())
    {
        CopySharedSlot(&slot, &g_dword_1DCA52C);
        key = g_dword_1DCA518;
    }

    int *first = *obj;
    sub_10146D0_stub(&slot, (int)first);

    //  the first object: resolve its UIContract and send it through vt[6]
    {
        int attrNode = sub_10152C0((int)first);
        F3SharedBuffer *nameSlot;
        RefSharedSlot(&nameSlot, &g_dword_1DCA534);
        int resolved = sub_1015300_stub(nameSlot, attrNode, (int)first);
        (*(void (__thiscall **)(int, int, int))(*(DWORD *)first + 24))((int)first, key, resolved);
    }

    //  the CGui +0x44 paired object: the same publish + contract send
    int **pair = *(int ***)(GetCGuiThisObject() + 0x44);
    int *second = *pair;
    if (second != 0)
    {
        sub_10146D0_stub(&slot, (int)second);
        int attrNode = sub_10152C0((int)second);
        F3SharedBuffer *nameSlot;
        RefSharedSlot(&nameSlot, &g_dword_1DCA534);
        int resolved = sub_1015300_stub(nameSlot, attrNode, (int)second);
        (*(void (__thiscall **)(int, int, int))(*(DWORD *)second + 24))((int)second, key, resolved);
    }

    if (a2 != 0)
    {
        int vec = *(int *)(GetCGuiPauseDebugSub() + 0x24);
        unsigned count = (unsigned)((*(int *)(vec + 0x30) - *(int *)(vec + 0x2C)) >> 2);
        if (count <= 5)
            F3InvalidParam();
        sub_D9AC80_stub(*(int *)(*(int *)(vec + 0x2C) + 0x14));
    }

    return (int)ReleaseSharedSlot(&slot);
}

//  EngineNetSaveGame  (sub_61A2D0, 0x61A2D0 - 0x61A2D7) -- the engine's
//  +0xA8 slot getter (the PDB names it Concurrency::details::
//  SchedulerProxy::GetNumBorrowedCores, but the slot holds the 0x2E0-byte
//  CNetSaveGame object RunFrontEnd's 0x61D3D0 LHAlloc + CNetSaveGameCtor
//  constructs and stores at [engine + 0xA8]; ~100 call sites, the receiver
//  is GetGameEngine()).  [NOT byte-identical] the project keeps the trivial
//  getters as plain C++ (the same convention as NetManagerSlot10).
static int EngineNetSaveGame(int engine)
{
    return (int)*(DWORD *)(engine + 0xA8);
}

//  CoreNetSaveGame  (sub_673BD0, 0x673BD0 - 0x673BD8) -- the VM-core thunk:
//  `mov ecx,[ecx+8]; jmp EngineNetSaveGame` -- the engine (the VM core's +8
//  slot) CNetSaveGame.  [NOT byte-identical] placement-dependent (the
//  relative E8 / jmp thunk shape).
static int CoreNetSaveGame(int core)
{
    return EngineNetSaveGame(*(int *)(core + 8));
}

//  EngineSlot28  (sub_61A240, 0x61A240 - 0x61A244) -- thiscall: *(this +
//  0x28).  The engine's +0x28 lock-guarded-flag holder: the object whose +8
//  critical section / +4 flag LockGuardedFlag reads (sub_753010 calls it
//  over GetGameEngine(); PauseDebugSubUpdate and NetSaveGameBusyRelease feed
//  it LockGuardedFlag over *(core + 8)).  [NOT byte-identical] the project
//  keeps the trivial getters as plain C++.
static int EngineSlot28(int obj)
{
    return (int)*(DWORD *)(obj + 0x28);
}

//  sub_753010  (0x753010 - 0x7533AA)  -- the CNetSaveGame publish step
//  (thiscall + retn 14h; a2..a6): the GameEngine+0x148 critical-section
//  guard, the +0x2B7 / +0x2B8 gates, the dword_1DBD020 game-state gate
//  ((dword_1DBD020 - 22) <= 6 bails), the NetManagerHeld paused-state send
//  (sub_755420 / SendPausedState / sub_7325F0), and the
//  CNetReceivedSaveGamePacket user-match build / send chain (sub_752F40 /
//  sub_747ED0 / sub_751CB0 / sub_7487E0 / sub_74A1F0 / sub_7521F0 /
//  sub_751DC0 / sub_BBE760 / sub_75EA90 / sub_673CB0 / sub_752E80 / the
//  sub_749A00 tail).  [remaining stub]: the deep chain is unimplemented;
//  returns 0.
static int sub_753010_stub(int self, int a2, int a3, int a4, int a5, int a6)
{
    (void)self; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return 0;
}

//  NetSaveGameBusyRelease  (sub_7536B0, 0x7536B0 - 0x753795)  -- the
//  CNetSaveGame +0x2B0 busy-flag set / release step (thiscall + retn 8;
//  a2 = the arm flag, a3 = the force-pending flag stored at +0x2B1):
//    * a2 != 0: set the +0x2B0 busy flag, return a3;
//    * a2 == 0: clear +0x2B0, and when +0x2B1 is set OR the current core
//      value (CGuiMaybeCoreValue) has passed the +0x158 last-publish stamp
//      plus the ceil(dbl_1C94068 * 5.0) frame grace (sub_673C70 * dbl_1AF5D48
//      (5.0), the __ftol2_sse truncate) -- cache the engine lock state
//      (LockGuardedFlag(EngineSlot28(engine))) into +0x2B6, run the
//      sub_753010 publish (its a5 = the cached lock state, gated to 0 by the
//      NetManagerSlot10(GetNetManager()) session object's +0x41 byte, the
//      sub_6743D0 close gate, and a clear byte_1DBD018), and re-stamp
//      +0x158 with the fresh CGuiMaybeCoreValue; then clear +0x2B1.
//      Returns a3 (or the fresh stamp on the publish path).
//  Called with (obj, 0, 1) from the CGuiFrameUpdate +0x11C countdown tail,
//  sub_753DD0 (the save-request packet handler), sub_753EC0 (the per-frame
//  CNetSaveGame step, force = +0x2B1), StartPVPGame, and the
//  sub_C20190 / sub_C21460 / sub_C21990 / sub_C21E20 / sub_CC8390 / sub_D85190
//  (1, 1) arm sites; sub_7543C0 arms +0x2B0 / +0x2B1 directly on save
//  completion.  [NOT byte-identical] placement-dependent (the relative E8
//  calls to ceil / __ftol2_sse / CoreNetSaveGame / CGuiMaybeCoreValue /
//  LockGuardedFlag / sub_6743D0 / sub_753010_stub and the high-VA
//  g_dbl_1C94068 / g_byte_1DBD018 globals).  IDA renamed sub_7536B0 ->
//  NetSaveGameBusyRelease / sub_673BD0 -> CoreNetSaveGame /
//  sub_61A2D0 -> EngineNetSaveGame / sub_61A240 -> EngineSlot28.
static int NetSaveGameBusyRelease(char *obj, int a2, int a3)
{
    *(BYTE *)(obj + 0x2B1) = (BYTE)a3;          // the +0x2B1 force-pending flag
    int result = a3;
    if (a2 != 0)
    {
        *(BYTE *)(obj + 0x2B0) = 1;             // the +0x2B0 busy flag
    }
    else
    {
        *(BYTE *)(obj + 0x2B0) = 0;
        int grace = (int)ceil(g_dbl_1C94068 * 5.0);
        if (*(BYTE *)(obj + 0x2B1) != 0
            || CGuiMaybeCoreValue() > grace + *(int *)(obj + 0x158))
        {
            int core = KoreGetVMCore();
            int locked = (char)LockGuardedFlag(EngineSlot28(*(int *)(core + 8)));
            *(BYTE *)(obj + 0x2B6) = (BYTE)locked;
            int publish = 1;
            int session = NetManagerSlot10(GetNetManager());
            if (*(BYTE *)(sub_6835B0(session) + 5) != 0
                || sub_6743D0(KoreGetVMCore()) != 0
                || g_byte_1DBD018 == 0)
                publish = 0;
            (void)sub_753010_stub((int)obj, 1, 0, 0, publish, 0);
            result = CGuiMaybeCoreValue();
            *(int *)(obj + 0x158) = result;
        }
        *(BYTE *)(obj + 0x2B1) = 0;
    }
    return result;
}

//  CGuiSlotContainerFlush  forward declaration (sub_6AF270 -- the +0x74
//  slot-container walk-and-clear; implemented with the slot-node cluster
//  below the slot functions).
static DWORD *CGuiSlotContainerFlush(char *o);

//  Forward declarations for the owner-attribute publish cluster defined
//  below in this module (the sub_10152C0 resolve / sub_10146F0 publish /
//  sub_10147B0 check trio) -- PauseDebugAttrReset below runs over them.
static int sub_10152C0(int a1);
static void sub_10146F0(int a1, int a2, int a3);
static int sub_10147B0_stub(int a1, int a2);

//  sub_19D1570  (0x19D1570 - 0x19D186A)  -- the wait/poll follow step;
//  [remaining stub] (the luavm.cpp copy is also a documented no-op; the
//  deep chain sub_19C0400 / sub_19D1140 / sub_19C0660 / dword_20B6BB8 is
//  unimplemented in this build).
static int sub_19D1570_stub(int a1)
{
    (void)a1;
    return 0;
}

//  sub_19E1D20  (0x19E1D20)  -- the wait/poll follow forward: the double
//  (GetEngineTime) is discarded and the call reduces to sub_19D1570(a3).
//  [NOT byte-identical] placement-dependent (the relative E8 call).
static int sub_19E1D20_stub(double a1, int a3)
{
    (void)a1;
    return sub_19D1570_stub(a3);
}

//  ScreenSlotReset  (sub_D9AEE0, 0xD9AEE0 - 0xD9AFAF)  -- the menu-screen
//  slot reset (thiscall + `retn 4`: the slot in ECX, the screen id on the
//  stack): slot[0] = 0, slot[2] = the screen id, and slot[5..8] the default
//  slot values (dword_1DD48D8 / dword_1DD48DC / dword_1D174F0 /
//  dword_1D174F4 = -1 / -1 / 0x400 / 0x200 -- read-only in the original).
//  Returns the screen id.  The other four call sites (the 0x7328xx /
//  0x733xxx cluster) keep the original call.  [NOT byte-identical]
//  placement-dependent (the high-VA global loads).
static int ScreenSlotReset(DWORD *obj, int screenId)
{
    obj[0] = 0;
    obj[2] = (DWORD)screenId;
    obj[5] = (DWORD)-1;      // dword_1DD48D8 (0x1DD48D8)
    obj[6] = (DWORD)-1;      // dword_1DD48DC (0x1DD48DC)
    obj[7] = 0x400;          // dword_1D174F0 (0x1D174F0)
    obj[8] = 0x200;          // dword_1D174F4 (0x1D174F4)
    return screenId;
}

//  PauseDebugAttrReset  (sub_849720, 0x849720 - 0x849772)  -- the
//  pause-debug sub's owner-attribute reset (the original is a stdcall
//  `retn 4`; 22 call sites, this is the first): read the +0x1C sub-object's
//  owner (pd[0]), resolve its attribute (sub_10152C0) and check it
//  (sub_10147B0); when the check does not return 1 -- or the force flag is
//  set -- re-read / re-resolve and re-publish with mode 1 (sub_10146F0).
//  [NOT byte-identical] placement-dependent (the relative E8 calls).
static void PauseDebugAttrReset(int force)
{
    int owner = *(int *)GetCGuiPauseDebugSub();
    int resolved = sub_10152C0(owner);
    if (sub_10147B0_stub(resolved, owner) != 1 || force != 0)
    {
        owner = *(int *)GetCGuiPauseDebugSub();
        resolved = sub_10152C0(owner);
        sub_10146F0(resolved, owner, 1);
    }
}

//  CloseCountdownUpdate  (sub_C0F9C0, 0xC0F9C0 - 0xC0FA85)  -- the
//  per-frame countdown step of the CGUI +0x3C close-transition manager
//  (thiscall: the +0x3C object in ECX; the sole caller is
//  CGuiFrameUpdate's VMState release-gate path).
//
//  Object layout: +0 the countdown counter, +4 the previous-frame "closing"
//  flag (flag4), +5 the current "closing" flag (flag5), +0x24 the
//  menu-screen id.  Siblings (same object, unnamed): sub_C0F930 arms the
//  close (flag5 = 1, counter = dword_1D01E6C = 3); sub_C0FA90 cancels it
//  (when flag4: the attr reset, then flag5 = 0, counter = dword_1D01E60 = 4);
//  sub_C0F970 / sub_C0F980 / sub_C0F9A0 are the counter/flag predicates.
//
//  Faithful structure:
//    * counter <= 0 and flag4: release the CGUI +0x40 handle
//      (CGuiMaybeReleaseHandle) -- the closed-and-settled teardown.
//    * counter > 0: decrement; while not closing (flag5 == 0):
//        - counter == 3 (dword_1D01E64): when byte [[CGUI+8+0x10]+0x24]
//          is clear, ScreenSlotReset([CGUI+8+0x38], the current screen id)
//          and set the screen id to 2.
//        - counter == 2 (dword_1D01E68): sub_19E1D20(GetEngineTime(), 1)
//          (the wait/poll follow); when [[CGUI+0x40]+8] is set, counter++
//          -- the hold: the counter stays at 2 while that slot is busy.
//    * counter == 1 (dword_1D01E74): when closing (flag5),
//      PauseDebugAttrReset(0) over the pause-debug sub; then flag4 = flag5.
//  Returns the (possibly re-incremented) counter.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to the
//  CGuiMaybeReleaseHandle / ScreenSlotReset / sub_19E1D20 /
//  PauseDebugAttrReset chain and the high-VA global loads).
static int CloseCountdownUpdate(DWORD obj)
{
    char *o = (char *)obj;

    //  the settled-teardown release: counter <= 0 with the previous-frame
    //  closing flag set releases the CGUI +0x40 handle (the original's
    //  dead eax+8 load is preserved as the dropped GetCGuiThisObject call).
    if (*(int *)o <= 0 && *(BYTE *)(o + 4) != 0)
    {
        DWORD gto = GetCGuiThisObject();
        (void)GetCGuiThisObject();               // the original's dead eax+8 load
        CGuiMaybeReleaseHandle(*(DWORD *)(gto + 0x40));
    }

    int counter = *(int *)o;
    if (counter > 0)
    {
        counter--;
        *(int *)o = counter;

        BYTE closing = *(BYTE *)(o + 5);
        if (closing == 0)
        {
            if (counter == 3)                    // dword_1D01E64
            {
                DWORD gto = GetCGuiThisObject();
                DWORD gate = *(DWORD *)(gto + 8 + 0x10);
                if (*(BYTE *)(gate + 0x24) == 0)
                {
                    DWORD gto2 = GetCGuiThisObject();
                    (void)ScreenSlotReset((DWORD *)(*(DWORD *)(gto2 + 8 + 0x38)),
                                          *(int *)(o + 0x24));
                    *(int *)(o + 0x24) = 2;
                }
            }
            else if (counter == 2)               // dword_1D01E68
            {
                (void)sub_19E1D20_stub(GetEngineTime(), 1);
                DWORD gto3 = GetCGuiThisObject();
                if (*(DWORD *)(*(DWORD *)(gto3 + 0x40) + 8) != 0)
                {
                    counter++;                   // the hold: inc [esi] in the original
                    *(int *)o = counter;
                }
            }
        }

        if (counter == 1)                        // dword_1D01E74
        {
            if (*(BYTE *)(o + 5) != 0)
            {
                (void)GetCGuiPauseDebugSub();    // the original's dead ecx load
                PauseDebugAttrReset(0);
            }
            *(BYTE *)(o + 4) = *(BYTE *)(o + 5);
        }
    }
    return counter;
}

//  GuiRootSlotFrameNoop  (nullsub_3626, 0xD9B600 - 0xD9B601) -- the empty
//  per-frame step of the CGUI +0x20 slot-root sub-object.  thiscall: the
//  sub-object in ECX, no stack args, no result (EAX is whatever the caller
//  left in it); the body is the original's single `retn` byte.
//
//  The +0x20 sub-object is the 64-byte shared-slot container that
//  sub_B9C760's CGUI+8 sub-object chain builds with sub_D9B6A0 (LHAlloc(64);
//  SetSharedSlot "Root" at +0x00 and an empty slot at +0x04, the +0x08
//  counter / +0x0C flag, and the two self-referencing 4-byte container boxes
//  at +0x10 / +0x28 -- the F3SlotBlockCtor "owner box" empty-container
//  idiom).  It installs no vtable (no image data reference points at any of
//  its members), so this and its sibling nullsub_3625 (0xD9B5F0 -- the
//  CGuiTick tail step over the very same object, still a [remaining stub])
//  are direct calls to plain non-virtual members, not vtable slots.
//
//  Both call sites are CGuiFrameUpdate's ReleaseGateByte tails, immediately
//  before CGuiSlotContainerFlush walks the +0x74 container.
//
//  [BYTE-IDENTICAL] no calls / no absolute refs / no high-VA globals -- the
//  body is the original's exact instruction sequence (retn), emitted as naked
//  asm so it matches the original 1 byte exactly.  The C++ call sites reach
//  the ECX-argument method through the GuiRootSlotFrameNoopFn cast.
//  IDA: nullsub_3626 -> GuiRootSlotFrameNoop.
typedef void (__thiscall *GuiRootSlotFrameNoopFn)(void *);
static __declspec(naked) void GuiRootSlotFrameNoop(void)
{
    __asm
    {
        retn
    }
}

//  nullsub_3628  (0x3628)  -- a dead-code no-op; [remaining stub].
static void nullsub_3628_stub(DWORD obj)
{
    (void)obj;
}

// ================================================================
//  FlagWordGate (sub_AA1510) cluster -- the VM script-object flag-entry
//  gate and the keyed entry map it resolves through.
//
//  The VM sub-object (sub_658E80(VmCoreSlot1C(KoreGetVMCore())), or any
//  script object's +4 sub-object) carries the flag word at +0 and an
//  8-byte-keyed entry map at +0xA4.  FlagWordGate resolves the query
//  object (null / unflagged queries fall through to the sub-object
//  itself) and tests the mask against the resolved entry's +0 flag
//  word.  The map is the MSVC-style red-black tree over 0x20-byte
//  nodes {left +0, right +8, key +0xC (8 bytes, word 0 dominating),
//  entry payload +0x14, +0x18 link word, sentinel flag +0xB9}, with
//  the tree header at container +0x18 (root at header +4) and the
//  chain head at container +0.
// ================================================================

//  EntryKeyLess  (0x77DCD0 - 0x77DD09)  -- the 8-byte entry-key
//  comparison (thiscall in the original: the left key in ECX, the right
//  key on the stack): 1 when a[0] < b[0], or a[0] == b[0] and
//  a[1] < b[1] -- word 0 dominates the ordering.  Shared by ~30 tree
//  walks across the engine; only this cluster needs it here.  [NOT
//  byte-identical] placement-dependent.
static int EntryKeyLess(int *a, int *b)
{
    if ((unsigned)a[0] < (unsigned)b[0])
        return 1;
    if ((unsigned)a[0] > (unsigned)b[0])
        return 0;
    return (unsigned)a[1] < (unsigned)b[1];
}

//  EntryTreeLowerBound  (sub_AA7D60, 0xAA7D60 - 0xAA7DA7)  -- the MSVC
//  _Rb_tree lower-bound descent over the entry map: starting at the
//  root (*(container + 0x18) + 4), while the node is internal
//  (node + 0xB9 sentinel flag clear) it descends right when the node
//  key is < the query key and otherwise records the node as the last
//  hit and descends left; returns the last recorded node (the first
//  node whose key is >= the query key) or the header sentinel when no
//  node qualifies.  [NOT byte-identical] placement-dependent (the
//  relative E8 calls + the push esi/edi/ebx prologue).
static int *EntryTreeLowerBound(int *container, int *query)
{
    int *header = *(int **)(container + 0x18);
    int *node = *(int **)(header + 4);
    int *last = header;
    while (*(unsigned char *)(node + 0xB9) == 0)
    {
        if (EntryKeyLess(node + 3, query))
            node = *(int **)(node + 8);    // node key < query -> right
        else
        {
            last = node;
            node = *(int **)node;          // node key >= query -> left
        }
    }
    return last;
}

//  EntryTreeFindExact  (sub_AA97E0, 0xAA97E0 - 0xAA987A)  -- the
//  exact-key find over the entry map: runs the lower-bound descent and,
//  when the landed node is the header sentinel or its key is strictly
//  greater than the query key, reports a miss by writing
//  {container[0], container[0x18]} to the out pair; on an exact hit it
//  writes {container[0], node}.  The container null / empty-head traps
//  are the original's _Stl_checked __invalid_parameter_noinfo calls
//  (plus its dead `cmp first, first` re-test).  [NOT byte-identical]
//  placement-dependent (the relative E8 calls + the __security_cookie
//  prologue).
static int **EntryTreeFindExact(int **out, int *container, int *key)
{
    int *node = EntryTreeLowerBound(container, key);
    if (container == 0)
        F3InvalidParam();
    int *first = *(int **)container;
    int *sentinel = *(int **)(container + 0x18);
    if (first == 0)
        F3InvalidParam();
    //  (the original re-tests `first != first` here -- a dead trap)
    if (node == sentinel || EntryKeyLess(key, node + 3))
    {
        out[0] = first;
        out[1] = sentinel;
    }
    else
    {
        out[0] = first;
        out[1] = node;
    }
    return out;
}

//  FlagEntryResolve  (sub_AA1140, 0xAA1140 - 0xAA11DC)  -- the flag-entry
//  resolver: when the query object is null or its +0xAC flag byte lacks
//  bit 1, the sub-object itself is the entry (the original's early-out);
//  otherwise it runs the exact find over the +0xA4 entry map with the
//  query's +0x18 8-byte key, revalidates the returned pair against the
//  map head / sentinel (the _Stl_checked __invalid_parameter_noinfo
//  traps) and returns the found node's +0x14 entry payload -- or the
//  sub-object again on a miss.  [NOT byte-identical] placement-dependent
//  (the relative E8 calls + the __security_cookie prologue).
static int *FlagEntryResolve(int *obj, int *query)
{
    if (query == 0 || (*(unsigned char *)(query + 0xAC) & 2) == 0)
        return obj;
    int *container = obj + 0x29;           // +0xA4
    int *out[2];
    EntryTreeFindExact(out, container, query + 6);    // +0x18
    int *first = out[0];
    int *sentinel = *(int **)(container + 0x18);
    if (first == 0)
        F3InvalidParam();
    if (first != *(int **)container)
        F3InvalidParam();
    int *second = out[1];
    if (second == sentinel)
        return obj;                        // miss -> the sub-object
    if (first != 0)
    {
        int *node = *(int **)first;
        if (second == *(int **)(node + 0x18))
            F3InvalidParam();
    }
    else
        F3InvalidParam();
    return second + 5;                     // +0x14 entry payload
}

//  FlagWordGate  (sub_AA1510, 0xAA1510 - 0xAA152D)  -- the flag-word
//  gate; the original is a thiscall + `retn 8` hybrid (the sub-object in
//  ECX, the query object and the mask on the stack):
//  `return (*(DWORD *)sub_AA1140(*(this + 4), query) & mask) != 0`.
//  With a null / unflagged query the gate reads the sub-object's own +0
//  flag word (the (0, 0x8000000) "VM flag word" call sites); with a
//  flagged query object it reads the resolved entry's flag word instead
//  (the (entity, 4) / (o, 0x40404) call sites).  [NOT byte-identical]
//  placement-dependent (the relative E8 call).
static int FlagWordGate(int obj, int query, int mask)
{
    int *entry = FlagEntryResolve((int *)(*(int *)(obj + 4)), (int *)query);
    return (*(unsigned int *)entry & (unsigned int)mask) != 0;
}

//  PausePairCurrentEntryId  (sub_BBD4D0, 0xBBD4D0 - 0xBBD4E4)  -- the
//  pause-debug pair's first (+0x04) name-key container's current-entry-id
//  read (thiscall over the pair: ECX = the pair, one stack int* out-slot,
//  retn 4): stores sub_DA6210 over (pair + 4) into the out-slot and returns
//  1 when that entry id is valid (>= 0, i.e. != -1).  sub_BBD4F0 is the
//  identical read over the pair's second (+0x34) container.
//  [remaining stub]: sub_DA6210 is unimplemented (returns 0), so the
//  out-slot always reads 0 and the validity flag always reads true.
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  sub_DA6210_stub).
static int sub_DA6210_stub(int *obj);   // forward decl (defined below)
static int PausePairCurrentEntryId(int obj, int *outSlot)
{
    int v = sub_DA6210_stub((int *)((char *)obj + 4));
    *outSlot = v;
    return v != -1;
}

// ================================================================
//  The pause-debug pair's name-key registry (the [CGui+0x18]+0x34 object
//  the GUI input manager owns -- the same pair PauseDebugPairTick /
//  PauseDebugPairTick2 tick through their +0x04 / +0x34 sub-objects).
//
//  The pair holds two 0x30-byte name-keyed entry containers at +0x04 and
//  +0x34, plus an F3OptionMap at +0x68.
//
//  Container layout (0x30 bytes, inferred from sub_DA6320 / sub_DA6500 /
//  sub_DA60B0 / sub_DA6210 / PauseSubIsEmpty (sub_DA5D50) /
//  PauseSubHasCurrent (sub_DA5D90) / sub_DA5DA0):
//    +0x04  the self-linked cursor -- the walk traps
//           (__invalid_parameter_noinfo) unless *(c+4) still equals c+4 on
//           every iteration, i.e. the cursor word is never mutated
//    +0x18  the walk sentinel: *(c+0x18) points at it, the node chain
//           (node+0x00 = next) stops when a node equals it
//    +0x1C  the live-entry count (the unlink step decrements it)
//    +0x20  the "current" entry object -- a vtable'd record whose key block
//           sits at +0x04 (PauseSubHasCurrent tests it non-null, sub_DA6210
//           dispatches its vt[10] for the entry id, sub_DA5DA0 reads its
//           +0x0C byte, and the drop step releases it through vt[2])
//
//  Entry-list node layout: +0x00 next, +0x04 prev, +0x08 the key block
//  (an F3SharedBuffer *: +0x00 data / +0x04 length), +0x0C the refcounted
//  key record (its +0x04 is a free function and +0x08 the free argument).
// ================================================================

//  the key-block compare the whole container cluster repeats inline:
//  pointer equality, else equal lengths (F3SharedBuffer +0x04) and equal
//  payloads (SpeechBankStrCompare over the two +0x00 data pointers).
static int PauseSubKeyEqual(F3SharedBuffer *a, F3SharedBuffer *b)
{
    if (a == b)
        return 1;
    if (a == 0 || b == 0)
        return 0;
    if (a->length != b->length)
        return 0;
    return SpeechBankStrCompare(a->data, b->data) == 0;
}

//  the +0x0C key-record release the cluster repeats inline: drop the ref and,
//  at zero, run the record's own +0x04 free function over its +0x08 argument
//  and free the record itself.
static void PauseSubKeyRecordRelease(int rec)
{
    if (rec != 0)
    {
        volatile long *ref = (volatile long *)rec;
        if (InterlockedDecrement(ref) == 0)
        {
            ((void (__cdecl *)(int))*(int *)(rec + 4))(*(int *)(rec + 8));
            LHFree((void *)rec);
        }
    }
}

//  sub_C141D0  (0xC141D0, 166 B)  -- the global name table's
//  bucket touch for one FNV-1a hash (thiscall: ECX = the table at
//  [GetCGuiPauseDebugSub() + 0x4C], a2 = the hash).  When the table's
//  byte_1C8D68D enable flag is set it walks the table's +0x50 / +0x54
//  bucket span pushing each bucket's hash through sub_C13960, then runs the
//  +0x00 / +0x01 / +0x02 / +0x05 state fixups (the two stamp values
//  1140457472 / 1008981770 and the sub_C13410 / sub_C18060 chain).
//  [remaining stub]: the sub_C13C60 / sub_C13960 / sub_C13410 / sub_C18060
//  chain is unimplemented, so the table is left untouched.
static void NameTableBucketTouch(int table, int hash)
{
    (void)table;
    (void)hash;
}

//  sub_DA81F0  (0xDA81F0 - 0xDA8269)  -- the entry unlink (thiscall: ECX =
//  the container's +0x04 cursor, a2 = the 8-byte out pair, a3 = the same
//  cursor word, a4 = the node).  When the node is not the +0x18 sentinel it
//  splices the node out of the chain (prev->next = next; next->prev = prev),
//  releases the node's +0x0C key record, clears +0x08 / +0x0C, frees the
//  node and decrements the +0x1C count.  The out pair receives
//  { *(cursor), node->next } on both paths (node->next is read up front).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  InterlockedDecrement / LHFree and the __security_cookie prologue).
static int *PauseSubUnlinkEntry(int cursorObj, int *out, int headerObj, int node)
{
    (void)headerObj;

    char *c = (char *)cursorObj;             // the container's +0x04 cursor
    int next = *(int *)node;

    if (node != *(int *)(c + 0x14))          // the +0x18 walk sentinel
    {
        int prev = *(int *)(node + 4);
        *(int *)prev = next;                 // prev->next = next
        *(int *)(next + 4) = prev;           // next->prev = prev
        PauseSubKeyRecordRelease(*(int *)(node + 0x0C));
        *(int *)(node + 8) = 0;
        *(int *)(node + 0x0C) = 0;
        LHFree((void *)node);
        *(int *)(c + 0x18) = *(int *)(c + 0x18) - 1;      // --[container+0x1C]
    }

    out[0] = *(int *)c;
    out[1] = next;
    return out;
}

//  sub_DA6320  (0xDA6320 - 0xDA64F9)  -- drop the named entry from one
//  pause-debug sub container (thiscall: ECX = the container at the pair's
//  +0x04 / +0x34, a1 = the F3SharedBuffer ** key slot; retn 4).
//  Hashes the key's string FNV-1a (0x811C9DC5 / 0x01000193) and touches the
//  global name table's bucket for it, then:
//    - when the +0x20 "current" entry's +0x04 key matches, releases that
//      entry through its vt[2] and reports the drop;
//    - else walks the +0x18 sentinel chain (holding the node's +0x0C key
//      record across each compare) and unlinks the first matching node.
//  Returns 1 when an entry was dropped, 0 when neither held the key.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  GetSlotString / GetCGuiPauseDebugSub / NameTableBucketTouch /
//  PauseSubUnlinkEntry / InterlockedIncrement / LHFree plus the
//  __security_cookie prologue).
static int PauseDebugSubDropKey(int subObj, F3SharedBuffer **keySlot)
{
    char *c = (char *)subObj;
    int out;

    //  the inline FNV-1a hash of the key's string
    const char *s = GetSlotString(keySlot);
    DWORD hash = 0x811C9DC5u;
    for (; *s != 0; ++s)
    {
        hash *= 0x01000193u;
        hash ^= (unsigned char)*s;
    }

    //  the global name table's bucket touch for this hash
    NameTableBucketTouch(*(int *)(GetCGuiPauseDebugSub() + 0x4C), (int)hash);

    //  the +0x20 "current" entry: a vtable'd record with its key at +0x04
    int entry = *(int *)(c + 0x20);
    if (entry != 0 && PauseSubKeyEqual(*(F3SharedBuffer **)(entry + 4), *keySlot))
    {
        ((void (__thiscall *)(int))*(int *)(*(int *)entry + 8))((int)entry);
        return 1;
    }

    //  the +0x18 sentinel chain.  A null sentinel means the container was
    //  never built (the input manager's +0x34 pair is not constructed in this
    //  port); the original's ctor always leaves a valid sentinel here, so
    //  this reads as the empty container.
    int sentinel = *(int *)(c + 0x18);
    if (sentinel == 0)
        return 0;

    int cursor = *(int *)(c + 4);            // the self-linked cursor (ebx)
    int node = *(int *)sentinel;             // the first node

    for (;;)
    {
        if (cursor != *(int *)c)             // the original's cursor trap
            F3InvalidParam();
        if (node == sentinel)
            break;

        int rec = *(int *)(node + 0x0C);     // hold the key record
        if (rec != 0)
            InterlockedIncrement((volatile long *)rec);

        int matched = PauseSubKeyEqual((F3SharedBuffer *)*(int *)(node + 8), *keySlot);

        if (matched)
        {
            (void)PauseSubUnlinkEntry(cursor, &out, cursor, node);
            PauseSubKeyRecordRelease(rec);
            return 1;
        }

        PauseSubKeyRecordRelease(rec);
        node = *(int *)node;
    }
    return 0;
}

//  sub_4542A0  (0x4542A0 - 0x454408)  -- the F3OptionMap get-or-insert
//  (thiscall: ECX = the map, a2 = the 12-byte out { value, node, inserted },
//  a3 = the key slot; returns a2).  Descends the tree from the sentinel's
//  left child toward the key -- left while the slot key is null or sorts
//  strictly below the node key, right otherwise -- then either reports the
//  found node ({ map wrapper, node, 0 }) or builds a new node through the
//  insert cluster and reports ({ the new node's pair, node, 1 }).
//  [remaining stub]: the insert machinery (sub_455170) and the post-insert
//  re-validation (sub_458F90) are unimplemented, so the out triple is zeroed
//  and this returns 0 (the callers read that as "nothing inserted").
static int *OptionMapFindOrInsert(F3OptionMap *obj, int *out, F3SharedBuffer **keySlot)
{
    (void)obj;
    (void)keySlot;
    if (out != 0)
    {
        out[0] = 0;
        out[1] = 0;
        out[2] = 0;
    }
    return 0;
}

//  sub_BBDAE0  (0xBBDAE0 - 0xBBDB27)  -- the pause-debug pair's named-entry
//  drop / register (thiscall: ECX = the pair object, a1 = the
//  F3SharedBuffer ** key slot; retn 4).
//  Drops the key from both the +0x04 and the +0x34 sub container
//  (PauseDebugSubDropKey).  When neither sub held it, and the key slot's
//  block is non-null with a non-zero length, find-or-inserts the key into
//  the +0x68 option map (OptionMapFindOrInsert) and returns its result.
//  Returns 1 when a sub dropped the key; otherwise the map result (0 when
//  the key block or its length is null).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  PauseDebugSubDropKey / OptionMapFindOrInsert plus the
//  __security_cookie prologue).
static int PausePairDropOrRegister(int pairObj, F3SharedBuffer **keySlot)
{
    char *o = (char *)pairObj;
    int out[3];                 // the original's 12-byte out triple local
    int result;

    result = PauseDebugSubDropKey(*(int *)(o + 0x04), keySlot);
    if (result == 0)
    {
        result = PauseDebugSubDropKey(*(int *)(o + 0x34), keySlot);
        if (result == 0)
        {
            F3SharedBuffer *block = *keySlot;
            if (block != 0 && block->length != 0)
                //  the original returns the out triple's address (always
                //  non-null); the stub reports "nothing inserted" as 0
                result = (int)OptionMapFindOrInsert((F3OptionMap *)(o + 0x68), out, keySlot);
        }
    }
    return result;
}

//  sub_10D6160  (0x10D6160 - 0x10D636D)  -- the persistent GUI render-target
//  sprite entry update (thiscall + `retn 8`: the entry in ECX, a2 = the slot
//  index and a3 = a float on the stack).  When the entry's +0 byte is set it
//  builds the "Art\GUI\Persistant\target" / "...targetA" / "...targetB" texture
//  name (the +0x20 slot picks the letter, and the lettered variants carry a
//  PI/4 rotation), resolves the resolution, lays out the
//  NEngineInterface::CEnginePrimitive2DSprite descriptor (the entry's +8..+0x17
//  words, the x/y pair +/- 12, the rotation) and creates / refreshes the sprite
//  handle at entry + 0x24 + 4 * a2 through the VM core's vt[5] /
//  KoreFinishMistInstance chain (a2's slot) or sub_19E25C0, then commits the
//  record.  When the entry is dead it releases the sprite handle (vt[?]) and
//  zeroes the +0x28 float.  [remaining stub] -- the deep sprite / record chain
//  is unimplemented, so the entry keeps its handle and the refresh is a no-op.
static void sub_10D6160_stub(int entry, int slotIndex, float angle)
{
    (void)entry; (void)slotIndex; (void)angle;
}

//  sub_10A9EA0  (0x10A9EA0 - 0x10A9F92)  -- the node's child update (thiscall
//  + `retn 4`: the node in ECX, the frame-time float on the stack).  Walks the
//  node's +0x1C sub-object's {cur, end} element range (the node's +0x18 /
//  +0x1C slots) with the _Stl_checked iterator validation and dispatches
//  vt[4] over every element.  [remaining stub] -- unimplemented, so the
//  children are not ticked in this build.
static void sub_10A9EA0_stub(int node, float dt)
{
    (void)node; (void)dt;
}

//  sub_1015190  (0x1015190 - 0x1015213)  -- the SimValue number write with the
//  scale flag (cdecl: the attribute object, the owner object, and an int flag;
//  the other callers push 0 / 1).  Reads the current value (sub_1014630) and,
//  when its low byte differs from the flag and both objects are live, reads the
//  raw value (sub_1014440), scales it by 1024 (flag set) or 1/1024 (flag clear)
//  against the dword_1D37A1C bound, and writes it through sub_10143B0.
//  [remaining stub] -- unimplemented.
static int sub_1015190_stub(int attrObj, int ownerId, int flag)
{
    (void)attrObj; (void)ownerId; (void)flag;
    return 0;
}

//  GuiPersistentTargetRefresh  (sub_10D63F0, 0x10D63F0 - 0x10D643B) -- the
//  persistent GUI render-target sprite refresh over the CGUI +0x1C sub-object's
//  +0x3C holder: two iterations (i = 0, 0x30) over the two 2-entry arrays at
//  holder + 0x08 and holder + 0x1C, and for every entry runs the entry update
//  (sub_10D6160, [remaining stub]) with slot 0 / angle 0.0f and then bumps the
//  entry's +0x28 counter by one.  thiscall (the holder in ECX).  Called only
//  from GuiSubManagerTick.  [NOT byte-identical] placement-dependent (the two
//  relative E8 calls + the push ebx/ebp/esi/edi prologue).
static void GuiPersistentTargetRefresh(int holder)
{
    int i;
    for (i = 0; i < 96; i += 48)
    {
        int first = *(int *)(holder + 0x08) + i;
        sub_10D6160_stub(first, 0, 0.0f);
        *(int *)(first + 0x28) += 1;

        int second = *(int *)(holder + 0x1C) + i;
        sub_10D6160_stub(second, 0, 0.0f);
        *(int *)(second + 0x28) += 1;
    }
}

//  GuiNodeListTimeTick  (sub_8513A0, 0x8513A0 - 0x8514A0) -- the +0x24 node
//  list's time-driven tick (thiscall + `retn 4`: the +0x24 sub-object in ECX,
//  the frame-time float on the stack).  Runs only when the object's +0x1C byte
//  is clear AND its +0x1D byte is set:
//    (1) publishes the +0x1E byte into element[2] of the 8-byte-element vector
//        at +0x10..+0x14 (the F3InvalidParam range guard is the original's
//        `size() > 2` _STL_VERIFY over the element[2] access), and when it
//        differs from the element's +0x14 flag byte, stores it and pushes it as
//        the scale flag of the SimValue number write (sub_1015190) over the
//        element's +0x10 attribute object and the owner's +0x1C sub-object;
//    (2) walks the 4-byte-element node list at +0x2C..+0x30 and ticks every
//        node's +0 first word through sub_10A9EA0 with the frame time.
//  The original re-validates its _Stl_checked iterators on every step (the +0x20
//  anchor and the anchor node's +0x10 bound must stay put); that validation is
//  documented here rather than reproduced, and only the leading list guard is
//  kept.  [NOT byte-identical] placement-dependent (the three relative E8 calls
//  + the push esi/edi/ebp/ebx prologue).  Returns the tail call's result.
static int GuiNodeListTimeTick(int obj, float dt)
{
    if (*(BYTE *)(obj + 0x1C) != 0 || *(BYTE *)(obj + 0x1D) == 0)
        return 0;

    //  the owner's +0x1C sub-object (the SimValue owner; the original loads it
    //  before the first range check).
    int ownerSub = *(int *)(*(int *)(*(int *)obj + 0x1C));

    int begin = *(int *)(obj + 0x10);
    int end = *(int *)(obj + 0x14);
    if ((unsigned int)((end - begin) >> 3) <= 2)
        F3InvalidParam();                       // the vector must hold > 2 elements

    if (*(BYTE *)(obj + 0x1E) != *(BYTE *)(begin + 0x14))
    {
        *(BYTE *)(begin + 0x14) = *(BYTE *)(obj + 0x1E);
        if ((unsigned int)((*(int *)(obj + 0x14) - begin) >> 3) <= 2)
            F3InvalidParam();
        sub_1015190_stub(*(int *)(begin + 0x10), ownerSub, (int)*(BYTE *)(obj + 0x1E));
    }

    int cur = *(int *)(obj + 0x2C);
    int last = *(int *)(obj + 0x30);
    if (cur > last)
        F3InvalidParam();
    while (cur != last)
    {
        sub_10A9EA0_stub(*(int *)cur, dt);
        cur += 4;
    }
    return 0;
}

//  GuiSubManagerTick  (sub_849900, 0x849900 - 0x84994D) -- the CGUI +0x1C
//  sub-manager's per-frame tick (thiscall + `retn 4`: the sub-object in ECX,
//  the frame-time float on the stack).  Called from CGuiFrameUpdate's
//  FrameNetManagerSend tail (the three +0x1C branches) with sub_6ACB40's engine
//  time, right after PauseDebugSubUpdate -- but unlike that method it has no
//  +4 enable-byte gate:
//    (1) unless the VM is live AND the VM flag word's 0x8000000 bit is set
//        (the sub_AA1510(sub_658E80(VmCoreSlot1C(KoreGetVMCore())), 0,
//        0x8000000) gate), refreshes the persistent GUI render-target sprites
//        over the +0x3C holder (GuiPersistentTargetRefresh);
//    (2) always runs the +0x24 node list's time-driven tick
//        (GuiNodeListTimeTick) and returns its result.
//  [NOT byte-identical] placement-dependent (the relative E8 calls, the
//  `push esi` prologue and the dead `push ecx` float-slot reservation the
//  original folds into the tail call).
static int GuiSubManagerTick(int obj, float dt)
{
    if (VMStateByte() == 0
        || FlagWordGate(sub_658E80(VmCoreSlot1C(KoreGetVMCore())), 0, 0x8000000) == 0)
    {
        GuiPersistentTargetRefresh(*(int *)(obj + 0x3C));
    }
    return GuiNodeListTimeTick(*(int *)(obj + 0x24), dt);
}

// ================================================================
//  GuiInputManagerUpdate (sub_BB17C0) cluster -- the +0x18 GUI
//  input-manager frame step (the per-frame update / send driven from
//  FrameNetManagerSend's __uncaught_exception tail).  The manager owns
//  the +0x34 pause-debug pair, the +0x38 fade timer, the +0x3C / +0x40
//  pad sub-objects, and the +0x44 GUI element map (GuiMapLookup).
//  The thumbstick leaves (sub_B9B240 / sub_B9B380) and the deep pad /
//  element ticks (sub_DA6780 / sub_13A65E0 / sub_D2FF40 / sub_D89260 /
//  sub_D30170 / sub_D2FB10 / sub_1346E60) are [remaining stubs]; the
//  control flow, the +0x44 map lookup + validation and the VM-entity
//  vt[4] return are faithful.
// ================================================================

static char sub_BB0EC0(void);   // (sub_BB0EC0, defined below)

//  sub_673F60  (0x673F60 - 0x673F66) -- thiscall: *(*(this + 0x0C) + 0x2C).
static int VmCoreField2C(int obj)
{
    return *(int *)(*(int *)(obj + 0x0C) + 0x2C);
}

//  sub_71C4F0  (0x71C4F0 - 0x71C4F6) -- thiscall: *(*(this + 0x0C) + 0x1C).
static int StartupField1C(int obj)
{
    return *(int *)(*(int *)(obj + 0x0C) + 0x1C);
}

//  sub_B6CAD0  (0xB6CAD0 - 0xB6CAFC) -- the active entity-core source: when
//  the VM is live, VmCoreField2C over KoreGetVMCore(); else when the startup
//  component gate is set, StartupField1C over GetStartupComponent(); else 0.
static int GuiEntitySource(void)
{
    if (VMStateByte() != 0)
        return VmCoreField2C(KoreGetVMCore());
    if (StartupComponentGateByte() != 0)
        return StartupField1C(GetStartupComponent());
    return 0;
}

//  sub_D2FF40  (0xD2FF40 - 0xD300DB) -- the menu-index membership test over
//  the +0x14 id (returns 1 when the id is NOT in the sub_D2FCC0-built list, so
//  an empty list yields 1); [remaining stub]: the sub_D2FCC0 list build /
//  scan is unimplemented.
static int MenuIndexTest(int id)
{
    (void)id;
    return 1;
}

//  sub_D300E0  (0xD300E0 - 0xD30110) -- the menu-index element select
//  (thiscall): the +0xA0 override when the +4 index passes the MenuIndexTest
//  (sub_D2FF40) gate, else the +8 default when the index is >= 0x20 (32) or
//  == 0x21 (33), else the indexed element *(this + 8 + index*4).
static int MenuIndexSelect(int obj)
{
    int *t = (int *)obj;
    int idx = t[1];                       // this + 4
    if (MenuIndexTest(idx) != 0)
        return t[40];                     // *(this + 0xA0)
    if (idx == 0x21) return t[2];         // *(this + 8)
    if (idx >= 0x20)  return t[2];        // *(this + 8)
    return t[idx + 2];                    // *(this + 8 + idx*4)
}

//  sub_D7EB30  (0xD7EB30 - 0xD7EB5F) -- the +0x38 fade-timer decrement
//  (thiscall): when the +0x0C byte is clear and the +4 float is above 0.0f,
//  subtract the CGUI +0xB8 per-frame delta from it.
static void FloatTimerDecrement(int obj)
{
    if (*(unsigned char *)(obj + 0x0C) == 0 &&
        *(const float *)(obj + 4) > 0.0f)
        *(float *)(obj + 4) -=
            *(const float *)(GetCGuiThisObject() + 0xB8);
}

//  sub_13A65E0  (0x13A65E0 - 0x13A6670) -- the +0x3C pad sub-object's tick;
//  [remaining stub]: the sub_135D760 / sub_1447C30 / sub_135D640 / ...
//  chain is unimplemented.
static int PadSubTick40Inner(int obj)
{
    (void)obj;
    return 0;
}

//  sub_D80E60  (0xD80E60 - 0xD80E6E) -- the +0x40 pad sub-object tick
//  (thiscall + jmp): when the +0x20 byte is set, tail-call PadSubTick40Inner
//  over (this + 0x3C); else 0.
static int PadSubTick40(int obj)
{
    if (*(unsigned char *)(obj + 0x20) != 0)
        return PadSubTick40Inner(obj + 0x3C);
    return 0;
}

//  sub_DA6780  (0xDA6780 - 0xDA6836) -- the pause-debug sub-object tick
//  (thiscall): the +0x2C refcount bump + the +0x20 / +0x1C child gate + the
//  vt[8] dispatch + the SEH-block release; [remaining stub]: the sub_DA5CB0 /
//  sub_DA80D0 / sub_6937F0 / sub_DA8370 / PauseDebugSubGate cluster.  Returns
//  1 on the live path (the caller GuiInputManagerUpdate ignores it).
static int PauseDebugSubTick(int obj)
{
    (void)obj;
    return 1;
}

//  sub_BBD0A0  (0xBBD0A0 - 0xBBD0BB) -- the pause-debug pair tick (thiscall):
//  1 when the VM entity is mode-1 (sub_BB0EC0), else PauseDebugSubTick over
//  (this + 4).
static int PauseDebugPairTick(int obj)
{
    if (sub_BB0EC0() != 0)
        return 1;
    return PauseDebugSubTick(obj + 4);
}

//  sub_BBD070  (0xBBD070 - 0xBBD094) -- the two-stage pause-debug pair tick
//  (thiscall): 1 when sub_BB0EC0, else PauseDebugSubTick(this + 4) and, when
//  that is 0, PauseDebugSubTick(this + 0x34).
static int PauseDebugPairTick2(int obj)
{
    if (sub_BB0EC0() != 0)
        return 1;
    int r = PauseDebugSubTick(obj + 4);
    if (r != 0)
        return r;
    return PauseDebugSubTick(obj + 0x34);
}

//  sub_B9B240  (0xB9B240 - 0xB9B380) -- the left-thumbstick value store
//  (thiscall over the slot + two floats): the "Float1" / "Float2" /
//  "GUI:StoreLeftThumbstickValues()" shared-slot publish + the +0x74 magnitude
//  write; [remaining stub]: the sub_BB0F30 gate / sub_131F410 / sub_10146D0 /
//  SetSharedSlot / ReleaseSharedSlot cluster.
static int ThumbstickLeftStore(int obj, float a, float b)
{
    (void)obj; (void)a; (void)b;
    return 0;
}

//  sub_B9B380  (0xB9B380 - 0xB9B46C) -- the right-thumbstick value store
//  (thiscall over the slot + two ints): the mirror of ThumbstickLeftStore for
//  "GUI:StoreRightThumbstickValues()"; [remaining stub] as above.
static int ThumbstickRightStore(int obj, int a, int b)
{
    (void)obj; (void)a; (void)b;
    return 0;
}

//  sub_BB0E60  (0xBB0E60 - 0xBB0EB0) -- the thumbstick reset (thiscall): the
//  +8 vtable block's player-1 slot; clears its +4 / +5 latch bytes, else
//  re-stores the default thumbstick values (ThumbstickLeftStore /
//  ThumbstickRightStore with 0.0).
static int GuiInputResetThumbsticks(int obj)
{
    char *block = (char *)(*(int *)obj) + 8;
    int slot = GuiSlotByPlayer(block, 1);
    char *s = (char *)slot;
    if (*(unsigned char *)(s + 4) != 0)
        *(unsigned char *)(s + 4) = 0;
    else
        ThumbstickLeftStore(slot, 0.0f, 0.0f);
    if (*(unsigned char *)(s + 5) != 0)
        *(unsigned char *)(s + 5) = 0;
    else
        ThumbstickRightStore(slot, 0, 0);
    return slot;
}

//  sub_BB0FE0  (0xBB0FE0 - 0xBB103C) -- the input-manager refresh gate
//  (thiscall): 0 when the CGUI +0x34 field word equals 0x21 (33); else 1 when
//  the vtable +0xB0 double, cast to float, is below 1.0f (dword_1B1A65C); else
//  1 when the VM entity is mode-1 (vt[4] == 1); else 0.
static int GuiInputRefreshGate(int obj)
{
    int fieldWord = *(int *)(GetCGuiThisObject() + 0x34);
    if (*(int *)(fieldWord + 4) == 0x21)
        return 0;
    double d = *(const double *)((char *)(*(int *)obj) + 0xB0);
    if ((float)d < 1.0f)
        return 1;
    if (VMStateByte() != 0)
    {
        int sub = EntitySubObject((void *)VMEntityOfCore(KoreGetVMCore()));
        if ((int)(*(int (__thiscall **)(int))(*(DWORD *)sub + 4))(sub) == 1)
            return 1;
    }
    return 0;
}

//  sub_D30170  (0xD30170 - 0xD3036E) -- the manager +0x34 sub-object's frame
//  tick A; [remaining stub]: its deep chain is unimplemented.
static int ManagerTickA(int obj) { (void)obj; return 0; }

//  sub_D2FB10  (0xD2FB10 - 0xD2FCB5) -- the manager +0x34 sub-object's frame
//  tick B; [remaining stub]: its deep chain is unimplemented.
static int ManagerTickB(int obj) { (void)obj; return 0; }

//  sub_D89260  (0xD89260 - 0xD893F8) -- the GUI element's +0xA8 sub-tick;
//  [remaining stub]: its deep chain is unimplemented.
static int GuiElementTick(int obj) { (void)obj; return 0; }

//  sub_1346E60  (0x1346E60 - 0x1346FC5) -- the +0x3C pad sub-object's frame
//  step; [remaining stub]: its deep chain is unimplemented.
static int ManagerSubTick(int obj) { (void)obj; return 0; }

//  sub_BB17C0  (0xBB17C0 - 0xBB19C4) -- the +0x18 GUI input-manager frame
//  step (thiscall + retn 4; a2 is the discarded engine-time int -- the caller
//  FrameNetManagerSend passes sub_6ACB40's time but the body never reads it):
//  the __uncaught_exception-gated per-frame update / send.  Returns the VM
//  entity's vt[4] mode when the VM is live, else 0.  [NOT byte-identical]
//  placement-dependent (the many relative E8 calls + the __security_cookie
//  prologue); the control flow, the +0x44 map lookup + validation and the
//  vt[4] return are faithful.  Replaces the old sub_BB17C0_stub.
static char GuiInputManagerUpdate(int obj, int a2)
{
    (void)a2;

    //  the mode-1 latch (v6): set when the refresh gate + a live VM agree the
    //  entity is mode-1.
    char v6 = 0;
    if (GuiInputRefreshGate(obj) != 0 && VMStateByte() != 0)
    {
        int sub = EntitySubObject((void *)VMEntityOfCore(KoreGetVMCore()));
        if ((int)(*(int (__thiscall **)(int))(*(DWORD *)sub + 4))(sub) == 1)
            v6 = 1;
    }

    //  v10: the VM-mode-1 path is (this + 0x28 == 1); the non-VM /
    //  non-mode-1 path is (PauseDebugPairGate(this + 0x34) == 0).  The
    //  thumbsticks reset when !v10 or the mode-1 latch (v6).
    char vmMode1 = 0;
    if (VMStateByte() != 0)
    {
        int sub = EntitySubObject((void *)VMEntityOfCore(KoreGetVMCore()));
        vmMode1 = ((int)(*(int (__thiscall **)(int))(*(DWORD *)sub + 4))(sub) == 1);
    }
    char v10;
    if (vmMode1)
        v10 = (*(int *)(obj + 0x28) == 1);
    else
        v10 = (PauseDebugPairGate(*(int *)(obj + 0x34)) == 0);
    if (!v10 || v6)
        GuiInputResetThumbsticks(obj);

    //  the +0x44 map lookup + the F3InvalidParam validation + the found-node
    //  double GuiMapLookup / vt[4] dispatch (all gated on the refresh gate).
    if (GuiInputRefreshGate(obj) != 0)
    {
        int key = *(int *)(*(int *)(GetCGuiThisObject() + 0x34) + 4);
        int header = *(int *)(obj + 0x5C);         // v28 -- the map header
        int comparator = *(int *)(obj + 0x44);     // v12 -- the map head tag
        int out[2];
        int *v13 = MapLowerBound((int *)(obj + 0x44), out, &key);
        if (v13[0] == 0 || v13[0] != comparator)
            F3InvalidParam();
        if (v13[1] != header)
        {
            int slot = GuiMapLookup(obj, key);
            if (slot != 0)
            {
                int slot2 = GuiMapLookup(obj, key);
                (int)(*(int (__thiscall **)(int))(*(DWORD *)slot2 + 4))(slot2);
            }
        }
    }

    //  the switch over the CGUI +0x34 field word: every value except
    //  {1, 2, 5, 6, 8, 15, 26} (and <= 0x1F) runs MenuIndexSelect; then the
    //  shared VM-state block always runs.
    {
        int key2 = *(int *)(*(int *)(GetCGuiThisObject() + 0x34) + 4);
        int doSelect = (key2 <= 0x1F) &&
            !(key2 == 1 || key2 == 2 || key2 == 5 || key2 == 6 ||
              key2 == 8 || key2 == 15 || key2 == 26);
        if (doSelect)
            MenuIndexSelect(*(int *)(GetCGuiThisObject() + 0x34));

        //  the shared VM-state block: mode-1 -> the pause-debug pair tick;
        //  else the two-stage pair tick + the fade timer + the +0x3C/+0x40
        //  pad ticks + the +0x44 slot-6 element latch.
        if (VMStateByte() != 0 &&
            FlagWordGate(sub_658E80(VmCoreSlot1C(KoreGetVMCore())),
                         0, 0x8000000) != 0)
        {
            PauseDebugPairTick(*(int *)(obj + 0x34));
        }
        else
        {
            PauseDebugPairTick2(*(int *)(obj + 0x34));
            FloatTimerDecrement(*(int *)(obj + 0x38));
            PadSubTick40(*(int *)(obj + 0x40));
            ManagerSubTick(*(int *)(obj + 0x3C));
            int v = GuiMapLookup(obj, 6);
            if (v != 0 && *(unsigned char *)(v + 0x18) != 0 &&
                *(unsigned char *)(v + 0x1A) == 0)
            {
                int b = GuiEntitySource();
                if (b != 0)
                {
                    GuiElementTick(*(int *)(b + 0xA8));
                    *(unsigned char *)(v + 0x1A) = 1;
                }
            }
        }

        //  the tail: the two +0x34 manager frame ticks.
        ManagerTickA(*(int *)(GetCGuiThisObject() + 0x34));
        ManagerTickB(*(int *)(GetCGuiThisObject() + 0x34));
    }

    //  the return: the VM entity's vt[4] mode when the VM is live, else 0.
    if (VMStateByte() != 0)
    {
        int sub = EntitySubObject((void *)VMEntityOfCore(KoreGetVMCore()));
        return (char)(int)(*(int (__thiscall **)(int))(*(DWORD *)sub + 4))(sub);
    }
    return 0;
}

// ================================================================
//  RelationshipBarUpdate (sub_D7C8B0) helpers -- the canvas-projection
//  cluster (sub_7116E0 / sub_EC5900 / sub_EC5EC0 / sub_18F02C0) and the
//  NEM.SimValue resolve/set chain (the sub_1015430 / sub_1015BD0 /
//  sub_10157F0 / sub_1013BD0 / sub_1015FE0 family) + the event post
//  (sub_9F8AB0).
// ================================================================

//  The six RelationshipBar SimValue shared slots (the originals at
//  0x1DD442C..0x1DD4440; the startup inits sub_1A77DC0 .. sub_1A77E7C
//  name them through SetSharedSlot + atexit -- [remaining stub] -- so the
//  slots stay empty in this build and the SimValue resolves read as
//  "not found").
static F3SharedBuffer *g_slot_1DD442C = 0;   // 0x1DD442C -- "NEM.SimValue.SimValue.RelationshipBar"
static F3SharedBuffer *g_slot_1DD4430 = 0;   // 0x1DD4430 -- "...RelationshipBar.Elements.BarBackground"
static F3SharedBuffer *g_slot_1DD4434 = 0;   // 0x1DD4434 -- "...BarBackground.BarGroup.OpinionBar_BG"
static F3SharedBuffer *g_slot_1DD4438 = 0;   // 0x1DD4438 -- "...Elements.BarOuter.RelationshipBar_TopBottom"
static F3SharedBuffer *g_slot_1DD443C = 0;   // 0x1DD443C -- "...Elements.BarOuter.RelationshipBar_Filegree"
static F3SharedBuffer *g_slot_1DD4440 = 0;   // 0x1DD4440 -- "...RelationshipBar.Elements.BarOuter"

//  ResolutionGet  (sub_18F02C0, 0x18F02C0 - 0x18F02DD)  -- the current
//  display resolution getter (a 77-caller sibling clone of
//  GetCurrentResolution, 0x18F1100): copies the {width, height} pair out
//  of the shared resolution global g_qword_20FC928 (0x20FC928).
static void ResolutionGet(int *out)
{
    out[0] = (int)g_qword_20FC928[0];
    out[1] = (int)g_qword_20FC928[1];
}

//  CanvasPairAcquire  (sub_7116E0, 0x7116E0 - 0x711704)  -- acquire the
//  game-impl's canvas pair (the impl +0x58 canvas handle / +0x5C canvas
//  object ref): copies both words into the out pair and takes a reference
//  on the +0x5C canvas pointer (InterlockedIncrement).
static void CanvasPairAcquire(int *out)
{
    int *impl = g_dword_1DC269C;
    out[0] = impl[22];      // the impl +0x58 canvas handle
    out[1] = impl[23];      // the impl +0x5C canvas object ref
    if (out[1] != 0)
        InterlockedIncrement((volatile LONG *)out[1]);   // the canvas +0 refcount
}

//  CanvasPairRelease  (sub_7134B0, 0x7134B0 - 0x7134EB)  -- release the
//  acquired canvas pair: drops the +0x5C canvas ref (InterlockedDecrement)
//  and, on zero, runs the canvas's release function (the fn at +4 over the
//  arg at +8) and frees it through LHFree; zeroes both words.
static void CanvasPairRelease(int *pair)
{
    int canvas = pair[1];
    if (canvas != 0)
    {
        if (InterlockedDecrement((volatile LONG *)canvas) == 0)
        {
            (*(void (__cdecl **)(int))(canvas + 4))(*(int *)(canvas + 8));
            LHFree((void *)canvas);
        }
    }
    pair[0] = 0;
    pair[1] = 0;
}

//  CanvasScaleGet  (sub_EC5900, 0xEC5900 - 0xEC5904)  -- the canvas scale
//  field: (double)*(float *)(canvas + 0x70).
static double CanvasScaleGet(int canvas)
{
    return (double)*(float *)(canvas + 0x70);
}

//  CanvasProject  (sub_EC5EC0, 0xEC5EC0 - 0xEC5F74)  -- the canvas
//  space-to-screen mapping (thiscall: the canvas in ECX, the out vector on
//  the stack): copies the canvas's +0x50 four-float vector into the out
//  vector and, when the +0x44 flag is set, remaps lane 0 through
//  (v * (f3C - f34) + f34) and lane 1 through (v * (f40 - f38) + f38).
static void CanvasProject(int canvas, float *out)
{
    out[0] = *(float *)(canvas + 0x50);
    out[1] = *(float *)(canvas + 0x54);
    out[2] = *(float *)(canvas + 0x58);
    out[3] = *(float *)(canvas + 0x5C);
    if (*(BYTE *)(canvas + 0x44) != 0)
    {
        float loX = *(float *)(canvas + 0x34);
        float hiX = *(float *)(canvas + 0x3C);
        out[0] = (hiX - loX) * out[0] + loX;
        float loY = *(float *)(canvas + 0x38);
        float hiY = *(float *)(canvas + 0x40);
        out[1] = (hiY - loY) * out[1] + loY;
    }
}

//  sub_1015300  (0x1015300 - 0x101542C)  -- the SimValue name-tree resolve
//  (the 86-caller core of the sub_1015430 / sub_1015BD0 / sub_10157F0
//  family): splits the slot name on ".", rebuilds the intermediate tree
//  nodes (sub_10152C0 / sub_1A00D20 / SubstringSharedSlot / sub_1A015C0)
//  and resolves the final element against the owner object (the vt[8] /
//  vt[21] chain through sub_407BE0).  [remaining stub] -- the deep chain
//  is unimplemented, so the resolve reads as "not found" (0).
static int sub_1015300_stub(F3SharedBuffer *slot, int prefix, int ownerId)
{
    (void)slot; (void)prefix; (void)ownerId;
    return 0;
}

//  SimValueResolve  (sub_1015430, 0x1015430 - 0x101545C)  -- resolve the
//  SimValue named by a shared slot against the owner object: copies the
//  slot (RefSharedSlot), runs the sub_1015300 name-tree resolve over the
//  copy, and releases the slot copy (the original releases the by-value
//  slot parameter, consuming the caller's reference).
static int SimValueResolve(F3SharedBuffer *slot, int ownerId)
{
    F3SharedBuffer *local;
    RefSharedSlot(&local, &slot);
    int result = sub_1015300_stub(local, 0, ownerId);
    ReleaseSharedSlot(&slot);
    return result;
}

//  sub_10143B0  (0x10143B0 - 0x101443A)  -- the resolved-SimValue number
//  writer (the sub_1015BD0 tail: validates the resolved object through its
//  vt[8], clamps the value against the dword_1D37A1C bound and writes it
//  through the vt[18] dispatch).  [remaining stub] -- unimplemented.
static void sub_10143B0_stub(int found, int ownerId, float value)
{
    (void)found; (void)ownerId; (void)value;
}

//  SimValueNumberSet  (sub_1015BD0, 0x1015BD0 - 0x1015C24)  -- set a
//  SimValue number on the owner object: copies the slot (RefSharedSlot),
//  re-copies it, runs the sub_1015300 resolve over the second copy,
//  releases the first copy, and -- when the resolve finds the value --
//  writes it through sub_10143B0.
static void SimValueNumberSet(F3SharedBuffer **slot, int ownerId, float value)
{
    if (ownerId == 0)
        return;
    F3SharedBuffer *local;
    RefSharedSlot(&local, slot);
    F3SharedBuffer *copy;
    RefSharedSlot(&copy, &local);
    int found = sub_1015300_stub(copy, 0, ownerId);
    ReleaseSharedSlot(&local);
    if (found != 0)
        sub_10143B0_stub(found, ownerId, value);
}

//  SimValueLevelSet  (sub_10157F0, 0x10157F0 - 0x1015860)  -- set a
//  SimValue level on the owner object: the same copy/resolve chain as
//  SimValueNumberSet, and -- when the resolve finds the value -- reads the
//  owner's vt[9] level object and writes the value x1000 (the int round
//  trip the original keeps) through its vt[11].
static void SimValueLevelSet(F3SharedBuffer **slot, int ownerId, float value)
{
    if (ownerId == 0)
        return;
    F3SharedBuffer *local;
    RefSharedSlot(&local, slot);
    F3SharedBuffer *copy;
    RefSharedSlot(&copy, &local);
    int found = sub_1015300_stub(copy, 0, ownerId);
    ReleaseSharedSlot(&local);
    if (found != 0)
    {
        int levelObj = (int)(*(int (__thiscall **)(int))(*(DWORD *)ownerId + 0x24))(ownerId);
        int scaled = (int)(value * 1000.0f);
        scaled = (int)(float)scaled;   // the original's int -> float -> int round trip
        (*(void (__thiscall **)(int, int, int))(*(DWORD *)levelObj + 0x2C))(levelObj, found, scaled);
    }
}

//  sub_1013B00  (0x1013B00 - 0x1013BCx)  -- the resolved-SimValue point
//  fetch (the sub_1013BD0 head: writes the value's screen-space point).
//  [remaining stub] -- unimplemented; writes the {0, 0} point.
static void sub_1013B00_stub(float *out, int found, int ownerId)
{
    (void)found; (void)ownerId;
    out[0] = 0.0f;
    out[1] = 0.0f;
}

//  SimValueAnchorGet  (sub_1013BD0, 0x1013BD0 - 0x1013C24)  -- the
//  screen-space anchor of a resolved SimValue: takes the value's point
//  (sub_1013B00) and offsets it by half the screen -- out = { point.x +
//  width * 0.5, height * 0.5 - point.y }.
static void SimValueAnchorGet(float *out, int found, int ownerId)
{
    float point[2];
    sub_1013B00_stub(point, found, ownerId);
    int res[2];
    ResolutionGet(res);
    out[0] = (float)res[0] * 0.5f + point[0];
    out[1] = (float)res[1] * 0.5f - point[1];
}

//  sub_1015FE0  (0x1015FE0 - 0x1016240)  -- the resolved-SimValue screen
//  bounding box {left, top, right, bottom}: gates on the sub_1014580
//  extent test, then walks the element array (the AKArray "CArray<T>"
//  growth chain sub_19EB580 / sub_19EB2B0 / sub_19EAF40 + the sub_10154F0
//  child walk), recursing into the children and unioning the boxes.  [remaining
//  stub] -- the deep chain is unimplemented; writes the empty {0, 0, 0, 0}
//  box (the original's empty-path result; lanes 2/3 are uninitialized there).
static void sub_1015FE0_stub(float *out, int found, int ownerId, char force)
{
    (void)found; (void)ownerId; (void)force;
    out[0] = 0.0f; out[1] = 0.0f; out[2] = 0.0f; out[3] = 0.0f;
}

//  CoreTimeScaleGet  (sub_6740C0, 0x6740C0 - 0x6740CA)  -- thiscall: the
//  double at *(*(core + 0x0C) + 0x90) -- the VM core's time-scale field
//  (the smoothing factor RelationshipBarUpdate multiplies by 10).
static double CoreTimeScaleGet(int core)
{
    return *(double *)(*(int *)(core + 0x0C) + 0x90);
}

//  sub_9F8AB0  (0x9F8AB0 - 0x9FB0xx)  -- the VM-core event-queue post (211
//  callers): builds the two CTrackingPointer<CEntity> chains and pushes the
//  record (the event type, the anchor quad, the two object refs, the GUI id
//  and the stage) onto the per-type 28-byte list slot (this + 7*type + 4),
//  bumping the +1241 post counter.  [remaining stub] -- the sub_9FAF70 /
//  SetSaveGamePath / PauseDebug chain / sub_9FD880 list machinery is
//  unimplemented.
static void sub_9F8AB0_stub(int obj, int type, float *anchor, int a4, int a5, int a6, int a7)
{
    (void)obj; (void)type; (void)anchor; (void)a4; (void)a5; (void)a6; (void)a7;
}

//  RelationshipBarUpdate  (sub_D7C8B0 - sub_D7CC69)  -- the per-frame
//  update of the CGUI +0x68 RelationshipBar panel object (called from
//  CGuiFrameUpdate for the +0x68 sub-object; the +0x6C sibling is
//  EdgeCueUpdate (sub_D7DC40, implemented below)).
//
//  Object layout: +0x44 the panel mode (must be 4), +0x48 the
//  inside-the-box flag (0 = outside / 1 = inside), +0x50 the previous
//  frame's projected position quad, +0x60 the five-step meter stage,
//  +0x64 the smoothed fill level, +0x68 the target fill ([0, 1]), +0x6D
//  the enabled byte, +0x70 the SimValue owner object.
//
//  Flow: gate on the enabled byte + mode 4; acquire the game-impl's canvas
//  pair (g_dword_1DC269C +0x58/+0x5C) and bail when the canvas handle is
//  null or the canvas scale (+0x70) is <= 0; project the canvas's +0x50
//  quad to screen space (CanvasProject) and scale it by the display
//  resolution (the x lane through a double multiply, the y lane through the
//  float-rounded height, the z lane zeroed); resolve the RelationshipBar
//  root and BarOuter SimValues (the g_slot_1DD442C / g_slot_1DD4440 slots)
//  against the owner -- bailing (after storing the position) when either is
//  missing; compute the anchor (SimValueAnchorGet) and the bounding box
//  (sub_1015FE0) and test the projected point inside the box; on an
//  inside/outside transition flip the +0x48 flag and write the OpinionBar_BG
//  / TopBottom / Filegree SimValues (50/10/20 outside, 75/35/45 inside);
//  while the flag is set, drag the target (+0x68) by -(dx * 0.0005) (dx =
//  the horizontal movement of the projected point vs the stored previous
//  position), clamp it to [0, 1], snap it to the five-step meter (the +0x60
//  stage, 0.25 grid, 0.1 hysteresis -- posting event 134 / GUI id 101
//  through sub_9F8AB0 on a stage change and re-snapping the target to the
//  stage grid); smooth the level (+0x64) toward the target by the core time
//  scale * 10 and publish it through the BarBackground SimValue (sub_10157F0);
//  finally store the projected quad as the new previous position and release
//  the canvas pair.
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  __security_cookie prologue) and the SimValue / event deep chains are
//  [remaining stubs], so the box test and the stage meter stay dormant in
//  this build (the resolves read as "not found").
static void RelationshipBarUpdate(int obj)
{
    if (*(BYTE *)(obj + 0x6D) == 0 || *(int *)(obj + 0x44) != 4)
        return;

    //  Acquire the game-impl's canvas pair; bail when the canvas is
    //  inactive or unscaled.
    int canvasPair[2];
    CanvasPairAcquire(canvasPair);
    if (canvasPair[0] == 0 || CanvasScaleGet(canvasPair[1]) <= 0.0)
    {
        CanvasPairRelease(canvasPair);
        return;
    }

    //  Project the canvas quad to screen space and scale by the display
    //  resolution.
    float pos[4];
    CanvasProject(canvasPair[1], pos);
    int res[2];
    ResolutionGet(res);
    pos[0] = (float)((double)pos[0] * (double)res[0]);
    float height = (float)res[1];
    pos[1] = (float)((double)pos[1] * (double)height);
    pos[2] = 0.0f;

    //  Resolve the RelationshipBar-root and BarOuter SimValues.
    int ownerId = *(int *)(obj + 0x70);
    F3SharedBuffer *slotCopy;
    RefSharedSlot(&slotCopy, &g_slot_1DD442C);
    int rootValue = SimValueResolve(slotCopy, ownerId);
    RefSharedSlot(&slotCopy, &g_slot_1DD4440);
    int outerValue = SimValueResolve(slotCopy, ownerId);

    if (rootValue == 0 || outerValue == 0)
    {
        //  Store the position and release.
        *(float *)(obj + 0x50) = pos[0];
        *(float *)(obj + 0x54) = pos[1];
        *(float *)(obj + 0x58) = pos[2];
        *(float *)(obj + 0x5C) = pos[3];
        CanvasPairRelease(canvasPair);
        return;
    }

    //  The anchor + the bounding box; the inside test.
    float anchor[2];
    SimValueAnchorGet(anchor, rootValue, ownerId);
    float bounds[4];
    sub_1015FE0_stub(bounds, outerValue, ownerId, 0);

    float halfW = fabsf(bounds[2] - bounds[0]) * 0.5f;
    float halfH = fabsf(bounds[3] - bounds[1]) * 0.5f;
    int inside = (pos[0] > anchor[0] - halfW && halfW + anchor[0] > pos[0]
               && pos[1] > anchor[1] - halfH && halfH + anchor[1] > pos[1]);

    //  The inside/outside transition.
    if (*(BYTE *)(obj + 0x48) != 0)
    {
        if (!inside)
        {
            *(BYTE *)(obj + 0x48) = 0;
            SimValueNumberSet(&g_slot_1DD4434, ownerId, 50.0f);
            SimValueNumberSet(&g_slot_1DD4438, ownerId, 10.0f);
            SimValueNumberSet(&g_slot_1DD443C, ownerId, 20.0f);
        }
    }
    else
    {
        if (inside)
        {
            *(BYTE *)(obj + 0x48) = 1;
            SimValueNumberSet(&g_slot_1DD4434, ownerId, 75.0f);
            SimValueNumberSet(&g_slot_1DD4438, ownerId, 35.0f);
            SimValueNumberSet(&g_slot_1DD443C, ownerId, 45.0f);
        }
    }

    //  The stage meter + the smoothing.
    if (*(BYTE *)(obj + 0x48) != 0)
    {
        //  Drag the target by the horizontal movement.
        float target = *(float *)(obj + 0x68)
                     - (pos[0] - *(float *)(obj + 0x50)) * 0.0005f;
        if (target < 0.0f)
            target = 0.0f;
        else if (target >= 1.0f)
            target = 1.0f;
        *(float *)(obj + 0x68) = target;

        //  The five-step meter with the 0.1 hysteresis (the decrement test
        //  runs against the pre-increment grid, as in the original).
        int stage = *(int *)(obj + 0x60);
        float grid = (float)stage * 0.25f;
        int bumped = 0;
        if (target > grid + 0.1f)
        {
            stage = stage + 1;
            *(int *)(obj + 0x60) = stage;
            bumped = 1;
        }
        if (grid - 0.1f <= target)
        {
            if (bumped == 0)
                goto LevelSmooth;
        }
        else
        {
            stage = stage - 1;
            *(int *)(obj + 0x60) = stage;
        }

        //  Stage change: post the event and re-snap the target.
        float eventAnchor[4];
        eventAnchor[0] = 0.0f; eventAnchor[1] = 0.0f;
        eventAnchor[2] = 0.0f; eventAnchor[3] = 0.0f;
        sub_9F8AB0_stub(sub_658EE0(VmCoreSlot1C(KoreGetVMCore())),
                        134, eventAnchor, 0, 0, 101, stage);
        target = (float)stage * 0.25f;
        *(float *)(obj + 0x68) = target;
    }
    else
    {
        //  Flag clear: re-snap the target to the stage grid.
        *(float *)(obj + 0x68) = (float)*(int *)(obj + 0x60) * 0.25f;
    }

LevelSmooth:
    //  Smooth the level toward the target and publish.
    {
        float level = *(float *)(obj + 0x64);
        double scale = CoreTimeScaleGet(KoreGetVMCore());
        level = level + (*(float *)(obj + 0x68) - level) * scale * 10.0;
        *(float *)(obj + 0x64) = level;
        SimValueLevelSet(&g_slot_1DD4430, ownerId, level);
    }

    //  Store the position and release.
    *(float *)(obj + 0x50) = pos[0];
    *(float *)(obj + 0x54) = pos[1];
    *(float *)(obj + 0x58) = pos[2];
    *(float *)(obj + 0x5C) = pos[3];
    CanvasPairRelease(canvasPair);
}

// ================================================================
//  EdgeCueUpdate (sub_D7DC40) -- the +0x6C panel's edge-cue trigger
//  update and the two cue helpers it drives.
// ================================================================

//  sub_19F9340_stub  (0x19F9340 - 0x19F938C)  -- forward declaration: the
//  attribute-value validator / fallback walker (defined further down in this
//  module with the InteractionMenuUpdate helpers).
static int sub_19F9340_stub(int a1, int a2);

//  AttributePublishAndClear  (sub_1014740, 0x1014740 - 0x10147AC)  -- the
//  owner attribute publish with the reset tail (the sub_10146F0 sibling:
//  validates the value through the owner's vt[8] object (sub_19F9340),
//  dispatches the owner's vt[9] object's vt[2](value, mode, 1), then -- when
//  the owner is non-null and the value was not a null-value early-out --
//  re-reads the vt[9] object and clears it through its vt[15](value, 0)).
static void AttributePublishAndClear(int value, int owner, int mode)
{
    int v3 = value;
    if (value != 0)
    {
        if (owner == 0)
            return;
        int v4 = (*(int (__thiscall **)(int))(*(DWORD *)owner + 36))(owner);   // vt[9]
        int v5 = (*(int (__thiscall **)(int))(*(DWORD *)owner + 32))(owner);   // vt[8]
        int v6 = sub_19F9340_stub(v5, value);
        if (v6 != value)
            v3 = v6;
        if (v3 != 0)
            (*(void (__thiscall **)(int, int, int, int))(*(DWORD *)v4 + 8))(v4, v3, mode, 1);
    }
    if (owner != 0)
    {
        int v7 = (*(int (__thiscall **)(int))(*(DWORD *)owner + 36))(owner);   // vt[9]
        (*(void (__thiscall **)(int, int, int))(*(DWORD *)v7 + 60))(v7, value, 0);   // vt[15]
    }
}

//  CueTrigger  (sub_13A0C30, 0x13A0C30 - 0x13A0C63)  -- fire an attribute
//  cue (thiscall: the cue object): when the cue's state word [+4] is <= 1
//  (unsigned), cancels the cue's pending object (the +0x18 pointer's vt[3])
//  when set, publishes the cue's attribute through AttributePublishAndClear
//  (the +0x10 value against the +0x14 owner, mode 1) and resets the state
//  word to 0.
//
//  Cue layout: +0 vftable, +4 the state word, +0x10 the attribute value,
//  +0x14 the attribute owner object, +0x18 the pending object.
static void CueTrigger(int cue)
{
    if ((DWORD) * (DWORD *)(cue + 4) <= 1u)
    {
        int pending = *(int *)(cue + 0x18);
        if (pending != 0)
            (*(void (__thiscall **)(int))(*(DWORD *)pending + 12))(pending);   // vt[3]
        AttributePublishAndClear(*(int *)(cue + 0x10), *(int *)(cue + 0x14), 1);
        *(int *)(cue + 4) = 0;
    }
}

//  EdgeCueUpdate  (sub_D7DC40, 0xD7DC40 - 0xD7DEED)  -- the per-frame
//  edge-cue trigger update of the CGUI +0x6C HUD panel object (called from
//  CGuiFrameUpdate for the +0x6C sub-object; the +0x68 sibling is
//  RelationshipBarUpdate).
//
//  Panel layout: +0x14 / +0x18 the right / left attribute cues (mode 4),
//  +0x2C / +0x30 the right / left attribute cues (mode 5), +0xA0 the panel
//  mode (4 or 5), +0xA4 the enabled byte, +0xAC the last arm time (float),
//  +0xB0 the armed byte.
//
//  Flow: gate on the enabled byte + mode 4/5; acquire the game-impl's canvas
//  pair (CanvasPairAcquire) and bail when the canvas handle is null or the
//  canvas scale (CanvasScaleGet) is <= 0; project the canvas's +0x50 quad to
//  screen space (CanvasProject) and read its x lane (the four identical
//  projection tests in the original all read the same quad -- the sub_412AB0
//  component getter folds into a direct float read); when x < 0.1 (left
//  edge) or x > 0.9 (right edge) while the panel is armed (+0xB0 == 1) and
//  the last arm (+0xAC) is within 0.1 s, fire the mode's left / right cue
//  (CueTrigger) and disarm; then, when x > 0.333 and x < 0.667 (the middle
//  band), re-arm: store the engine time and set the armed byte; finally
//  release the canvas pair (CanvasPairRelease).
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  __security_cookie prologue), and the four identical CanvasProject calls
//  collapse to the single x read.
static void EdgeCueUpdate(int obj)
{
    if (*(BYTE *)(obj + 0xA4) == 0)
        return;

    int mode = *(int *)(obj + 0xA0);
    if (mode != 4 && mode != 5)
        return;

    //  Acquire the game-impl's canvas pair; bail when the canvas is
    //  inactive or unscaled.
    int canvasPair[2];
    CanvasPairAcquire(canvasPair);
    if (canvasPair[0] == 0 || CanvasScaleGet(canvasPair[1]) <= 0.0)
    {
        CanvasPairRelease(canvasPair);
        return;
    }

    //  Project the canvas quad to screen space and read its x lane.
    float pos[4];
    CanvasProject(canvasPair[1], pos);
    float x = pos[0];

    //  The left / right edge cues (mode 4: +0x18 / +0x14, mode 5: +0x30 / +0x2C).
    int leftCue;
    int rightCue;
    if (mode == 4)
    {
        leftCue = *(int *)(obj + 0x18);
        rightCue = *(int *)(obj + 0x14);
    }
    else
    {
        leftCue = *(int *)(obj + 0x30);
        rightCue = *(int *)(obj + 0x2C);
    }

    if (x < 0.1f
        && *(BYTE *)(obj + 0xB0) == 1
        && GetEngineTime() - (double)*(float *)(obj + 0xAC) < 0.1f)
    {
        CueTrigger(leftCue);
        *(BYTE *)(obj + 0xB0) = 0;
    }
    if (x > 0.9f
        && *(BYTE *)(obj + 0xB0) == 1
        && GetEngineTime() - (double)*(float *)(obj + 0xAC) < 0.1f)
    {
        CueTrigger(rightCue);
        *(BYTE *)(obj + 0xB0) = 0;
    }

    if (x <= 0.333f)
    {
        CanvasPairRelease(canvasPair);
        return;
    }
    if (x < 0.667f)
    {
        //  Arm: the middle band re-opens the 0.1 s cue window.
        *(float *)(obj + 0xAC) = (float)GetEngineTime();
        *(BYTE *)(obj + 0xB0) = 1;
    }

    CanvasPairRelease(canvasPair);
}

//  sub_D727E0 is implemented as InteractionMenuPendingUpdate (the +0x44
//  interaction-menu pending-event drain) -- see the "ValuePublish /
//  InteractionMenuValuePublish" section after NetClientSideActive.

//  sub_DA8DB0 -- the +0x5C popup-manager update; implemented as
//  CornerBoxUpdate (see the "CornerBoxUpdate" section below).

// ================================================================
//  sub_D78F60 -- the +0x48 GUI input-callback manager frame
//  update, plus its prune / pop list helpers (the
//  NTools::CTrackingPointer<NGUIInputCallback::CGUIInputCallback>
//  registry: the manager's +0x14 circular doubly-linked node list
//  -- node = {next@0, prev@4, key@8, holder@0xC, cell@0x10} --
//  with the +0x18 entry count; the insert sibling sub_D78F80 and
//  the remove-by-key sibling sub_D78D30 stay [remaining stubs]).
// ================================================================

//  Placeholder for the CTrackingPointer<CGUIInputCallback> vftable
//  that the prune path stores into the freshly constructed tracking
//  holder. Zeroed, like the other placeholder vtables in this build
//  (nothing dispatches through it in this build).
static void *g_NToolsCTrackingPointerCGUIInputCallbackVtable[1] = { 0 };

//  sub_BA0860  (0xBA0860 - 0xBA0E45)  -- the 1509-byte capture-state
//  eval pass (thiscall over CGuiThisObject+0x4C) that
//  InputCallbackManagerUpdate runs first: the pause-debug /
//  input-device / "UnwrappingGift" / "Guild:IsLocalHeroInLocalGUI"
//  / marketplace-settings gate chain that drives the manager's
//  +0xD8 / +0xDB / +0xDC capture flags and the active-input-device
//  vt[14] capture dispatch.  [remaining stub]: the body is
//  unimplemented.
static int sub_BA0860_stub(int obj)
{
    (void)obj;
    return 0;
}

//  InputCallbackListPopNode  (sub_D79180, 0xD79180 - 0xD7920B)  --
//  thiscall + retn 0Ch: unlink the given node from the manager's
//  +0x14 callback list, finalize the node's +0xC tracking holder,
//  LHFree the node, decrement the +0x18 count, and return the out
//  pair {the manager's +0x00 record (re-read), the popped node's
//  saved next} -- the caller's continuing cursor.  The node ==
//  header guard skips the unlink (the empty-list case); the
//  original's _Debug_check guards (the record null/equality and
//  the record's +0x14 pair-marker compare) are kept as
//  F3InvalidParam calls.
//  [NOT byte-identical] placement-dependent (the relative E8 calls
//  to F3InvalidParam / PauseDebugSharedNodeFinalize / LHFree and
//  the __invalid_parameter_noinfo thunk).
static DWORD *InputCallbackListPopNode(DWORD obj, DWORD *out, DWORD elem, DWORD node)
{
    DWORD header = *(DWORD *)(obj + 0x14);
    DWORD v6;
    if (elem != 0)
        v6 = *(DWORD *)elem;
    else
    {
        F3InvalidParam();
        v6 = 0;
    }
    if (node == *(DWORD *)(v6 + 0x14))
        F3InvalidParam();

    DWORD next = *(DWORD *)node;               // the node's +0x00 next
    if (node != header)
    {
        //  unlink: prev->next = next; next->prev = prev.
        *(DWORD *)(*(DWORD *)(node + 4)) = next;
        *(DWORD *)(next + 4) = *(DWORD *)(node + 4);
        PauseDebugSharedNodeFinalize((DWORD *)(node + 0xC));
        LHFree((void *)node);
        *(DWORD *)(obj + 0x18) -= 1;
    }
    out[0] = *(DWORD *)obj;                    // the +0x00 record (re-read)
    out[1] = next;
    return out;
}

//  InputCallbackListPrune  (sub_D78DD0, 0xD78DD0 - 0xD78EE2)  --
//  thiscall: prune the dead entries out of the +0x14 callback
//  list.  Walk the list from the header's first node; for each
//  node resolve its +0x10 cell's shared handler word (releasing
//  the node's +0xC tracking holder when the cell's word is dead),
//  build a fresh CTrackingPointer<CGUIInputCallback> holder over
//  the resolved handler, and keep the node when the holder's
//  block is live (advance past it via the node's +0x00 next) or
//  pop it through InputCallbackListPopNode when it is not.
//  [NOT byte-identical] placement-dependent (the relative E8 calls
//  to the tracking-holder helpers / InputCallbackListPopNode and
//  the __security_cookie prologue).
static void InputCallbackListPrune(DWORD obj)
{
    DWORD *header0 = *(DWORD **)(obj + 0x14);  // the +0x14 list header
    DWORD node = *header0;                     // the header's first node
    DWORD elem = *(DWORD *)obj;                // the +0x00 record
    DWORD out[2];

    for (;;)
    {
        DWORD header = *(DWORD *)(obj + 0x14);
        if (elem == 0 || elem != *(DWORD *)obj)
            F3InvalidParam();
        if (node == header)
            break;

        DWORD v6;
        if (elem != 0)
            v6 = *(DWORD *)elem;
        else
        {
            F3InvalidParam();
            v6 = 0;
        }
        if (node == *(DWORD *)(v6 + 0x14))
            F3InvalidParam();

        //  Build the fresh tracking holder over the node's resolved handler.
        DWORD holder[2];
        PauseDebugDNameNodeCtor(holder);
        holder[0] = (DWORD)g_NToolsCTrackingPointerCGUIInputCallbackVtable;

        DWORD cell = *(DWORD *)(node + 0x10);
        DWORD handler;
        if (cell != 0)
        {
            if (*(DWORD *)cell != 0)
                handler = *(DWORD *)cell;
            else
            {
                PauseDebugSharedNodeRelease((DWORD *)(node + 0xC));
                handler = 0;
            }
        }
        else
            handler = 0;

        PauseDebugSharedNodeRef(holder, handler);
        DWORD block = holder[1];
        if (block != 0 && *(DWORD *)block != 0)
        {
            //  Live entry -- keep the node and advance past it.
            DWORD v10;
            if (elem != 0)
                v10 = *(DWORD *)elem;
            else
            {
                F3InvalidParam();
                v10 = 0;
            }
            if (node == *(DWORD *)(v10 + 0x14))
                F3InvalidParam();
            node = *(DWORD *)node;
            PauseDebugSharedNodeFinalize(holder);
        }
        else
        {
            //  Dead entry -- pop the node from the list.
            if (block != 0)
                PauseDebugSharedNodeRelease(holder);
            DWORD *v9 = InputCallbackListPopNode(obj, out, elem, node);
            elem = *v9;
            node = v9[1];
            PauseDebugSharedNodeFinalize(holder);
        }
    }
}

//  InputCallbackManagerUpdate  (sub_D78F60, 0xD78F60 - 0xD78F7B)  --
//  thiscall: the +0x48 GUI input-callback manager's per-frame
//  update, run from both CGuiFrameUpdate ReleaseGateByte paths
//  (the StartupComponentGateByte path and the VMState path after
//  InteractionMenuUpdate).  Runs the sub_BA0860 capture-state eval
//  pass over CGuiThisObject+0x4C (the original's dead `add eax, 8`
//  is preserved as the dropped guiThis+8 load), then prunes the
//  manager's own +0x14 callback list through InputCallbackListPrune
//  (the original's tail jmp).
//  [NOT byte-identical] placement-dependent (the relative E8 calls
//  to GetCGuiThisObject / sub_BA0860 and the E9 tail jmp).
static void InputCallbackManagerUpdate(DWORD obj)
{
    DWORD guiThis = GetCGuiThisObject();
    (void)(guiThis + 8);                       // the original's dead add eax, 8
    sub_BA0860_stub((int)*(DWORD *)(guiThis + 0x4C));
    InputCallbackListPrune(obj);
}

// ================================================================
//  InteractionMenuClose (sub_D71DD0) helpers -- the deep-chain
//  [remaining stubs] and the small field readers the close chain runs.
// ================================================================

//  The module's high-VA static globals (the original reads them from .data;
//  the project convention is a per-module static copy).
static int  g_dword_1DD4360 = 0;      // 0x1DD4360 -- the sub_1019E40 publish tag
static WORD g_word_1BDFD50 = 0;       // 0x1BDFD50 -- the empty wide string (the sub_1A00210 source)
static BYTE g_byte_1DBDC3F = 0;       // 0x1DBDC3F -- the UI-refresh gate byte
static BYTE g_byte_1D14E68 = 0;       // 0x1D14E68 -- the tail [this+0x10] = 3 gate byte

//  The placeholder vftables the original writes (zeroed, like the other
//  placeholder vtables in this build).
static void *g_NToolsCTrackingPointerCEntityVtable[1] = { 0 };        // NTools::CTrackingPointer<CEntity>::`vftable'
static void *g_NUIOverlayButtonsBaseVtable[1] = { 0 };                // NUI::COverlayButtonsBase::`vftable'
static void *g_CNetCloseInteractionModeGUIPacketVtable[4] = { 0 };    // CNetCloseInteractionModeGUIPacket::`vftable'

//  The FNV-1a 32-bit hash of the ASCII event name -- the same loop the
//  original inlines twice (0xD71F99 / 0xD72196) for "WeaponPanelToggle" /
//  "InteractionMenuRight" (seed 0x811C9DC5, prime 0x01000193, first char
//  folded before the loop -- equivalent to the standard FNV-1a).
static unsigned int Fnv1aHashString(const char *s)
{
    unsigned int hash = 0x811C9DC5u;
    for (; *s != 0; s++)
    {
        hash = hash * 0x01000193u;
        hash ^= (unsigned char)*s;
    }
    return hash;
}

//  sub_1019E40  (0x1019E40 - 0x1019E45)  -- the stdcall thunk to sub_10AA5A0
//  (the interaction-menu publish; the original also loads ecx =
//  [*[vec+0xC]+0x1C] as the thiscall this).  [remaining stub]: the
//  sub_10AA5A0 chain is unimplemented.
static int sub_1019E40_stub(int a1, int a2)
{
    (void)a1; (void)a2;
    return 0;
}

//  sub_1A00210  (0x1A00210 - 0x1A002A9)  -- thiscall (obj, Source): the
//  wide-string assign onto the 4-byte holder object at obj (the fresh
//  16-byte {vftable, data, len, cap} record build + the old-record
//  InterlockedDecrement release).  [remaining stub]: the sub_404C40 /
//  sub_404370 chain is unimplemented.
static void sub_1A00210_stub(void *obj, const void *src)
{
    (void)obj; (void)src;
}

//  sub_673ED0  (0x673ED0 - 0x673ED7)  -- the +0x24 slot of the VM core's
//  +0x0C sub-object (thiscall): *(*(core + 0x0C) + 0x24).
static int sub_673ED0(int core)
{
    return (int)*(DWORD *)(*(DWORD *)(core + 0x0C) + 0x24);
}

//  sub_9EE460  (0x9EE460 - 0x9EE466)  -- thiscall: **(*(this + 4)).
static int sub_9EE460(int obj)
{
    int p = *(DWORD *)(obj + 4);
    int q = *(DWORD *)p;
    return *(DWORD *)q;
}

//  sub_9EE270  (0x9EE270 - ...)  -- the entity-chain walker; [remaining
//  stub] (the ~8-callee chain is unimplemented) -- returns 0.
static int sub_9EE270_stub(int obj)
{
    (void)obj;
    return 0;
}

//  sub_9EE3E0  (0x9EE3E0 - 0x9EE418)  -- the VM-state-driven field reader:
//  v1 = *(this + 4); the VM-core vtable slot 6 dispatch; when it is nonzero
//  return sub_9EE270(v1) ([remaining stub]), else when VMStateByte() is
//  live return VmCoreSlot1C(KoreGetVMCore()), else 0.  The same body shape
//  as the gamemain_net.cpp VmCoreSlot9EE3E0Or420 copy.
static int sub_9EE3E0(int obj)
{
    int v1 = *(DWORD *)(obj + 4);
    int core = KoreGetVMCore();
    int vt6 = (core != 0) ? ((int (__thiscall *)(int))(*(DWORD *)core + 24))(core) : 0;
    if (vt6 != 0)
        return sub_9EE270_stub(v1);
    if (VMStateByte() == 0)
        return 0;
    return VmCoreSlot1C(KoreGetVMCore());
}

//  sub_661B50  (0x661B50 - 0x661B70)  -- the CEntity tracking-pointer ctor
//  (thiscall): PauseDebugDNameNodeCtor, the derived
//  NTools::CTrackingPointer<CEntity> vftable store, then the
//  PauseDebugSharedNodeRef(a2) share.  Returns obj.
static DWORD *sub_661B50(DWORD *obj, DWORD a2)
{
    PauseDebugDNameNodeCtor(obj);
    obj[0] = (DWORD)g_NToolsCTrackingPointerCEntityVtable;
    PauseDebugSharedNodeRef(obj, a2);
    return obj;
}

//  sub_661B70  (0x661B70 - 0x661BA8)  -- the tracking-pointer copy (thiscall):
//  when the source holder's node is live and its word nonzero, share that
//  word; else release the source node; else share null.  Returns obj.
static DWORD *sub_661B70(DWORD *obj, DWORD *a2)
{
    DWORD v3 = a2[1];
    if (v3 != 0)
    {
        if (*(DWORD *)v3 != 0)
        {
            PauseDebugSharedNodeRef(obj, *(DWORD *)v3);
            return obj;
        }
        PauseDebugSharedNodeRelease(a2);
    }
    PauseDebugSharedNodeRef(obj, 0);
    return obj;
}

//  sub_6CD070 / sub_63C160  (0x6CD070 - 0x6CD087 / 0x63C160 - 0x63C177) --
//  the +4 slot resolve/release (thiscall, one shared body): v1 = *(this + 4);
//  when v1 != 0 return *v1 when the pointed-to block is live, else release
//  the shared node at this and return 0.  (The same one-line shape as the
//  module's other slot getters.)
static int sub_6CD070(int obj)
{
    DWORD v1 = *(DWORD *)(obj + 4);
    if (v1 != 0)
    {
        if (*(DWORD *)v1 != 0)
            return *(DWORD *)v1;
        PauseDebugSharedNodeRelease((DWORD *)obj);
    }
    return 0;
}

static int sub_63C160(int obj)
{
    DWORD v1 = *(DWORD *)(obj + 4);
    if (v1 != 0)
    {
        if (*(DWORD *)v1 != 0)
            return *(DWORD *)v1;
        PauseDebugSharedNodeRelease((DWORD *)obj);
    }
    return 0;
}

//  sub_CB2D00  (0xCB2D00 - 0xCB2F6A)  -- thiscall (obj, a2): the "Character
//  Interaction Setup" descriptor step (the +0x88 state machine, the Lua
//  global-function lookup, the sub_CB4BE0 / sub_CB4D00 callback pair).
//  [remaining stub]: the deep chain (sub_674030 / sub_BDA140 / sub_825100 /
//  sub_CB0460 / sub_6A8640 / sub_6A8760 / sub_673F30 / sub_6F0070 /
//  sub_CB4BE0 / sub_CB4D00 ...) is unimplemented.
static int sub_CB2D00_stub(int obj, int a2)
{
    (void)obj; (void)a2;
    return 0;
}

//  sub_677910  (0x677910 - 0x677960)  -- the close-gate body (thiscall over
//  the VM core's +0x0C sub-object): true when byte[+0xBC] or byte[+0xC1] is
//  set, or when bytes[+0xC2]/[+0xC3] are set AND the published VM core's
//  vtable slot 6 is nonzero AND sub_9EE460 of its +0x0C sub-object's +0x24
//  slot equals 16.
static int sub_677910(int obj)
{
    BYTE *b = (BYTE *)obj;
    if (b[188] != 0 || b[193] != 0)
        return 1;
    if (b[194] == 0 || b[195] == 0)
        return 0;
    int core = g_dword_1DBDD4C;
    int vt6 = ((int (__thiscall *)(int))(*(DWORD *)core + 24))(core);
    if (vt6 == 0)
        return 0;
    return sub_9EE460(*(int *)(*(int *)(core + 12) + 36)) == 16;
}

//  sub_6743D0  (0x6743D0 - 0x6743D8)  -- the close gate (thiscall over the
//  VM core): sub_677910(*(core + 0x0C)).
static int sub_6743D0(int core)
{
    return sub_677910(*(DWORD *)(core + 0x0C));
}

//  sub_6BCBA0  (0x6BCBA0 - 0x6BCBC0)  -- the +0xF4 slot resolve/release
//  (thiscall): v1 = *(this + 0xF4); when v1 != 0 return *v1 when the
//  pointed-to block is live, else release the shared node at this + 0xF0
//  and return 0.  (The SubObjSlotGetRelease shape at +0xF4/+0xF0.)
static int sub_6BCBA0(int obj)
{
    DWORD v1 = *(DWORD *)(obj + 0xF4);
    if (v1 != 0)
    {
        if (*(DWORD *)v1 != 0)
            return *(DWORD *)v1;
        PauseDebugSharedNodeRelease((DWORD *)(obj + 0xF0));
    }
    return 0;
}

// ================================================================
//  IsCutsceneInEffect (sub_91A200) -- the Lua builtin gate over the
//  entity tracking-pointer chain, plus the tracked-slot match helpers
//  and the net-side role gates it runs.  The name comes from the
//  builtin registration at 0x926227 (the "IsCutsceneInEffect" slot +
//  the "Player" parameter + `mov edi, offset sub_91A200` at 0x926233,
//  inside the big Lua-builtin register chain sub_924780).
// ================================================================

//  dword_1CCCE00  (0x1CCCE00, .data, initialised to 10) -- the 10-frame
//  grace window added to the +0x6C frame stamp before the current-frame
//  comparison; the only two readers are IsCutsceneInEffect and the
//  un-analysed gate helper at 0x913420 (the same flag/time test).
static int g_dword_1CCCE00 = 10;

//  SubObjSlot8  (sub_824EE0, 0x824EE0 - 0x824EE3) -- thiscall: *(this + 8).
static int SubObjSlot8(int obj)
{
    return (int)*(DWORD *)(obj + 8);
}

//  ResolveTrackedEntity  (sub_DB8DA0, 0xDB8DA0 - 0xDB8DAA) -- the
//  tracking-pointer resolve chain (the tail-jmp `mov ecx,[ecx+4]; call
//  sub_824EE0; mov ecx,eax; jmp SubObjSlot4`, plain retn): p = *(obj + 4),
//  then the SubObjSlot8 of p, then the SubObjSlot4 of that.
static int ResolveTrackedEntity(int obj)
{
    int p = *(DWORD *)(obj + 4);
    return SubObjSlot4(SubObjSlot8(p));
}

//  NetSessionHostReady  (sub_6835D0, 0x6835D0 - 0x6835D8) -- the session
//  object's byte +0x3C / +0x3D pair test (thiscall over the session).
static int NetSessionHostReady(int session)
{
    const unsigned char *b = (const unsigned char *)session;
    return b[0x3C] != 0 && b[0x3D] != 0;
}

//  NetSessionClientReady  (sub_6835F0, 0x6835F0 - 0x6835F8) -- the session
//  object's byte +0x3C / +0x3E pair test.
static int NetSessionClientReady(int session)
{
    const unsigned char *b = (const unsigned char *)session;
    return b[0x3C] != 0 && b[0x3E] != 0;
}

//  NetHostSideActive  (sub_6A8780, 0x6A8780 - 0x6A878B) /  NetClientSideActive
//  (sub_6A8760, 0x6A8760 - 0x6A876B) -- the net-manager role gates: the
//  NetManagerSlot10(GetNetManager()) session object's host / client
//  readiness pair.
static int NetHostSideActive(void)
{
    return NetSessionHostReady(NetManagerSlot10(GetNetManager()));
}

static int NetClientSideActive(void)
{
    return NetSessionClientReady(NetManagerSlot10(GetNetManager()));
}

// ================================================================
//  ValuePublish / InteractionMenuValuePublish /
//  InteractionMenuPendingUpdate -- the +0x44 interaction-menu
//  pending-event drain (sub_D727E0) and the value-publish pair its
//  event path runs (sub_D726B0 / sub_CBA800).
// ================================================================

//  sub_CBA750  (0xCBA750 - 0xCBA7FA) -- thiscall (this): the value-object
//  identity refresh -- the PauseDebugDNameNodeCtor node build, the resolved
//  entity share into +0xC0 (PauseDebugSharedNodeRef / Release / Finalize),
//  the CHeroUniqueIDCtor record copy into +0xD0..+0xE3 and the +0xE8
//  wide-slot assign + release (AssignSharedSlotWide / ReleaseSharedSlotWide).
//  [remaining stub]: the deep chain is unimplemented.
static void sub_CBA750_stub(int obj)
{
    (void)obj;
}

//  sub_CBA220  (0xCBA220 - 0xCBA2B0) -- thiscall (this, a2, a3): the
//  CNetMultiplayerMarriageGeneralPacket send -- the packet vftable build +
//  the sub_C0FCD0 / sub_C0FD10 record init, gated on a2's byte[+0xAC] bit 1,
//  then the sub_6A8640 send through sub_9EDB40 (payload a3 + [this+4]).
//  [remaining stub]: the deep chain is unimplemented.
static void sub_CBA220_stub(int obj, int a2, int a3)
{
    (void)obj; (void)a2; (void)a3;
}

//  sub_CC4B70 / sub_CC6F60  (0xCC4B70 - 0xCC4C05 / 0xCC6F60 - 0xCC6FF5) --
//  the thiscall (valueObj, target, kind, value, a5, a6, publish) value-write
//  pair: the sub_CBD4C0 target resolve with the sub_CC3A30 / sub_CC1FB0 (or
//  sub_CC5860 / sub_CC37A0) write, then the shared publish tail -- the
//  a7 != 0 branch is the ValuePublish body (sub_CBA220 on the client side,
//  the off_753EB0 save-game append otherwise).  [remaining stubs]: the deep
//  chain is unimplemented.
static void sub_CC4B70_stub(int valueObj, int target, int kind, int value,
                            int a5, int a6, int publish)
{
    (void)valueObj; (void)target; (void)kind; (void)value;
    (void)a5; (void)a6; (void)publish;
}

static void sub_CC6F60_stub(int valueObj, int target, int kind, int value,
                            int a5, int a6, int publish)
{
    (void)valueObj; (void)target; (void)kind; (void)value;
    (void)a5; (void)a6; (void)publish;
}

//  SaveGameValueAppend  (the off_753EB0 indirect target -- 0x16A016A, the
//  tail fragment of the 0x16A00E0 save-buffer serializer) -- the thiscall
//  over the CNetSaveGame object with the caller's re-used eax/edx/esi
//  register state: stores the object into the buffer slot at [eax +
//  [esi+4]*4] and bumps the [esi+4] count.  [remaining stub]: the
//  fragment's register-reuse ABI is out of scope.
static void SaveGameValueAppend(int saveGame)
{
    (void)saveGame;
}

//  ValuePublish  (sub_CBA800, 0xCBA800 - 0xCBA848) -- thiscall + retn 8
//  (this = the resolved value object, a2, a3): the value's net /
//  save-game publish -- when a3 is set, optionally refreshes the object's
//  identity (a2 -> sub_CBA750 [remaining stub]), then sends the
//  CNetMultiplayerMarriageGeneralPacket (type 0x13, payload [this+4])
//  through sub_CBA220 [remaining stub] on the client side, or appends the
//  core's CNetSaveGame (CoreNetSaveGame(KoreGetVMCore())) through the
//  off_753EB0 fragment otherwise.  [NOT byte-identical] placement-
//  dependent (the relative E8 calls + the off_753EB0 indirect call).
static void ValuePublish(int valueObj, int a2, int a3)
{
    if (a3 != 0)
    {
        if (a2 != 0)
            sub_CBA750_stub(valueObj);
        if (NetClientSideActive() != 0)
            sub_CBA220_stub(valueObj, *(DWORD *)(valueObj + 4), 0x13);
        else
            SaveGameValueAppend(CoreNetSaveGame(KoreGetVMCore()));
    }
}

//  InteractionMenuValuePublish  (sub_D726B0, 0xD726B0 - 0xD727D8) --
//  thiscall + retn 4 (this = the +0x44 interaction-menu object, a2 = the
//  publish flag): the menu holder's selected-value publish -- resolves the
//  [this+0x64] holder's +4 entity slot (the shared-node release when the
//  slot is dead), requires the entity's byte[+0xAC] bit 1 and the
//  re-resolved block's +0x30 bit 19 flag, picks the 'S' (0x53) field value
//  object (the +0xA8 index byte over the +0x58 table, or the sub_640AC0
//  lower-bound with the array-end fallback), then runs the holder's +8
//  owner write through sub_CC4B70 [remaining stub] (byte[holder+0x31] set)
//  or sub_CC6F60 [remaining stub] with (holder[+0x30], holder[+0x34], 1,
//  1, a2).  [NOT byte-identical] placement-dependent (the relative E8
//  calls + the __security_cookie prologue); the q == 0 re-read path feeds
//  the null-v7 +0x30 fault -- the original's unreachable quirk (the
//  re-read holder is always live).
static void InteractionMenuValuePublish(int menuObj, int a2)
{
    int holder = *(DWORD *)(menuObj + 0x64);
    if (holder == 0)
        return;
    int *q = *(int **)(holder + 4);
    if (q == 0)
        return;
    if (*q == 0)
    {
        PauseDebugSharedNodeRelease((DWORD *)holder);
        return;
    }
    int v5 = *q;
    if (v5 == 0 || (*(BYTE *)(v5 + 0xAC) & 2) == 0)
        return;

    //  the holder slot re-resolve (the dead-slot release path).
    int *v7 = 0;
    q = *(int **)(holder + 4);
    if (q != 0)
    {
        if (*q != 0)
            v7 = (int *)*q;
        else
            PauseDebugSharedNodeRelease((DWORD *)holder);
    }

    if ((*(DWORD *)(v7 + 0x30) & 0x80000) != 0)
    {
        //  the 'S' (0x53) field value-object resolve.
        int idxObj = *(int *)(v7 + 0xA8);
        int valueObj;
        int key = 0x53;
        if (idxObj != 0)
            valueObj = *(int *)(*(int *)(idxObj + 0x58) + 8 * *(BYTE *)(idxObj + 0x53) + 4);
        else
        {
            DWORD *objp = (DWORD *)((char *)v7 + 0x50);
            DWORD pair[2];
            sub_640AC0(objp, pair, (DWORD *)&key);
            DWORD *sel = (DWORD *)pair[1];
            if (sel == (DWORD *)objp[3] || *(int *)sel > key)
                sel = (DWORD *)objp[3];
            valueObj = *(int *)(sel + 4);
        }
        int kind = *(BYTE *)(holder + 0x30);
        int value = *(int *)(holder + 0x34);
        if (*(BYTE *)(holder + 0x31) != 0)
            sub_CC4B70_stub(valueObj, holder + 8, kind, value, 1, 1, a2);
        else
            sub_CC6F60_stub(valueObj, holder + 8, kind, value, 1, 1, a2);
    }
}

//  InteractionMenuPendingUpdate  (sub_D727E0, 0xD727E0 - 0xD729B6) --
//  thiscall (this = the +0x44 interaction-menu object): the per-frame
//  pending-event drain that CGuiFrameUpdate runs right before
//  InteractionMenuUpdate -- when the [this+0x64] holder is live, reads the
//  engine's interaction-queue count (the sub_658EE0 engine resolve's +0x40C
//  gate + the +0x408 / +0x3F4 head/end validation, the same +0x14 block
//  comparison shape as the CGuiFrameUpdate +0x114 pending-message guard)
//  and, when it grew past the [this+0x6C] watermark, latches it.  A type-1
//  event (+0x24 == 1) then either runs the VM-core switch guard
//  (VmCoreSwitchEnter -> InteractionMenuValuePublish(this, 0) under the
//  switched core + VmCoreSwitchLeave) and -- when the VM's vt[6] is clear
//  -- InteractionMenuValuePublish(this, 1) directly, followed by the
//  resolved holder entity's 'S' (0x53) value ValuePublish(value, 0, 1)
//  (the +0xA8 index / +0x50 lower-bound pick).  The tail releases the
//  [this+0x68] refcounted object (the +4 fn over the +8 arg, then LHFree
//  on zero) and zeroes +0x64 / +0x68.  [NOT byte-identical]
//  placement-dependent (the relative E8 calls + the __security_cookie
//  prologue + the InterlockedDecrement IAT slot).
static void InteractionMenuPendingUpdate(int menuObj)
{
    char *o = (char *)menuObj;

    if (*(DWORD *)(o + 0x64) == 0)
        return;
    int watermark = *(DWORD *)(o + 0x6C);
    int engine = sub_658EE0(VmCoreSlot1C(KoreGetVMCore()));
    if (*(DWORD *)(engine + 0x40C) == 0)
        return;

    //  the engine queue head/end validation (the null end-pointer path is
    //  the original's fault quirk -- it reads [0x14] and keeps going).
    int *begin = (int *)*(int *)(*(int *)(engine + 0x408));
    int endPtr = *(int *)(engine + 0x3F4);
    int *endBlk;
    if (endPtr != 0)
        endBlk = (int *)*(int *)endPtr;
    else
    {
        F3InvalidParam();
        endBlk = 0;
    }
    if (begin == (int *)(*(DWORD *)((char *)endBlk + 0x14)))
        F3InvalidParam();

    int vCount = *(int *)((char *)begin + 0x28);
    if (vCount <= watermark)
        return;
    *(DWORD *)(o + 0x6C) = vCount;

    if (*(int *)((char *)begin + 0x24) == 1)
    {
        int core = KoreGetVMCore();
        if ((*(unsigned __int8 (__thiscall **)(int))(*(DWORD *)core + 0x18))(core) != 0)
        {
            //  the VM-core switch guard (the sub_9EDDA0 zero-init +
            //  VmCoreSwitchEnter / VmCoreSwitchLeave).
            int savedCore = 0;
            if (VmCoreSwitchEnter(&savedCore) != 0)
                InteractionMenuValuePublish(menuObj, 0);
            VmCoreSwitchLeave(&savedCore);

            //  the holder entity's 'S' (0x53) value publish (the same
            //  +0xAC bit-1 / +0x30 bit-19 gate + the +0xA8 index /
            //  +0x50 lower-bound pick as InteractionMenuValuePublish).
            int p = *(DWORD *)(o + 0x64);
            if (p != 0)
            {
                int *q = *(int **)(p + 4);
                if (q != 0)
                {
                    if (*q == 0)
                    {
                        PauseDebugSharedNodeRelease((DWORD *)p);
                    }
                    else
                    {
                        int v14 = *q;
                        if (v14 != 0 && (*(BYTE *)(v14 + 0xAC) & 2) != 0)
                        {
                            int v15 = sub_6CD070(p);
                            if ((*(DWORD *)(v15 + 0x30) & 0x80000) != 0)
                            {
                                int idxObj = *(int *)(v15 + 0xA8);
                                int valueObj;
                                int key = 0x53;
                                if (idxObj != 0)
                                    valueObj = *(int *)(*(int *)(idxObj + 0x58) + 8 * *(BYTE *)(idxObj + 0x53) + 4);
                                else
                                {
                                    DWORD *objp = (DWORD *)((char *)v15 + 0x50);
                                    DWORD pair[2];
                                    sub_640AC0(objp, pair, (DWORD *)&key);
                                    DWORD *sel = (DWORD *)pair[1];
                                    if (sel == (DWORD *)objp[3] || *(int *)sel > key)
                                        sel = (DWORD *)objp[3];
                                    valueObj = *(int *)(sel + 4);
                                }
                                ValuePublish(valueObj, 0, 1);
                            }
                        }
                    }
                }
            }
        }
        else
        {
            InteractionMenuValuePublish(menuObj, 1);
        }
    }

    //  the [this+0x68] refcounted-object release + the +0x64/+0x68 clear.
    DWORD r = *(DWORD *)(o + 0x68);
    if (r != 0)
    {
        if (InterlockedDecrement((volatile LONG *)r) == 0)
        {
            (*(void (__cdecl *)(int))(*(DWORD *)(r + 4)))((int)*(DWORD *)(r + 8));
            LHFree((void *)r);
        }
    }
    *(DWORD *)(o + 0x68) = 0;
    *(DWORD *)(o + 0x64) = 0;
}

//  TrackedSlotPairMatch  (sub_6BC710, 0x6BC710 - 0x6BC78A) -- thiscall
//  (obj, a2): the +0xEC / +0xF4 tracked-slot match with the entity-flag
//  precheck -- a2 must be non-null with the byte[a2 + 0xAC] bit 1 set,
//  and a2 must equal either resolved slot value (the SubObjSlotGetRelease
//  +0xEC/+0xE8 resolve, then the sub_6BCBA0 +0xF4/+0xF0 resolve).
static int TrackedSlotPairMatch(int obj, int a2)
{
    if (a2 != 0 && (*(unsigned char *)(a2 + 0xAC) & 2) != 0)
    {
        if (a2 == SubObjSlotGetRelease(obj))
            return 1;
        if (a2 == sub_6BCBA0(obj))
            return 1;
    }
    return 0;
}

//  TrackedSlotRoleMatch  (sub_6BD2F0, 0x6BD2F0 - 0x6BD36A) -- thiscall
//  (obj, a2): the role-gated entity match -- the TrackedSlotPairMatch
//  precheck, then the +0xEC slot only counts under NetHostSideActive and
//  the +0xF4 slot only under NetClientSideActive (a host-side miss falls
//  through to the client-side check).
static int TrackedSlotRoleMatch(int obj, int a2)
{
    if (TrackedSlotPairMatch(obj, a2) == 0)
        return 0;
    if (NetHostSideActive() != 0)
    {
        if (a2 == SubObjSlotGetRelease(obj))
            return 1;
    }
    if (NetClientSideActive() == 0)
        return 0;
    return a2 == sub_6BCBA0(obj);
}

//  TrackedSlotOwner  (sub_6BD370, 0x6BD370 - 0x6BD3C9) -- thiscall: the
//  tracked-owner resolve -- the +0xEC slot value when it passes
//  TrackedSlotRoleMatch, else the +0xF4 slot value (the SubObjSlotGetRelease
//  / sub_6BCBA0 resolves).
static int TrackedSlotOwner(int obj)
{
    int v = SubObjSlotGetRelease(obj);
    if (TrackedSlotRoleMatch(obj, v) != 0)
        return v;
    return sub_6BCBA0(obj);
}

//  IsCutsceneInEffect  (sub_91A200 - 0x91A347) -- thiscall (obj): the
//  Lua builtin gate.  Resolves the object's +0x4 tracking pointer through
//  ResolveTrackedEntity; when the resolved object's tracked slots match the
//  pointer (TrackedSlotRoleMatch), the gate passes on the +0x34 auto-remove
//  flag (the SetLevelUpHUDSuggestionAsAutoRemoving setter at 0x913400
//  writes it) or when the current core frame value is within
//  g_dword_1CCCE00 frames of the +0x6C frame stamp (the
//  GetFrameLastForegroundCutsceneFinished getter at 0x913450 reads the same
//  word -- the same test as the un-analysed helper at 0x913420).  Otherwise
//  it walks the tracked owner (TrackedSlotOwner) and, when the owner is a
//  flagged entity carrying field 37 (the +0xAC bit 1 / +0x2C 0x20 pair
//  test), recurses into the owner's field-37 object -- the same +0xA8
//  descriptor / +0x50 {key, object} array lookup EntityFieldAt runs
//  (the sub_69BE50 FieldArray8LowerBound binary search).  [NOT
//  byte-identical] placement-dependent (the E8 calls to
//  ResolveTrackedEntity / TrackedSlotRoleMatch / TrackedSlotOwner /
//  EntityFieldAt + the high-VA global g_dword_1CCCE00).
static int IsCutsceneInEffect(int obj)
{
    int tracked = *(DWORD *)(obj + 4);
    int resolved = ResolveTrackedEntity(obj);

    if (TrackedSlotRoleMatch(resolved, tracked) != 0)
    {
        if (*(unsigned char *)(obj + 0x34) != 0)
            return 1;
        return (unsigned)CGuiMaybeCoreValue()
               <= (unsigned)(*(DWORD *)(obj + 0x6C) + g_dword_1CCCE00);
    }

    int owner = TrackedSlotOwner(resolved);
    if (owner != 0
        && (*(unsigned char *)(owner + 0xAC) & 2) != 0
        && (*(DWORD *)(owner + 0x2C) & 0x20) != 0)
    {
        return IsCutsceneInEffect((int)EntityFieldAt((char *)owner, 37));
    }
    return 0;
}

//  sub_9EDBB0 / sub_9EDB40  (0x9EDBB0 - 0x9EDBB9 / 0x9EDB40 - 0x9EDB47) --
//  the CApplicationPacket ctor thunk (the first word := the packet vftable,
//  returns this) and the vftable-reset thunk (the first word back to the
//  vftable).  The g_CApplicationPacketVtable placeholder is exported from
//  gamemain_net.cpp.
static DWORD *sub_9EDBB0(void *pkt)
{
    *(DWORD *)pkt = (DWORD)g_CApplicationPacketVtable;
    return (DWORD *)pkt;
}

static void sub_9EDB40(void *pkt)
{
    *(DWORD *)pkt = (DWORD)g_CApplicationPacketVtable;
}

//  sub_C0FCD0 / sub_A1A2E0  -- the packet-holder build / send pair behind
//  sub_6A8690.  [remaining stubs]: both chains are unimplemented.
static void sub_C0FCD0_stub(void *obj)
{
    (void)obj;
}

static int sub_A1A2E0_stub(int pkt, void *holder)
{
    (void)pkt; (void)holder;
    return 0;
}

//  sub_6A8690  (0x6A8690 - 0x6A86D9)  -- the net-manager packet send (cdecl):
//  GetNetManager() -> CNetManagerGetPacketManager (the +4 slot, zero in this
//  build) -> the sub_C0FCD0 holder -> sub_A1A2E0(a1, holder).  The packet
//  manager read's result is unused before the holder build; both tails are
//  [remaining stubs].
static int sub_6A8690_stub(int pkt)
{
    void *nm = GetNetManager();
    (void)*(DWORD *)((char *)nm + 4);            // CNetManagerGetPacketManager
    char holder[16];
    sub_C0FCD0_stub(holder);
    return sub_A1A2E0_stub(pkt, holder);
}

//  sub_6A8A90  (0x6A8A90 - 0x6A8A9E)  -- the net-manager local-player gate:
//  NetManagerSlot10(GetNetManager()) -> SchedulingRing::Id == 1.
//  [remaining stub]: reads 0.
static int sub_6A8A90_stub(void)
{
    return 0;
}

//  sub_849D10  (0x849D10 - 0x849D37)  -- thiscall (obj, a2, a3): the +0x30 /
//  +0x34 selector -- when a2 != 1 AND (sub_6A8A90() or a3 != 0) return
//  *(obj + 0x34), else *(obj + 0x30).
static int sub_849D10_stub(int obj, int a2, int a3)
{
    if (a2 != 1 && (sub_6A8A90_stub() != 0 || a3 != 0))
        return *(DWORD *)(obj + 0x34);
    return *(DWORD *)(obj + 0x30);
}

//  sub_D81C40 / sub_D82AC0  (0xD81C40 - 0xD81CCF / 0xD82AC0 - 0xD82ACF) --
//  the gate chain behind the GetCGuiThisObject +0xCD clear.  sub_D82AC0 is
//  thiscall: byte[this+0x30] = a2; sub_D82A80().  [remaining stubs]: the
//  sub_D81Axx / sub_D82A80 chains are unimplemented.
static int sub_D81C40_stub(int obj)
{
    (void)obj;
    return 0;
}

static int sub_D82AC0_stub(int obj, int a2)
{
    (void)obj; (void)a2;
    return 0;
}

//  sub_6A6840  (0x6A6840 - 0x6A6844)  -- thiscall: *(this + 8).
static int sub_6A6840(void *nm)
{
    return (int)*(DWORD *)((char *)nm + 8);
}

//  sub_D68EE0  (0xD68EE0 - 0xD7A020)  -- the handle teardown step (thiscall).
//  [remaining stub]: the deep chain is unimplemented.
static void sub_D68EE0_stub(int obj)
{
    (void)obj;
}

//  sub_851850  (0x851850 - 0x851878)  -- the UI refresh step: the vt[8]
//  (slot 8) + vt[0x44] (slot 17) dispatches over a1, then sub_851660.
//  [remaining stub]: sub_851660 is unimplemented -- returns 0.
static int sub_851850_stub(int obj, int a1)
{
    (void)obj; (void)a1;
    return 0;
}

//  sub_6AFA50  (0x6AFA50 - 0x6AFEEA)  -- the CGUI-obj refresh (thiscall).
//  [remaining stub]: the deep chain is unimplemented.
static void sub_6AFA50_stub(int obj, int a1)
{
    (void)obj; (void)a1;
}

//  sub_10AB9B0 / sub_10DF490  (0x10AB9B0 - 0x10AB9FA / 0x10DF490 - 0x10DF518) --
//  the CGuiPauseDebugSub event dispatches: sub_10AB9B0 is thiscall (obj,
//  hash, 0); sub_10DF490 is thiscall (obj, hash, 0.0f, 0.0f).  [remaining
//  stubs]: the sub_10AAxxx event chains are unimplemented.
static void sub_10AB9B0_stub(int obj, int a2, int a3)
{
    (void)obj; (void)a2; (void)a3;
}

static void sub_10DF490_stub(int obj, int a2, float a3, float a4)
{
    (void)obj; (void)a2; (void)a3; (void)a4;
}

//  sub_10146D0 / sub_B827E0  -- the mini-game-bar hide tail behind
//  sub_B82870.  [remaining stubs]: both chains are unimplemented.
static int sub_10146D0_stub(void *a1, int a2)
{
    (void)a1; (void)a2;
    return 0;
}

static int sub_B827E0_stub(int obj)
{
    (void)obj;
    return 0;
}

//  sub_B82870  (0xB82870 - 0xB828B8)  -- the mini-game-bar hide step
//  (thiscall): when [obj+4] is live and byte[obj+8] is set, publish the
//  "g_MiniGameBar:Hide()" shared slot, run sub_10146D0 ([remaining stub])
//  over it and release the slot; then clear byte[obj+8] and run sub_B827E0
//  ([remaining stub]) over [obj].
static int sub_B82870_stub(void *obj)
{
    if (*(DWORD *)((char *)obj + 4) != 0 && ((BYTE *)obj)[8] != 0)
    {
        F3SharedBuffer *slot = 0;
        SetSharedSlot(&slot, "g_MiniGameBar:Hide()", -1);
        sub_10146D0_stub(&slot, *(DWORD *)((char *)obj + 4));
        ReleaseSharedSlot(&slot);
    }
    int v2 = *(DWORD *)obj;
    ((BYTE *)obj)[8] = 0;
    return sub_B827E0_stub(v2);
}

//  sub_B81820  (0xB81820 - 0xB8182B)  -- thiscall: byte[obj+8] = 0;
//  *obj = 0.
static void sub_B81820(void *obj)
{
    ((BYTE *)obj)[8] = 0;
    *(DWORD *)obj = 0;
}

//  sub_138E340  (0x138E340 - 0x138E358)  -- the overlay-button reset
//  (thiscall): the COverlayButtonsBase vftable store + the five zero words.
static int sub_138E340(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0] = (DWORD)g_NUIOverlayButtonsBaseVtable;
    o[1] = 0;
    o[2] = 0;
    o[3] = 0;
    o[4] = 0;
    o[5] = 0;
    return 0;
}

//  sub_138C7C0  (0x138C7C0 - 0x138C831)  -- the overlay-button slot release
//  (thiscall): byte[obj+12] = 0, then the twelve ReleaseSharedSlot calls
//  over obj + 0x88 down to obj + 0x5C (descending, as the original).
static int sub_138C7C0(void *obj)
{
    ((BYTE *)obj)[12] = 0;
    for (int off = 0x88; off >= 0x5C; off -= 4)
        ReleaseSharedSlot((F3SharedBuffer **)((char *)obj + off));
    return 0;
}

//  InteractionMenuClose  (sub_D71DD0, 0xD71DD0 - 0xD72295) -- the +0x44
//  interaction-menu close/teardown (thiscall, this = the menu object,
//  a2 = the force flag).  The faithful outer structure:
//
//    * [this+0x60] = -1 (the pending selection reset);
//    * when byte[this+4] is set and [this] is live: the mini-game-bar hide
//      (sub_B82870 over [this+0x1C]);
//    * the CGuiPauseDebugSub +0x24 vector capacity guard (count > 7 else
//      F3InvalidParam) + the sub_1019E40 (dword_1DD4360, [this]) publish;
//    * byte[this+0x94] = 0 + the sub_1A00210 wide-string reset over
//      [this+0x90] (the empty wide string at word_1BDFD50);
//    * when the menu kind ([this+0x14]) is not 10/7/3/15: the hero resolve
//      chain -- the [this+0x30] null path releases the +0x2C node; the
//      kind==4 path builds the CEntity tracking-pointer holder
//      (sub_661B50 + sub_661B70 + PauseDebugSharedNodeFinalize) from the
//      VM-core release object, then the +0x4C bit-14 descriptor pick (the
//      desc[+0x12E] index into desc[+0x58], else the sub_640AC0
//      lower-bound over the [v12+0x50] 8-byte array with the 302 key and
//      the out-of-range -> array-end fallback) feeding the
//      sub_CB2D00(thiscall descriptor, sub_63C160(this+0x34)) setup step;
//    * the VM-core gate (sub_6743D0 == 0) block: the +0x18 panel vt[2](0) /
//      vt[3] teardown + the "WeaponPanelToggle" FNV event through
//      sub_10AB9B0;
//    * the +0x20/+0x24 vt[0](0) resets and the +0x18 vt[0](1);
//    * the four panel frees: sub_B81820 / sub_138E340 x2 / sub_138C7C0 +
//      LHFree over [this+0x1C..0x28];
//    * the second gated block (sub_6743D0 == 0): the kind==4 /
//      kind==3&&!a2 / kind==0&&!a2 net close packet (the
//      CNetCloseInteractionModeGUIPacket stack packet through sub_6A8690,
//      gated on NetManagerHeld + sub_6BCBA0 + sub_6BD2F0), the
//      GetCGuiThisObject +0xCD byte clear + the sub_849D10/sub_D81C40/
//      sub_D82AC0 gate chain, the [this+0x5C] handle teardown (the
//      sub_6A6840 -> sub_D68EE0 pair through the net manager, then -1),
//      and the "InteractionMenuRight" FNV event through sub_10DF490;
//    * the [this] + byte_1DBDC3F gated UI refresh (the VM-core vt[6] /
//      sub_9EE460 == 13 gate -> sub_851850 + sub_6AFA50);
//    * the tail: the +0x2C/+0x34 node releases (PauseDebugSharedNodeRef
//      x2 -- the second's result is the function's return value),
//      byte[this+4] = 0, byte[this+9] = 1, [this+0x40] = 1, byte[this+6]
//      = 0, and [this+0x10] = 3 when [this] is live and byte_1D14E68 is
//      set.
//
//  [NOT byte-identical] placement-dependent (the E8 calls + the high-VA
//  globals dword_1DD4360 / word_1BDFD50 / byte_1DBDC3F / byte_1D14E68 /
//  dword_1DBDD4C, all static module globals).
static int InteractionMenuClose(DWORD obj_, int a2)
{
    char *o = (char *)obj_;

    *(DWORD *)(o + 0x60) = (DWORD)-1;
    if (*(BYTE *)(o + 4) != 0 && *(DWORD *)o != 0)
        sub_B82870_stub((void *)(*(DWORD *)(o + 0x1C)));

    //  the CGuiPauseDebugSub +0x24 vector capacity guard + the sub_1019E40
    //  publish (a1 = dword_1DD4360, a2 = [this]; the original also loads
    //  ecx = [*[vec+0xC]+0x1C]).
    int pauseSub = GetCGuiPauseDebugSub();
    DWORD vec = *(DWORD *)(pauseSub + 0x24);
    unsigned int count =
        (unsigned int)((*(DWORD *)(vec + 0x30) - *(DWORD *)(vec + 0x2C)) >> 2);
    if (count <= 7)
        F3InvalidParam();
    (void)sub_1019E40_stub((int)g_dword_1DD4360, *(DWORD *)o);

    //  the +0x90 wide-string reset (the empty wide string at word_1BDFD50).
    *(BYTE *)(o + 0x94) = 0;
    sub_1A00210_stub(o + 0x90, &g_word_1BDFD50);

    int kind = *(DWORD *)(o + 0x14);
    if (kind != 10 && kind != 7 && kind != 3 && kind != 15)
    {
        DWORD hero = *(DWORD *)(o + 0x30);
        if (hero != 0)
        {
            if (*(DWORD *)hero == 0)
            {
                PauseDebugSharedNodeRelease((DWORD *)(o + 0x2C));
            }
            else if ((*(BYTE *)(*(DWORD *)hero + 0xAC) & 2) != 0)
            {
                if (kind == 4)
                {
                    int core = KoreGetVMCore();
                    int v8 = sub_673ED0(core);
                    int v9 = sub_9EE3E0(v8);
                    int v10 = SubObjSlot4(v9);
                    int Release = SubObjSlotGetRelease(v10);
                    if (Release != 0 && (*(BYTE *)(Release + 0xAC) & 2) != 0)
                    {
                        DWORD temp[2];
                        sub_661B50(temp, Release);
                        sub_661B70((DWORD *)(o + 0x2C), temp);
                        PauseDebugSharedNodeFinalize(temp);
                    }
                }
                DWORD v12 = sub_6CD070((int)(o + 0x2C));
                if (((*(DWORD *)(v12 + 0x4C) >> 14) & 1) != 0)
                {
                    DWORD desc = *(DWORD *)(v12 + 0xA8);
                    int sel;
                    if (desc != 0)
                    {
                        unsigned char idx = *(unsigned char *)(desc + 0x12E);
                        sel = *(DWORD *)(*(DWORD *)(desc + 0x58) + idx * 8 + 4);
                    }
                    else
                    {
                        DWORD key = 302;
                        DWORD out[2];
                        sub_640AC0((DWORD *)(v12 + 0x50), out, &key);
                        DWORD arrEnd = *(DWORD *)(v12 + 0x5C);
                        if (out[1] != arrEnd && *(DWORD *)out[1] <= 302)
                            sel = out[1];
                        else
                            sel = arrEnd;
                        sel = *(DWORD *)(sel + 4);
                    }
                    (void)sub_CB2D00_stub(sel, sub_63C160((int)(o + 0x34)));
                }
            }
        }
    }

    //  the first gated block: the +0x18 panel teardown + the
    //  "WeaponPanelToggle" event.
    if (sub_6743D0(KoreGetVMCore()) == 0)
    {
        DWORD panel = *(DWORD *)(o + 0x18);
        if (panel != 0)
        {
            int (__thiscall *slot2)(int, int) =
                (int (__thiscall *)(int, int))*(DWORD *)(*(DWORD *)panel + 8);
            slot2((int)panel, 0);
            void (__thiscall *slot3)(int) =
                (void (__thiscall *)(int))*(DWORD *)(*(DWORD *)panel + 0xC);
            slot3((int)panel);
            unsigned int hash = Fnv1aHashString("WeaponPanelToggle");
            int pauseSub2 = GetCGuiPauseDebugSub();
            DWORD vec2 = *(DWORD *)(pauseSub2 + 0x24);
            unsigned int count2 =
                (unsigned int)((*(DWORD *)(vec2 + 0x30) - *(DWORD *)(vec2 + 0x2C)) >> 2);
            if (count2 <= 9)
                F3InvalidParam();
            DWORD evHolder = *(DWORD *)(vec2 + 0xC);
            sub_10AB9B0_stub((int)*(DWORD *)(evHolder + 0x24), (int)hash, 0);
        }
    }

    //  the +0x20/+0x24 vt[0](0) resets and the +0x18 vt[0](1).
    DWORD p20 = *(DWORD *)(o + 0x20);
    if (p20 != 0)
        ((void (__thiscall *)(int, int))*(DWORD *)p20)((int)p20, 0);
    DWORD p24 = *(DWORD *)(o + 0x24);
    if (p24 != 0)
        ((void (__thiscall *)(int, int))*(DWORD *)p24)((int)p24, 0);
    DWORD p18 = *(DWORD *)(o + 0x18);
    if (p18 != 0)
        ((void (__thiscall *)(int, int))*(DWORD *)p18)((int)p18, 1);
    *(DWORD *)(o + 0x18) = 0;

    //  the four panel frees.
    if (*(DWORD *)(o + 0x1C) != 0)
    {
        sub_B81820((void *)(*(DWORD *)(o + 0x1C)));
        LHFree(*(void **)(o + 0x1C));
        *(DWORD *)(o + 0x1C) = 0;
    }
    if (*(DWORD *)(o + 0x20) != 0)
    {
        sub_138E340((void *)(*(DWORD *)(o + 0x20)));
        LHFree(*(void **)(o + 0x20));
        *(DWORD *)(o + 0x20) = 0;
    }
    if (*(DWORD *)(o + 0x24) != 0)
    {
        sub_138E340((void *)(*(DWORD *)(o + 0x24)));
        LHFree(*(void **)(o + 0x24));
        *(DWORD *)(o + 0x24) = 0;
    }
    if (*(DWORD *)(o + 0x28) != 0)
    {
        sub_138C7C0((void *)(*(DWORD *)(o + 0x28)));
        LHFree(*(void **)(o + 0x28));
        *(DWORD *)(o + 0x28) = 0;
    }

    //  the second gated block.
    if (sub_6743D0(KoreGetVMCore()) == 0)
    {
        int kind2 = *(DWORD *)(o + 0x14);
        if (kind2 == 4 || (kind2 == 3 && a2 == 0) || (kind2 == 0 && a2 == 0))
        {
            int core = KoreGetVMCore();
            int v27 = SubObjSlot4(VmCoreSlot1C(core));
            int entity = sub_6BCBA0(v27);
            if (NetManagerHeld() != 0
                && entity != 0
                && (*(BYTE *)(entity + 0xAC) & 2) != 0
                && TrackedSlotRoleMatch(v27, entity) == 0)
            {
                DWORD pkt[2];
                sub_9EDBB0(pkt);                                        // the packet ctor
                pkt[0] = (DWORD)g_CNetCloseInteractionModeGUIPacketVtable;   // the derived vftable
                *(DWORD *)(pkt + 1) = 1;                                // the +4 flag
                (void)sub_6A8690_stub((int)pkt);
                sub_9EDB40(pkt);                                        // the vftable reset
            }
        }

        //  the GetCGuiThisObject +0xCD byte clear + the gate chain.
        DWORD gto = GetCGuiThisObject();
        *(BYTE *)(*(DWORD *)(gto + 0x34) + 0xCD) = 0;
        DWORD gto2 = GetCGuiThisObject();
        int gateRes = sub_849D10_stub((int)*(DWORD *)(gto2 + 8 + 0x14), 1, 0);
        if (sub_D81C40_stub(gateRes) == 0 && *(BYTE *)(o + 5) != 0)
        {
            DWORD gto3 = GetCGuiThisObject();
            int gateRes2 = sub_849D10_stub((int)*(DWORD *)(gto3 + 8 + 0x14), 1, 0);
            (void)sub_D82AC0_stub(gateRes2, 1);
        }

        //  the [this+0x5C] handle teardown.
        int handle = *(DWORD *)(o + 0x5C);
        *(BYTE *)(o + 5) = 0;
        if (handle != -1)
        {
            void *nm = GetNetManager();          // j_GetNetManager_1
            int sub = sub_6A6840(nm);
            (void)sub_D68EE0_stub(sub);
            *(DWORD *)(o + 0x5C) = (DWORD)-1;
        }

        //  the "InteractionMenuRight" event.
        unsigned int hash2 = Fnv1aHashString("InteractionMenuRight");
        DWORD gto4 = GetCGuiThisObject();
        DWORD evVec = *(DWORD *)(*(DWORD *)(gto4 + 8 + 0x14) + 0x24);
        unsigned int count3 =
            (unsigned int)((*(DWORD *)(evVec + 0x30) - *(DWORD *)(evVec + 0x2C)) >> 2);
        if (count3 <= 1)
            F3InvalidParam();
        DWORD evH = *(DWORD *)(evVec + 0xC);
        sub_10DF490_stub((int)*(DWORD *)(evH + 4), (int)hash2, 0.0f, 0.0f);
    }

    //  the [this] + byte_1DBDC3F gated UI refresh.
    if (*(DWORD *)o != 0 && g_byte_1DBDC3F != 0)
    {
        int core = KoreGetVMCore();
        int vt6 = ((int (__thiscall *)(int))(*(DWORD *)core + 24))(core);
        int refresh = (vt6 == 0)
            ? 1
            : (sub_9EE460(sub_673ED0(KoreGetVMCore())) == 13);
        if (refresh)
        {
            DWORD gto5 = GetCGuiThisObject();
            (void)sub_851850_stub((int)*(DWORD *)(*(DWORD *)(gto5 + 0x1C) + 0x24),
                                  *(DWORD *)o);
            sub_6AFA50_stub((int)GetCGuiThisObject(), (int)obj_);
        }
    }

    //  the tail: the node releases + the flag resets.
    DWORD result = PauseDebugSharedNodeRef((DWORD *)(o + 0x2C), 0);
    result = PauseDebugSharedNodeRef((DWORD *)(o + 0x34), 0);
    *(BYTE *)(o + 4) = 0;
    *(BYTE *)(o + 9) = 1;
    *(DWORD *)(o + 0x40) = 1;
    *(BYTE *)(o + 6) = 0;
    if (*(DWORD *)o != 0 && g_byte_1D14E68 != 0)
        *(DWORD *)(o + 0x10) = 3;
    return (int)result;
}

// ================================================================
//  InteractionMenuUpdate (sub_D72EC0) helpers -- the attribute
//  dispatch / attribute-node resolve chain (the sub_10146F0 /
//  sub_10152C0 / sub_1016AB0 family), the small gate leaves
//  (sub_BB0EC0 / sub_BBD710 / sub_B83D50 / sub_D9AA70) and the
//  bank-load step (sub_D701B0) the per-frame menu update runs.
// ================================================================

//  The menu's high-VA static globals (the originals in .data; the project
//  convention is a per-module static copy).  The three SimValue slots are
//  named by the startup init chain (sub_1A76C50's MakeSettingsFilePath +
//  sub_1A76C80's SetSharedSlot -- [remaining stubs] -- so the slots stay
//  empty in this build and the resolves read as "not found").
static F3SharedBuffer *g_dword_1DD4324 = 0;   // 0x1DD4324 -- the +9 attribute SimValue slot (the ".BuildingInfo" settings-path base)
static F3SharedBuffer *g_dword_1DD4280 = 0;   // 0x1DD4280 -- the ".BuildingInfo" settings-path slot
static F3SharedBuffer *g_dword_1DD4284 = 0;   // 0x1DD4284 -- "LowerElements.InteractionMenuRight"
static BYTE g_byte_1D14F87 = 1;               // 0x1D14F87 -- the tail SimValue publish gate (.data, set)
static int  g_dword_1D14E6C = 3;              // 0x1D14E6C -- the sub_D70040 Scene.Layer reset count

//  sub_19F9340  (0x19F9340 - 0x19F938C)  -- the attribute-value validator /
//  fallback walker (a1 = the vt[19]/vt[22] object, a2 = the value): when
//  vt[19](a2, 1) passes, the value stands; otherwise it walks the vt[22] chain
//  for the first passing alternative (0 when none).  [remaining stub] --
//  unimplemented, so the value stands as-is (the direct-hit path).
static int sub_19F9340_stub(int a1, int a2)
{
    (void)a1;
    return a2;
}

//  sub_10146F0  (0x10146F0 - 0x101473B)  -- the owner attribute publish
//  (cdecl: the resolved value, the owner object, the mode): validates the
//  value through the owner's vt[8] object (sub_19F9340), then dispatches the
//  owner's vt[9] object's vt[2](value, mode, 1).
static void sub_10146F0(int a1, int a2, int a3)
{
    int v3 = a1;
    if (a1 != 0 && a2 != 0)
    {
        int v4 = (*(int (__thiscall **)(int))(*(DWORD *)a2 + 36))(a2);   // vt[9]
        int v5 = (*(int (__thiscall **)(int))(*(DWORD *)a2 + 32))(a2);   // vt[8]
        int v6 = sub_19F9340_stub(v5, a1);
        if (v6 != a1)
            v3 = v6;
        if (v3 != 0)
            (*(void (__thiscall **)(int, int, int, int))(*(DWORD *)v4 + 8))(v4, v3, a3, 1);
    }
}

//  sub_D2FF40  (0xD2FF40 - 0xD2FFxx)  -- the sub_D30110 default-entry gate;
//  [remaining stub]: unimplemented, so the gate reads as "closed".
static int sub_D2FF40_stub(int obj)
{
    (void)obj;
    return 0;
}

//  sub_D30110  (0xD30110 - 0xD30161)  -- the attribute-entry default
//  resolver (thiscall: the +0x2C table in ECX, the entry-slot pointer on the
//  stack): when the entry is null, resolves the default through the
//  sub_D2FF40-gated type table and stores it back; returns 1 when the entry
//  ends up live.
static char sub_D30110(int thisObj, int *val)
{
    if (*val == 0)
    {
        int v3;
        if (sub_D2FF40_stub(*(DWORD *)(thisObj + 4)) != 0)
        {
            v3 = *(DWORD *)(thisObj + 40);
        }
        else
        {
            int v4 = *(DWORD *)(thisObj + 4);
            v3 = (v4 == 33) ? *(DWORD *)(thisObj + 8)
                            : (v4 < 32 ? *(DWORD *)(thisObj + v4 * 4 + 8)
                                       : *(DWORD *)(thisObj + 8));
        }
        *val = v3;
        if (v3 == 0)
            return 0;
    }
    return 1;
}

//  sub_10152C0  (0x10152C0 - 0x10152FA)  -- the owner attribute-node resolve
//  (cdecl: the owner object): runs the +0x2C table's sub_D30110 default
//  resolve over the entry, then walks the entry's vt[8] / vt[17] pair.
static int sub_10152C0(int a1)
{
    int local = a1;
    DWORD cgui = GetCGuiThisObject();
    if (sub_D30110((int)*(DWORD *)(cgui + 8 + 0x2C), &local) == 0)
        return 0;
    int v1 = (*(int (__thiscall **)(int))(*(DWORD *)local + 32))(local);   // vt[8]
    return (*(int (__thiscall **)(int))(*(DWORD *)v1 + 68))(v1);           // vt[17]
}

//  sub_1016720  (0x1016720 - 0x10167xx)  -- the sub_1016AB0 attribute-sync
//  tail; [remaining stub]: unimplemented.
static void sub_1016720_stub(int a1, int a2)
{
    (void)a1; (void)a2;
}

//  sub_1016AB0  (0x1016AB0 - 0x1016B18)  -- the owner attribute write
//  (cdecl: the value, the owner, the mode byte, the force flag): when the
//  owner's vt[8] object's vt[19](value, 0x2000) disagrees with the mode (or
//  the force flag is set), writes through its vt[20] and runs the sub_1016720
//  sync tail when the mode clears.
static void sub_1016AB0(int a1, int a2, int a3, char a4)
{
    if (a1 != 0 && a2 != 0)
    {
        int v4 = (*(int (__thiscall **)(int))(*(DWORD *)a2 + 32))(a2);   // vt[8]
        if ((*(unsigned char (__thiscall **)(int, int, int))(*(DWORD *)v4 + 76))(v4, a1, 0x2000)
                != (unsigned char)a3 || a4 != 0)
        {
            (*(void (__thiscall **)(int, int, int, int))(*(DWORD *)v4 + 80))(v4, a1, 0x2000, a3);
            if (a3 == 0 || a4 != 0)
                sub_1016720_stub(a1, a2);
        }
    }
}

//  sub_1327ED0  (0x1327ED0 - 0x1327xxx)  -- the sub_D95470 kind-2 element
//  step; [remaining stub]: unimplemented.
static void sub_1327ED0_stub(int obj)
{
    (void)obj;
}

//  sub_13A77E0  (0x13A77E0 - 0x13A7xxx)  -- the sub_D95470 kind-5 element
//  step; [remaining stub]: unimplemented.
static void sub_13A77E0_stub(int obj)
{
    (void)obj;
}

//  sub_D95470  (0xD95470 - 0xD954DC)  -- the owner 12-byte element-list walk
//  (stdcall: the owner object): over the vt[3] / vt[7] chain's 12-byte node
//  array, dispatches each live node's vt[2] -- kind 2 through sub_1327ED0,
//  kind 5 through sub_13A77E0 (both [remaining stubs]).
static void sub_D95470(int a1)
{
    if (a1 != 0)
    {
        int v1 = (*(int (__thiscall **)(int))(*(DWORD *)a1 + 12))(a1);       // vt[3]
        if (v1 != 0)
        {
            int v2 = (*(int (__thiscall **)(int))(*(DWORD *)v1 + 28))(v1);   // vt[7]
            int node = *(DWORD *)(v2 + 0x14);
            int end = *(DWORD *)(v2 + 0x18);
            while (node != end)
            {
                int v5 = *(DWORD *)(node + 4);
                if (v5 != 0)
                {
                    if ((*(int (__thiscall **)(int))(*(DWORD *)v5 + 8))(v5) == 2)   // vt[2]
                        sub_1327ED0_stub(v5);
                    else if ((*(int (__thiscall **)(int))(*(DWORD *)v5 + 8))(v5) == 5)
                        sub_13A77E0_stub(v5);
                }
                node += 12;
            }
        }
    }
}

//  sub_10AA190  (0x10AA190 - 0x10AAxxx)  -- the sub_D9AA70 event-vector
//  lookup; [remaining stub]: unimplemented, so the gate reads as "closed".
static int sub_10AA190_stub(int a1)
{
    (void)a1;
    return 0;
}

//  sub_D9AA70  (0xD9AA70 - 0xD9AAA1)  -- the event-vector kind gate (stdcall:
//  the tag): when the sub_10AA190 vector is non-empty, returns 1 when its
//  first element's +0x24 field is 3.
static char sub_D9AA70(int a1)
{
    int v1 = sub_10AA190_stub(a1);
    if (v1 == 0)
        return 0;
    DWORD begin = *(DWORD *)(v1 + 8);
    if ((*(DWORD *)(v1 + 12) - begin) == 0)
        return 0;
    DWORD first = *(DWORD *)begin;
    return *(DWORD *)(first + 0x24) == 3;
}

// ================================================================
//  CornerBoxUpdate (sub_DA8DB0) -- the per-frame update of the CGUI
//  +0x5C popup manager (the achievement-corner-box / stat-comparison
//  timers), plus the widget-counter removal chain (CounterRemoveById
//  sub_D87DD0 / CounterEntryClear sub_D86EB0 / CounterActiveSweep
//  sub_D86D00 / CounterRepublishAll sub_10AB910 / CounterEntryRepublish
//  sub_10AB9B0 / SharedSlotValueOf sub_19FF550) and the entity busy
//  gate (EntityBusyQuery sub_AADAB0 / EntityBusyQueryBlock sub_AAD110 /
//  PendingEntityCount sub_659380 / SubObjField8C sub_659200).
// ================================================================

//  The popup manager's high-VA static globals (the originals in .data; the
//  project convention is a per-module static copy).  The five widget IDs are
//  the FNV-1a hashes the startup inits (sub_1A7AB70 / sub_1A7ABA0 /
//  sub_1A7ABD0 / sub_1A7AC00 / sub_1A7AC30, [remaining stubs]) publish into
//  them -- the same loop as Fnv1aHashString below.
static int g_dword_1DD4AB4 = (int)0x211764C4;   // 0x1DD4AB4 -- FNV-1a hash of "AchievementCornerBox"
static int g_dword_1DD4AB8 = (int)0x8D288FEE;   // 0x1DD4AB8 -- hash of "AchievementCornerBoxTitle"
static int g_dword_1DD4ABC = (int)0x50F9DE76;   // 0x1DD4ABC -- hash of "StatComparisonTitle"
static int g_dword_1DD4AC0 = (int)0x7345E018;   // 0x1DD4AC0 -- hash of "StatComparisonUpper"
static int g_dword_1DD4AC4 = (int)0x11C7B5FB;   // 0x1DD4AC4 -- hash of "StatComparisonLower"
static int g_dword_1DD4708 = (int)(DWORD)-1;    // 0x1DD4708 -- the counter republish collection tag (.data init -1)

//  The placeholder vftable the original writes for the CNetRemoveCounterPacket.
static void *g_CNetRemoveCounterPacketVtable[2] = { 0 };   // CNetRemoveCounterPacket::`vftable'

//  The deep leaves the chain below still runs through.  (sub_673E00 is now the
//  implemented CoreStateByteOf above -- the Recv3 worker pass renamed it.)
static int  sub_61ABB0_stub(int self, int a2) { (void)self; (void)a2; return 0; }   // 0x61ABB0 (thiscall + 1 stack arg)
static char sub_748AE0_stub(int self, char a1, char a2)                             // 0x748AE0 (thiscall + stdcall 2)
{
    (void)self; (void)a1; (void)a2;
    return 0;
}
static void sub_D87CA0_stub(int self) { (void)self; }                               // 0xD87CA0 (thiscall)

//  sub_659380  (0x659380 - 0x6593F4) -- the pending-entity count: when the VM
//  is live, the +0x100 field of the VM slot's +4 sub-object, plus the same
//  field of the engine's resolved sub-core (the sub_61ABB0 [remaining stub] /
//  CoreStateByteOf chain); plus the startup-component count
//  (GetStartupComponent -> StartupWorldFrame) when the gate byte is set.
static int PendingEntityCount(void)
{
    int count = 0;
    if (VMStateByte() != 0)
    {
        int slot = VmCoreSlot1C(KoreGetVMCore());
        count = (int)*(DWORD *)(*(DWORD *)(slot + 4) + 0x100);
        int core = KoreGetVMCore();
        if (core != 0)
        {
            int v4 = sub_61ABB0_stub((int)GetGameEngine(), core);
            if (v4 != 0 && CoreStateByteOf(v4) != 0)
                count += (int)*(DWORD *)(*(DWORD *)(VmCoreSlot1C(v4) + 4) + 0x100);
        }
    }
    if (StartupComponentGateByte() != 0)
        count += ((StartupWorldFrameFn)StartupWorldFrame)(GetStartupComponent());
    return count;
}

//  sub_659200  (0x659200 - 0x65920A) -- thiscall: the +0x8C field of the
//  object at (this + 4) (the same slot-read shape as SubObjSlot4 above).
static int SubObjField8C(int obj)
{
    return (int)*(DWORD *)(*(DWORD *)(obj + 4) + 0x8C);
}

//  sub_AAD110  (0xAAD110 - 0xAAD249) -- the entity +4 block's busy query:
//  1 when the +0x31 flag is set, or (the +0x59 flag is set and the
//  PendingEntityCount is under the +0x5C threshold).  Otherwise it walks the
//  +0x28 shared-node / +0x2C holder chain -- when the resolved entity's +0xAC
//  flag bit 1 is set and its +0x2C bit 25 is set, it reads the +0x50
//  {key, object} array (the +0xA8 index byte over the +0x58 table, or the
//  sub_640AC0 lower-bound for key 57) and runs the object's vt[26] (offset
//  0x68), returning its low byte when non-zero.  Tail: when the net host is
//  active and the +0x5A flag is set, it clears the flag and runs
//  sub_748AE0(GetNumBorrowedCores(), 0, 1) -- whose result the original
//  discards (the return register reloads the zeroed flag byte).
//  [NOT byte-identical] placement-dependent; the v9 == 0 guard below is the
//  original's unreachable fault path (the re-read holder is always live).
static char EntityBusyQueryBlock(int obj)
{
    char result = 0;
    if (*(BYTE *)(obj + 0x31) != 0)
        return 1;
    if (*(BYTE *)(obj + 0x59) != 0)
    {
        (void)VmCoreSlot1C(KoreGetVMCore());     // the dead slot resolve in the original
        if (PendingEntityCount() < *(int *)(obj + 0x5C))
            return 1;
    }
    {
        DWORD *node = (DWORD *)(obj + 0x28);
        int *v9 = 0;
        int *holder = (int *)*(int *)(obj + 0x2C);
        if (holder != 0)
        {
            if (*holder != 0)
            {
                int *v7 = (int *)*holder;
                if (v7 != 0 && (*(BYTE *)(v7 + 0xAC) & 2) != 0)
                {
                    int *v8 = (int *)*(int *)(obj + 0x2C);
                    if (*v8 != 0)
                        v9 = (int *)*v8;
                    else
                    {
                        PauseDebugSharedNodeRelease(node);
                        v9 = 0;
                    }
                }
            }
            else
                PauseDebugSharedNodeRelease(node);
        }
        if (v9 != 0 && ((*(DWORD *)(v9 + 0x2C) >> 25) & 1) != 0)
        {
            int idxObj = *(int *)(v9 + 0xA8);
            int key = 57;
            int *valueObj;
            if (idxObj != 0)
                valueObj = *(int **)(*(int *)(v9 + 0x58) + 8 * *(BYTE *)(idxObj + 0x39) + 4);
            else
            {
                DWORD *objp = (DWORD *)((char *)v9 + 0x50);
                DWORD pair[2];
                sub_640AC0(objp, pair, (DWORD *)&key);
                DWORD *sel = (DWORD *)pair[1];
                if (sel == (DWORD *)objp[3] || *(int *)sel > key)
                    sel = (DWORD *)objp[3];
                valueObj = (int *)*(DWORD *)(sel + 4);
            }
            int vtRes = (*(int (__thiscall **)(int))(*(DWORD *)valueObj + 0x68))((int)valueObj);
            result = (char)vtRes;                // the original truncates to the flag byte
            if (result != 0)
                return result;
        }
    }
    if (NetHostSideActive() != 0 && *(BYTE *)(obj + 0x5A) != 0)
    {
        *(BYTE *)(obj + 0x5A) = 0;
        (void)sub_748AE0_stub(EngineNetSaveGame((int)GetGameEngine()), 0, 1);
    }
    return result;
}

//  sub_AADAB0  (0xAADAB0 - 0xAADAB8) -- thiscall thunk: the busy query over
//  the object's +4 block.
static char EntityBusyQuery(int obj)
{
    return EntityBusyQueryBlock(obj + 4);
}

//  sub_19FF550  (0x19FF550 - 0x19FF55B) -- thiscall: the shared slot's value
//  pointer (*(*slot + 4)), or 0 when the slot is empty.
static int SharedSlotValueOf(int slot)
{
    int block = *(int *)slot;
    return block != 0 ? (int)*(DWORD *)(block + 4) : 0;
}

//  sub_10AB910  (0x10AB910 - 0x10AB951) -- stdcall (tag, mode): over the
//  sub_10AA190 [remaining stub] vector's 4-byte entries, publishes each
//  entry's (+4, +8) value/owner pair through sub_10146F0 with the mode.
static void CounterRepublishAll(int tag, int mode)
{
    int v2 = sub_10AA190_stub(tag);
    if (v2 != 0)
    {
        DWORD *p = *(DWORD **)(v2 + 8);
        DWORD *end = *(DWORD **)(v2 + 12);
        for (; p != end; p += 4)
        {
            DWORD *e = *(DWORD **)p;
            sub_10146F0((int)*(DWORD *)(e + 4), (int)*(DWORD *)(e + 8), mode);
        }
    }
}

//  sub_10AB9B0  (0x10AB9B0 - 0x10AB9FB) -- stdcall (tag, flag): the same
//  walk, but each entry's (+4, +8) pair goes through AttributePublishAndClear
//  with mode 2 (flag set) or mode 1.
static void CounterEntryRepublish(int tag, char flag)
{
    int v2 = sub_10AA190_stub(tag);
    if (v2 != 0)
    {
        DWORD *p = *(DWORD **)(v2 + 8);
        DWORD *end = *(DWORD **)(v2 + 12);
        for (; p != end; p += 4)
        {
            DWORD *e = *(DWORD **)p;
            AttributePublishAndClear((int)*(DWORD *)(e + 4), (int)*(DWORD *)(e + 8),
                                     flag != 0 ? 2 : 1);
        }
    }
}

//  sub_D86EB0  (0xD86EB0 - 0xD86F88) -- thiscall (obj, id): the counter-list
//  entry sweep -- for each 4-byte entry in [obj+8, obj+0xC] whose +0x10 id
//  field matches: clears the entry's +4 active flag; when its +8 publish flag
//  was set, clears it too and republishes through CounterEntryRepublish
//  (*(entry + 0x18), 0); and when the net host is active and the entry's +9
//  flag is set, sends the CNetRemoveCounterPacket (the id payload) over
//  sub_6A8690 [remaining stub].
static void CounterEntryClear(int obj, int id)
{
    DWORD *p = *(DWORD **)(obj + 8);
    DWORD *end = *(DWORD **)(obj + 0xC);
    for (; p != end; p += 4)
    {
        int entry = *(int *)p;
        if (*(int *)(entry + 0x10) == id)
        {
            char wasPublishing = *(BYTE *)(entry + 8) != 0;
            *(BYTE *)(entry + 4) = 0;
            if (!wasPublishing)
            {
                *(BYTE *)(entry + 8) = 0;
                int pd = GetCGuiPauseDebugSub();
                int vec = *(int *)(pd + 0x24);
                if (((*(DWORD *)(vec + 0x30) - *(DWORD *)(vec + 0x2C)) >> 2) <= 9u)
                    F3InvalidParam();
                CounterEntryRepublish(*(int *)(entry + 0x18), 0);
            }
            if (NetHostSideActive() != 0 && *(BYTE *)(entry + 9) != 0)
            {
                DWORD packet[2];
                sub_9EDBB0(packet);
                packet[0] = (DWORD)g_CNetRemoveCounterPacketVtable;
                packet[1] = (DWORD)id;
                (void)sub_6A8690_stub((int)packet);
                sub_9EDB40(packet);
            }
        }
    }
}

//  sub_D86D00  (0xD86D00 - 0xD86D86) -- thiscall: the counter-list active
//  sweep -- skips the entries whose +4 flag is clear; the first flagged
//  entry is queried through its vt[2] (offset 8) into a shared slot: when
//  the slot value is null (SharedSlotValueOf), the entry's flag clears and
//  the walk continues; otherwise the sweep returns 1 (an entry is still
//  active).  0 when the list is empty or no entry stayed active.
static int CounterActiveSweep(int obj)
{
    DWORD *p = *(DWORD **)(obj + 8);
    DWORD *end = *(DWORD **)(obj + 0xC);
    for (; p != end; p += 4)
    {
        int entry = *(int *)p;
        if (*(BYTE *)(entry + 4) == 0)
            continue;
        DWORD slot;
        int (__thiscall *q)(int, DWORD *) =
            (int (__thiscall *)(int, DWORD *))(*(DWORD *)entry + 8);
        q(entry, &slot);
        int alive = SharedSlotValueOf((int)&slot) != 0;
        ReleaseSharedSlotWide((F3SharedBuffer **)&slot);
        if (alive)
            return 1;
    }
    return 0;
}

//  sub_D87DD0  (0xD87DD0 - 0xD87E25) -- thiscall (obj, id): the counter
//  removal -- CounterEntryClear(obj, id) drops the matching entries,
//  sub_D87CA0 [remaining stub] resets the list state, and when
//  CounterActiveSweep(obj) finds no active entry left, the whole counter
//  collection republishes through CounterRepublishAll(g_dword_1DD4708, 4).
static int CounterRemoveById(int obj, int id)
{
    CounterEntryClear(obj, id);
    sub_D87CA0_stub(obj);
    int result = CounterActiveSweep(obj);
    if ((BYTE)result == 0)
    {
        int pd = GetCGuiPauseDebugSub();
        int vec = *(int *)(pd + 0x24);
        if (((*(DWORD *)(vec + 0x30) - *(DWORD *)(vec + 0x2C)) >> 2) <= 3u)
            F3InvalidParam();
        CounterRepublishAll(g_dword_1DD4708, 4);
    }
    return result;
}

//  CornerBoxUpdate  (sub_DA8DB0, 0xDA8DB0 - 0xDA8E92) -- the per-frame
//  update of the CGUI +0x5C popup manager (thiscall + retn 4: the object in
//  ECX, the engine-time delta in ms on the stack, the callee cleans).  It
//  stores the delta at +0x14; when the +0 state is 0 the manager is idle and
//  it bails.  Otherwise, when the delta exceeds the +8 threshold OR the
//  entity busy gate (SubObjField8C over the VM slot + EntityBusyQuery)
//  fires, the state machine runs: state 1 (the achievement corner box)
//  removes the "AchievementCornerBoxTitle" counter, then the
//  "AchievementCornerBox" counter; state 2 (the stat comparison) first
//  resets the +0xC / +0x10 float pair to the NaN bit pattern, then removes
//  "StatComparisonTitle", "StatComparisonUpper" and "StatComparisonLower".
//  Any other state skips the removals.  The tail resets the state to 0 and
//  clears the +4 name slot (SetSaveGamePath, the empty string).  The counter
//  removes run over the CGUI +0x1C sub-object's +0x48 counter list
//  (CounterRemoveById).
//  [NOT byte-identical] placement-dependent (the E8 calls + the high-VA
//  globals g_dword_1DD4AB4 .. g_dword_1DD4AC4).
static void CornerBoxUpdate(void *obj, float a2)
{
    char *o = (char *)obj;
    int state = (int)*(DWORD *)o;
    *(float *)(o + 0x14) = a2;
    if (state == 0)
        return;
    if (a2 > *(float *)(o + 8)
        || EntityBusyQuery(SubObjField8C(VmCoreSlot1C(KoreGetVMCore()))) != 0)
    {
        int lastId;
        DWORD cgui;
        if (state == 1)
        {
            cgui = GetCGuiThisObject();
            CounterRemoveById((int)*(DWORD *)(*(DWORD *)(cgui + 0x1C) + 0x48),
                              g_dword_1DD4AB8);
            lastId = g_dword_1DD4AB4;
        }
        else if (state == 2)
        {
            *(DWORD *)(o + 0x0C) = (DWORD)-1;    // the float NaN bit pattern
            *(DWORD *)(o + 0x10) = (DWORD)-1;
            cgui = GetCGuiThisObject();
            CounterRemoveById((int)*(DWORD *)(*(DWORD *)(cgui + 0x1C) + 0x48),
                              g_dword_1DD4ABC);
            cgui = GetCGuiThisObject();
            CounterRemoveById((int)*(DWORD *)(*(DWORD *)(cgui + 0x1C) + 0x48),
                              g_dword_1DD4AC0);
            lastId = g_dword_1DD4AC4;
        }
        else
            goto done;
        cgui = GetCGuiThisObject();
        CounterRemoveById((int)*(DWORD *)(*(DWORD *)(cgui + 0x1C) + 0x48), lastId);
    done:
        *(DWORD *)o = 0;
        SetSaveGamePath((F3SharedBuffer **)(o + 4), "");
    }
}

//  sub_D72D90  (0xD72D90 - 0xD72EB2)  -- the byte[this+0x94] one-shot menu
//  publish; [remaining stub]: the deep chain (sub_1A00310 /
//  AssignSharedSlotWide / sub_7D87F0 / sub_101A3D0 / sub_7D8280 / sub_101AA70
//  / sub_7D7E40) is unimplemented.
static void sub_D72D90_stub(DWORD obj)
{
    (void)obj;
}

//  sub_BB0EC0  (0xBB0EC0 - 0xBB0EEE)  -- the VM entity mode-1 gate: when the
//  VM is live, returns 1 when the VM entity's sub-object vt[4]() == 1.
static char sub_BB0EC0(void)
{
    if (VMStateByte() == 0)
        return 0;
    int sub = EntitySubObject((void *)VMEntityOfCore(KoreGetVMCore()));
    return (*(int (__thiscall **)(int))(*(DWORD *)sub + 4))(sub) == 1;
}

//  sub_DA6210  (0xDA6210 - 0xDA62xx)  -- the +4 sub-object state read;
//  [remaining stub]: the vt[10] dispatch / the node walk is unimplemented,
//  so this returns 0 (the sub_BBD710 gate reads as "closed").
static int sub_DA6210_stub(int *obj)
{
    (void)obj;
    return 0;
}

//  sub_BBD710  (0xBBD710 - 0xBBD732)  -- the pause-debug state gate
//  (thiscall): returns 1 when the +4 sub-object's sub_DA6210 state is
//  11 / 12 / 13 / 20.
static char sub_BBD710(void *obj)
{
    int v1 = sub_DA6210_stub((int *)((char *)obj + 4));
    return v1 == 11 || v1 == 12 || v1 == 13 || v1 == 20;
}

//  sub_B83380  (0xB83380 - 0xB833xx)  -- the mini-game-bar state step;
//  [remaining stub]: unimplemented.
static int sub_B83380_stub(int obj)
{
    (void)obj;
    return 0;
}

//  sub_B83D50  (0xB83D50 - 0xB83D5E)  -- the guarded mini-game-bar step
//  (thiscall): when the +8 flag is set, runs sub_B83380 ([remaining stub])
//  over the +0 owner; otherwise returns the stale eax (the caller ignores
//  it -- 0 here).
static int sub_B83D50(void *obj)
{
    if (((BYTE *)obj)[8] != 0)
        return sub_B83380_stub(*(DWORD *)obj);
    return 0;
}

//  sub_138DB20  (0x138DB20 - 0x138E1B0, 1,712 B)  -- the +0x28 panel
//  per-frame step (thiscall: the panel + the float time delta); [remaining
//  stub]: the deep chain (sub_640AC0 / PauseDebugSharedNodeRelease / the
//  ~40-call body) is unimplemented.
static void sub_138DB20_stub(int obj, float a2)
{
    (void)obj; (void)a2;
}

//  sub_119BA40  (0x119BA40 - 0x119BA44)  -- the panel refcount bump:
//  ++*(DWORD *)(obj + 0x38).
static void sub_119BA40(void *obj)
{
    *(DWORD *)((char *)obj + 0x38) += 1;
}

//  sub_1016850  (0x1016850 - 0x101697A)  -- the resolved-SimValue publish
//  (cdecl: the resolved value, the owner); [remaining stub]: the
//  sub_6B3310 / sub_1016440 / sub_132AC40 / sub_6B29B0 chain is
//  unimplemented.
static void sub_1016850_stub(int a1, int a2)
{
    (void)a1; (void)a2;
}

//  sub_1014550  (0x1014550 - 0x101457D)  -- the attribute-presence test
//  (cdecl: the value, the owner): the owner's vt[8] object's vt[19](value,
//  0x2000) result.
static char sub_1014550(int a1, int a2)
{
    if (a1 == 0 || a2 == 0)
        return 0;
    int v2 = (*(int (__thiscall **)(int))(*(DWORD *)a2 + 32))(a2);   // vt[8]
    return (*(int (__thiscall **)(int, int, int))(*(DWORD *)v2 + 76))(v2, a1, 0x2000);
}

//  sub_D70040  (0xD70040 - 0xD70079)  -- the Scene.Layer opacity-0 reset
//  (thiscall: the menu object): publishes the
//  "setAttribute(getElement('Scene.Layer'), 'opacity', 0)" slot through
//  sub_10146D0 ([remaining stub]) over the owner and re-arms the [this+0xC]
//  publish counter to dword_1D14E6C (3).
static void sub_D70040(DWORD obj)
{
    F3SharedBuffer *slot;
    SetSharedSlot(&slot, "setAttribute(getElement('Scene.Layer'), 'opacity', 0)", -1);
    sub_10146D0_stub(&slot, (int)*(DWORD *)obj);
    ReleaseSharedSlot(&slot);
    *(DWORD *)(obj + 0xC) = g_dword_1D14E6C;
}

//  sub_D2F7F0  (0xD2F7F0 - 0xD2F88C)  -- the sub_D701B0 bank-load step;
//  [remaining stub]: unimplemented.
static void sub_D2F7F0_stub(int thisObj, int a1, int a2)
{
    (void)thisObj; (void)a1; (void)a2;
}

//  sub_851820  (0x851820 - 0x8518xx)  -- the sub_D701B0 UI step;
//  [remaining stub]: unimplemented.
static int sub_851820_stub(int thisObj, int a1)
{
    (void)thisObj; (void)a1;
    return 0;
}

//  sub_D2F9E0  (0xD2F9E0 - 0xD2FAxx)  -- the sub_D701B0 UI step;
//  [remaining stub]: unimplemented.
static int sub_D2F9E0_stub(int thisObj, int a1)
{
    (void)thisObj; (void)a1;
    return 0;
}

//  sub_D701B0  (0xD701B0 - 0xD70218)  -- the menu's lazy bank load
//  (thiscall: the menu object; the same function CGuiActivate runs over the
//  +0x44 object): when the VM is live, publishes the "InteractionMode.bgf"
//  slot, runs the sub_D2F7F0 load step over the CGUI +0x34 object, then the
//  sub_851820 / sub_D2F9E0 UI steps (all [remaining stubs]).  The original's
//  dead GetCGuiThisObject ecx loads are dropped.
static char sub_D701B0(void *obj)
{
    if (VMStateByte() == 0)
        return 0;
    F3SharedBuffer *slot;
    SetSharedSlot(&slot, "InteractionMode.bgf", -1);
    (void)sub_D2F7F0_stub((int)*(DWORD *)(GetCGuiThisObject() + 0x34),
                          (int)obj, (int)&slot);
    ReleaseSharedSlot(&slot);
    DWORD cgui = GetCGuiThisObject();
    (void)sub_851820_stub((int)*(DWORD *)(*(DWORD *)(cgui + 0x18) + 0x24),
                          *(DWORD *)obj);
    cgui = GetCGuiThisObject();
    return (char)sub_D2F9E0_stub((int)*(DWORD *)(cgui + 0x2C), *(DWORD *)obj);
}

//  InteractionMenuUpdate  (sub_D72EC0, 0xD72EC0 - 0xD73230) -- the +0x44
//  interaction-menu per-frame update (thiscall: this = the menu object, a2 =
//  the engine-time delta in milliseconds from sub_6ACB40 over the CGUI
//  object; the caller CGuiFrameUpdate runs it only while the menu's owner
//  slot ([this]) is live).  The faithful outer structure:
//
//    * the lazy bank load: when [this] is null and the g_byte_1DBDC3F UI gate
//      is clear, run sub_D701B0 (the "InteractionMode.bgf" load) and, when
//      both the +4 byte and the +0x10 field are still zero, seed
//      [this+0x10] = 1;
//    * the +9-gated attribute resolve: when [this] is live and byte[this+9]
//      is set, resolve the g_dword_1DD4324 SimValue slot against the owner
//      (SimValueResolve) and -- when found -- publish it through sub_10146F0
//      (the owner vt[9]/vt[8] attribute dispatch with [this+0x40] as the
//      mode) and clear byte[this+9];
//    * the +0x10 countdown: while [this+0x10] > 0, decrement it and, when the
//      owner is live -- at 1, run sub_1016AB0(sub_10152C0(owner), owner, 0,
//      0); at 0, run sub_D95470(owner) plus the owner vt[23](1) / vt[25](1)
//      pair;
//    * when byte[this+4] is set and [this] is live (the menu is open):
//      - the [this+0xC]-counted "setAttribute(getElement('Scene.Layer'),
//        'opacity', 100)" publish (SetSharedSlot + sub_10146D0 + release);
//      - the +0x60 deferred-panel counter: > 3 tears the +0x18 panel down
//        (its vt[1]) and latches -1, otherwise (>= 0) increments;
//      - the byte[this+0x94] one-shot gate: the CGuiPauseDebugSub +0x24
//        vector capacity guard (count <= 5 -> F3InvalidParam) + the
//        sub_D9AA70(g_dword_1DD4360) gate -> sub_D72D90(this) + clear;
//      - the gate chain: sub_BB0EC0 (the VM entity mode-1 gate) OR the
//        [[[cgui+0x18]]+0x3C] byte OR sub_BBD710([[cgui+0x18]+0x34]) -- when
//        the gate is open, latch byte[this+7] (publishing mode 2 through
//        sub_10146F0) and exit;
//      - else the byte[this+7] clear (the sub_1014550 re-check + the mode-1
//        publish), then the byte[this+8] pause-debug toggle (the
//        PauseDebugPairHasEntry gate over [[cgui+0x18]+0x34]: set + mode 2,
//        or clear + mode 1 +
//        sub_D70040's opacity-0 reset);
//      - when byte[this+6] is set, the InteractionMenuClose(this,
//        byte[this+0x95]) close (the return value carries through);
//      - else the +0x1C mini-game-bar step (sub_B83D50 when its +8 flag is
//        set), the +0x28 panel step (sub_138DB20 with the time delta when
//        its +0xC flag is set), and the +0x18 panel step (the vt[13] time
//        call when its +0x28 flag is set, the sub_119BA40 refcount bump, the
//        vt[7] / vt[8] dispatches) plus the g_byte_1D14F87-gated
//        g_dword_1DD4280 / g_dword_1DD4284 SimValue resolve + sub_1016850
//        publish pair;
//    * else (the menu is closed): the [this+0x14] == 5 gate clears
//      byte[this+6].
//
//  The original returns a merged tail register (the decompiler's LOBYTE(v5)
//  chain over the counter and the last call's result); the sole caller
//  ignores it, so this reimplementation returns the InteractionMenuClose
//  result on the close path and 0 otherwise.
//  [NOT byte-identical] placement-dependent (the E8 calls + the high-VA
//  globals byte_1DBDC3F / dword_1DD4360 / dword_1DD4324 / dword_1DD4280 /
//  dword_1DD4284 / byte_1D14F87 / dword_1D14E6C, all static module globals).
static int InteractionMenuUpdate(DWORD menuObj, float a2)
{
    char *o = (char *)menuObj;

    //  the lazy bank load.
    if (*(DWORD *)o == 0)
    {
        if (g_byte_1DBDC3F == 0)
        {
            sub_D701B0((void *)o);
            if ((BYTE)o[4] == 0 && *(DWORD *)(o + 0x10) == 0)
                *(DWORD *)(o + 0x10) = 1;
        }
    }

    //  the +9-gated attribute resolve.
    if (*(DWORD *)o != 0 && (BYTE)o[9] != 0)
    {
        F3SharedBuffer *local;
        RefSharedSlot(&local, &g_dword_1DD4324);
        int found = SimValueResolve(local, *(DWORD *)o);
        if (found != 0)
        {
            sub_10146F0(found, *(DWORD *)o, *(DWORD *)(o + 0x40));
            o[9] = 0;
        }
    }

    //  the +0x10 countdown.
    int countdown = *(DWORD *)(o + 0x10);
    if (countdown > 0)
    {
        DWORD owner = *(DWORD *)o;
        countdown -= 1;
        *(DWORD *)(o + 0x10) = countdown;
        if (owner != 0)
        {
            if (countdown == 1)
            {
                sub_1016AB0(sub_10152C0(owner), owner, 0, 0);
            }
            else if (countdown == 0)
            {
                sub_D95470(owner);
                (*(void (__thiscall *)(int, int))(*(DWORD *)(*(DWORD *)owner + 0x5C)))((int)owner, 1);
                (*(void (__thiscall *)(int, int))(*(DWORD *)(*(DWORD *)owner + 0x64)))((int)owner, 1);
            }
        }
    }

    if ((BYTE)o[4] != 0 && *(DWORD *)o != 0)
    {
        //  the [this+0xC]-counted Scene.Layer opacity publish.
        if (*(DWORD *)(o + 0xC) > 0)
        {
            F3SharedBuffer *slot;
            SetSharedSlot(&slot,
                          "setAttribute(getElement('Scene.Layer'), 'opacity', 100)", -1);
            sub_10146D0_stub(&slot, *(DWORD *)o);
            ReleaseSharedSlot(&slot);
            *(DWORD *)(o + 0xC) -= 1;
        }

        //  the +0x60 deferred-panel counter.
        int v8 = *(DWORD *)(o + 0x60);
        if (v8 > 3)
        {
            DWORD panel = *(DWORD *)(o + 0x18);
            if (panel != 0)
            {
                (*(void (__thiscall *)(int))(*(DWORD *)panel + 4))((int)panel);   // vt[1]
                *(DWORD *)(o + 0x60) = -1;
            }
        }
        else if (v8 >= 0)
        {
            *(DWORD *)(o + 0x60) = v8 + 1;
        }

        //  the byte[this+0x94] one-shot publish gate.
        if ((BYTE)o[0x94] != 0)
        {
            DWORD vec = *(DWORD *)(GetCGuiPauseDebugSub() + 0x24);
            unsigned int count =
                (unsigned int)((*(DWORD *)(vec + 0x30) - *(DWORD *)(vec + 0x2C)) >> 2);
            if (count <= 5)
                F3InvalidParam();
            if (sub_D9AA70(g_dword_1DD4360) != 0)
            {
                sub_D72D90_stub((DWORD)o);
                o[0x94] = 0;
            }
        }

        //  the gate chain: the VM entity mode-1 gate, the [[[cgui+0x18]]+0x3C]
        //  byte gate and the sub_BBD710 state gate.
        char gate = sub_BB0EC0();
        if (gate == 0)
        {
            DWORD panel = *(DWORD *)(GetCGuiThisObject() + 0x18);
            gate = (*(BYTE *)(*(DWORD *)(panel + 0x3C)) != 0);
        }
        if (gate == 0)
        {
            DWORD panel = *(DWORD *)(GetCGuiThisObject() + 0x18);
            gate = sub_BBD710((void *)(*(DWORD *)(panel + 0x34)));
        }

        if (gate != 0)
        {
            //  the gate is open: latch byte[this+7] and exit.
            if ((BYTE)o[7] == 0)
            {
                o[7] = 1;
                DWORD owner = *(DWORD *)o;
                if (owner != 0)
                    sub_10146F0(sub_10152C0(owner), owner, 2);
            }
            return 0;
        }

        //  the byte[this+7] clear (the sub_1014550 re-check).
        if ((BYTE)o[7] != 0)
        {
            DWORD owner = *(DWORD *)o;
            if (owner != 0 && sub_1014550(sub_10152C0(owner), owner) != 0)
            {
                o[7] = 0;
                sub_10146F0(sub_10152C0(owner), owner, 1);
            }
        }

        //  the byte[this+8] pause-debug toggle.
        DWORD cgui = GetCGuiThisObject();
        if (PauseDebugPairHasEntry((int)(*(DWORD *)(*(DWORD *)(cgui + 0x18) + 0x34))) != 0)
        {
            if ((BYTE)o[8] == 0)
            {
                o[8] = 1;
                DWORD owner = *(DWORD *)o;
                if (owner != 0)
                    sub_10146F0(sub_10152C0(owner), owner, 2);
            }
        }
        else if ((BYTE)o[8] != 0)
        {
            o[8] = 0;
            DWORD owner = *(DWORD *)o;
            if (owner != 0)
            {
                sub_10146F0(sub_10152C0(owner), owner, 1);
                sub_D70040((DWORD)o);
            }
        }

        //  the +6 close gate.
        if ((BYTE)o[6] != 0)
            return InteractionMenuClose((DWORD)o, (BYTE)o[0x95]);

        //  the +0x1C mini-game-bar step.
        DWORD p1C = *(DWORD *)(o + 0x1C);
        if (p1C != 0 && ((BYTE *)p1C)[8] != 0)
            (void)sub_B83D50((void *)p1C);

        //  the +0x28 panel step (the time delta).
        DWORD p28 = *(DWORD *)(o + 0x28);
        if (p28 != 0 && ((BYTE *)p28)[0xC] != 0)
            sub_138DB20_stub((int)p28, a2);

        //  the +0x18 panel step.
        DWORD panel = *(DWORD *)(o + 0x18);
        if (panel == 0)
            return 0;
        if (((BYTE *)panel)[0x28] != 0)
            (*(void (__thiscall *)(int, float))(*(DWORD *)panel + 0x34))((int)panel, a2);   // vt[13]
        sub_119BA40((void *)panel);
        (*(void (__thiscall *)(int))(*(DWORD *)panel + 0x1C))((int)panel);                  // vt[7]
        (*(void (__thiscall *)(int))(*(DWORD *)panel + 0x20))((int)panel);                  // vt[8]

        //  the g_byte_1D14F87-gated SimValue publish pair.
        if (g_byte_1D14F87 != 0)
        {
            DWORD owner = *(DWORD *)o;
            F3SharedBuffer *local;
            RefSharedSlot(&local, &g_dword_1DD4280);
            sub_1016850_stub(SimValueResolve(local, owner), owner);
            RefSharedSlot(&local, &g_dword_1DD4284);
            sub_1016850_stub(SimValueResolve(local, owner), owner);
        }
        return 0;
    }
    else if (*(DWORD *)(o + 0x14) == 5 && (BYTE)o[6] != 0)
    {
        //  the menu is closed: the [this+0x14] == 5 gate clears byte[this+6].
        o[6] = 0;
    }
    return 0;
}

// ============================================================
//  GamerpicCacheUpdate (sub_D7A690) -- the async XUser profile-settings /
//  gamer-picture cache of the loader object at CGUI + 0x50
// ============================================================

//  The 12-byte settings descriptor both XUserReadProfileSettings calls pass
//  as pFields (the original's unk_1B2A200, .rdata):
//  { 0F 00 64 40 5C 1C 7C 3F 5C 1C 7C 3F }.
static const unsigned char g_unk_1B2A200[12] =
    { 0x0F, 0x00, 0x64, 0x40, 0x5C, 0x1C, 0x7C, 0x3F, 0x5C, 0x1C, 0x7C, 0x3F };

//  sub_912C10  (0x912C10 - 0x912C1F) -- the +0x14 chain read: when
//  *(obj + 0x14) is live, return *(that + 0x34), else -1.
static int sub_912C10(int obj)
{
    int v1 = *(int *)(obj + 0x14);
    if (v1 != 0)
        return *(int *)(v1 + 0x34);
    return -1;
}

//  sub_4F9160  (0x4F9160 - 0x4F9194) -- the pending-request slot sync
//  (thiscall on obj + 0x48): when +0x08 != +0x0C, copy +0x08 onto +0x0C
//  (the case-2 gate then reads the two slots equal and stands down).
static void sub_4F9160(int obj)
{
    if (*(int *)(obj + 8) != *(int *)(obj + 12))
        *(int *)(obj + 12) = *(int *)(obj + 8);
}

//  sub_463220  (0x463220 - 0x463239) -- the asset-reader release (thiscall
//  on obj + 0x48 -- the preserved ecx is sub_4632D0's this, a1 = the
//  reader): zero the local flag, forward to sub_4632D0(this, a1, &flag)
//  -- [remaining stub] the deep chain.
static int sub_463220_stub(int obj, int a1)
{
    (void)obj; (void)a1;
    return 0;
}

//  sub_D7A540  (0xD7A540 - 0xD7A685) -- the tree-entry commit (stdcall,
//  a1 = obj + 0x40): format the 64-bit xuid via SharedSlotFormat "%I64u" +
//  KorePushString, build the mist instance (sub_19DAE80 / sub_D95130 /
//  KoreFinishMistInstance), then sub_D7B7F0 / sub_D79BF0 /
//  KoreCommitRecordBuffer / sub_D79B90 -- [remaining stub] the deep chain.
static int sub_D7A540_stub(int a1)
{
    (void)a1;
    return 0;
}

//  sub_D7B7F0  (0xD7B7F0 - 0xD7B8C4) -- the sorted-tree find-or-insert
//  (thiscall: the loader object, a2 = obj + 0x40): the sub_D798A0 key prep,
//  the sub_D79840 / sub_D7B5C0 insert path and the sub_D79B90 pair, returning
//  node + 24 -- [remaining stub] the deep chain.  The stub returns 0, so the
//  case 2/3 callers' *(node + 24) reads stay dormant until the tree machinery
//  lands (the loader itself is null in this build).
static int sub_D7B7F0_stub(DWORD obj, DWORD key)
{
    (void)obj; (void)key;
    return 0;
}

//  FindSigninUserByXuid  (sub_771E00, 0x771E00 - 0x771F45) -- the signed-in
//  user lookup (thiscall on the CNetUserManager): scan the four 32-byte user
//  slots (the +0x14 array, +0x18 end), and for each live slot (byte 0 or 1
//  set, byte 2 clear) match the 64-bit xuid against XUserGetSigninInfo(user,
//  2) then XUserGetSigninInfo(user, 1) (the 40-byte out buffer's first 8
//  bytes); on a match write the user index to pOut and return 1, else 0.
static int FindSigninUserByXuid(int obj, __int64 xuid, int *pOut)
{
    DWORD *array = *(DWORD **)((char *)obj + 0x14);
    int count = ((int)*(DWORD *)((char *)obj + 0x18) - (int)array) >> 5;
    int v3 = 0;
    for (int i = 0; i < 0x80; i += 32)
    {
        if (v3 <= 3)
        {
            if (v3 >= count)
                F3InvalidParam();
            BYTE *v6 = (BYTE *)((char *)array + i);
            if ((v6[1] != 0 || v6[0] != 0) && v6[2] == 0)
            {
                __int64 buf[5];              // the 40-byte sign-in out buffer
                buf[0] = 0; buf[1] = 0; buf[2] = 0; buf[3] = 0; buf[4] = 0;
                if (XUserGetSigninInfo(v3, 2, buf) == 0
                    && *(__int64 *)buf == xuid)
                {
                    *pOut = v3;
                    return 1;
                }
                buf[0] = 0; buf[1] = 0; buf[2] = 0; buf[3] = 0; buf[4] = 0;
                if (XUserGetSigninInfo(v3, 1, buf) == 0
                    && *(__int64 *)buf == xuid)
                {
                    *pOut = v3;
                    return 1;
                }
            }
        }
        ++v3;
    }
    return 0;
}

//  PendingQueuePeek  (sub_D7AB50, 0xD7AB50 - 0xD7AB76) -- the pending-queue
//  front peek (thiscall: the +0x20 queue-head block): read the +0x14
//  sentinel pointer and the +0x00 block, assert the block live and the front
//  entry != the sentinel, and return entry + 8 (the 8-byte xuid pair lives
//  at entry + 8 / +12).
static DWORD *PendingQueuePeek(DWORD *queueHead)
{
    DWORD *sentinel = *(DWORD **)((char *)queueHead + 0x14);
    DWORD *block = *(DWORD **)queueHead;
    DWORD *entry = *(DWORD **)sentinel;
    if (block == 0)
        F3InvalidParam();
    //  block[0] back-points to the head itself; the null-block path reads
    //  VA 0x14 (the original's ecx = 0 quirk).
    DWORD *x = (block != 0) ? (DWORD *)block[0] : 0;
    if (entry == (DWORD *)*(DWORD *)((char *)x + 0x14))
        F3InvalidParam();
    return entry + 8;
}

//  PendingQueuePopEntry  (sub_D7AB90, 0xD7AB90 - 0xD7AC13) -- the
//  pending-queue pop core (thiscall: the +0x20 queue-head block; a2 = the
//  out {head[0], next} pair, a3 = the block, a4 = the front entry): assert
//  the block live and the entry != the sentinel, capture entry[0] (the next
//  entry), and -- when the entry is not the sentinel -- unlink it
//  (entry[1][0] = entry[0]; entry[0][4] = entry[1]), LHFree it and decrement
//  the +0x18 count.  The out pair is {head[0], next}.
static DWORD *PendingQueuePopEntry(DWORD *head, DWORD *a2, DWORD *a3, DWORD *a4)
{
    int block0 = 0;
    if (a3 != 0)
        block0 = (int)*(DWORD *)a3;         // block[0] -- back-points to the head
    else
        F3InvalidParam();
    if ((int)a4 == *(int *)(block0 + 0x14)) // the front entry == the sentinel
        F3InvalidParam();                   // (block0 = 0 -> reads VA 0x14)
    int next = (int)*(DWORD *)a4;           // entry[0]
    if ((int)a4 != *(int *)((char *)head + 0x14))
    {
        *(DWORD *)a4[1] = a4[0];            // entry[1][0] = entry[0]
        *(DWORD *)(a4[0] + 4) = a4[1];      // entry[0][4] = entry[1]
        LHFree(a4);
        --*(int *)((char *)head + 0x18);    // --head[6]
    }
    a2[0] = 0;
    a2[1] = (DWORD)next;
    a2[0] = (int)*(DWORD *)head;            // a2[0] = head[0]
    return a2;
}

//  PendingQueuePop  (sub_D7AC60, 0xD7AC60 - 0xD7AC7A) -- the pending-queue
//  pop wrapper: PendingQueuePopEntry(&local, block, sentinel[0]) with the
//  out pair discarded (the original's retn-4 + add-8 dance is plain cdecl
//  here).
static void PendingQueuePop(DWORD *head)
{
    DWORD *block = *(DWORD **)head;                    // [obj + 0x20]
    DWORD *sentinel = *(DWORD **)((char *)head + 0x14);
    DWORD out[2];
    PendingQueuePopEntry(head, out, block, *(DWORD **)sentinel);
}

//  TreeNextNode  (sub_D79900, 0xD79900 - 0xD79963) -- the in-order successor
//  step of the loader's sorted tree (thiscall: this = the 8-byte
//  {block, node} pair -- the +0x00 iterator block and the node pointer).
//  Assert the block live, then advance the node: the node's +0x08 right
//  child when it is not the sentinel (descending to its leftmost
//  descendant), else climbing the +0x04 parent chain while the node is the
//  parent's right child.  The sentinel flag is the byte at +0x29 (41).
//  A sentinel node tail-jumps to the invalid-parameter handler without
//  writing a successor back, so this returns early.
static void TreeNextNode(DWORD *iter)
{
    DWORD *block = (DWORD *)iter[0];
    DWORD *node = (DWORD *)iter[1];
    if (block == 0)
        F3InvalidParam();
    if (((BYTE *)node)[0x29] != 0)
    {
        F3InvalidParam();
        return;
    }
    if (((BYTE *)(DWORD *)node[2])[0x29] == 0)  // the right child is live
    {
        DWORD *l = (DWORD *)node[0];            // right->left
        if (((BYTE *)l)[0x29] == 0)
        {
            do
            {
                node = l;
                l = (DWORD *)node[0];
            } while (((BYTE *)l)[0x29] == 0);
        }
        else
        {
            node = (DWORD *)node[2];            // right itself
        }
    }
    else                                       // the right child is the sentinel
    {
        DWORD *parent = (DWORD *)node[1];
        if (((BYTE *)parent)[0x29] != 0)
        {
            node = parent;
        }
        else
        {
            for (;;)
            {
                if (node != (DWORD *)parent[2])
                {
                    node = parent;
                    break;
                }
                node = parent;
                parent = (DWORD *)parent[1];
                if (((BYTE *)parent)[0x29] != 0)
                {
                    node = parent;
                    break;
                }
            }
        }
    }
    iter[1] = (DWORD)node;
}

//  sub_19DB010  (0x19DB010 - 0x19DB02D) -- the CR-guarded +0x14 read
//  (thiscall).  The a2/a3 stack args are never read (bare `retn`): the
//  caller leaves them on the stack and the trailing
//  XUserReadGamerpictureByKey call consumes them as its a4..a6.
static int sub_19DB010(int obj, int a2, int a3)
{
    (void)a2; (void)a3;
    EnterCriticalSection((LPCRITICAL_SECTION)(obj + 0x1C));
    int result = *(int *)(obj + 0x14);
    LeaveCriticalSection((LPCRITICAL_SECTION)(obj + 0x1C));
    return result;
}

//  sub_19DB030  (0x19DB030 - 0x19DB04D) -- the CR-guarded +0x10 read
//  (thiscall; a2 is never read -- bare `retn`, the caller leaves it on the
//  stack for the trailing XUserReadGamerpictureByKey call).
static int sub_19DB030(int obj, int a2)
{
    (void)a2;
    EnterCriticalSection((LPCRITICAL_SECTION)(obj + 0x1C));
    int result = *(int *)(obj + 0x10);
    LeaveCriticalSection((LPCRITICAL_SECTION)(obj + 0x1C));
    return result;
}

//  sub_19DAF20  (0x19DAF20 - 0x19DAFA2) -- the in-place slot constructor
//  (thiscall, retn 4): *obj = the CEnginePrimitiveUpdateCustomAtlasTexture
//  vftable (0x1BE3B48); *(obj + 4) = value; when value is live the refcount
//  at +4 is incremented then decremented, and the value's vt[1] release
//  dispatch runs when the decrement reaches zero.
static DWORD *sub_19DAF20(DWORD *obj, DWORD value)
{
    *(DWORD *)obj = (DWORD)0x01BE3B48;
    *(DWORD *)(obj + 4) = value;
    if (value != 0)
    {
        InterlockedIncrement((volatile LONG *)(value + 4));
        if (InterlockedDecrement((volatile LONG *)(value + 4)) == 0)
        {
            void (__thiscall *fn)(DWORD) =
                (void (__thiscall *)(DWORD))*(DWORD *)(*(DWORD *)value + 4);
            fn(value);
        }
    }
    return obj;
}

//  sub_19DD430  (0x19DD430 - 0x19DD437) -- *obj = the CEnginePrimitiveUpdate
//  vftable (0x1BE37C4) (thiscall) -- the local-slot vtable reset.
static void sub_19DD430(DWORD *obj)
{
    *(DWORD *)obj = (DWORD)0x01BE37C4;
}

//  sub_4268B0  (0x4268B0 - 0x42690E) -- the local-slot release (thiscall):
//  when *(obj + 4) is live, decrement its +4 refcount and, at zero, run the
//  object's vt[1] release dispatch; clear the slot and reset *obj to the
//  CEnginePrimitiveUpdate vftable (0x1BE37C4).  Returns the decrement /
//  dispatch result (unspecified when the slot was empty -- the original
//  leaves eax there, so this mirrors a zero-initialised return).
static int sub_4268B0(DWORD *obj)
{
    DWORD v2 = *(DWORD *)(obj + 4);
    int result = 0;
    if (v2 != 0)
    {
        result = InterlockedDecrement((volatile LONG *)(v2 + 4));
        if (result == 0)
        {
            int (__thiscall *fn)(DWORD) =
                (int (__thiscall *)(DWORD))*(DWORD *)(*(DWORD *)v2 + 4);
            result = fn(v2);
        }
        *(DWORD *)(obj + 4) = 0;
    }
    *(DWORD *)obj = (DWORD)0x01BE37C4;
    return result;
}

//  qword_1BF9468 -- the -1.0 time sentinel sub_19D5C50 substitutes via
//  GetEngineTime() (the same 0xBFF0000000000000 the CNetSaveGame +0x160
//  slot stores in gamethread.cpp).
static double g_dbl_1BF9468 = -1.0;

//  sub_19D0CE0  (0x19D0CE0 - 0x19D0D4D) -- the a3>0 path's usercall
//  (edi = a2, stack a2 = a1, stack a3 = a3): the dword_20B6BB8 channel walk +
//  the WorkerChannelAlloc ring chain (the opcode-6 emitter -- the direct
//  sibling of WorkerChannelPostRelease, sub_19D0C00) -- [remaining stub] the
//  emitter body, though the ring allocator it needs is implemented.
static DWORD sub_19D0CE0_stub(DWORD a1, int a2, int a3)
{
    (void)a1; (void)a2; (void)a3;
    return 0;
}

//  sub_19D5C50  (0x19D5C50 - 0x19D5CFA) -- the worker-slot dispatch usercall
//  (this = a1 in ecx, the slot index = a2 in eax, the double on the stack):
//  the dword_20B685C slot walk + the vt[4] dispatch + the sub_1959690 /
//  sub_1A1BFD0 tail -- [remaining stub].
static void sub_19D5C50_stub(DWORD obj, int index, double value)
{
    (void)obj; (void)index; (void)value;
}

//  WorkerStepDispatch  (sub_19E24E0, 0x19E24E0 - 0x19E252D) -- the
//  worker-step dispatch used by the gamerpic-cache tail (cdecl: a1 = the
//  object, a2 = the index, a3 = the mode).  When a3 > 0 the usercall
//  sub_19D0CE0 runs (edi = a2, stack a2 = a1, stack a3 = a3) -- [remaining
//  stub].  Otherwise: WorkerWaitAndFlush(), then the usercall sub_19D5C50
//  (this = a1, the index = a2, the double = qword_1BF9468 = -1.0) --
//  [remaining stub] -- then WorkerCommit().  The structural sibling of
//  CGuiMaybeReleaseStep (sub_19E2430) above.  [NOT byte-identical]
//  placement-dependent (the E8 calls + the high-VA global).
static DWORD WorkerStepDispatch(DWORD a1, int a2, int a3)
{
    if (a3 > 0)
        return sub_19D0CE0_stub(a1, a2, a3);
    WorkerWaitAndFlush();
    sub_19D5C50_stub(a1, a2, g_dbl_1BF9468);
    return WorkerCommit();
}

//  GamerpicCacheUpdate  (sub_D7A690, 0xD7A690 - 0xD7AACF)  -- the async
//  XUser profile-settings / gamer-picture cache tick of the 120-byte loader
//  object at CGUI + 0x50 (built by sub_D7AAE0 for sub_B9C760; sole caller
//  CGuiFrameUpdate's tail).  The state machine (the +0x3C field):
//    state 0 -- the +0x38 flag live: peek the +0x20 pending queue
//               (PendingQueuePeek); a non-zero xuid pair lands in the +0x40
//               key slot and the state advances (PendingQueuePop).
//    state 1 -- the VM-core release gate (the +0xAC byte 2 / +0x2C bit 5):
//               resolve the current index through the release field array
//               (sub_640AC0 / the +0x58 array), sub_912C10, then
//               XUserReadProfileSettings (the signed-in user) /
//               XUserReadProfileSettingsByXuid (the +0x40 xuid); 0x7A
//               (pending) cancels the request (sub_4F9160 / sub_463220),
//               zeroes the +0x5C buffer and re-issues with the live
//               request pair; 0x3E5 (997) or 0 advances.
//    state 2 -- the +0x5C/+0x54 gates: commit the entry (sub_D7A540),
//               build the gamerpic read over the sub_D7B7F0 tree entry
//               (sub_19DB010 / sub_19DB030 + XUserReadGamerpictureByKey);
//               0x3E5 or 0 advances.
//    state 3 -- the +0x5C gate: adopt the tree entry's +0x18 value
//               (sub_19DAF20), dispatch its +0x20 value through
//               WorkerStepDispatch, release the local, reset to state 0.
//  The shared tail walks the +0x18 sorted tree from the +0x00 iterator
//  block (the MSVC debug-iterator validation preserved): every node's +0x18
//  value is refcounted and adopted into the local slot, its +0x20 value is
//  dispatched through WorkerStepDispatch, the local is released and reset
//  (sub_19DD430), and TreeNextNode advances.  [NOT byte-identical]
//  placement-dependent (the E8 calls to the helpers / xlive IAT slots + the
//  __security_cookie prologue).
static void GamerpicCacheUpdate(DWORD obj)
{
    //  The original has no guard: sub_B9C760 always constructs the loader
    //  (sub_D7AAE0) into CGUI + 0x50 before the first frame update.  In this
    //  build InitGuiObject leaves that sub-init chain a [remaining stub], so
    //  the slot is null and the update is a no-op.
    if (obj == 0)
        return;

    switch (*(DWORD *)(obj + 0x3C))
    {
      case 0:
        if (*(DWORD *)(obj + 0x38) != 0)
        {
            DWORD *p = PendingQueuePeek((DWORD *)(obj + 0x20));
            int lo = (int)p[0];
            int hi = (int)p[1];
            if ((lo | hi) != 0)
            {
                *(DWORD *)(obj + 0x40) = (DWORD)lo;
                *(DWORD *)(obj + 0x44) = (DWORD)hi;
                *(DWORD *)(obj + 0x3C) = 1;
                PendingQueuePop((DWORD *)(obj + 0x20));
            }
        }
        break;

      case 1:
        {
            int core = KoreGetVMCore();
            int v6 = VmCoreSlot1C(core);
            int v7 = SubObjSlot4(v6);
            int release = SubObjSlotGetRelease(v7);
            if (release != 0
                && (*(BYTE *)(release + 172) & 2) != 0
                && (*(DWORD *)(release + 44) & 0x20) != 0)
            {
                int v9 = *(DWORD *)(release + 0xA8);
                DWORD keyBuf[3];
                keyBuf[0] = 37;
                int v10;
                if (v9 != 0)
                {
                    v10 = *(int *)(*(int *)(release + 0x58)
                                   + 8 * (int)*(BYTE *)(v9 + 0x25) + 4);
                }
                else
                {
                    DWORD *v11 = (DWORD *)(release + 0x50);
                    DWORD outPair[2];
                    sub_640AC0(v11, outPair, keyBuf);
                    int *v12 = *(int **)((char *)v11 + 0xC);   // the array end
                    int *v13 = (int *)outPair[1];              // the lower bound
                    if (v13 == v12 || *v13 > 37)
                        v13 = v12;
                    else
                        keyBuf[1] = outPair[0];
                    v10 = v13[1];
                }
                int v41 = 0;                              // the asset reader
                int v14 = sub_912C10(v10);
                int v32 = *(DWORD *)(obj + 0x40);         // the xuid lo
                int v34 = *(DWORD *)(obj + 0x44);         // the xuid hi
                keyBuf[0] = (DWORD)v14;                   // keep v14
                int v42 = -1;
                int userManager = (int)CNetManagerGetUserManager(GetNetManager());
                __int64 xuid = ((unsigned __int64)(unsigned int)v34 << 32)
                             | (unsigned __int64)(unsigned int)v32;
                int found = FindSigninUserByXuid(userManager, xuid, &v42);
                int v16;
                if (found)
                    v16 = XUserReadProfileSettings(0, v42, 1,
                                                   (void *)g_unk_1B2A200, &v41, 0, 0);
                else
                    v16 = XUserReadProfileSettingsByXuid(0, v14, 1,
                                                         (void *)(obj + 0x40), 1,
                                                         (void *)g_unk_1B2A200,
                                                         &v41, 0, 0);
                if (v16 == 122)
                {
                    sub_4F9160((int)(obj + 0x48));        // cancel the request
                    sub_463220_stub((int)(obj + 0x48), v41);
                    *(unsigned __int64 *)(obj + 0x5C) = 0;
                    *(unsigned __int64 *)(obj + 0x64) = 0;
                    *(unsigned __int64 *)(obj + 0x6C) = 0;
                    *(DWORD *)(obj + 0x74) = 0;
                    int v35 = *(DWORD *)(obj + 0x50);     // the live request
                    int v18;
                    if (v42 == -1)
                        v18 = XUserReadProfileSettingsByXuid(0, (int)keyBuf[0], 1,
                                                             (void *)(obj + 0x40),
                                                             1,
                                                             (void *)g_unk_1B2A200,
                                                             &v41, (void *)v35,
                                                             (void *)(obj + 0x5C));
                    else
                        v18 = XUserReadProfileSettings(0, v42, 1,
                                                       (void *)g_unk_1B2A200, &v41,
                                                       (void *)v35, (void *)(obj + 0x5C));
                    if (v18 == 997 || v18 == 0)
                        *(DWORD *)(obj + 0x3C) = 2;
                }
            }
        }
        break;

      case 2:
        if (*(DWORD *)(obj + 0x5C) != 997
            && *(DWORD *)(obj + 0x54) != *(DWORD *)(obj + 0x50))
        {
            int v20 = *(int *)(*(DWORD *)(obj + 0x50) + 4) + 0x18;
            sub_D7A540_stub((int)(obj + 0x40));
            *(unsigned __int64 *)(obj + 0x5C) = 0;
            *(unsigned __int64 *)(obj + 0x64) = 0;
            *(unsigned __int64 *)(obj + 0x6C) = 0;
            *(DWORD *)(obj + 0x74) = 0;
            int key1 = *(DWORD *)sub_D7B7F0_stub((DWORD)obj, (DWORD)(obj + 0x40));
            int key2 = *(DWORD *)sub_D7B7F0_stub((DWORD)obj, (DWORD)(obj + 0x40));
            int v21 = sub_19DB010(key1, 64, (int)(obj + 0x5C));
            int v22 = sub_19DB030(key2, v21);
            int hr = XUserReadGamerpictureByKey(v20, 0, v22, v21, 64,
                                                (int)(obj + 0x5C));
            if (hr == 997 || hr == 0)
                *(DWORD *)(obj + 0x3C) = 3;
        }
        break;

      case 3:
        if (*(DWORD *)(obj + 0x5C) != 997)
        {
            *(unsigned __int64 *)(obj + 0x5C) = 0;
            *(unsigned __int64 *)(obj + 0x64) = 0;
            *(unsigned __int64 *)(obj + 0x6C) = 0;
            *(DWORD *)(obj + 0x74) = 0;
            int v24 = *(DWORD *)sub_D7B7F0_stub((DWORD)obj, (DWORD)(obj + 0x40));
            DWORD local[2];                               // the {vt, slot} pair
            if (v24 != 0)
                InterlockedIncrement((volatile LONG *)(v24 + 4));
            sub_19DAF20(local, (DWORD)v24);
            int v25 = sub_D7B7F0_stub((DWORD)obj, (DWORD)(obj + 0x40));
            WorkerStepDispatch(*(DWORD *)(v25 + 8), (int)local, 1);
            *(DWORD *)(obj + 0x3C) = 0;
            sub_4268B0(local);
        }
        break;

      default:
        break;
    }

    //  the shared tail: the +0x18 sorted-tree walk from the +0x00 iterator
    //  block (the MSVC debug-iterator validation preserved).
    DWORD header = *(DWORD *)(obj + 0x18);
    DWORD iter[2];
    iter[0] = *(DWORD *)obj;
    iter[1] = *(DWORD *)header;                   // header[0] -- the end
    for (;;)
    {
        DWORD node = iter[1];
        DWORD *b0 = 0;
        if (iter[0] == 0 || iter[0] != *(DWORD *)obj)
            F3InvalidParam();
        if (node == header)
            break;
        if (iter[0] != 0)
            b0 = (DWORD *)*(DWORD *)iter[0];      // block[0]
        else
            F3InvalidParam();
        if ((int)node == *(int *)(b0 + 0x18))     // b0 = 0 -> reads VA 0x18
            F3InvalidParam();
        int v29 = *(DWORD *)(node + 0x18);        // the node's value slot
        if (v29 != 0)
            InterlockedIncrement((volatile LONG *)(v29 + 4));
        DWORD local[2];
        sub_19DAF20(local, (DWORD)v29);
        if (iter[0] != 0)
            b0 = (DWORD *)*(DWORD *)iter[0];
        else
            F3InvalidParam();
        if ((int)node == *(int *)(b0 + 0x18))
            F3InvalidParam();
        WorkerStepDispatch(*(DWORD *)(node + 0x20), (int)local, 1);
        DWORD slot = local[1];
        if (slot != 0)
        {
            if (InterlockedDecrement((volatile LONG *)(slot + 4)) == 0)
            {
                void (__thiscall *fn)(DWORD) =
                    (void (__thiscall *)(DWORD))*(DWORD *)(*(DWORD *)slot + 4);
                fn(slot);
            }
            local[1] = 0;
        }
        sub_19DD430(local);
        TreeNextNode(iter);                       // advance the node
    }
}

// ================================================================
//  PauseDebugSubUpdate (sub_84A090) helpers -- the deep chain of
//  [remaining stubs] the per-frame NUI::CGUI +0x1C sub-object update
//  calls.  Each is a thiscall (first param = the this pointer in ECX)
//  unless noted; they return 0 / do nothing in this build.  The IDA
//  addresses are recorded per stub.
// ================================================================
static void sub_C27200_stub(int self) { (void)self; }                          // 0xC27200
static void sub_C27300_stub(int self) { (void)self; }                          // 0xC27300
static void sub_10ABA00_stub(int self, int a1) { (void)self; (void)a1; }       // 0x10ABA00 (thiscall + 1 stack arg)
static int sub_10147B0_stub(int a1, int a2) { (void)a1; (void)a2; return 0; }   // 0x10147B0 (cdecl 2)
static int  sub_DA8840_stub(int self) { (void)self; return 0; }                // 0xDA8840
static void sub_831FC0_stub(int self, float a2) { (void)self; (void)a2; }      // 0x831FC0
static void sub_10DD0B0_stub(int self) { (void)self; }                         // 0x10DD0B0
static int  sub_D85080_stub(int self) { (void)self; return 0; }                // 0xD85080
static void sub_D83570_stub(int self) { (void)self; }                          // 0xD83570
static void sub_10DCF70_stub(int self) { (void)self; }                         // 0x10DCF70
static void nullsub_3629_stub(int self) { (void)self; }                        // 0x10DC4B0 (retn-only)
static void sub_D88070_stub(int self, float a2) { (void)self; (void)a2; }      // 0xD88070
static void sub_C16020_stub(int self, float a2) { (void)self; (void)a2; }      // 0xC16020
static void sub_10DB500_stub(int self) { (void)self; }                         // 0x10DB500
static void sub_10D5620_stub(int self) { (void)self; }                         // 0x10D5620
static void sub_DA2C60_stub(int self) { (void)self; }                          // 0xDA2C60
static void sub_C83A50_stub(int self, float a2) { (void)self; (void)a2; }      // 0xC83A50
static void nullsub_3627_stub(int self) { (void)self; }                        // 0xDA8700 (retn-only)
static void sub_10D7C10_stub(int self) { (void)self; }                         // 0x10D7C10
static void sub_DAA240_stub(int self) { (void)self; }                          // 0xDAA240
static void sub_10DAB50_stub(int self) { (void)self; }                         // 0x10DAB50
static int  sub_6AC720_stub(int self) { (void)self; return 0; }                // 0x6AC720
static void sub_849F60_stub(int self, int a2) { (void)self; (void)a2; }        // 0x849F60
static int  sub_849980_stub(int self) { (void)self; return 0; }                // 0x849980
static void sub_BABC20_stub(int self, float a2, int a3) { (void)self; (void)a2; (void)a3; }  // 0xBABC20
static void sub_C7D0A0_stub(int self) { (void)self; }                          // 0xC7D0A0
static void sub_D85190_stub(int self) { (void)self; }                          // 0xD85190
static void sub_10D9AE0_stub(int self) { (void)self; }                         // 0x10D9AE0
static int  sub_D85020_stub(int self) { (void)self; return 0; }                // 0xD85020
static int  sub_7D5410_stub(void) { return 0; }                                // 0x7D5410
static int  sub_7D5530_stub(void) { return 0; }                                // 0x7D5530

// ================================================================
//  PauseLabelRefresh (sub_7D5650) helpers -- the transient NUI text-object
//  cluster shared with sub_7D5330 / sub_7D5410: the counted-pointer slot
//  helpers, the wide shared-slot string builder, the font-metric text measure
//  and the 0x20-byte text-object ctor.
//
//  Every one of them is a thiscall / userpurge in the original (the object or
//  slot in ECX, the rest on the stack, some with a callee-side `retn N`);
//  they are declared here as plain free functions with the object / slot as
//  the first parameter, matching the project convention.
// ================================================================

//  Single-slot placeholder vtables for the two .rdata vftables this cluster
//  stores (unimplemented in this build).
static void *g_NuiTextObjectVtable[1]  = { 0 };   // 0x1BE7440 -- the transient text-object vftable
static void *g_NuiBaseClassVtable[1]   = { 0 };   // 0x1AF6E74 -- NTools::CBaseClass::vftable

//  The pause-label configuration globals (all .data / .rdata at high VAs, so
//  they are declared as module statics here).
static BYTE  g_byte_1DBDBED  = 0;                // 0x1DBDBED -- the PauseLabelRefresh gate byte
static int   g_dword_1DD4070 = (int)-1;          // 0x1DD4070 -- the pause-text cache key id
static WORD  g_word_1CBB0F0  = 0;                // 0x1CBB0F0 -- the pause-label colour bytes 0/1
static BYTE  g_byte_1CBB0F2  = 0;                // 0x1CBB0F2 -- the pause-label colour byte 2
static float g_flt_1AEE650   = 1.0f;             // 0x1AEE650 -- the pause-label text scale
static float g_flt_1D9E200   = 1.0f;             // 0x1D9E200 -- the font-metric scale (NuiMeasureText)
static float g_flt_1D9E174   = 1.0f;             // 0x1D9E174 -- the font-metric final width scale
static const WCHAR g_wstr_Paused[] = L"Paused";  // 0x1AFA0F8 -- the "Paused" wide literal

//  CountedRefAssign  (sub_415370, 0x415380 - 0x4153C6)  -- the counted-pointer
//  slot assign: `*dst = *src` and, when the new pointer is non-null, bump the
//  refcount stored at (+4) of the pointee.  userpurge in the original (dst in
//  ECX, src on the stack, callee cleans via `retn 4`); declared as a plain
//  free function.
//  [NOT byte-identical] placement-dependent (the InterlockedIncrement IAT slot).
static void CountedRefAssign(void *dst, void *src)
{
    void *p = *(void **)src;
    *(void **)dst = p;
    if (p != 0)
        InterlockedIncrement((volatile LONG *)((char *)p + 4));
}

//  ReleaseCountedRef  (sub_1_18EAAE0, 0x18EAAF0 - 0x18EAB46)  -- the
//  counted-pointer slot release: when the slot holds a pointer, decrement the
//  refcount at (+4) of the pointee and, when it reaches 0, run the pointee's
//  vtable slot 1 (the deleting destructor) over it; null the slot either way.
//  thiscall in the original (the slot in ECX, plain `retn`); declared as a
//  plain free function.
//  [NOT byte-identical] placement-dependent (the relative call to the vtable
//  dispatch + the __security_cookie prologue).
static void ReleaseCountedRef(void **slot)
{
    void *p = *slot;
    if (p != 0)
    {
        if (InterlockedDecrement((volatile LONG *)((char *)p + 4)) == 0)
        {
            void **vt = (void **)*(void **)p;
            ((void (__thiscall *)(void *))vt[1])(p);
        }
        *slot = 0;
    }
}

//  ResetBaseClassVtable  (sub_1_1898460, 0x1898470 - 0x1898477)  -- overwrite
//  the object's vtable with NTools::CBaseClass's vftable (the base-class
//  "dtor" idiom: `mov dword ptr [ecx], 1AF6E74h; retn`).  thiscall in the
//  original; declared as a plain free function.
//  [NOT byte-identical] placement-dependent (the high-VA vftable address, not
//  present in this build -- a local placeholder array stands in for it).
static void ResetBaseClassVtable(void *obj)
{
    *(void **)obj = g_NuiBaseClassVtable;
}

//  VmCorePauseManager  (sub_673BA0, 0x673BA0 - 0x673BA8)  -- the VM core's
//  text/font manager: `mov ecx, [ecx+8]; jmp sub_61A210`, and sub_61A210 is
//  `mov eax, [ecx+98h]; retn`.  I.e. `*(int *)(*(int *)(core + 8) + 0x98)`.
//  [NOT byte-identical] placement-dependent (the two relative calls / the
//  tail jump).
static int VmCorePauseManager(int core)
{
    return *(int *)(*(int *)(core + 8) + 0x98);
}

//  EngineServiceInsertInner  (sub_57B390, 0x57B3A0 - 0x57B422)  -- the engine
//  service's container insert (userpurge: the container in EDI, the two dwords
//  on the stack, callee cleans via `retn 8`).  [remaining stub]: the
//  critical-section + sub_57CEB0 / sub_57B710 chain is unimplemented.
static void EngineServiceInsertInner(int mgr, int a2, int a3)
{
    (void)mgr; (void)a2; (void)a3;
}

//  EngineServiceInsert  (sub_1_18E8C30, 0x18E8C40 - 0x18E8C55)  -- register a
//  freshly built text object with the engine service: `edi = *(int *)(svc + 4)`
//  then `sub_57B390(edi, a2, a3)` (a 2-arg stdcall wrapper, `retn 8`).  The
//  thiscall `this` is the engine service returned by GetEngineService (0x18E8960).
//  [NOT byte-identical] placement-dependent; the deep sub_57B390 chain is a
//  [remaining stub].
static void EngineServiceInsert(void *svc, void *a2, int a3)
{
    EngineServiceInsertInner((int)*(int *)((char *)svc + 4), (int)a2, a3);
}

//  PauseTextCacheAcquire  (sub_1_18EBC80, 0x18EBC90 - 0x18EBE7A)  -- the
//  manager's keyed find-or-create of a counted NUI text/font object under the
//  manager's +0x20 critical section: it resolves the key (a3 = &dword_1DD4070)
//  through sub_5780C0, either reuses the matching cached entry or builds a new
//  one through sub_1_18EB290, refs it (the +4 count), publishes it through
//  sub_57A690 / sub_57A710 / sub_577C00 / sub_577A80 / sub_577A20, stores the
//  result into *out and returns one extra reference.  stdcall in the original
//  (a1 = the out slot, a2 = the key, callee cleans via `retn 8`).
//  [remaining stub]: the 491-byte critical-section map chain is unimplemented;
//  the out slot is left null (the measure / ctor then run over a null object).
static void *PauseTextCacheAcquire(int mgr, void **out, int *key)
{
    (void)mgr; (void)key;
    *out = 0;
    return out;
}

//  SharedBufferAssignWideCopy  (sub_1_404C30, 0x404C40 - 0x404CBD)  -- the wide
//  buffer assign that COPIES src: free the old payload, allocate
//  (2*len+5) & ~3, retarget the capacity / length fields, copy 2*len bytes,
//  null-terminate at code unit len and zero the tail padding.  (Distinct from
//  the project's SharedBufferAssignWide at 0x404CC0, which only space-fills.)
//  userpurge in the original (the block in ESI, src + len on the stack).
//  [NOT byte-identical] placement-dependent (the relative calls to LHAlloc /
//  memcpy_s / memset and the high-VA heap table at 0x2075AE4).
void SharedBufferAssignWideCopy(F3SharedBuffer *blk, const void *src, unsigned int len)
{
    unsigned int aligned = (2u * len + 5u) & 0xFFFFFFFCu;

    if (blk->data != 0)
    {
        LHFree(blk->data);
        blk->data = 0;
    }

    char *buf = (char *)LHAlloc(aligned);
    blk->capacity = ((aligned ^ blk->capacity) & 0x7FFFFFFFu) ^ blk->capacity;
    blk->data     = buf;
    blk->length   = len;

    if (buf != 0)
    {
        ((WCHAR *)buf)[len] = 0;
        if (aligned > 2u * len + 2u)
            memset(buf + 2u * len + 2u, 0, aligned - (2u * len + 2u));
        if (len != 0)
            memcpy(buf, src, 2u * len);
    }
}

//  CreateSharedBufferWide  (sub_1_19FFB50, 0x19FFB60 - 0x19FFBD4)  -- the wide
//  (WCHAR) shared-buffer create: LHAlloc(16), zero the three header words,
//  assign (src, len) through sub_1_404C30 (len = the code-unit count when
//  size == -1) and set the refcount to 1.  userpurge in the original (src in
//  EDI, size on the stack, callee cleans via `retn 4`).
//  [NOT byte-identical] placement-dependent (the relative calls).
static F3SharedBuffer *CreateSharedBufferWide(const WCHAR *src, int size)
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
        while (src != 0 && src[len] != 0)
            ++len;
    }
    else
        len = (unsigned int)size;

    SharedBufferAssignWideCopy(blk, src, len);
    blk->refcount = 1;
    return blk;
}

//  SetSlotWide  (sub_1_1A00300, 0x1A00310 - 0x1A00375)  -- the wide (WCHAR)
//  shared-slot setter: the wide analogue of SetSharedSlot (0x1A01CC0).  It
//  nulls the slot, bumps the wide live-slot count (g_WideSlotCount,
//  0x02075C4C), builds a fresh counted wide buffer from (src, size) when src
//  is a non-empty buffer, releases whatever the slot still held (the refcount
//  at +12; SharedBufferFree on zero -- the original uses the family's inline
//  clone sub_404370) and stores the new block.  thiscall in the original (the
//  slot in ECX, src/size on the stack, callee cleans via `retn 8`).
//  [NOT byte-identical] placement-dependent (the relative calls + the high-VA
//  wide live-slot counter).
void SetSlotWide(F3SharedBuffer **obj, const WCHAR *src, int size)   // non-static: used cross-file by AudioDocumentRegister (gamemain_banks.cpp)
{
    F3SharedBuffer *v4 = 0;

    *obj = 0;
    InterlockedIncrement(&g_WideSlotCount);

    if (src != 0 && *src != 0)
        v4 = CreateSharedBufferWide(src, size);

    if (*obj != 0)
    {
        if (InterlockedDecrement(&(*obj)->refcount) <= 0 && *obj != 0)
            SharedBufferFree(*obj);   // original: sub_404360 (wide release clone)
        *obj = 0;
    }

    if (v4 != 0)
        *obj = v4;
}

//  NuiMeasureText  (sub_1_18EA830, 0x18EA840 - 0x18EAAE3)  -- the font-metric
//  text extent measure (thiscall: the font object's slot in ECX, five stack
//  args, callee cleans via `retn 14h`).
//
//  int *NuiMeasureText(const int *font, int *out, const WCHAR *text, int wrap,
//                      float scale, int (*tagFn)(void *, int, const WCHAR *, int))
//
//  `font` is the counted text/font object the cache produced (the original
//  receives the address of its slot and derefs it first -- passing the object
//  itself is equivalent because every use goes through `*this`).  The layout it
//  reads: font[13] (+52) / font[14] (+56) bound the per-character glyph-index
//  array (a WORD per character) and font[4] (+16) / font[5] (+20) bound the
//  28-byte-per-glyph metric table (+16 = the advance width, +24 = the line
//  height); out-of-range glyph indices fall back to 126.
//
//  It walks the text accumulating the advance widths into out[0] and the line
//  heights into out[1] (both clamped to the running maximum as ints).  A '\n'
//  (10) with wrap == 0 ends the line (adding one line step, plus 8.0f more
//  when the line holds more than one character) and resets the per-line
//  accumulators; with wrap != 0 the walk stops at the first newline.  '<' (60)
//  / '>' (62) bracket an inline tag whose measured width is contributed by
//  tagFn (null here).  The final out[0] is scaled by g_flt_1D9E174.  Returns
//  the out pair.
//  [NOT byte-identical] placement-dependent (the relative calls + the high-VA
//  float constants).
static int *NuiMeasureText(const int *font, int *out, const WCHAR *text, int wrap,
                           float scale, int (*tagFn)(void *, int, const WCHAR *, int))
{
    const float k        = g_flt_1D9E200;
    const char *metrics  = (const char *)font[4];
    int metricCount      = (font[5] - font[4]) / 28;
    float width          = 0.0f;
    const WCHAR *p       = text;

    out[0] = 0;
    out[1] = 0;

    unsigned short cur    = (unsigned short)*text;
    float lineStep        = scale * k;
    float lineY           = scale * k;
    float tagY            = 0.0f;
    float savedY          = scale * k;
    int   inTag           = 0;
    const WCHAR *tagStart = 0;

    for (; *p != 0; )
    {
        unsigned short prev = cur;
        ++p;

        if (prev == 10)
        {
            if (wrap != 0)
                return out;
            width  = 0.0f;
            lineY  = lineY + lineStep;
            tagY   = 0.0f;
            savedY = lineY;
            {
                unsigned short nxt = *p;
                const WCHAR *q     = p;
                int hitEnd = 0;
                if (nxt != 0)
                {
                    while (nxt != 10)
                    {
                        nxt = q[1];
                        ++q;
                        if (nxt == 0)
                        { hitEnd = 1; break; }
                    }
                    if (!hitEnd)
                    {
                        lineY  = lineY + 8.0f;
                        savedY = lineY;
                    }
                }
            }
        }

        {
            const unsigned short *glyphs   = (const unsigned short *)font[13];
            unsigned int glyphCount        = (unsigned int)((font[14] - font[13]) >> 1);

            if (prev <= glyphCount &&
                (unsigned int)glyphs[2 * prev] < (unsigned int)metricCount)
            {
                if (tagFn != 0 && prev == 60)
                {
                    inTag    = 1;
                    tagStart = p;
                }
                else if (inTag != 0)
                {
                    if (prev == 62)
                    {
                        lineY = savedY;
                        tagY  = tagY + (float)tagFn((void *)font, (int)scale, tagStart,
                                                    (int)(p - tagStart - 1));
                        inTag = 0;
                        width = tagY;
                    }
                }
                else
                {
                    int idxA = (int)(unsigned short)glyphs[2 * prev];
                    int idxB = (int)(unsigned short)glyphs[2 * prev];
                    if (idxA >= metricCount) idxA = 126;
                    if (idxB >= metricCount) idxB = 126;
                    width = (float)((float)(*(const float *)(metrics + 28 * idxB + 24) *
                                            (scale * 0.03125f)) * k)
                          + ((float)((float)(*(const float *)(metrics + 28 * idxA + 16) *
                                             (scale * 0.03125f)) * k) + width);
                    tagY = width;
                    if (width > (float)out[0]) out[0] = (int)width;
                    if (lineY > (float)out[1]) out[1] = (int)lineY;
                }
            }
        }

        cur = (unsigned short)*p;
    }

    out[0] = (int)((float)out[0] * g_flt_1D9E174);
    return out;
}

//  NuiTextObjectCtor  (sub_1_18E8A40, 0x18E8A50 - 0x18E8AB7)  -- the ctor of
//  the 0x20-byte transient NUI text object (thiscall + `retn 18h`: six stack
//  args, callee cleans).  Layout it builds:
//      +0x00  the vftable (0x1BE7440)
//      +0x04  the counted pointer copied from srcSlot (CountedRefAssign)
//      +0x08  rect[0], +0x0C rect[1]   (the label position pair)
//      +0x10  style[0..3]              (the 4-byte label colour)
//      +0x14  the wide shared slot copied from slot (CopySharedSlotWide)
//      +0x18  the float scale
//      +0x1C  the flag int
//  [NOT byte-identical] placement-dependent (the relative calls + the high-VA
//  vftable address).
static void *NuiTextObjectCtor(void *obj, void *srcSlot, F3SharedBuffer **slot,
                               const int *rect, const unsigned char *style,
                               int flag, float scale)
{
    char *o = (char *)obj;

    *(void **)o = g_NuiTextObjectVtable;
    CountedRefAssign(o + 4, srcSlot);
    *(int *)(o + 0x08) = rect[0];
    *(int *)(o + 0x0C) = rect[1];
    o[0x10] = style[0];
    o[0x11] = style[1];
    o[0x12] = style[2];
    o[0x13] = style[3];
    CopySharedSlotWide((F3SharedBuffer **)(o + 0x14), slot);
    *(float *)(o + 0x18) = scale;
    *(int *)(o + 0x1C)   = flag;
    return obj;
}

//  PauseLabelRefresh  (sub_7D5650, 0x7D5650 - 0x7D57A5)  -- the per-frame
//  transient "Paused" HUD text object, the gate + mode-1/2 variant of
//  sub_7D5410 ("Work In Progress | Combat Testbed") and sub_7D5330.
//  Called from CGuiTick (0x6AE0C6) on both the VM-live and the startup path.
//
//  void PauseLabelRefresh(void)
//
//  1. bails when the gate byte (0x1DBDBED) is clear.
//  2. reads the VM entity's mode through the vt[1] slot dispatch over
//     EntitySubObject(VMEntityOfCore(KoreGetVMCore())) and only continues in
//     mode 1 or 2 (the original's short-circuit `f() == 1 || f() == 2`).
//  3. acquires the cached text/font object for the pause label
//     (PauseTextCacheAcquire over VmCorePauseManager(core), keyed by
//     dword_1DD4070).
//  4. interns the localized "Paused" wide string into a shared slot
//     (SetSlotWide + GetLocalizedString).
//  5. builds the 4-byte label colour {word_1CBB0F0 lo, word_1CBB0F0 hi,
//     byte_1CBB0F2, 0x60}.
//  6. measures the text extent (NuiMeasureText at scale g_flt_1AEE650).
//  7. builds the label rect {50, screen height - text height - 30} (the
//     screen height from ResolutionGet).
//  8. constructs the 0x20-byte text object (NuiTextObjectCtor) and registers
//     it with the engine service (EngineServiceInsert).
//  9. tears everything down in the original's order: the object's wide slot,
//     the object's counted ref, the base vtable reset, the "Paused" slot and
//     the cached object.
//
//  [NOT byte-identical] placement-dependent (the relative E8 calls, the
//  __security_cookie prologue and the high-VA .data / .rdata operands).
static void PauseLabelRefresh(void)
{
    if (g_byte_1DBDBED == 0)
        return;

    //  the VM entity's mode -- the vt[1] slot dispatch over the entity
    //  sub-object; the label only shows in mode 1 or 2.
    int subObj = EntitySubObject((void *)VMEntityOfCore(KoreGetVMCore()));
    int mode = (int)(*(int (__thiscall **)(int))(*(DWORD *)subObj + 4))(subObj);
    if (mode != 1)
        mode = (int)(*(int (__thiscall **)(int))(*(DWORD *)subObj + 4))(subObj);
    if (mode != 2)
        return;

    //  the cached text/font object for the pause label (keyed by dword_1DD4070)
    void *cached = 0;
    PauseTextCacheAcquire(VmCorePauseManager(KoreGetVMCore()), &cached, &g_dword_1DD4070);

    //  the localized "Paused" string slot (the wide shared-slot family)
    F3SharedBuffer *textSlot = 0;
    SetSlotWide(&textSlot, g_wstr_Paused, -1);

    //  the 4-byte label colour
    unsigned char style[4];
    style[0] = (unsigned char)(g_word_1CBB0F0 & 0xFF);
    style[1] = (unsigned char)((g_word_1CBB0F0 >> 8) & 0xFF);
    style[2] = g_byte_1CBB0F2;
    style[3] = 0x60;

    const WCHAR *text = GetLocalizedString((const WCHAR ***)&textSlot);

    //  the measured text extent
    int extent[2];
    NuiMeasureText((const int *)cached, extent, text, 1, g_flt_1AEE650, 0);

    //  the label rect: x = 50, y = screen height - text height - 30
    int res[2];
    ResolutionGet(res);
    int rect[2];
    rect[0] = 50;
    rect[1] = res[1] - extent[1] - 30;

    //  the transient text object + its engine-service registration
    char obj[0x20];
    NuiTextObjectCtor(obj, &cached, &textSlot, rect, style, 0, g_flt_1AEE650);
    EngineServiceInsert(GetEngineService(), obj, 0);

    //  the teardown (the original's order)
    ReleaseSharedSlotWide((F3SharedBuffer **)(obj + 0x14));
    ReleaseCountedRef((void **)(obj + 4));
    ResetBaseClassVtable(obj);

    ReleaseSharedSlotWide(&textSlot);
    ReleaseCountedRef(&cached);
}

//  PauseDebugSubUpdate  (sub_84A090, 0x84A090 - 0x84A389) -- the per-frame
//  update / send of the NUI::CGUI +0x1C sub-object (the pause-debug sub, the
//  same object GetCGuiPauseDebugSub returns): maintains the obj+0x0C float
//  time delta, drives the obj+8 / obj+9 attribute-publish toggle pair through
//  sub_10146D0 (the unk_1DCA53C / unk_1DCA538 slots), and -- while the +0x1C
//  block is live and the VM core is unlocked -- runs either the pause-debug
//  vector publish (the sub_10ABA00 / sub_10152C0 / sub_10147B0 / sub_10146F0 /
//  sub_DA8840 chain) or the full ~30-member teardown/update block (the
//  sub_831FC0 / sub_D83570 / sub_10DCF70 / sub_D88070 / sub_C16020 / ... float-
//  delta updates, the four vtable slot-2 dispatches, the sub_6AC720 /
//  ListEntryGetRelease / sub_849F60 release tail, sub_849980, and the
//  sub_BABC20 / sub_C7D0A0 / ... update tail).  The VM gate at the top bails
//  when the VM is live and the engine sub-object is locked (LockGuardedFlag).
//  [NOT byte-identical] placement-dependent (the relative E8 calls + the
//  high-VA globals g_dword_1DC9798 / g_unk_1DCA538 / g_unk_1DCA53C /
//  g_byte_1DBDBEC).  IDA renamed sub_84A090 -> PauseDebugSubUpdate.
static char PauseDebugSubUpdate(char *obj, float a2)
{
    char result = 0;

    // The +0x58 sub-object's +0x8A / +0x8B gates.
    DWORD sub58 = *(DWORD *)(obj + 0x58);
    if (*(BYTE *)(sub58 + 0x8A) != 0)
        sub_C27200_stub((int)sub58);
    sub58 = *(DWORD *)(obj + 0x58);
    if (*(BYTE *)(sub58 + 0x8B) != 0)
        sub_C27300_stub((int)sub58);

    // The obj+0x0C time-delta accumulator.
    float prev = *(float *)(obj + 0x0C);
    float delta = a2 - prev;
    *(float *)(obj + 0x0C) = a2;

    // VM gate: when the VM is live and the engine sub-object is locked, bail.
    if (VMStateByte() != 0)
    {
        int core = KoreGetVMCore();
        int v = EngineSlot28(*(int *)(core + 8));
        result = (char)LockGuardedFlag(v);
        if (result != 0)
            return result;
    }

    if (*(BYTE *)(obj + 8) == 0)
    {
        // Flag A clear: arm it (publishing the unk_1DCA53C slot) when the VM
        // is live, then set flag B.
        if (VMStateByte() != 0)
        {
            *(BYTE *)(obj + 8) = 1;
            result = (char)sub_10146D0_stub((void *)&g_unk_1DCA53C, *(int *)obj);
            *(BYTE *)(obj + 9) = 1;
        }
        return result;
    }

    if (*(BYTE *)(obj + 9) != 0)
    {
        // Flag B set: unpublish (unk_1DCA538) and run the pause-debug vector
        // publish chain.
        sub_10146D0_stub((void *)&g_unk_1DCA538, *(int *)obj);
        *(BYTE *)(obj + 9) = 0;

        DWORD pd = (DWORD)GetCGuiPauseDebugSub();
        DWORD vec = *(DWORD *)(pd + 0x24);
        if (((*(DWORD *)(vec + 0x30) - *(DWORD *)(vec + 0x2C)) >> 2) <= 9u)
            F3InvalidParam();
        sub_10ABA00_stub(*(int *)(*(DWORD *)(vec + 0x2C) + 0x24), (int)g_dword_1DC9798);

        int pd2 = GetCGuiPauseDebugSub();
        int r1 = sub_10152C0(*(int *)pd2);
        sub_10147B0_stub(r1, *(int *)pd2);

        int pd3 = GetCGuiPauseDebugSub();
        int r2 = sub_10152C0(*(int *)pd3);
        sub_10146F0(r2, *(int *)pd3, 1);

        int pd4 = GetCGuiPauseDebugSub();
        result = (char)sub_DA8840_stub(*(int *)(*(DWORD *)(pd4 + 0x6C)));
        return result;
    }

    // Flag A set, flag B clear.
    DWORD gto = GetCGuiThisObject();
    if (*(BYTE *)(gto + 0x95) == 0)
        return (char)gto;

    int core = KoreGetVMCore();
    int slot1c = VmCoreSlot1C(core);
    int sub658 = sub_658E80(slot1c);
    if (FlagWordGate(sub658, 0, 0x8000000) != 0)
    {
        sub_831FC0_stub(*(int *)(obj + 0x38), delta);
        sub_10DD0B0_stub(*(int *)(obj + 0x2C));
        result = (char)sub_D85080_stub(*(int *)(obj + 0x14));
        return result;
    }

    // The full update block.
    sub_D83570_stub(*(int *)(obj + 0x30));
    sub_D83570_stub(*(int *)(obj + 0x34));
    sub_831FC0_stub(*(int *)(obj + 0x38), delta);
    sub_10DCF70_stub(*(int *)(obj + 0x40));
    nullsub_3629_stub(*(int *)(obj + 0x44));
    sub_D88070_stub(*(int *)(obj + 0x48), a2);
    sub_C16020_stub(*(int *)(obj + 0x4C), delta);
    sub_10DB500_stub(*(int *)(obj + 0x50));
    sub_10D5620_stub(*(int *)(obj + 0x5C));
    sub_DA2C60_stub(*(int *)(obj + 0x64));
    sub_C83A50_stub(*(int *)(obj + 0x68), delta);
    nullsub_3627_stub(*(int *)(obj + 0x6C));
    sub_10D7C10_stub(*(int *)(obj + 0x7C));
    sub_10D7C10_stub(*(int *)(obj + 0x80));
    sub_DAA240_stub(*(int *)(obj + 0x74));
    sub_DAA240_stub(*(int *)(obj + 0x78));
    {
        DWORD vt;
        vt = *(DWORD *)(obj + 0x84);
        ((int (__thiscall *)(DWORD))*(DWORD *)(*(DWORD *)vt + 8))(vt);
        vt = *(DWORD *)(obj + 0x88);
        ((int (__thiscall *)(DWORD))*(DWORD *)(*(DWORD *)vt + 8))(vt);
        vt = *(DWORD *)(obj + 0x8C);
        ((int (__thiscall *)(DWORD))*(DWORD *)(*(DWORD *)vt + 8))(vt);
        vt = *(DWORD *)(obj + 0x90);
        ((int (__thiscall *)(DWORD))*(DWORD *)(*(DWORD *)vt + 8))(vt);
    }
    sub_10DAB50_stub(*(int *)(obj + 0x60));

    gto = GetCGuiThisObject();
    int entry = sub_6AC720_stub((int)gto);
    if (entry != 0)
    {
        int rel = ListEntryGetRelease(entry);
        if (rel != 0)
            sub_849F60_stub((int)obj, rel);
    }
    sub_849980_stub((int)obj);
    sub_BABC20_stub(*(int *)(obj + 0x18), a2, 1);
    sub_C7D0A0_stub(*(int *)(obj + 0x1C));
    sub_D85190_stub(*(int *)(obj + 0x20));
    sub_10D9AE0_stub(*(int *)(obj + 0x28));
    sub_10DD0B0_stub(*(int *)(obj + 0x2C));
    result = (char)sub_D85020_stub(*(int *)(obj + 0x14));
    if (g_byte_1DBDBEC != 0)
        result = (char)sub_7D5410_stub();
    if (*(BYTE *)(obj + 5) != 0)
        result = (char)sub_7D5530_stub();
    return result;
}

//  The shared net-manager send tail: when the net manager's +0x40 byte is
//  clear and the +0x1C block is live, run sub_6ACB40(this) and the
//  PauseDebugSubUpdate (sub_84A090, implemented, guarded by the +0x1C block's
//  +4 byte) / GuiSubManagerTick (sub_849900, implemented, ungated) pair; then
//  the __uncaught_exception-gated GuiInputManagerUpdate (sub_BB17C0,
//  implemented).
static void FrameNetManagerSend(char *o, int v57)
{
    if (*(BYTE *)(sub_6835B0(v57) + 4) == 0 && *(DWORD *)*(DWORD *)(o + 0x1C) != 0)
    {
        int v58 = sub_6ACB40(o);
        DWORD obj1C = *(DWORD *)(o + 0x1C);
        if (*(BYTE *)(obj1C + 4) != 0)
            (void)PauseDebugSubUpdate((char *)obj1C, (float)v58);
        (void)GuiSubManagerTick((int)obj1C, (float)v58);
    }
    if (__uncaught_exception() != 0)
    {
        float v60 = (float)sub_6ACB40(o);
        (void)GuiInputManagerUpdate((int)(DWORD)*(DWORD *)(o + 0x18), (int)(DWORD)v60);
    }
}

//  The first vtable dispatch of the release-gate paths: vt[0x34] (slot 13 of
//  the object at this + 0x10) with the vt[0x10]/vt[0x0C] guards -- when the
//  vt[0x10] result is negative, the vt[0x0C] thiscall dispatch runs.  Returns
//  the vt[0x34] result.
static int FrameUpdateDispatch34(char *o)
{
    DWORD obj10 = *(DWORD *)(o + 0x10);
    int (__thiscall *slot0x34)(DWORD) =
        (int (__thiscall *)(DWORD))*(DWORD *)(*(DWORD *)obj10 + 0x34);
    int v55 = slot0x34(obj10);
    int (__thiscall *slot0x10)(int) =
        (int (__thiscall *)(int))*(DWORD *)(*(DWORD *)v55 + 0x10);
    void (__thiscall *slot0x0C)(int) =
        (void (__thiscall *)(int))*(DWORD *)(*(DWORD *)v55 + 0x0C);
    if (slot0x10(v55) < 0)
        slot0x0C(v55);
    return v55;
}

//  The final vt[0x2C] thiscall tail-dispatch (slot 11 of the object at
//  this + 0x10): called with this = *(this + 0x10).
static void FrameReleaseGateTailCall(char *o)
{
    DWORD obj10 = *(DWORD *)(o + 0x10);
    void (__thiscall *slot)(void *) = (void (__thiscall *)(void *))*(DWORD *)(*(DWORD *)obj10 + 0x2C);
    slot((void *)obj10);
}

//  The shared tail: nullsub_3628(v61) + GamerpicCacheUpdate(v50) +
//  GetEngineTime() -> [this+0xA8].  [remaining stub] for the no-op call.
static void FrameUpdateTail(char *o)
{
    int v61 = *(DWORD *)(o + 0x28);
    *(BYTE *)(o + 0x94) = 0;
    nullsub_3628_stub(v61);
    GamerpicCacheUpdate(*(DWORD *)(o + 0x50));
    *(double *)(o + 0xA8) = GetEngineTime();
}

//  CGuiFrameUpdate  (sub_6AF3F0, 0x6AF3F0 - 0x6AFA41) -- slot 2, the
//  big frame update (the ~90-call VM / packet-callback chain).  The faithful
//  outer structure: the VMStateByte/StartupComponentGateByte guard, the
//  +0x118 counter decrement (GuiDeferredFlush -- implemented), the
//  +0x120/+0x124 block (the +0x112 byte store, the GetEngineTime +
//  dbl_1C9D838 delta, the +0x130 video-query-box build (AttachVideoQueryBox
//  (sub_BBD2F0) [implemented] over the VideoQueryBoxCtor / NuiBoxAttach
//  chain) + the ReleaseSharedSlotWide pair, the +0x124 store through
//  the inlined sub_9F6DF0, the +0x1C-gated pause-debug block (LHAlloc +
//  sub_C2B4E0 + PauseDebugThunk + EntityInstanceTeardown +
//  PauseDebugThunkRelease -- all implemented, exported from
//  gamemain_net.cpp), the VMStateByte-gated +0x11C counter block
//  (CoreNetSaveGame (sub_673BD0) + NetSaveGameBusyRelease (sub_7536B0)
//  [implemented -- the CNetSaveGame +0x2B0 busy-flag release step]),
//  the VM-core gate read
//  (sub_658EE0/sub_71C4C0 inline), the +0x114 vtable-gate block
//  (F3InvalidParam on the null/equality paths), the sub_6ACC40
//  (implemented structure -- the vt[0x18] core-gate + sub_7D67F0 [remaining
//  stub]) + CGuiContainerWalk (implemented) tail, and the ReleaseGateByte
//  chain: the StartupComponentGateByte path (the vt[0x34]/vt[0x10]/vt[0x0C]
//  dispatch, GetGameEngine + GetNetManager + NetManagerSlot10 [inline] +
//  sub_6ACB40 [inline] + sub_84A090/sub_849900 [implemented] +
//  __uncaught_exception + GuiInputManagerUpdate (sub_BB17C0) [implemented] +
//  InputCallbackManagerUpdate (sub_D78F60) [implemented -- over its sub_BA0860
//  [remaining stub] + InputCallbackListPrune chain] + GuiRootSlotFrameNoop (nullsub_3626, byte-identical) + CGuiSlotContainerFlush (sub_6AF270)
//  [implemented] + the vt[0x2C] tail dispatch) and the VMState path (CloseCountdownUpdate
//  (sub_C0F9C0) [implemented] + the sub_6ACAD0 [implemented] + the vt[0x34]/vt[0x10]/vt[0x0C]
//  dispatch + the sub_658E80 [inline] + the FlagWordGate (sub_AA1510) gate
//  + the +0x120 block (LHAlloc + the pause-debug block) + the
//  the PausePairCurrentEntryId (sub_BBD4D0) [remaining stub] + PausePairDropOrRegister (sub_BBDAE0)
//  [implemented] step + the
//  NetManagerSlot10/sub_6835B0 [inline] + sub_6ACB40 [inline] +
//  sub_84A090/sub_849900 [implemented] + __uncaught_exception +
//  GuiInputManagerUpdate (sub_BB17C0) [implemented] + the +0x44 v35-block (sub_6B2040 [implemented]
//  + sub_640AC0 [implemented] + IsCutsceneInEffect (sub_91A200) [implemented] +
//  InteractionMenuClose (sub_D71DD0) [implemented]) + EdgeCueUpdate
//  (sub_D7DC40) [implemented] + RelationshipBarUpdate (sub_D7C8B0) [implemented] + the +0x44
//  block (InteractionMenuPendingUpdate (sub_D727E0) [implemented] +
//  InteractionMenuUpdate (sub_D72EC0) [implemented]) +
//  InputCallbackManagerUpdate (sub_D78F60) [implemented -- over its sub_BA0860
//  [remaining stub] + InputCallbackListPrune chain] + CornerBoxUpdate (sub_DA8DB0)
//  [implemented]) + GuiRootSlotFrameNoop (nullsub_3626, byte-identical)
//  + CGuiSlotContainerFlush (sub_6AF270) [implemented] + the vt[0x2C] tail
//  dispatch, and the shared
//  tail (nullsub_3628 [remaining stub] + GamerpicCacheUpdate (sub_D7A690)
//  [implemented] + GetEngineTime -> [this+0xA8]).
//  [NOT byte-identical] placement-dependent (the E8 calls + the LHHeap addrs).
//  cdecl + cdecl dispatch cast (crash #27): see CGuiActivate -- the original
//  slot is thiscall; the rebuild dispatches through a plain cdecl cast.
static void CGuiFrameUpdate(void *obj)
{
    char *o = (char *)obj;

    if (VMStateByte() != 0 || StartupComponentGateByte() != 0)
    {
        int v6;
        if (VMStateByte() != 0)
        {
            int core = KoreGetVMCore();
            int slot1c = VmCoreSlot1C(core);
            v6 = sub_658EE0(slot1c);
        }
        else
        {
            int v5 = GetStartupComponent();
            v6 = sub_71C4C0(v5);
        }

        //  the +0x118 counter decrement.
        int v7 = *(DWORD *)(o + 0x118);
        if (v7 >= 0)
        {
            *(DWORD *)(o + 0x118) = v7 - 1;
            if (v7 == 0)
                GuiDeferredFlush(o);
        }

        //  the +0x120 block (the +0x112 byte store + the engine-time delta +
        //  the +0x130 video-query-box build + the +0x124 store + the +0x1C-gated
        //  pause-debug block).  The two out slots are built by BankStringForId
        //  (sub_7D40C0, implemented) over the dword_1DC257C / dword_1DC2578
        //  name ids and handed to AttachVideoQueryBox (sub_BBD2F0, implemented)
        //  -- but sub_720310 (the bank-string lookup behind BankStringForId) is
        //  itself a [remaining stub], so both slots stay null and the query box
        //  builds over null slots; the ReleaseSharedSlotWide release pair still
        //  runs (null-slot no-ops), matching the original's call shape.
        if (*(int *)(o + 0x120) > 0
            && !PauseDebugPairHasEntry((int)(*(DWORD *)(o + 0x18) + 0x34))
            && (*(DWORD *)(o + 0x120))-- == 1)
        {
            *(BYTE *)(o + 0x112) = 1;
            double engineTime = GetEngineTime();
            *(double *)(o + 0x130) = engineTime + g_dbl_1C9D838;
            F3SharedBuffer *v63 = 0;
            F3SharedBuffer *v66 = 0;
            (void)BankStringForId(&v63, g_dword_1DC257C);
            (void)BankStringForId(&v66, g_dword_1DC2578);
            (void)AttachVideoQueryBox((char *)(*(DWORD *)(o + 0x18)) + 0x34,
                                      &g_unk_1DC2580, &v66,
                                      (double *)(o + 0x130), &v63);
            (void)ReleaseSharedSlotWide(&v66);
            (void)ReleaseSharedSlotWide(&v63);
            *(DWORD *)(o + 0x124) = sub_9F6DF0(v6);
            (void)GuiSetDisplayMode((int **)(*(DWORD *)(o + 0x1C)), 1);
            if (VMStateByte() != 0)
            {
                int core = KoreGetVMCore();
                if ((*(unsigned __int8 (__thiscall **)(int))(*(DWORD *)core + 0x18))(core) == 0)
                {
                    int v12 = (int)LHAlloc(52);
                    int v13 = (v12 != 0) ? (int)PauseDebugUICtor((DWORD *)v12) : 0;
                    DWORD thunkPair[2] = { 0, 0 };
                    PauseDebugThunk(thunkPair, v13);
                    int core2 = KoreGetVMCore();
                    int entity = VMEntityOfCore(core2);
                    EntityInstanceTeardown((DWORD *)entity, thunkPair);
                    PauseDebugThunkRelease(thunkPair);
                }
            }
        }

        //  the VMStateByte-gated +0x11C counter block.
        if (VMStateByte() != 0)
        {
            int v16 = *(DWORD *)(o + 0x11C);
            if (v16 >= 0)
            {
                *(DWORD *)(o + 0x11C) = v16 - 1;
                if (v16 - 1 < 0)
                {
                    //  sub_673BD0 (CoreNetSaveGame) -- the engine's CNetSaveGame
                    //  (the VM core's +8 engine -> +0xA8); its result is the
                    //  release step's this.  The release step's own result is
                    //  unused (the original discards it too).
                    (void)NetSaveGameBusyRelease((char *)CoreNetSaveGame(KoreGetVMCore()), 0, 1);
                }
            }
        }

        //  the VM-core gate read + the +0x114 vtable-gate block.
        int v18 = *(DWORD *)(o + 0x114);
        if (*(DWORD *)(v6 + 0x11F0) != 0)
        {
            int *v19 = *(int **)(v6 + 0x11D8);
            int v20 = *(DWORD *)*(DWORD *)(v6 + 0x11EC);
            int v21;
            if (v19 != 0)
            {
                v21 = *v19;
            }
            else
            {
                F3InvalidParam();
                v21 = 0;
            }
            if (v20 == *(DWORD *)(v21 + 0x14))
                F3InvalidParam();
            int v22 = *(DWORD *)(v20 + 0x28);
            if (v22 > v18)
            {
                *(DWORD *)(o + 0x114) = v22;
                *(BYTE *)(o + 0x10F) = 1;
                *(BYTE *)(o + 0x10E) = 1;
            }
        }

        sub_6ACC40((char *)o, 0);
        (void)CGuiContainerWalk(o);

        //  the ReleaseGateByte chain.
        if (ReleaseGateByte() != 0)
        {
            if (VMStateByte() == 0)
            {
                //  the StartupComponentGateByte path.
                if (StartupComponentGateByte() == 0)
                    return;
                FrameUpdateDispatch34(o);
                (void)GetGameEngine();
                DWORD *NetManager = (DWORD *)GetNetManager();
                int v57 = NetManagerSlot10(NetManager);
                FrameNetManagerSend(o, v57);
                InputCallbackManagerUpdate(*(DWORD *)(o + 0x48));
                ((GuiRootSlotFrameNoopFn)GuiRootSlotFrameNoop)((void *)*(DWORD *)(o + 0x20));
                (void)CGuiSlotContainerFlush(o);
                FrameReleaseGateTailCall(o);
                FrameUpdateTail(o);
                return;
            }

            (void)CloseCountdownUpdate(*(DWORD *)(o + 0x3C));

            if (*(BYTE *)(o + 0x95) == 0)
                return;

            //  the VMState path.
            int v25 = EntitySubObject((void *)VMEntityOfCore(KoreGetVMCore()));
            int (__thiscall *entityVt4)(int) =
                (int (__thiscall *)(int))*(DWORD *)(*(DWORD *)v25 + 4);
            if (entityVt4(v25) != 7)
            {
                sub_6ACAD0(o);
                FrameUpdateDispatch34(o);
                //  the original's gate here is (sub_658E80(...), o,
                //  0x40404) -- the query object in the first stack slot.
                if (FlagWordGate(sub_658E80(VmCoreSlot1C(KoreGetVMCore())),
                                 (int)o, 0x40404) != 0)
                {
                    int pair = *(int *)(*(int *)(o + 0x18) + 0x34);
                    int v66_local = 0;
                    if (PausePairCurrentEntryId(pair, &v66_local) != 0 && v66_local == 15)
                        (void)PausePairDropOrRegister(pair,
                                                      (F3SharedBuffer **)&g_unk_1DD35D4);
                    DWORD *NetManager = (DWORD *)GetNetManager();
                    int v31 = NetManagerSlot10(NetManager);
                    FrameNetManagerSend(o, v31);
                    int v35 = *(DWORD *)(o + 0x44);
                    if (v35 != 0 && *(DWORD *)(v35 + 0x18) != 0)
                    {
                        int v36 = *(DWORD *)(v35 + 0x14);
                        if (v36 == 0 || v36 == 13)
                        {
                            int core = KoreGetVMCore();
                            int obj1 = VmCoreSlot1C(core);
                            int obj2 = SubObjSlot4(obj1);
                            int Release = SubObjSlotGetRelease(obj2);
                            DWORD *v41 = (DWORD *)Release;
                            if (Release != 0
                                && (*(BYTE *)(Release + 0xAC) & 2) != 0
                                && sub_6B2040(*(DWORD *)(o + 0x44)) == Release
                                && (*(DWORD *)(Release + 0x2C) & 0x20) != 0)
                            {
                                //  the entity's field-37 object -- the same
                                //  +0xA8 descriptor / +0x50 {key, object} array
                                //  lookup CGuiPauseStatusGate runs.
                                int v43 = (int)EntityFieldAt((char *)Release, 37);
                                if (IsCutsceneInEffect(v43) != 0)
                                    InteractionMenuClose(*(DWORD *)(o + 0x44), 1);
                            }
                        }
                    }
                }
                else
                {
                    DWORD *NetManager = (DWORD *)GetNetManager();
                    int v49 = NetManagerSlot10(NetManager);
                    FrameNetManagerSend(o, v49);
                    EdgeCueUpdate(*(DWORD *)(o + 0x6C));
                    RelationshipBarUpdate(*(DWORD *)(o + 0x68));
                    DWORD d44 = *(DWORD *)(o + 0x44);
                    if (d44 != 0)
                    {
                        InteractionMenuPendingUpdate((int)d44);
                        if (*(DWORD *)d44 != 0)
                        {
                            int v53 = sub_6ACB40(o);
                            InteractionMenuUpdate(d44, (float)v53);
                        }
                    }
                    InputCallbackManagerUpdate(*(DWORD *)(o + 0x48));
                    float f54 = (float)sub_6ACB40(o);
                    CornerBoxUpdate((void *)(*(DWORD *)(o + 0x5C)), f54);
                }
                ((GuiRootSlotFrameNoopFn)GuiRootSlotFrameNoop)((void *)*(DWORD *)(o + 0x20));
                (void)CGuiSlotContainerFlush(o);
                FrameReleaseGateTailCall(o);
                FrameUpdateTail(o);
            }
            //  entity vt[4] == 7 -- the early-return path: skip everything.
        }
    }
}


//  ================== slot 3: CGuiTick (sub_6ADF50) ==================

//  CGuiTick  (sub_6ADF50, 0x6ADF50 - 0x6ADF??) -- slot 3, the per-frame
//  tick/update (thiscall: the this-object in ECX, the double a2 on the
//  stack).  The faithful outer structure: the pair store (sub_D951A0 --
//  implemented), the sub-sub-object tick (sub_D2F740 -- [remaining stub]),
//  the engine-time math (GetEngineTime + float math, implemented), the
//  VMStateByte-gated chain ([remaining stubs] + the trivial gated flags
//  implemented), and the +0xE4 container walk tail (sub_6ADDF0, implemented).
//  [NOT byte-identical] placement-dependent (the E8 calls + the LHHeap addrs).
//  cdecl + cdecl dispatch cast (crash #27): see CGuiActivate -- the original
//  slot is thiscall (a2 on the stack); the rebuild passes the object as the
//  first cdecl argument.
static int CGuiTick(void *obj, double a2)
{
    char *o = (char *)obj;

    //  sub_D951A0 -- the pair store: *((double *)(*(DWORD *)(o + 8)) + 9) = a2
    *(double *)((char *)*(DWORD *)(o + 8) + 0x48) = a2;

    //  sub_D2F740(*(o + 0x34), *(o + 8) + 0x18)  -- the sub-sub-object tick
    //  [remaining stub]
    (void)CGuiMaybeReleaseAny(*(DWORD *)(o + 0x34));

    //  The engine-time math.
    double now = GetEngineTime();
    now -= (double)*(float *)(o + 0xBC);
    *(float *)(o + 0xB8) = (float)now;
    *(float *)(o + 0xBC) = (float)GetEngineTime();

    if (VMStateByte() != 0)
    {
        //  The VM-time-scale bookkeeping + the VM-core gate chain
        //  [remaining stubs]: sub_673C70 (implemented trivial getter),
        //  CGuiMaybeCoreValue (sub_659320, implemented -- the VM-core gate
        //  value), KoreGetVMCore + VMEntityOfCore +
        //  EntitySubObject + the vt[1] dispatch, GetCGuiThisObject (implemented),
        //  sub_BB1420 [remaining stub], PauseDebugPairHasEntry (implemented),
        //  sub_6321F0 (implemented trivial getter), CGuiGateCheck (implemented
        //  faithfully), sub_7D5330 [remaining stub], PauseLabelRefresh
        //  (sub_7D5650, implemented).
        double v12 = 1.0 / g_dbl_1C94068;
        *(float *)(o + 0xC0) = (float)(((double)CGuiMaybeCoreValue() - (double)*(float *)(o + 0xC4)) * v12);
        *(float *)(o + 0xC4) = (float)CGuiMaybeCoreValue();
        *(DWORD *)(*(DWORD *)(o + 0x20) + 8) = 0;

        int core = KoreGetVMCore();
        int entity = VMEntityOfCore(core);
        int subObj = EntitySubObject((void *)entity);
        int slot4 = (int)(*(int (__thiscall **)(int))(*(DWORD *)subObj + 4))(subObj);
        if (slot4 == 7)
            (void)CGuiMaybeReleaseAny(0);            // sub_7D5330 [remaining stub]
        else
        {
            //  GetCGuiThisObject (implemented): the this-object store -- the frontend
            //  this back-pointer.
            int mgr = GetCGuiThisObject();
            (void)CGuiMaybeReleaseAny(*(DWORD *)(mgr + 0x18));   // sub_BB1420 [remaining stub]
        }

        //  sub_6321F0 -> the release gate (implemented trivial getter) + the
        //  CGuiGateCheck gate (implemented faithfully).
        if (ReleaseGateByte() != 0 && CGuiGateCheck((void *)*(DWORD *)(o + 0x38)) != 0)
        {
            //  the vtable[12] slot dispatch on the +0x10 object.
            void *obj10 = *(void **)(o + 0x10);
            void (__thiscall *slot12)(void *) = (void (__thiscall *)(void *))*(DWORD *)(*(DWORD *)obj10 + 0x30);
            slot12(obj10);
            goto TAIL;
        }
        PauseLabelRefresh();                           // sub_7D5650 (implemented)
    }
    else
    {
        //  StartupComponentGateByte (implemented trivial getter) + the +0x20 block zeroing.
        if (StartupComponentGateByte() != 0)
        {
            *(DWORD *)(*(DWORD *)(o + 0x20) + 8) = 0;
            //  CGuiGateCheck/sub_6321F0/the vt[12] dispatch -- [remaining stubs]
            if (ReleaseGateByte() != 0 && CGuiGateCheck((void *)*(DWORD *)(o + 0x38)) != 0)
            {
                void *obj10 = *(void **)(o + 0x10);
                void (__thiscall *slot12)(void *) = (void (__thiscall *)(void *))*(DWORD *)(*(DWORD *)obj10 + 0x30);
                slot12(obj10);
                goto TAIL;
            }
            PauseLabelRefresh();                       // sub_7D5650 (implemented)
        }
    }

    //  the tail -- byte_1DBDBD0 -> nullsub_3625 [remaining stub]; sub_D9B560
    //  [remaining stub]; the +0xE4 container walk (implemented).
    TAIL:
    if (g_byte_1DBDBD0 != 0)
        (void)CGuiMaybeReleaseAny(*(DWORD *)(o + 0x20));   // nullsub_3625 [remaining stub]
    (void)CGuiMaybeReleaseAny(*(DWORD *)(o + 0x40));       // sub_D9B560 [remaining stub]
    return (int)CGuiContainerWalk(o);
}

//  ================== slot 4: CGuiShutdown (sub_6AFC90) ==================

//  CGuiShutdown  (sub_6AFC90, 0x6AFC90 - 0x6AFD48) -- slot 4, the shutdown
//  dispatch (thiscall: the this-object in ECX): the +0x44/+0x40/+0x10/+0x1C/
//  +0x18/+0x08 chains + the +0x58 InterlockedDecrement release, then the
//  CGuiContainerWalk tail-call.  The chain helpers
//  (sub_D73BC0 / sub_84AD90 / sub_6B6190 -- [remaining stubs]) are
//  documented; the sub_D9AFA0 step is CGuiMaybeReleaseHandle (implemented).
//  The direct LHFree/InterlockedDecrement/dispatch steps are faithful.
//  [NOT byte-identical] placement-dependent (the E8 calls + the LHHeap addrs).
//  cdecl + cdecl dispatch cast (crash #27): see CGuiActivate -- the original
//  slot is thiscall; RebuildGuiObject now pushes the object per the project
//  convention (plain free function + matching cdecl cast).
static int CGuiShutdown(void *obj)
{
    char *o = (char *)obj;

    //  +0x44: sub_D73BC0 + LHFree, then zero.
    DWORD d44 = *(DWORD *)(o + 0x44);
    if (d44 != 0)
    {
        CGuiMaybeReleaseAny(d44);   // sub_D73BC0 [remaining stub]
        LHFree((void *)d44);
    }
    *(DWORD *)(o + 0x44) = 0;

    //  +0x40: CGuiMaybeReleaseHandle (sub_D9AFA0) -- the guarded +3 slot
    //  handle release (sub_6AE200, CGuiQueueDeferredRelease -- implemented).
    (void)CGuiMaybeReleaseHandle(*(DWORD *)(o + 0x40));   // sub_D9AFA0

    //  +0x10: the vtable slot 0 release dispatch.
    void *obj10 = *(void **)(o + 0x10);
    if (obj10 != 0)
    {
        void (__thiscall *release)(void *, int) =
            (void (__thiscall *)(void *, int))*(DWORD *)*(DWORD *)obj10;
        release(obj10, 1);
    }
    *(DWORD *)(o + 0x10) = 0;

    //  +0x1C: sub_84AD90 + LHFree, then zero.
    DWORD d1c = *(DWORD *)(o + 0x1C);
    if (d1c != 0)
    {
        CGuiMaybeReleaseAny(d1c);   // sub_84AD90 [remaining stub]
        LHFree((void *)d1c);
    }
    *(DWORD *)(o + 0x1C) = 0;

    //  +0x18: sub_6B6190 + LHFree, then zero.
    DWORD d18 = *(DWORD *)(o + 0x18);
    if (d18 != 0)
    {
        CGuiMaybeReleaseAny(d18);   // sub_6B6190 [remaining stub]
        LHFree((void *)d18);
    }
    *(DWORD *)(o + 0x18) = 0;

    //  +0x08: the vtable slot 0 release dispatch.
    void *obj8 = *(void **)(o + 0x08);
    if (obj8 != 0)
    {
        void (__thiscall *release2)(void *, int) =
            (void (__thiscall *)(void *, int))*(DWORD *)*(DWORD *)obj8;
        release2(obj8, 1);
    }
    *(DWORD *)(o + 0x08) = 0;

    //  +0x58: the InterlockedDecrement-to-zero release.
    DWORD p58 = *(DWORD *)(o + 0x58);
    if (p58 != 0 && InterlockedDecrement((volatile LONG *)p58) == 0)
    {
        void (__cdecl *fn)(DWORD) = (void (__cdecl *)(DWORD))*(DWORD *)((char *)p58 + 4);
        fn(*(DWORD *)((char *)p58 + 8));
        LHFree((void *)p58);
    }
    *(DWORD *)(o + 0x58) = 0;
    *(DWORD *)(o + 0x54) = 0;

    //  the sub_6ADDF0 tail-call.
    return (int)CGuiContainerWalk(o);
}

//  ================== the vtable itself ==================

//  The real vtable (??_7CGUI@NUI@@6B@, 0x1AF2058) -- the 5-slot shape.  The
//  five slots are real functions; the deep-chain bodies behind them are
//  documented [remaining stubs].  Slot 2 (the ~90-call frame-update chain) is
//  a documented [remaining stub].
static void *g_CGuiVtable[5] = {
    (void *)CGuiRelease,
    (void *)CGuiActivate,
    (void *)CGuiFrameUpdate,
    (void *)CGuiTick,
    (void *)CGuiShutdown
};

//  ================== the helpers (defined after the slot functions) ==================

//  sub_664860  (0x664860 - 0x6648A7) -- the +0xE4 self-ref block release
//  (the +0xD0 slot's +0x14 field read step): the block's first/second words
//  are rebuilt as self-references, the +0xE8 word is zeroed, the chain is
//  freed (the self-referencing block skips the walk -- the first check always
//  fires), the block is freed, and the +0xE4 slot is cleared.
static void CGuiSelfRefBlockRelease(DWORD *slot)
{
    DWORD *block = (DWORD *)slot[5];   // the +0xE4 block (read via the +0xD0 slot's +0x14 slot)
    if (block == 0)
        return;
    DWORD *v3 = (DWORD *)block[0];
    block[0] = (DWORD)block;           // block[0] = block (self-reference)
    block[1] = (DWORD)block;           // block[1] = block (self-reference)
    slot[6] = 0;                       // the +0xE8 word = 0
    if (v3 != (DWORD *)block)
    {
        for (;;)
        {
            DWORD *v4 = (DWORD *)v3[0];
            LHFree((void *)v3);
            v3 = v4;
            if (v4 == (DWORD *)block)
                break;
        }
    }
    LHFree((void *)block);
    slot[5] = 0;                       // the +0xE4 slot = 0
}

//  CGuiSlotBlockFree  (the +0xEC / +0x74 slot-block free sequence -- the
//  sub_6B4A20 / sub_6B52D0 tail shape): free the +0x18 (the 48-byte self-
//  referencing block), zero +0x18/+0x1C, then free the +0x00 (the 4-byte
//  self-referencing block).  The helper chains themselves (sub_6B4050 /
//  sub_6B05A0 / sub_6B4140 / sub_6B4C70) are not implemented here; sub_6B4C70
//  is the slot-node chain teardown SlotContainerTailFree below (the cluster
//  serves CGuiSlotContainerFlush), the other three stay [remaining stubs], so
//  only the free sequence is faithful.
static void CGuiSlotBlockFree(DWORD *slot)
{
    void *v5 = (void *)slot[6];   // +0x18 (the 48-byte self-referencing block)
    if (v5 != 0)
        LHFree(v5);
    slot[6] = 0;
    slot[7] = 0;                   // +0x1C
    void *v4 = (void *)slot[0];   // +0x00 (the 4-byte self-referencing block)
    if (v4 != 0)
        LHFree(v4);
}

//  ================== the slot-node container cluster ==================
//
//  The F3SlotBlockCtor container shape (the +0x74 / +0xEC slot blocks built
//  by InitGuiObject) is a self-managing linked list: the +0x00 owner box (the
//  4-byte LHAlloc block whose single word is the container address), the
//  +0x18 48-byte sentinel node and the +0x1C element count.  A node's +0x2D
//  byte is the chain terminator marker (set on every sentinel), its +0x00 /
//  +0x04 links are the chain-next / chain-prev links, its +0x08 link is the
//  child / sub-head, its +0x0C word is the owning object (a virtual key
//  getter), its +0x10 word is the element box and its +0x24 / +0x28 words are
//  the embedded sublist sentinel and the sublist count.  The three helpers
//  below are that shape's iterator step, chain teardown and element publish.

//  SlotElementPublish  (sub_D6FE10, 0xD6FE10 - 0xD6FE6D) -- the per-element
//  publish step (cdecl: the element's +0x08 slot-word pointer and the key).
//  sub_19FAF90(key) builds the Kore value record; the record's +0x1C..+0x20
//  span divided by 8 is the element count; sub_D6FDF0 is registered as the
//  record's built-in closure; sub_604D50 records the element's string (the
//  slot's own word when non-null, else the empty-string literal Str1);
//  KoreHashTableInsert(0, -1, -2) inserts the record and KoreValueEq compares
//  it against the count, which is the return value (0 when sub_19FAF90 fails).
//  [remaining stub]: sub_19FAF90 / sub_604D50 / sub_D6FDF0 are unimplemented
//  in this build, so nothing is published and this returns 0.  3 callers:
//  sub_6AF270 (below), sub_6ACB90 and sub_6AFAF0.
static int SlotElementPublish(DWORD **slot, int key)
{
    (void)slot;
    (void)key;
    return 0;
}

//  SlotNodeAdvance  (sub_6B1B40, 0x6B1B40 - 0x6B1BA3) -- the slot-node
//  iterator step.  thiscall over the caller's 2-word iterator pair
//  ({ owner box, node }): the pair's first word is null-checked (the
//  _Debug_check guard) and the step writes the second word.  The node's +0x2D
//  marker is checked first (a marked node is not a valid cursor).
//
//  Two shapes, exactly as the original branches:
//   - the node's +0x08 chain is live (its head is unmarked): descend it along
//     the +0x00 links to the LAST unmarked node and store that;
//   - the node's +0x08 chain is empty: walk back along the +0x04 links while
//     the node is unmarked AND still belongs to the cursor (its +0x08 == the
//     cursor), storing each visited node, and stop on the first marked or
//     foreign node.
static void SlotNodeAdvance(DWORD **iter)
{
    DWORD *node = iter[1];

    if (iter[0] == 0)
        F3InvalidParam();
    if (*(unsigned char *)((char *)node + 0x2D) != 0)
        F3InvalidParam();

    {
        DWORD *sub = (DWORD *)node[2];   // the +0x08 child / sub head

        if (*(unsigned char *)((char *)sub + 0x2D) == 0)
        {
            //  live sub-chain: descend to its last unmarked node.
            DWORD *p = sub;
            DWORD *n = (DWORD *)p[0];
            while (*(unsigned char *)((char *)n + 0x2D) == 0)
            {
                p = n;
                n = (DWORD *)p[0];
            }
            iter[1] = p;
            return;
        }
    }

    //  empty sub-chain: walk back through the +0x04 links that still belong
    //  to the cursor node.
    {
        DWORD *i = (DWORD *)node[1];   // the +0x04 link
        while (*(unsigned char *)((char *)i + 0x2D) == 0 && iter[1] == (DWORD *)i[2])
        {
            iter[1] = i;
            i = (DWORD *)i[1];
        }
        iter[1] = i;
    }
}

//  SlotContainerTailFree  (sub_6B4C70, 0x6B4C70 - 0x6B4CFC) -- the slot-node
//  chain teardown.  A thiscall + `retn 4` hybrid: the container owner in ECX
//  (carried into the recursion but never read by the body) and the node to
//  free on the stack, cleaned by the callee.
//
//  Walks the +0x00 chain from the given node while the node's +0x2D marker is
//  clear: recurse into the node's +0x08 child head, rebuild the node's +0x24
//  sublist as empty (the two sentinel self-links plus the +0x28 count reset),
//  free the saved element chain (ReleaseSharedSlot over each element's +0x08
//  slot, then LHFree), then free the sublist container itself, the node's
//  +0x10 box and the node.  Advances to the next +0x00 link and stops on the
//  next marked node.  The original's return value (the last LHFree's result)
//  is unused by every caller, so this is void.
static void SlotContainerTailFree(DWORD *node)
{
    DWORD *cur = node;
    DWORD *next = node;

    while (*(unsigned char *)((char *)next + 0x2D) == 0)
    {
        DWORD *sub;
        DWORD *first;

        SlotContainerTailFree((DWORD *)next[2]);   // the +0x08 child head

        sub = (DWORD *)cur[9];                     // the +0x24 sublist sentinel
        first = (DWORD *)sub[0];                   // the saved first element
        next = (DWORD *)next[0];                   // the +0x00 chain link
        sub[0] = (DWORD)sub;                       // rebuild as empty
        sub[1] = (DWORD)sub;
        cur[10] = 0;                               // the +0x28 sublist count

        if (first != (DWORD *)sub[0])
        {
            DWORD *n;
            do
            {
                n = (DWORD *)first[0];
                ReleaseSharedSlot((F3SharedBuffer **)((char *)first + 8));
                LHFree((void *)first);
                first = n;
            } while (n != (DWORD *)sub[0]);
        }

        LHFree((void *)sub[0]);                    // the sublist container
        LHFree((void *)cur[4]);                    // the +0x10 box
        cur[9] = 0;
        LHFree((void *)cur);

        if (*(unsigned char *)((char *)next + 0x2D) != 0)
            break;
        cur = next;
    }
}

//  CGuiSlotContainerFlush  (sub_6AF270, 0x6AF270 - 0x6AF3E7) -- the +0x74
//  slot-container walk-and-clear, run twice per frame from CGuiFrameUpdate
//  (both ReleaseGateByte paths, right after sub_D78F60 / GuiRootSlotFrameNoop and
//  right before the +0x10 vt[0x2C] tail dispatch).  thiscall: the NUI::CGUI
//  object in ECX; returns the container's sentinel node.
//
//  The cursor starts at *(sentinel + 0x00).  For every cursor node, the
//  node's +0x24 sublist is walked from *(sublist + 0x00) until the sublist
//  sentinel itself; each element is published through SlotElementPublish with
//  (&element->+0x08, the node's +0x0C object vt[5]()) -- the vtable lookup and
//  the virtual key getter are re-run per element, as in the original.  The
//  cursor advances through SlotNodeAdvance over the { box, cursor } iterator
//  pair the original spills to the stack.  The redundant _Debug_check guards
//  (the box null/equality check, `cursor == *(owner + 0x18)` and
//  `element == *(elementBox + 0x14)`) are kept as F3InvalidParam calls.
//
//  Tail: SlotContainerTailFree over the sentinel's +0x04 link, the sentinel's
//  three self-links rebuilt (+0x00 / +0x04 / +0x08), the +0x1C count zeroed
//  and the sentinel returned.
//  [NOT byte-identical] placement-dependent (the __security_cookie prologue,
//  the E8 calls and the high-VA security-cookie global).
static DWORD *CGuiSlotContainerFlush(char *o)
{
    DWORD **container = (DWORD **)(o + 0x74);   // the +0x74 slot container
    DWORD *box = container[0];                  // the +0x74 owner box
    DWORD *cursor = (DWORD *)container[6][0];   // **(o + 0x8C) -- the first node
    DWORD *sentinel;

    for (;;)
    {
        DWORD *node;
        DWORD *sub;
        DWORD *element;
        DWORD *elementBox;

        sentinel = container[6];

        //  the original's box guard: `box != 0 && box == container[0]` (the
        //  second term is the compiler-folded self-compare -- only the null
        //  check can fire).
        if (box == 0 || box != container[0])
            F3InvalidParam();
        if (cursor == sentinel)
            break;
        {
            DWORD *owner;
            if (box != 0)
                owner = *(DWORD **)box;
            else
            {
                F3InvalidParam();
                owner = 0;
            }
            if (cursor == (DWORD *)*(DWORD *)((char *)owner + 0x18))
                F3InvalidParam();
        }

        node = cursor;
        sub = (DWORD *)node[9];              // the node's +0x24 sublist sentinel
        element = (DWORD *)sub[0];           // *(sublist + 0x00) -- the first
        elementBox = (DWORD *)node[4];       // the node's +0x10 element box

        while (element != sub)
        {
            DWORD *owner;
            int key;

            if (box != 0)
                owner = *(DWORD **)box;
            else
            {
                F3InvalidParam();
                owner = 0;
            }
            if (cursor == (DWORD *)*(DWORD *)((char *)owner + 0x18))
                F3InvalidParam();
            if (elementBox == 0 || elementBox != (DWORD *)node[4])
                F3InvalidParam();
            if (box != 0)
                owner = *(DWORD **)box;
            else
            {
                F3InvalidParam();
                owner = 0;
            }
            if (cursor == (DWORD *)*(DWORD *)((char *)owner + 0x18))
                F3InvalidParam();
            {
                DWORD *eBox;
                if (elementBox != 0)
                    eBox = *(DWORD **)elementBox;
                else
                {
                    F3InvalidParam();
                    eBox = 0;
                }
                if (element == (DWORD *)*(DWORD *)((char *)eBox + 0x14))
                    F3InvalidParam();
            }

            //  the key: (*(node->+0x0C))->vt[5]() -- re-read per element.
            {
                DWORD *keyObj = (DWORD *)node[3];
                typedef int (__thiscall *fn_key)(DWORD *);
                fn_key fn = (fn_key)(*(DWORD *)(*(DWORD *)keyObj + 0x14));
                key = fn(keyObj);
            }
            (void)SlotElementPublish((DWORD **)((char *)element + 8), key);

            {
                DWORD *eBox;
                if (elementBox != 0)
                    eBox = *(DWORD **)elementBox;
                else
                {
                    F3InvalidParam();
                    eBox = 0;
                }
                if (element == (DWORD *)*(DWORD *)((char *)eBox + 0x14))
                    F3InvalidParam();
            }

            element = (DWORD *)element[0];   // the element chain's +0x00 link
        }

        //  the outer iterator pair the original keeps spilled on the stack.
        {
            DWORD *iter[2];
            iter[0] = box;
            iter[1] = cursor;
            SlotNodeAdvance(iter);
            cursor = iter[1];
        }
    }

    sentinel = container[6];
    SlotContainerTailFree((DWORD *)sentinel[1]);   // the sentinel's +0x04 link
    sentinel[1] = (DWORD)sentinel;
    container[7] = 0;                              // the +0x90 element count
    sentinel[0] = (DWORD)sentinel;
    sentinel[2] = (DWORD)sentinel;
    return sentinel;
}

//  CGuiContainerWalk  (sub_6ADDF0, 0x6ADDF0 - 0x6ADBF0) -- the +0xD0/+0xE4
//  container chain walk (the slot-3/4 tail-call): walks the +0xE4 12-byte
//  self-ref block chain (the CGuiMaybeReleaseStep release per step),
//  then rewrites the sentinel's first/second words as self-references, zeroes
//  the +0xE8 word, and frees the chain when it does not close back on itself.
//  [NOT byte-identical] placement-dependent (the E8 calls + the LHHeap addrs).
static DWORD *CGuiContainerWalk(char *o)
{
    DWORD *block = (DWORD *)*(DWORD *)(o + 0xE4);   // the +0xE4 block pointer (blk)
    DWORD *v2 = (DWORD *)block[0];                   // **(this + 0xE4)
    DWORD *v3 = (DWORD *)*(DWORD *)(o + 0xD0);       // the +0xD0 slot block

    for (;;)
    {
        DWORD *v4 = (DWORD *)*(DWORD *)(o + 0xE4);
        if (v3 == 0 || v3 != (DWORD *)*(DWORD *)(o + 0xD0))
            F3InvalidParam();
        if (v2 == v4)
            break;
        DWORD v5;
        if (v3 != 0)
            v5 = *(DWORD *)v3;
        else
        {
            F3InvalidParam();
            v5 = 0;
        }
        if (v2 == (DWORD *)*(DWORD *)((char *)v5 + 20))
            F3InvalidParam();
        //  CGuiMaybeReleaseStep(v2[2], 1) -- the release step (the +0xE4 container-walk release step)
        (void)CGuiMaybeReleaseStep(v2[2], 1);
        if (v3 != 0)
            v5 = *(DWORD *)v3;
        else
        {
            F3InvalidParam();
            v5 = 0;
        }
        if (v2 == (DWORD *)*(DWORD *)((char *)v5 + 20))
            F3InvalidParam();
        v2 = (DWORD *)v2[0];
    }

    //  the tail: the sentinel rewrite + zero the +0xE8 word.
    DWORD *result = (DWORD *)block[0];        // *v7 (block[0])
    block[0] = (DWORD)block;                  // *v7 = v7
    block[1] = (DWORD)block;                  // block[1] = block
    *(DWORD *)(o + 0xE8) = 0;                 // +0xE8 = 0

    //  the chain free (the self-referencing block skips the walk).
    if (result != (DWORD *)*(DWORD *)(o + 0xE4))
    {
        for (;;)
        {
            DWORD *next = (DWORD *)result[0];
            LHFree((void *)result);
            result = next;
            if (next == (DWORD *)*(DWORD *)(o + 0xE4))
                break;
        }
    }
    return result;
}

//  CGuiGateCheck  (0xB802C0 - 0xB802FB) -- the +0x38 gate helper (the gate
//  predicate: the float at +0 must be >= 1.0, and NOT all four bytes at
//  +0xC/+0xD/+0xE/+0xF may equal the constants byte_1DD2D94/95/96/97 -- the
//  same shape as the paired sibling sub_B804C0).  Returns 0 (gate rejects /
//  "not satisfied") when the float < 1.0, or the four bytes all match the
//  constants; otherwise 1.  [NOT byte-identical] placement-dependent (refs
//  the high-VA globals dword_1AE4618 / unk_1DD2D94-0x1DD2D97, declared as
//  static module globals).
static int CGuiGateCheck(void *obj)
{
    if (obj == 0)
        return 0;
    const BYTE *p = (const BYTE *)obj;
    const float f = *(const float *)obj;
    if (!(f >= g_f32_1AE4618))     //  (comiss + jb: below-or-unordered -> 0)
        return 0;
    if (p[0xE] != g_byte_1DD2D96)  //  byte at +14 vs byte_1DD2D96
        return 1;
    if (p[0xD] != g_byte_1DD2D95)  //  byte at +13 vs unk_1DD2D95
        return 1;
    if (p[0xC] != g_byte_1DD2D94)  //  byte at +12 vs unk_1DD2D94
        return 1;
    if (p[0xF] == g_byte_1DD2D97)  //  byte at +15 == byte_1DD2D97 -> fail
        return 0;
    return 1;
}

//  CGuiTeardown  (sub_6AFB80, 0x6AFB80 - 0x6AFAD0) -- the NUI::CGUI teardown
//  helper (thiscall: the 400-byte object in ECX).  The faithful outer
//  structure: the vtable overwrite, the this-object store clear, the +0xC8
//  manager-player release, the +0x180 audio-block release, the +0x16C
//  CNetPacketCallbackDtor, the +0xEC / +0x74 slot-block releases (the
//  sub_6B4A20 / sub_6B52D0 chains -- [remaining stubs]), the +0xD0 self-ref
//  block release (sub_664860, implemented), the +0xCC ReleaseSharedSlot, and
//  the tail jump into the +0x08 block teardown (sub_6B6670 -- [remaining
//  stub]).  [NOT byte-identical] placement-dependent (the E8 calls + the
//  LHHeap addrs).
static void CGuiTeardown(void *obj)
{
    char *o = (char *)obj;

    //  *(this) = &NUI::CGUI::vftable (the release dispatcher's own shape --
    //  stores the real vftable; this build stores g_CGuiVtable, the same
    //  5-slot shape).
    *(void **)o = g_CGuiVtable;
    g_dword_1DC2558 = 0;

    //  sub_18FB200(v3 = *(this + 0xC8))  -- the manager-player release
    //  [remaining stub]
    //  sub_D6FD80()  -- the 80-byte audio-subsystem block release [remaining stub]

    //  The +0x180 block (the audio-subsystem block): the free + the 3 stores.
    void *blk = (void *)*(DWORD *)(o + 0x180);
    if (blk != 0)
        LHFree(blk);
    *(DWORD *)(o + 0x180) = 0;
    *(DWORD *)(o + 0x184) = 0;
    *(DWORD *)(o + 0x188) = 0;

    //  CNetPacketCallbackDtor(this + 0x16C) -- the +0x16C DNameNode teardown.
    CNetPacketCallbackDtor(o + 0x16C);

    //  The +0xEC slot block -- sub_6B4A20 [remaining stub] + the free sequence.
    CGuiSlotBlockFree((DWORD *)(o + 0xEC));

    //  The +0xD0 self-ref block + the +0xD0 slot block:
    //  sub_664860(&(o + 0xD0)) -- the +0xE4 block release (implemented), then
    //  LHFree(*(o + 0xD0)) -- the +0xD0 slot block (the 4-byte self-ref block).
    CGuiSelfRefBlockRelease((DWORD *)(o + 0xD0));
    LHFree(*(void **)(o + 0xD0));

    //  ReleaseSharedSlot(this + 0xCC) -- the +0xCC shared-slot destructor.
    ReleaseSharedSlot((F3SharedBuffer **)(o + 0xCC));

    //  The +0x74 slot block -- sub_6B52D0 [remaining stub] + the free sequence.
    CGuiSlotBlockFree((DWORD *)(o + 0x74));

    //  sub_6B6670(&(this + 0x08))  -- the +0x08 block teardown [remaining stub]
    (void)o;
}


// Placeholder NTools::CBaseObject vtable (0x01BF901C): the DNameNode base ctor
// stores it into +0x16C (then the ctor overwrites it with the derived
// CNetPacketCallback vtable).  Zeroed like the other placeholder vtables.
static void *g_NToolsCBaseObjectVtable[1] = { 0 };


// Placeholder NPacketCallback::CNetPacketCallback vtable (the derived vftable
// overwritten into the +0x16C DNameNode slot by the ctor).  Zeroed like the
// other placeholder vtables in this build.
static void *g_CNetPacketCallbackVtable[8] = { 0 };


// Forward declaration so InitGuiObject (below) can call the manager-player
// ctor, which is defined further down in this file with the rest of the
// manager cluster.
extern void *RegisterManagerPlayer(void *mgr, const float *vec);


// The two trivial thunks the file-callback / report-handler slots point at:
// the file-end dispatcher (sub_6AC5B0, a bare `ret`) and the report handler
// (nullsub_23, a bare `ret`).
static int F3FileEndNoop(void) { return 0; }

static int F3ReportNoop(int a1, int a2) { (void)a1; (void)a2; return 0; }


// The allocator-callback slots (the original ctor installs the three heap
// callbacks through sub_19EB560): the re-alloc slot (sub_1A03580, the
// LHBaseMemory::ReAlloc path) is not implemented in this build, so it stays
// null; the alloc / free slots store LHAlloc / LHFree.
static int (*g_dword_2075C8C)(int, int) = 0;   // 0x2075C8C: re-alloc callback [remaining stub]

static void *(*g_dword_2075C90)(unsigned int) = 0;  // 0x2075C90: alloc callback (LHAlloc)

static void (*g_dword_2075C94)(void *) = 0;     // 0x2075C94: free callback (LHFree)


// The file-callback slots (the original ctor installs the four file-I/O
// dispatchers through sub_19FAF50): the file-create / file-close / file-write
// dispatchers (sub_6AD330 / sub_6AC590 / sub_6AC5C0) are not implemented in
// this build, so those slots stay null; the file-end dispatcher (sub_6AC5B0,
// the trivial `return 0`) is F3FileEndNoop.
static void *g_off_1DADC70 = 0;                    // 0x1DADC70: file-create callback [remaining stub]

static void *g_off_1DADC74 = 0;                    // 0x1DADC74: file-close dispatcher [remaining stub]

static void *g_off_1DADC78 = 0;                    // 0x1DADC78: file-write dispatcher [remaining stub]

static int (*g_off_1DADC7C)(void) = 0;              // 0x1DADC7C: file-end dispatcher (sub_6AC5B0)


// The report-handler slot (off_1DADBB4) and the Lua-module / load-file slots
// (off_1DADCB8 / off_1DADCBC) the original ctor installs through sub_19EB6B0
// and the two direct stores: the Lua module ctor (sub_6AC620, the Kore Lua
// module builder) and the load-file callback (sub_628F60, the file-load
// dispatcher) are not implemented in this build, so those slots stay null; the
// report handler (nullsub_23, a bare ret) is F3ReportNoop.
static int (*g_off_1DADBB4)(int, int) = 0;   // 0x1DADBB4: report handler (nullsub_23)

static void *g_off_1DADCB8 = 0;                   // 0x1DADCB8: Lua module ctor callback [remaining stub]

static void *g_off_1DADCBC = 0;                   // 0x1DADCBC: load-file callback [remaining stub]


// sub_D6FD50's 80-byte audio-subsystem block (LHAlloc(0x50) + the
// audio-subsystem init calls sub_D6F700, which are not implemented in this
// build -- only the block allocation + global store happen).  Set by
// InitGuiObject.
static DWORD g_dword_1DD4268 = 0;   // 0x1DD4268


// The this-object this ctor stored (the ctor's own `this`), read back by the
// engine-time / debug subsystem.  Set by InitGuiObject.


//  sub_6B3430 / sub_6B34B0  (0x6B3430 - 0x6B34A1)  -- the 4-byte
//  self-referencing slot block + the 48-byte self-referencing
//  {self, self, self} block.  The ctor at this+0x74 (sub_6B3430) and this+0xEC
//  (sub_6B34B0) are identical in behavior, so both are served by one helper.
static void *F3SlotBlockCtor(void *obj)
{
    DWORD *slot = (DWORD *)obj;

    // The 4-byte block holding the slot address.
    void *v4 = LHAlloc(4);
    if (v4 != 0)
        *(void **)v4 = obj;
    else
        v4 = 0;
    slot[0] = (DWORD)v4;

    // The 48-byte block: the first 3 words zeroed (guarded), the +0x2D/+0x2C
    // flag pair set, the block self-referencing through slot+0x18, and
    // slot+0x1C zeroed.
    void *v5 = LHAlloc(48);
    if (v5 != 0)
        *(DWORD *)v5 = 0;
    if ((char *)v5 + 4 != 0)
        *(DWORD *)((char *)v5 + 4) = 0;
    if ((char *)v5 + 8 != 0)
        *(DWORD *)((char *)v5 + 8) = 0;
    *(BYTE *)((char *)v5 + 45) = 0;   // +0x2D
    *(BYTE *)((char *)v5 + 44) = 1;   // +0x2C
    slot[6] = (DWORD)v5;              // +0x18
    *(BYTE *)((char *)v5 + 45) = 1;
    *(DWORD *)((char *)v5 + 4) = (DWORD)v5;   // +0x04: self-reference
    *(DWORD *)v5 = (DWORD)v5;                  // +0x00: self-reference
    *(DWORD *)((char *)v5 + 8) = (DWORD)v5;   // +0x08: self-reference
    slot[7] = 0;                              // +0x1C
    return obj;
}


//  InitGuiObject  (0x6AFD50 - 0x6AFFD0)  -- the NUI::CGUI ctor
//  [NOT byte-identical] placement-dependent (the E8 calls + the heap addrs).
//
//  void *InitGuiObject(void *obj)
//
//  The full GUI / options / packet-callback sub-construct over the 400-byte
//  object: zero the +0x08..+0x73 fields, store the real vtable, the
//  +0x74 slot block (F3SlotBlockCtor / sub_6B3430), the +0xA0/+0xA8/+0xB0
//  doubles, +0x94..+0x98 bytes, +0xB8..+0xC8 floats/dwords, InitSharedSlot
//  at +0xCC, the +0xD0 4-byte self-referencing block, the +0xE4 12-byte
//  self-referencing block, the +0xEC slot block (sub_6B34B0), +0xE8, the
//  +0x10C..+0x130 stores, InitVideoOptionsDefaults at +0x138, the DNameNode
//  base ctor at +0x16C (overwritten with the CNetPacketCallback vtable),
//  +0x174/+0x180/+0x184/+0x188, the +0x50-byte audio-subsystem block, the
//  allocator- and file-callback global slots, the this-object store
//  dword_1DC2558, SetSaveGamePath at +0xCC (Source = "GUI"), and the +0xC8
//  RegisterManagerPlayer.
//
//  The +0x08..+0x70 sub-object inits through sub_B9CC60 (the ~30-object audio
//  / packet-callback chain) and the audio-subsystem init inside sub_D6FD50 are
//  remaining stubs -- those fields are left zero / unwritten.
static void *InitGuiObject(void *obj)
{
    char *o = (char *)obj;

    // Zero the +0x08..+0x73 fields (27 dwords: [esi+8] .. [esi+0x70]).
    for (int i = 0; i < 27; ++i)
        *(DWORD *)(o + 8 + i * 4) = 0;

    // The vtable (the real 5-slot NUI::CGUI vtable 0x1AF2058 -- the five
    // real slot functions CGuiRelease / CGuiActivate / CGuiFrameUpdate /
    // CGuiTick / CGuiShutdown).
    *(void **)o = g_CGuiVtable;

    // sub_6B3430: the +0x74 slot block.
    F3SlotBlockCtor(o + 0x74);

    // +0xA0 / +0xA8 = 0.0; +0xB0 = 10.0 (the qword global at 0x1AF1FE8).
    *(double *)(o + 0xA0) = 0.0;
    *(double *)(o + 0xA8) = 0.0;
    *(double *)(o + 0xB0) = 10.0;

    // +0x94 = 1; +0x95..+0x98 = 0.
    *(BYTE *)(o + 0x94) = 1;
    *(BYTE *)(o + 0x95) = 0;
    *(BYTE *)(o + 0x96) = 0;
    *(BYTE *)(o + 0x97) = 0;
    *(BYTE *)(o + 0x98) = 0;

    // +0xB8..+0xC4 = 0.0f (four floats); +0xC8 = 0.
    *(float *)(o + 0xB8) = 0.0f;
    *(float *)(o + 0xBC) = 0.0f;
    *(float *)(o + 0xC0) = 0.0f;
    *(float *)(o + 0xC4) = 0.0f;
    *(DWORD *)(o + 0xC8) = 0;

    // InitSharedSlot at +0xCC (the original stores nothing from the return).
    InitSharedSlot((F3SharedBuffer **)(o + 0xCC));

    // +0xD0: the 4-byte self-referencing block (holding the +0xD0 slot).
    void *v3 = LHAlloc(4);
    if (v3 != 0)
        *(void **)v3 = o + 0xD0;
    else
        v3 = 0;
    *(void **)(o + 0xD0) = v3;

    // +0xE4: the 12-byte self-referencing block.
    void *v4 = LHAlloc(12);
    if (v4 != 0)
        *(void **)v4 = v4;
    if ((char *)v4 + 4 != 0)
        ((void **)v4)[1] = v4;
    *(void **)(o + 0xE4) = v4;

    // sub_6B34B0: the +0xEC slot block.
    F3SlotBlockCtor(o + 0xEC);

    // +0xE8 = 0.
    *(DWORD *)(o + 0xE8) = 0;

    // +0x10C..+0x112: 1,1,1,1,0,0,0 (the +0x113 byte is left unwritten, as the
    // original does not store it); +0x114 = 0; +0x118..+0x124 = -1;
    // +0x128 = 2; +0x130 = 0.0.
    *(BYTE *)(o + 0x10C) = 1;
    *(BYTE *)(o + 0x10D) = 1;
    *(BYTE *)(o + 0x10E) = 1;
    *(BYTE *)(o + 0x10F) = 1;
    *(BYTE *)(o + 0x110) = 0;
    *(BYTE *)(o + 0x111) = 0;
    *(BYTE *)(o + 0x112) = 0;
    *(DWORD *)(o + 0x114) = 0;
    *(DWORD *)(o + 0x118) = -1;
    *(DWORD *)(o + 0x11C) = -1;
    *(DWORD *)(o + 0x120) = -1;
    *(DWORD *)(o + 0x124) = -1;
    *(DWORD *)(o + 0x128) = 2;
    *(double *)(o + 0x130) = 0.0;

    // InitVideoOptionsDefaults at +0x138.
    InitVideoOptionsDefaults((F3VideoOptions *)(o + 0x138));

    // The DNameNode base ctor at +0x16C (store the CBaseObject vtable + clear
    // +4), then overwrite the vtable with the CNetPacketCallback vtable.
    *(void **)(o + 0x16C) = g_NToolsCBaseObjectVtable;
    *(DWORD *)(o + 0x16C + 4) = 0;
    *(void **)(o + 0x16C) = g_CNetPacketCallbackVtable;

    // +0x174 / +0x180 / +0x184 / +0x188 = 0.
    *(DWORD *)(o + 0x174) = 0;
    *(DWORD *)(o + 0x180) = 0;
    *(DWORD *)(o + 0x184) = 0;
    *(DWORD *)(o + 0x188) = 0;

    // sub_D6FD50: the 80-byte block.  The audio-subsystem init calls
    // (sub_D6F700, sub_19FE350 / sub_19FE6F0 / sub_19FE1E0 / sub_19FEA10 /
    // sub_19FE470) are not implemented in this build, so only the block
    // allocation + the global store happen.
    void *v6 = LHAlloc(0x50);
    if (v6 != 0)
        g_dword_1DD4268 = (DWORD)v6;
    else
        g_dword_1DD4268 = 0;

    // The allocator-callback slots: the re-alloc slot (sub_1A03580) is
    // unimplemented (stays null); the alloc / free slots store LHAlloc / LHFree.
    g_dword_2075C8C = 0;
    g_dword_2075C90 = LHAlloc;
    g_dword_2075C94 = LHFree;

    // The file-callback slots (sub_19FAF50): the create / close / write
    // dispatchers stay null ([remaining stubs]); the file-end dispatcher
    // (sub_6AC5B0, the trivial return-0) is live.
    g_off_1DADC70 = 0;
    g_off_1DADC74 = 0;
    g_off_1DADC78 = 0;
    g_off_1DADC7C = F3FileEndNoop;

    // The report-handler slot (nullsub_23) is live; the Lua-module ctor
    // (sub_6AC620) and load-file (sub_628F60) slots stay null.
    g_off_1DADBB4 = F3ReportNoop;
    g_off_1DADCB8 = 0;
    g_off_1DADCBC = 0;

    // dword_1DC2558 = this.
    g_dword_1DC2558 = (DWORD)obj;

    // [remaining stub] sub_B9CC60 (this+0x08) -- the ~30-object audio /
    // packet-callback sub-construct (sub_B9C6C0 + sub_B9C760).  Not implemented
    // in this build, so the +0x08.. fields stay zero.

    // SetSaveGamePath (this+0xCC, Source = "GUI" -- the original passes
    // byte_1AF206C = "GUI").
    SetSaveGamePath((F3SharedBuffer **)(o + 0xCC), "GUI");

    // GetHeapManager + RegisterManagerPlayer over the zeroed vec4; the
    // player is stored at +0xC8.
    float zeroVec[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    void *hm = GetHeapManager();
    *(DWORD *)(o + 0xC8) = (DWORD)RegisterManagerPlayer(hm, zeroVec);

    return obj;
}



//  RebuildGuiObject  (0x61A7C0 - 0x61A832)  -- replace the engine's +0xB8
//  NUI::CGUI object: run the old object's vtable slot 4 (the shutdown
//  dispatch) then slot 0 (release, free-it = 1) and clear the slot, build a
//  fresh 400-byte CGUI (LHAlloc + InitGuiObject over the real 5-slot vtable),
//  release the now-old value again (the free-it flag) if it reappeared, store
//  the new object, and tail-call its vtable slot 1 (the activate dispatch).
//  The original is thiscall (the engine in ECX); here a plain free function.
//  [NOT byte-identical] placement-dependent (the E8 calls + the tail jump).
extern int RebuildGuiObject(void *obj)
{
    char *o = (char *)obj;
    void *cur = *(void **)(o + 0xB8);
    if (cur != 0)
    {
        void **vt = (void **)(*(void **)cur);
        ((void (__cdecl *)(void *))vt[4])(cur);
        if (*(void **)cur != 0)
            ((void (__cdecl *)(void *, int))(void *)((void **)(*(void **)cur))[0])(cur, 1);
        *(void **)(o + 0xB8) = 0;
    }
    void *buf = LHAlloc(0x190);
    void *fresh = (buf != 0) ? InitGuiObject(buf) : 0;
    void *cur2 = *(void **)(o + 0xB8);
    if (cur2 != 0)
        ((void (__cdecl *)(void *, int))(void *)((void **)(*(void **)cur2))[0])(cur2, 1);
    *(void **)(o + 0xB8) = fresh;
    void **vt2 = (void **)(*(void **)fresh);
    return (int)((int (__cdecl *)(void *))vt2[1])(fresh);
}


//  FileSubsysMountCollection  (0x1801620 - 0x18016F3)  -- the file-subsystem
//  collection mount (the +0x4C self-tag / +0x58-begin / +0x5C-end debug-
//  iterator loop over the file-entry collection).  [NOT byte-identical]
//  placement-dependent (the E8 calls to the __invalid_parameter_noinfo IAT
//  slot and the entry vtable slot dispatches).
//
//  (void *)FileSubsysMountCollection(void *fs, void **out,
//                                    unsigned char (__cdecl *callback)(int, int),
//                                    int data)
//
//  Iterates the file-entry collection [begin = +0x58, end = +0x5C) of the
//  0x8C-byte file-subsystem object, one element per 4-byte slot: for each
//  entry it locks the entry (vtable slot 1, the original's stdcall dispatch),
//  then calls the mount callback with (entry, data); on a callback failure
//  (returns 0) the entry is stored in *out, re-locked + unlocked (vtable slots
//  1 and 2) and returned via *out.  When the collection runs to the end the
//  whole collection was processed and *out = 0 is written.  The MSVC
//  debug-iterator bounds checks (the live begin/end words and the self-tag
//  block at +0x4C) are reproduced as `F3InvalidParam` calls, matching the
//  original __invalid_parameter_noinfo sequence.
//  The original is thiscall + retn 0Ch (the object in ECX, the out slot in
//  EDX, the callback + data on the stack, callee cleans via retn 12); it is
//  declared as a plain free function here (the project convention).
extern void *FileSubsysMountCollection(void *fs, void **out,
                                       unsigned char (__cdecl *callback)(int, int),
                                       int data)
{
    DWORD *o = (DWORD *)fs;
    DWORD tag = o[0x4C / 4];      // the +0x4C self-tag block pointer
    DWORD begin = o[0x58 / 4];    // the collection begin (a 4-byte element ptr)
    DWORD end = o[0x5C / 4];      // the collection end

    if (begin > end)
        F3InvalidParam();

    DWORD element = 0;            // the slot written to *out below
    for (DWORD i = begin; ; i += 4)
    {
        end = o[0x5C / 4];
        if (o[0x58 / 4] > end)
            F3InvalidParam();
        if (tag == 0 || tag != o[0x4C / 4])
            F3InvalidParam();
        if (i == end)
        {
            *out = 0;
            return out;
        }

        DWORD m;
        if (tag != 0)
            m = *(DWORD *)tag;
        else
        {
            F3InvalidParam();
            m = 0;
        }
        if ((DWORD)i >= *(DWORD *)(m + 0x10))
            F3InvalidParam();

        element = *(DWORD *)i;
        if (element != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)element)[1])((void *)element);
        if (callback((int)element, data) == 0)
            break;
        if (element != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)element)[2])((void *)element);

        DWORD m2;
        if (tag != 0)
            m2 = *(DWORD *)tag;
        else
        {
            F3InvalidParam();
            m2 = 0;
        }
        if ((DWORD)i >= *(DWORD *)(m2 + 0x10))
            F3InvalidParam();
    }

    *out = (void *)(DWORD)element;
    if (element != 0)
    {
        ((void (WINAPI *)(void *))F3_VT((void *)element)[1])((void *)element);
        ((void (WINAPI *)(void *))F3_VT((void *)element)[2])((void *)element);
    }
    return out;
}


//  ReloadTextBookBank  (0x719CA0 - 0x719D64)  -- the file-subsystem mount
//  callback for the bank container: reload "language\\text\\book.babel"
//  through the VFS archive collection (GetVfsArchiveCollection +
//  VfsReloadFileEntry) and rebuild the 240-byte bank container over the
//  reloaded entry (InitBankContainer + sub_721F60 + SyncImplWithBankContainer
//  + DestroyBankContainer + the entry's vtable slot 2).  The original is
//  cdecl with a __security_cookie prologue.  The container-load leaf
//  (sub_721F60 -- the reloaded-entry step) is implemented (the 72-byte object
//  build + the entry dispatches; the member-sync leaves + the self-ref
//  iteration remain mostly no-op stubs).  SyncImplWithBankContainer (sub_7217B0) is
//  implemented (SyncNameBufferSlot + SyncSubNodeCollection + SyncBankStringCollection
//  are implemented [with documented deep-step stubs]; the SyncNameMapCollection
//  find-or-insert step remains a no-op stub).  The
//  container-build block is unreachable in this build because the VFS reload
//  never matches a provider (VfsReloadFileEntry writes a null out slot).
//  [NOT byte-identical]
//  placement-dependent (the E8 calls + the __security_cookie prologue).
extern void *GetVfsArchiveCollection(void);   // sub_180D9B0 (defined below)

extern void *VfsReloadFileEntry(void *collection, void **out, void *entry, void *path); // sub_180D220 (defined below)

//  LHVFS::CBasicStream COM base + stream methods.  The original installs the
//  CBasicStream vftable (0x1BF79AC, 10 slots) over the LHAlloc'd 72-byte block
//  in BuildReloadedObject: [0] QueryInterface (sub_5B6210), [1] AddRef
//  (sub_5B6170, InterlockedIncrement), [2] Release (sub_5B61B0), [3] Read
//  (sub_18A64F0), [4] Write (sub_18A6370), [5] the seek (sub_18A6180), [7] the size query (sub_18A6170
//  -- a tail-jmp to the wrapped file's vt[7] = Win32FileGetFileSize), [9] the
//  scalar deleting dtor (sub_5B6420), the rest the IFileStream methods.
//  NewBasicStream dispatches vt[1] (AddRef) and ResolveDirManifest dispatches
//  vt[7] (size), vt[3] (read) and vt[2] (release); the previous fake hardcoded
//  vftable address left slot [1] null and crashed the AddRef (call edx with
//  edx = 0).  vt[3] (CBasicStreamRead, sub_18A64F0) is now fully implemented
//  together with its payload-ring refill (CBasicStreamRefillPayload, sub_18A62D0)
//  and the copy-thunk table (0x1DB56C8), so the read clamps against
//  max(+0x18, the file size), refills the +0x30 ring per width-aligned block and
//  memcpy_s the spans into the caller's descriptor buffer.
//  The vftable is a real array (like g_CBasicFolderVtable) so the compiler
//  emits a relocated pointer instead of the original's raw 0x1BF79AC literal.
//  Slot [2] (sub_5B61B0, IDA-renamed CBasicStreamRelease) and slot [9] (the
//  vt[9] deleting dtor, IDA-renamed CBasicStreamDeletingDtor) are both
//  implemented, so the stream block is now really deleted at refcount zero --
//  the deviation FoundCrashes.md pass 128 recorded (the leaked block holding
//  the Win32-device reference alive) is gone.
static long WINAPI CBasicStreamAddRef(void *obj)
{
    return InterlockedIncrement((volatile long *)((char *)obj + 4));
}


//  CBasicStreamRelease  (sub_1_5B61A0, 0x5B61B0 - 0x5B6207)  -- the
//  LHVFS::CBasicStream vt[2] COM release (stdcall, `retn 4`): decrement the
//  +0x04 refcount and, when it reaches 0 on a non-null object, dispatch
//  obj->vt[9](obj, 1) -- the scalar deleting destructor (CBasicStreamDeleting-
//  Dtor, sub_5B6420, defined below) -- and return the new count.  The
//  project's vtable convention passes `self` as the first stdcall argument, so
//  the slot is arity-matched stdcall here (the same convention as
//  F3VfsRelease / VirtualFileSystemDeletingDtor in engine/gamemain_vfs.cpp).
//  [NOT byte-identical] placement-dependent (the `__security_cookie`
//  prologue/epilogue, the indirect vt[9] dispatch and the InterlockedDecrement
//  IAT call).
static long WINAPI CBasicStreamRelease(void *obj)
{
    long count = InterlockedDecrement((volatile long *)((char *)obj + 4));
    if (count == 0 && obj != 0)
    {
        //  the vt[9] slot through the vtable POINTER (the original:
        //  `mov eax,[edx]; mov edx,[eax+24h]; call edx`) -- the first
        //  port read the word at obj+0x24 itself, i.e. an object field,
        //  not the vtable slot; the branch only became live when a
        //  stream's refcount reached 0 (the crash-#47 read fix let the
        //  manifest stream die), and the field word then faulted.
        const void **vt = (const void **)F3_VT(obj);
        if (vt[9] != 0)
            ((void *(WINAPI *)(void *, int))vt[9])(obj, 1);
    }
    return count;
}

static int WINAPI CBasicStreamGetSize(void *stream)
{
    void *entry = (void *)((DWORD *)stream)[2];   // +0x08 the wrapped file
    return (int)((int (WINAPI *)(void *))F3_VT(entry)[7])(entry);   // the file's vt[7]
}

//  F3StreamMemcpyCopy  (0x403620 - 0x40363C)  -- the typed-copy thunk of the
//  stream copy-function table: memcpy_s(dest, size, src, size) and return
//  dest.  The original keeps four such thunks (0x403620 / 0x5C1AC0 / 0x5C1AD0 /
//  0x5C1AE0) -- byte-identical instruction-for-instruction apart from their
//  addresses -- selected by the descriptor's copy-kind word, so one
//  reimplementation backs every slot.  [NOT byte-identical] placement-dependent
//  (the relative E8 call to memcpy_s + the `push esi` frame the original uses).
//  CRASH #48 FIX: plain cdecl, NOT WINAPI -- the g_F3StreamCopyFns table is a
//  cdecl pointer type, so every call site (CBasicStreamRead / CBasicStreamWrite)
//  pushes the three args and cleans them itself (`add esp,0Ch`).  The WINAPI
//  (retn 0Ch) form double-cleaned: esp drifted +0xC per copy-loop iteration and
//  CBasicStreamRead's `dest += span` add -- compiled at [esp+0x1C] for the
//  caller-cleans convention -- landed on the caller's return-address slot, so
//  the retn jumped to retaddr+total (InitFrontendData+0x8ca after the 26856-byte
//  dir.manifest read) and InitFrontendData ran its tail with a dead frame.
static void *F3StreamMemcpyCopy(void *dest, const void *src, unsigned int size)
{
    memcpy_s(dest, size, src, size);
    return dest;
}

//  The stream copy-function table (the original's rdata array at 0x1DB56C8,
//  IDA's `funcs_189C88A`): the descriptor's second word indexes it and the
//  selected thunk copies `size` bytes from the payload ring to the caller's
//  buffer.  Every live slot (0 / 2 / 6 / 7 / 8) is the same memcpy_s thunk, so
//  the rebuilt table holds F3StreamMemcpyCopy throughout; slots 1 / 3 / 4 / 5
//  are null in the original (unused element sizes) and the words past index 8
//  are the adjacent string data, not function pointers.
static void *(*const g_F3StreamCopyFns[9])(void *, const void *, unsigned int) =
{
    (void *(*)(void *, const void *, unsigned int))F3StreamMemcpyCopy,  // [0] 0x403620
    0,                                                                  // [1]
    (void *(*)(void *, const void *, unsigned int))F3StreamMemcpyCopy,  // [2] 0x5C1AC0
    0,                                                                  // [3]
    0,                                                                  // [4]
    0,                                                                  // [5]
    (void *(*)(void *, const void *, unsigned int))F3StreamMemcpyCopy,  // [6] 0x5C1AE0
    (void *(*)(void *, const void *, unsigned int))F3StreamMemcpyCopy,  // [7] 0x5C1AE0
    (void *(*)(void *, const void *, unsigned int))F3StreamMemcpyCopy   // [8] 0x5C1AE0
};

static int WINAPI CBasicStreamFlushPending(void *stream);   // defined below (sub_1_18A61F0)

//  CBasicStreamRefillPayload  (sub_1_18A62C0, 0x18A62D0 - 0x18A6367)  -- the
//  CBasicStream payload-ring refill (thiscall, `this` in EAX, plain `retn`):
//  the +0x30 payload block caches one +0x20-wide ring of the wrapped file, and
//  the ring's file block starts at (the +0x10/+0x14 stream position) rounded
//  down to the width.  When the +0x28/+0x2C loaded-block pair already equals
//  that block the cache is hot and the function returns 1; otherwise it flushes
//  the pending payload (CBasicStreamFlushPending -- 0 returns 0), records the
//  new block in +0x28/+0x2C, clears the +0x38 dirty byte and the +0x3C/+0x40
//  write-offset / end pair, then reads min(width, fileSize - block) bytes from
//  the wrapped file's vt[3] (the Read: &the +0x30 block, the block offset, the
//  count, 0) and returns whether that read was >= 0.
//  CBasicStreamRead drives it once per ring span; CBasicStreamWrite (the
//  vt[4] write path, sub_18A6370) shares it.
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  CBasicStreamFlushPending / the entry's vt[7] + vt[3] dispatches).
static int WINAPI CBasicStreamRefillPayload(void *stream)
{
    DWORD *o = (DWORD *)stream;
    unsigned char *raw = (unsigned char *)stream;
    unsigned int width = o[8];                    // +0x20 the ring width
    unsigned int block = o[4] & ~(width - 1);     // the position's low word, block-aligned
    unsigned int blockHigh = o[5];                // the position's high word
    unsigned long long blockStart = ((unsigned long long)blockHigh << 32) | block;
    if (*(unsigned long long *)(o + 10) == blockStart)         // +0x28/+0x2C the loaded block
        return 1;                                 // the cache already covers this block
    if (CBasicStreamFlushPending(stream) == 0)
        return 0;
    o[10] = block;                                // +0x28
    o[11] = blockHigh;                            // +0x2C
    raw[56] = 0;                                  // +0x38 clear the dirty byte
    o[15] = 0;                                    // +0x3C the write offset
    o[16] = 0;                                    // +0x40 the payload end
    void *entry = (void *)o[2];                   // +0x08 the wrapped file
    unsigned long long fileSize = (unsigned long long)
        ((int (WINAPI *)(void *))F3_VT(entry)[7])(entry);   // the file's vt[7]
    if (blockStart >= fileSize)
        return 0;                                 // nothing left to cache
    unsigned int count = (unsigned int)(fileSize - blockStart);
    if (width < count)
        count = width;
    return ((int (WINAPI *)(void *, void **, unsigned int, unsigned int,
                            unsigned int, int))F3_VT(entry)[3])
               (entry, (void **)(o + 12), block, blockHigh, count, 0) >= 0;
}

//  CBasicStreamRead  (sub_1_18A64E0, 0x18A64F0 - 0x18A65A4)  -- the
//  LHVFS::CBasicStream vt[3] Read (thiscall + `retn 8`): clamp the limit to
//  max(the +0x18 word, the wrapped file's vt[7] size) exactly as the seek does,
//  reject a (the +0x10/+0x14 position) + chunk that runs past it with
//  E_INVALIDARG, then copy `chunk` bytes out of the +0x30 payload ring into the
//  caller's descriptor buffer, refilling the ring (CBasicStreamRefillPayload --
//  its result is ignored, as in the original) once per ring span: each span is
//  min(width - (position & (width - 1)), the bytes left), copied with the
//  descriptor's copy-kind thunk out of g_F3StreamCopyFns, and the position
//  advances by the span (64-bit, carry into +0x14).  Returns 0.
//  The descriptor is the caller's {void *data; unsigned int copyKind} pair
//  (BinaryReadUnsigned / BinaryReadStringSlot / ResolveDirManifest all pass
//  copyKind 0 = the byte memcpy_s thunk).
//  [NOT byte-identical] placement-dependent (the `and esp, -8` frame
//  alignment, the relative E8 calls to CBasicStreamRefillPayload / the copy
//  thunk and the indirect vt[7] dispatch).
static int WINAPI CBasicStreamRead(void *stream, void **desc, unsigned int chunk)
{
    DWORD *o = (DWORD *)stream;
    void *entry = (void *)o[2];                   // +0x08 the wrapped file
    unsigned int limit = o[6];                    // +0x18
    unsigned int size = (unsigned int)((int (WINAPI *)(void *))F3_VT(entry)[7])(entry);
    if (size >= limit)
        limit = size;
    unsigned long long position = *(unsigned long long *)(o + 4);   // +0x10/+0x14
    if (position + (unsigned long long)chunk > (unsigned long long)limit)
        return 0x80004005;                        // E_INVALIDARG past the limit
    char *dest = (char *)desc[0];                 // the caller's buffer
    unsigned int kind = (unsigned int)(DWORD)desc[1];   // the copy-kind index
    while (chunk != 0)
    {
        CBasicStreamRefillPayload(stream);        // the payload-ring refill
        unsigned int width = o[8];                // +0x20
        unsigned int offset = (unsigned int)o[4] & (width - 1);
        unsigned int span = width - offset;
        if (span > chunk)
            span = chunk;
        g_F3StreamCopyFns[kind](dest, (char *)o[12] + offset, span);   // +0x30 the ring
        dest += span;
        *(unsigned long long *)(o + 4) += span;   // advance the position
        chunk -= span;
    }
    return 0;
}

//  CBasicStreamWrite  (sub_18A6370, 0x18A6370 - 0x18A64E2)  -- the
//  LHVFS::CBasicStream vt[4] Write (thiscall + `retn 8`): write `chunk` bytes
//  from the caller's {void *data; unsigned int copyKind} descriptor.  When the
//  +0x10/+0x14 position's ring block (the position rounded down to the +0x20
//  width) differs from the +0x28/+0x2C loaded block, flush the pending payload
//  and refill the ring (CBasicStreamRefillPayload -- both results ignored, as
//  in the original).  Then:
//  - ring path (the chunk fits the current ring span): copy the bytes into the
//    +0x30 payload block at (the position & (width - 1)) through the copy-thunk
//    table slot (the ring's +0x34 copy kind + 3 * the descriptor's copy kind --
//    the original indexes g_F3StreamCopyFns that way on this path), set the
//    +0x38 dirty byte, widen the +0x3C dirty-start / +0x40 dirty-end pair
//    around the written span (min / max) and bump the +0x18/+0x1C limit to the
//    position plus the widened dirty end; the shared tail advances the
//    position.
//  - direct path (the chunk runs past the ring span): flush the dirty payload,
//    advance the position first, refill the ring for the new position, write
//    the whole chunk through the wrapped file's vt[6] at the old position (the
//    descriptor's second word forced to 0; a negative result is E_INVALIDARG),
//    then -- when the new position is not block-aligned -- copy the written
//    tail of the new ring block (the descriptor's bytes ending at the new
//    position, which start at the block start because the write began at or
//    before it) into the +0x30 payload block at slot 0, reset the +0x3C write
//    offset (copy path only) / +0x40 payload end / +0x38 dirty byte, and store
//    the new position into the +0x18/+0x1C limit.  The original's shared tail
//    (position -= chunk, then += chunk) is a no-op on this path because the
//    advance already happened before the write.
//  Returns 0, or 0x80004005 (E_INVALIDARG) when the wrapped file's vt[6]
//  rejects the direct write.
//  [NOT byte-identical] placement-dependent (the `and esp, -8` frame
//  alignment, the relative E8 calls to CBasicStreamFlushPending /
//  CBasicStreamRefillPayload, the high-VA copy-table ref 0x1DB56C8 and the
//  indirect vt[6] / copy-thunk dispatches).
static int WINAPI CBasicStreamWrite(void *stream, void **desc, unsigned int chunk)
{
    DWORD *o = (DWORD *)stream;
    unsigned char *raw = (unsigned char *)stream;
    void *entry = (void *)o[2];                   // +0x08 the wrapped file
    unsigned int width = o[8];                    // +0x20 the ring width
    unsigned int ringOff = (unsigned int)o[4] & (width - 1);
    unsigned long long blockStart = *(unsigned long long *)(o + 4) - ringOff;
    if (blockStart != *(unsigned long long *)(o + 10))   // +0x28 the loaded block
    {
        CBasicStreamFlushPending(stream);
        CBasicStreamRefillPayload(stream);
    }
    if (chunk > width - ringOff)
    {
        unsigned int oldLo = (unsigned int)o[4];   // +0x10 the old position
        unsigned int oldHi = o[5];                 // +0x14
        CBasicStreamFlushPending(stream);          // push the dirty payload out
        *(unsigned long long *)(o + 4) += chunk;   // advance first, as in the original
        CBasicStreamRefillPayload(stream);         // reload the ring for the new block
        struct F3StreamWriteDesc { void *data; unsigned int kind; } direct;
        direct.data = desc[0];
        direct.kind = 0;
        if (((int (WINAPI *)(void *, void *, unsigned int, unsigned int,
                                 unsigned int))
             F3_VT(entry)[6])(entry, &direct, oldLo, oldHi, chunk) < 0)
            return 0x80004005;                     // the file's vt[6] write failed
        unsigned int delta = (unsigned int)o[4] - o[10];   // the new position in the new block
        if (delta != 0)
        {
            g_F3StreamCopyFns[o[13] + 3 * (unsigned int)(DWORD)desc[1]](
                (void *)o[12], (char *)desc[0] + chunk - delta, delta);
            o[15] = 0;                             // +0x3C the write offset
        }
        o[16] = 0;                                 // +0x40 the payload end
        raw[56] = 0;                               // +0x38 clear the dirty byte
        o[6] = o[4];                               // +0x18 the limit <- the new position
        o[7] = o[5];                               // +0x1C
    }
    else
    {
        g_F3StreamCopyFns[o[13] + 3 * (unsigned int)(DWORD)desc[1]](
            (char *)o[12] + ringOff, desc[0], chunk);   // copy into the ring
        if (o[15] >= ringOff)
            o[15] = ringOff;                       // +0x3C widen the dirty start
        if (o[16] < ringOff + chunk)
            o[16] = ringOff + chunk;               // +0x40 widen the dirty end
        {
            unsigned long long limit = *(unsigned long long *)(o + 4)
                                     + (unsigned long long)(o[16] - ringOff);
            o[6] = (unsigned int)limit;            // +0x18 the limit
            o[7] = (unsigned int)(limit >> 32);    // +0x1C
        }
        *(unsigned long long *)(o + 4) += chunk;   // the original's shared tail
    }
    return 0;
}

//  CBasicStreamSeek  (sub_1_18A6170, 0x18A6180 - 0x18A61F7) -- the stream seek
//  (vt[5], thiscall + retn 0Ch): the limit is max(the +0x18 word, the file's
//  vt[7] size); whence 0 = absolute, 1 = current (+ the +0x10 64-bit
//  position), 2 = end, anything else E_INVALIDARG; an out-of-range target is
//  E_INVALIDARG too, otherwise the position is stored.  The CReadXMLLogicCtor
//  (sub_14713C0) rewinds through this before reading whole XML documents.
static int WINAPI CBasicStreamSeek(void *stream, long long offset, int whence)
{
    DWORD *o = (DWORD *)stream;
    unsigned int limit = o[6];                    // +0x18
    void *entry = (void *)o[2];                   // +0x08 the wrapped file
    unsigned int size = (unsigned int)((int (WINAPI *)(void *))F3_VT(entry)[7])(entry);
    if (size >= limit)
        limit = size;
    long long v6;
    if (whence == 0)
        v6 = offset;
    else if (whence == 1)
        v6 = *(long long *)(o + 4) + offset;      // +0x10 the position
    else if (whence == 2)
        v6 = (long long)limit + offset;
    else
        return 0x80004005;                        // E_INVALIDARG
    if (v6 > (long long)limit)
        return 0x80004005;                        // E_INVALIDARG past the limit
    *(long long *)(o + 4) = v6;
    return 0;
}

//  CBasicStreamFlushPending  (sub_1_18A61F0, 0x18A6200 - 0x18A625D)  -- the
//  CBasicStream pending-payload flush (thiscall, `this` in ESI, plain `retn`):
//  when the +0x38 payload-dirty byte is set, pull the (+0x40) - (+0x3C) bytes
//  from the wrapped file's vt[6] into the +0x30 payload block at the +0x3C
//  write offset (the 8-byte destination pair is {+0x30 + +0x3C, +0x34} and the
//  source offset is the +0x28/+0x2C 64-bit file position plus +0x3C, the high
//  word carrying the 32-bit add's overflow), clear the byte and return 1; a
//  negative vt[6] result returns 0 with the byte left set.  Five other call
//  sites share it (the read / tell / seek-family helpers 0x18A6263 / 0x18A6289
//  / 0x18A6301 / 0x18A63A6 / 0x18A6419) plus the vt[9] deleting dtor below.
//  Nothing sets +0x38 in this build (the vt[3] read path's refill chain is an
//  inert stub), so the byte stays clear and this returns 1 -- it is implemented
//  anyway so the deleting dtor's call is faithful.
//  [NOT byte-identical] placement-dependent (the `and esp, -8` frame alignment,
//  the relative E8 call through the entry's vt[6] slot and the push/adc
//  register shuffle the original uses for the 64-bit position add).
static int WINAPI CBasicStreamFlushPending(void *stream)
{
    DWORD *o = (DWORD *)stream;
    unsigned char *raw = (unsigned char *)stream;
    if (raw[56] != 0)                        // +0x38 the payload-dirty byte
    {
        unsigned int cur   = o[15];          // +0x3C the payload write offset
        unsigned int count = o[16] - cur;    // +0x40 the payload end - the offset
        unsigned int posLo = o[10];          // +0x28 the file position (low)
        unsigned int posHi = o[11];          // +0x2C the file position (high)
        struct F3StreamDest { void *data; unsigned int high; } dest;
        unsigned long long sum = (unsigned long long)posLo + cur;
        void *entry = (void *)o[2];          // +0x08 the wrapped file
        int result;
        dest.data = (void *)(o[12] + cur);   // +0x30 the payload block + the offset
        dest.high = o[13];                   // +0x34
        result = ((int (WINAPI *)(void *, void *, unsigned int, unsigned int,
                                 unsigned int))
                  F3_VT(entry)[6])(entry, &dest, (unsigned int)sum,
                                   posHi + (unsigned int)(sum >> 32), count);
        if (result < 0)
            return 0;
        raw[56] = 0;                         // +0x38 clear the dirty byte
    }
    return 1;
}


//  CBasicStreamFlush  (sub_1_18A6250, 0x18A6260 - 0x18A627B)  -- the
//  LHVFS::CBasicStream vt[8] Flush (thiscall + plain retn): flush the pending
//  payload (CBasicStreamFlushPending) and map its bool result onto the HRESULT
//  pair -- 0 (S_OK) when the flush succeeds, 0x80004005 (E_FAIL) when the
//  wrapped file's vt[6] write rejects it (the original builds the result with
//  the movzx / neg / sbb / and 7FFFBFFB / add 80004005 flag shuffle, which
//  selects {0, 0x80004005} from the bool).  Nothing sets the +0x38 dirty byte
//  in this build (the vt[3] read path's refill chain is inert), so the flush
//  always succeeds and this returns 0.
//  [NOT byte-identical] placement-dependent (the `push esi` frame and the
//  relative E8 call to CBasicStreamFlushPending).
static int WINAPI CBasicStreamFlush(void *stream)
{
    return CBasicStreamFlushPending(stream) != 0 ? 0 : 0x80004005;
}


//  CBasicStreamBodyDtor  (sub_1_5B6410, 0x5B6420 - 0x5B647A, inlined)  -- the
//  LHVFS::CBasicStream destructor body (~CBasicStream): the non-freeing half
//  of the vt[9] scalar deleting destructor.  Re-store the CBasicStream vtable
//  (0x1BF79AC), flush the pending payload (CBasicStreamFlushPending, the
//  result ignored), free the +0x30 payload block through the heap table
//  ([dword_2075B24+0x10], LHFree here) and zero +0x30 / +0x34, release the
//  +0x08 wrapped file through its vt[2] (Release) when non-null, then swap the
//  vtable to the CAddRelQueryImp<LHVFS::IFileStream, CNULLCompose,
//  CNULLCompose, CNULLCompose> base (0x1AF5B9C).  The object block itself is
//  freed by the caller (CBasicStreamDeletingDtor) on the free flag -- this is
//  the body / deleting-dtor split the LHVFS CAddRelQueryImp family uses
//  throughout (MemoryFileDtor / MemoryFileDeletingDtor, Win32FileDtor /
//  Win32FileDeletingDtor, CNetManagerDtorBody / CNetManagerDtor).  The
//  original inlines this body into the scalar deleting destructor, so it has
//  no separate address in the binary (it lives inside sub_5B6420).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  CBasicStreamFlushPending / the entry's vt[2] dispatch / LHFree and the
//  high-VA vtable + heap-table refs).
static void WINAPI CBasicStreamBodyDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0] = 0x1BF79AC;                        // &LHVFS::CBasicStream::vftable
    CBasicStreamFlushPending(obj);           // the pending-payload flush
    void *payload = (void *)o[12];           // +0x30 the payload block
    LHFree(payload);                         // [dword_2075B24+0x10]
    o[12] = 0;                               // +0x30
    o[13] = 0;                               // +0x34
    void *entry = (void *)o[2];              // +0x08 the wrapped file
    if (entry != 0)
        ((void (WINAPI *)(void *))F3_VT(entry)[2])(entry);   // the file's vt[2] (Release)
    o[0] = 0x1AF5B9C;                        // &CAddRelQueryImp<IFileStream,...>::vftable
}


//  CBasicStreamDeletingDtor  (sub_1_5B6410, 0x5B6420 - 0x5B647A)  -- the
//  LHVFS::CBasicStream vt[9] scalar deleting destructor (thiscall + `retn 4`,
//  the free flag on the stack): run the destructor body (CBasicStreamBodyDtor,
//  above -- the CBasicStream member teardown and the swap to the
//  CAddRelQueryImp<LHVFS::IFileStream, ...> base vtable) then free the object
//  itself through the heap when the flag's bit 0 is set, returning the object.
//  CBasicStreamRelease dispatches it as vt[2] -> vt[9] (obj, 1) at refcount
//  zero.  This is the body / deleting-dtor split the LHVFS CAddRelQueryImp
//  family uses (MemoryFileDeletingDtor / Win32FileDeletingDtor /
//  CNetManagerDtor: the body plus the conditional heap free).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  CBasicStreamBodyDtor / LHFree).
static void *WINAPI CBasicStreamDeletingDtor(void *self, int flag)
{
    CBasicStreamBodyDtor(self);              // the member teardown + base swap
    if (flag & 1)
        LHFree(self);
    return self;
}


//  CBasicStreamGetPos  (sub_18A6160, 0x18A6160 - 0x18A6167) -- the stream
//  position getter (vt[6], thiscall + plain retn): returns the +0x10 / +0x14
//  64-bit position field (EDX:EAX) that CBasicStreamSeek (sub_18A6180) writes
//  and CBasicStreamRead / CBasicStreamWrite advance.  thiscall: obj in ECX,
//  no stack args.  [NOT byte-identical] a stdcall reimplementation matching the
//  vtable's WINAPI dispatch convention (the original reads ECX, not the stack).
static unsigned __int64 WINAPI CBasicStreamGetPos(void *stream)
{
    const DWORD *o = (const DWORD *)stream;
    return (unsigned __int64)o[4] | ((unsigned __int64)o[5] << 32);   // +0x10 / +0x14
}

static void *g_CBasicStreamVtable[10] =
{
    0,                                  // [0] sub_5B6210 (QueryInterface)
    (void *)CBasicStreamAddRef,         // [1] sub_5B6170
    (void *)CBasicStreamRelease,        // [2] sub_5B61B0
    (void *)CBasicStreamRead,           // [3] sub_18A64F0
    (void *)CBasicStreamWrite,          // [4] sub_18A6370
    (void *)CBasicStreamSeek,           // [5] sub_18A6180
    (void *)CBasicStreamGetPos,         // [6] sub_18A6160
    (void *)CBasicStreamGetSize,        // [7] sub_18A6170
    (void *)CBasicStreamFlush,          // [8] sub_1_18A6250
    (void *)CBasicStreamDeletingDtor    // [9] sub_5B6420
};

//  BuildReloadedObject  (sub_18A65B0, 0x18A65B0 - 0x18A66AE)  -- the 72-byte
//  reloaded-object build over the LHAlloc'd buffer: the two vftable installs
//  (the CAddRelQueryImp<...IFileStream...> install, overwritten by the
//  LHVFS::CBasicStream vftable), the entry's +0x08 slot + the entry's vt[1]
//  dispatch, the +0x10/+0x14 zero words, the bitscan for the +0x20 width
//  field (1 << (pos + (value != 1 << pos))), the +0x28/+0x2C -1 words, the
//  +0x30/+0x34 zero words, the +0x38 byte zero, the +0x30 LHAlloc of the
//  width, and the +0x48 buffer store.  The original is userpurge (the buffer
//  in EDI, the args on the stack).  The +0x10 / +0x14 words take the
//  original's a3 / a4 arguments (NewBasicStream, sub_18A6660, passes them
//  through; the reload chain's own call site passes 0 / 0, which the header
//  declaration supplies as the defaults).  [NOT byte-identical] a plain C++
//  reimplementation -- placement-dependent (the LHAlloc IAT call + the vt[1]
//  dispatch).  Exposed (non-static) for NewBasicStream in
//  engine/gamemain_filesys.cpp; declared in gamemain_internal.h.
char *BuildReloadedObject(char *buffer, void *entry, unsigned int bitscanValue,
                          int a3, int a4)
{
    DWORD *p = (DWORD *)buffer;
    p[0]  = 0x1AF5B9C;         // &LHCOMUtils::CAddRelQueryImp<LHVFS::IFileStream, CNULLCompose, CNULLCompose, CNULLCompose>::vftable
    p[1]  = 0;
    p[0]  = (DWORD)g_CBasicStreamVtable;   // &LHVFS::CBasicStream::vftable (overwrites the first install)
    p[2]  = (DWORD)entry;      // +0x08 = the entry
    if (entry != 0)
        ((void (WINAPI *)(void *))F3_VT(entry)[1])(entry);   // the entry's vt[1] (stdcall)
    p[4]  = (DWORD)a3;          // +0x10 = a3
    p[5]  = (DWORD)a4;          // +0x14 = a4
    p[6]  = 0;                  // +0x18
    p[7]  = 0;                  // +0x1C
    //  the +0x20 width: the bitscan-reverse over bitscanValue (v2)
    unsigned int bits = 0;
    unsigned int v = bitscanValue;
    while (v != 0) { bits++; v >>= 1; }
    unsigned int bitPos = (bits == 0) ? 0 : (bits - 1);
    DWORD width = 1u << (bitPos + (bitscanValue != (1u << bitPos)));
    p[8]  = width;              // +0x20 = the width
    p[10] = (DWORD)-1;          // +0x28 = -1
    p[11] = (DWORD)-1;          // +0x2C = -1
    p[12] = 0;                  // +0x30 = 0 (placeholder)
    p[13] = 0;                  // +0x34 = 0
    buffer[56] = 0;              // +0x38 = 0
    void *blk = LHAlloc(width);  // the width-sized payload block
    p[13] = 0;                   // +0x34 = 0 (overwrite)
    p[12] = (DWORD)blk;         // +0x30 = the payload block
    return buffer;
}

//  SelfRefBlockInit  (sub_4C74F0, 0x4C74F0 - 0x4C7550)  -- the 24-byte
//  self-ref block init (the sibling of BuildReloadedObject's payload):
//  LHAlloc(24) the self-ref block; guard the +0x00/+0x04/+0x08 zero stores
//  (the v2 == 0 / -4 / -8 cases); byte [0x14] = 1; the block's +0x18 word =
//  the self-ref block; byte [0x15] = 1; the +0x04 / +0x00 / +0x08 words =
//  the self-ref block; the block's +0x1C word = 0; returns the block.  The
//  original is thiscall (this = the 32-byte block in ECX); declared
//  object-first here.  [NOT byte-identical] placement-dependent (the
//  LHAlloc call).
DWORD *SelfRefBlockInit(DWORD *block)   // non-static: shared with BankFsStreamExpand (gamemain_filesys.cpp)
{
    DWORD *out = (DWORD *)LHAlloc(24);
    if (out != 0)
        out[0] = 0;
    if (out != (DWORD *)-4)
        out[1] = 0;
    if (out != (DWORD *)-8)
        out[2] = 0;
    ((BYTE *)out)[0x14] = 1;
    block[6] = (DWORD)out;
    ((BYTE *)out)[0x15] = 1;
    out[1] = (DWORD)out;
    out[0] = (DWORD)out;
    out[2] = (DWORD)out;
    block[7] = 0;
    return out;
}


//  SelfWrapperInit  (sub_4C7540, 0x4C7540 - 0x4C7570)  -- the self-wrapper:
//  LHAlloc(4) the 4-byte wrapper block; the block's first word = the this
//  pointer; the wrapper block is stored in the 32-byte self-ref block's
//  +0x00 word (or 0 when the wrapper allocation fails); then the 24-byte
//  self-ref block init (sub_4C74F0) runs over the block.  Returns this.
//  [NOT byte-identical] placement-dependent (the LHAlloc call + the
//  SelfRefBlockInit call).
DWORD *SelfWrapperInit(DWORD *block)   // non-static: shared with BankFileSystemOpen (gamemain_filesys.cpp)
{
    DWORD *wrap = (DWORD *)LHAlloc(4);
    if (wrap != 0)
    {
        wrap[0] = (DWORD)block;
        block[0] = (DWORD)wrap;
    }
    else
    {
        block[0] = 0;
    }
    SelfRefBlockInit(block);
    return block;
}


//  SelfRefFreeChain  (sub_4C7640, 0x4C7640 - 0x4C7678)  -- the recursive
//  free-chain: walk the block's +0x08 word (the block's child), recursing
//  on each child, then free the current block through the heap-table free
//  slot (dword_2075B24 + 0x10 -> LHFree).  The walk terminates when the
//  block's byte [0x15] is set (the leaf marker -- the self-ref block always
//  carries byte [0x14] = 1 and byte [0x15] = 1, so it short-circuits on the
//  first check).  The return value is discarded by the caller.
//  [NOT byte-identical] placement-dependent (the LHFree call).
static int SelfRefFreeChain(DWORD *block)
{
    DWORD *cur = block;
    int result = 0;
    for (;;)
    {
        if (((BYTE *)cur)[0x15] != 0)
            break;   // the leaf marker -- the walk ends
        SelfRefFreeChain((DWORD *)cur[2]);   // the block's third word (+0x08) -- the child
        DWORD *next = (DWORD *)cur[0];
        LHFree((void *)cur);        // the current block via the heap-table free slot
        cur = next;
    }
    return result;
}


//  SelfRefCollectionIterate  (sub_4C8020, 0x4C8020 - 0x4C80B5)  -- the
//  self-ref collection iteration over the 32-byte self-ref block: validate
//  the first word of the block (the wrapper block -- non-null), collapse
//  the self-referencing walk (the loop body is never taken for the
//  self-referencing block -- the walk's first check always fires), then
//  run the release chain: the happy-path sub_4C7B80 (the SelfRefFreeChain
//  no-op over the self-referencing self-ref block + the no-op rewrites),
//  the free of the self-ref block through the heap-table free slot, the
//  [0x18]/[0x1C] word zeroings, and the free of the wrapper block.  The
//  out block {wrapper, self_ref} built by the happy path is discarded by
//  the caller.  The original is thiscall (this = the 32-byte block in ECX);
//  declared object-first here.  [NOT byte-identical] placement-dependent
//  (the F3InvalidParam stand-in + the LHFree calls).
int SelfRefCollectionIterate(DWORD *block)   // non-static: shared with BankFileSystemOpen (gamemain_filesys.cpp)
{
    //  v2 = block[0] -- the wrapper block (the original's v2 = *this)
    if (block[0] == 0)
        F3InvalidParam();

    DWORD self = block[6];       // the self-ref block (the +0x18 word)
    if (self != 0)
    {
        //  the happy-path sub_4C7B80: the free chain (the leaf marker
        //  short-circuits) + the no-op rewrites
        SelfRefFreeChain((DWORD *)self);
        ((DWORD *)self)[1] = self;    // *(self+4) = self
        ((DWORD *)self)[0] = self;    // *(self) = self
        ((DWORD *)self)[2] = self;    // *(self+8) = self
    }
    block[7] = 0;                      // block[0x1C] = 0

    //  sub_4C7D00's tail: free the self-ref block, zero the words, free the wrapper
    if (self != 0)
        LHFree((void *)self);
    block[6] = 0;                      // block[0x18] = 0
    block[7] = 0;                      // block[0x1C] = 0
    if (block[0] != 0)
        LHFree((void *)block[0]);
    return 0;
}


//  BankStringRecordMemmove  (sub_724BF0, 0x724BF0 - 0x724C3A)  -- the
//  12-byte-record copy helper: copies the range of 12-byte records over
//  [a1, a2) into the region at [a3, a3 + 12 * count) and returns the new
//  end position (a3 + 12 * ((a2 - a1) / 12)).  Only exercised from
//  BankStringClampCapacity, where a1 == a2 (the copy loop never runs).
//  [NOT byte-identical] placement-dependent (the magic-constant division
//  prologue -- a plain C++ reimplementation of the record copy).
static int BankStringRecordMemmove(int a1, int a2, int a3)
{
    int v3 = a1;
    int result = a3 + 12 * ((a2 - a1) / 12);
    if (a1 != a2)
    {
        int v5 = a3 - a1;
        do
        {
            *(unsigned __int64 *)(v5 + v3) = *(unsigned __int64 *)v3;
            *(DWORD *)(v5 + v3 + 8) = *(DWORD *)(v3 + 8);
            v3 += 12;
        } while (v3 != a2);
    }
    return result;
}


//  BankStringClampCapacity  (sub_7276F0, 0x7276F0 - 0x72777C)  -- the +0x20
//  count/capacity range update for the +0x1C string collection: guards the
//  pair (obj[3]/obj[4] -- the caller's this[4]/this[5]), writes the out-byref
//  {start, count} (the byref's words 0/1) and clamps the end word (obj[4],
//  the caller's this[5]) to the count when the two differ.  Returns the
//  byref (the caller ignores it).  [NOT byte-identical] placement-dependent
//  (the E8 call to BankStringRecordMemmove + the __invalid_parameter_noinfo
//  IAT slot).
static DWORD *BankStringClampCapacity(DWORD *obj, DWORD *byref, DWORD v7, DWORD v8)
{
    byref[0] = 0;
    if (obj == 0 || obj[3] > v7 || v7 > obj[4])
        F3InvalidParam();

    byref[0] = obj[0];                 // the out-byref word 0 = the caller's this[1]
    byref[1] = v7;                     // the out-byref word 1 = the count (the caller's this[4])

    if (obj[3] > v8 || v8 > obj[4])
        F3InvalidParam();

    if (byref[0] == 0 || byref[0] != obj[0])
        F3InvalidParam();

    int v9 = (int)byref[1];
    if (v9 != (int)v8)
        obj[4] = (DWORD)BankStringRecordMemmove((int)v8, (int)obj[4], v9);
    return byref;
}


//  BankStringCollapseRange  (sub_726B70, 0x726B70 - 0x726BFC)  -- the +0x28
//  range collapse for the +0x1C string collection: guards the {start, end}
//  pair (obj[3]/obj[4] -- the caller's this[10]/this[11]), writes the
//  out-byref {cursor, start} (the byref's words 0/1) and collapses the end
//  word (obj[4], the caller's this[11]) to the start when the two differ.
//  Returns the byref (the caller ignores it).  [NOT byte-identical]
//  placement-dependent (the memmove_s call + the __invalid_parameter_noinfo
//  IAT slot).
static DWORD *BankStringCollapseRange(DWORD *obj, DWORD *byref, DWORD a4, DWORD Source)
{
    byref[0] = 0;
    if (obj == 0 || obj[3] > a4 || a4 > obj[4])
        F3InvalidParam();

    DWORD v8 = Source;

    byref[0] = obj[0];                 // the out-byref word 0 = the caller's this[7]
    byref[1] = a4;                     // the out-byref word 1 = the start (the caller's this[10])

    if (obj[3] > v8 || v8 > obj[4])
        F3InvalidParam();

    if (byref[0] == 0 || byref[0] != obj[0])
        F3InvalidParam();

    DWORD v9 = byref[1];               // = a4 = the start pointer (the caller's this[10])
    if (v9 != v8)
    {
        int v10 = ((int)obj[4] - (int)v8) >> 2;   // (end - end) >> 2 -- always 0 here
        if (v10 > 0)
            memmove_s((char *)v9, (size_t)(4 * v10), (const char *)v8, (size_t)(4 * v10));
        obj[4] = v9;                   // the end word = the start word (this[11] = this[10])
    }
    return byref;
}


//  BankStringCollectionReset  (sub_72C090, 0x72C090 - 0x72C193)  -- the
//  +0x1C string-collection "reset" (the +0x20 self/free chain): the container
//  member block (obj = the +0x1C self-tag slot), the +0x20 payload-carrying
//  insert through BankStringClampCapacity (sub_7276F0), the +0x28 element
//  walk (free each element in the [start, end) range -- the element's data
//  buffer at +0x0C and the element itself), the range collapse through
//  BankStringCollapseRange (sub_726B70) and the CreateBankStringElement call
//  (the new element stored at +0x34).  Mutates obj (this[5]/this[11]/this[13]
//  and frees the elements) and returns the new element.  [NOT byte-identical]
//  placement-dependent (the E8 calls to the helpers + CreateBankStringElement
//  + LHFree + the __invalid_parameter_noinfo IAT slot).
static DWORD *BankStringCollectionReset(DWORD *obj)
{
    DWORD v3 = obj[5];                         // *(this + 5)
    if (obj[4] > v3)
        F3InvalidParam();                      // *(this + 4) > *(this + 5)
    DWORD v4 = obj[4];                         // v2[3] = this[4]
    DWORD v16[2];
    v16[0] = obj[1];                           // *v2
    if (v4 > obj[5])
        F3InvalidParam();                      // v4 > v2[4]

    //  the +0x20 payload-carrying insert (sub_7276F0 -- implemented)
    BankStringClampCapacity((DWORD *)(obj + 1), v16, v4, obj[5]);

    DWORD *v5 = (DWORD *)obj[10];              // *(this + 10) -- the start pointer
    DWORD *v6 = obj + 7;
    if ((unsigned int)v5 > (unsigned int)obj[11])
        F3InvalidParam();
    int *v7 = (int *)obj[7];
    while (1)
    {
        DWORD *v8 = (DWORD *)obj[11];          // v6[4] -- the end pointer
        if ((unsigned int)obj[10] > (unsigned int)v8)
            F3InvalidParam();
        if (v7 == 0 || v7 != (int *)obj[7])
            F3InvalidParam();
        if (v5 == (DWORD *)v8)
            break;
        int v9;
        if (v7 != 0)
            v9 = (int)*v7;
        else
        {
            F3InvalidParam();
            v9 = 0;
        }
        if ((unsigned int)v5 >= *(DWORD *)((char *)v9 + 16))
            F3InvalidParam();
        DWORD element = *v5;
        if (element != 0)
        {
            DWORD *el = (DWORD *)element;
            LHFree((void *)el[3]);              // LHFree(*(element + 0x0C))
            LHFree((void *)el);
        }
        int v10;
        if (v7 != 0)
            v10 = (int)*v7;
        else
        {
            F3InvalidParam();
            v10 = 0;
        }
        if ((unsigned int)v5 >= *(DWORD *)((char *)v10 + 16))
            F3InvalidParam();
        v5 = (DWORD *)((char *)v5 + 4);         // ++v5
    }

    DWORD *v11 = (DWORD *)obj[11];              // v6[4]
    if ((unsigned int)obj[10] > (unsigned int)v11)
        F3InvalidParam();
    DWORD v12 = obj[10];                        // v6[3]
    if (v12 > (DWORD)v11)
        F3InvalidParam();
    //  the range collapse (sub_726B70 -- implemented)
    BankStringCollapseRange((DWORD *)(obj + 7), v16, obj[10], obj[11]);

    DWORD *result = (DWORD *)CreateBankStringElement((void *)obj);
    obj[13] = (DWORD)result;                    // *(this + 13) = result
    return result;
}


//  BankStringImplPhase  (sub_72BBC0, 0x72BBC0 - 0x72BD0D) -- the +0x1C impl-side
//  phase codec: the +0x1C collection's inner-element codec over the container's
//  range (the +0x20 count/capacity pair through BankStringClampCapacity --
//  implemented -- then the object flag-byte re-check through ObjectFlagCodec --
//  [remaining stub] -- and the impl-side ElementInsert hand-off via
//  BankEntryFindOrInsert (sub_72B660 -- implemented in gamemain_videos.cpp)).
//  Deep dependency chain (ObjectFlagCodec -- [remaining stub (the vt[3] slot)]).
//  [NOT byte-identical] placement-dependent (the E8 calls
//  to BankStringClampCapacity / ObjectFlagCodec / BankEntryFindOrInsert + the
//  __invalid_parameter_noinfo IAT slot).
//  the flag-byte codec helper is defined further down the
//  file next to the other +0x1C string-collection helpers -- forward-declare
//  it here.
int ObjectFlagCodec(DWORD *object, int *buffer);   // non-static: shared with BankFileSystemOpen

static int BankStringImplPhase(DWORD *object, DWORD *a2)
{
    int v2 = (int)a2[5];                              // v2 = a2[5] (the end word)

    //  the invalid-parameter guards -- the original checks the count/end pair
    //  twice (once per guard); F3InvalidParam is a no-op stand-in.
    if ((int)a2[4] > v2)
        F3InvalidParam();

    int v4 = (int)a2[4];                              // the count (a2[4])
    int v17 = v4;                                     // the loop counter
    if (v4 > v2)
    {
        F3InvalidParam();
        v4 = v17;                                     // reset the count (a no-op -- v4 == v17)
    }

    //  the +0x20 count/capacity clamp (BankStringClampCapacity -- implemented)
    //  this = &a2[1], byref = &v16[0], count = v4, end = v2
    DWORD v16[2] = { 0, 0 };
    (void)BankStringClampCapacity((DWORD *)(a2 + 1), v16, (DWORD)v4, (DWORD)v2);

    //  the object flag-byte re-check (ObjectFlagCodec -- the vt[3] slot [remaining stub]); the
    //  inert dispatch leaves v17 untouched, but the flag-byte codec's byte-swap
    //  (sub_4C6770's behavior) reverses the out-buffer's first 4 bytes -- v17
    //  stays the count in this build only because the sentinel gate above returns
    //  before BankStringImplPhase is ever reached (the deep replay is dormant).
    if (*(BYTE *)((char *)object + 4) != 0)
        *(BYTE *)((char *)object + 4) = (BYTE)ObjectFlagCodec(object, (int *)&v17);

    if (v17 != 0)
    {
        int v18 = 0;
        int v12 = 0;
        int v13 = 0;
        int v15 = 0;
        int v5 = 0;
        do
        {
            --v17;
            if (*(BYTE *)((char *)object + 4) != 0)
            {
                v18 = 0;
                *(BYTE *)((char *)object + 4) = (BYTE)ObjectFlagCodec(object, (int *)&v18);
            }
            v15 = v18;
            v12 = 0;
            v13 = 0;
            //  the vt[3] dispatch (the flag-byte out-buffer = &v13) is dormant
            //  in this build: with the stub leaves the object flag byte is 0
            //  after the first flag-byte codec call (and the loop's flag-byte
            //  re-check is skipped), so a1[4] == 0 and this branch is never
            //  entered.  Kept faithful to the IDA control flow: the a1[5] != 0
            //  branch resets the loop counter to 0 (so the do-while exits
            //  after this iteration), the a1[5] == 0 branch leaves the
            //  container-member slot zeroed.  The codec is dispatched via the
            //  object's vtable slot 3 (thiscall, the vptr as this) with the
            //  byref as arg_2 and 4 as arg_3.  [remaining stub] -- the object's
            //  vt[3] slot cannot be reproduced statically.
            int v8 = v12;
            int v9 = v13;
            DWORD *v10 = (DWORD *)BankEntryFindOrInsert((int *)v15, (int *)&v15);
            if (v10 != 0)
            {
                *v10 = (DWORD)v8;
                v10[1] = (DWORD)v9;
            }
            v5 = (v17 == 0);
        } while (!v5);
    }
    return *(BYTE *)((char *)object + 4);
}


//  PayloadWriteCodec  (sub_726D00, 0x726D00 - 0x726D66)  -- the +0x20 payload-
//  write codec: reads the flag byte at [object + 4] (the +0x05 slot selects one
//  of two stack-buffer shapes that are behaviorally identical in the original);
//  when the flag is set, dispatches the object's vtable slot 3 (thiscall -- the
//  object handle in ECX, the {payload, 0} byref on the stack, 4 as the third
//  arg) and stores the bool result (slot_result == 0) at [object + 4].  Returns
//  the object pointer.  [NOT byte-identical] the indirect vt[3] call (FF D0 /
//  FF D2) and the short conditional jumps.
static BYTE *PayloadWriteCodec(BYTE *object, int payloadByref)
{
    if (*(object + 4) != 0)
    {
        DWORD buf[2] = { (DWORD)payloadByref, 0 };
        DWORD v3 = *(DWORD *)object;
        int result = ((int (__thiscall *)(DWORD, DWORD *, int))F3_VT((void *)v3)[3])(v3, buf, 4);
        *(object + 4) = (BYTE)(result == 0);
    }
    return object;
}


//  the pipeline helpers (ObjectFlagCodec / ContainerDecodeCodec / CursorBootstrap)
//  are defined further down the file; forward-declare them here.
int ObjectFlagCodec(DWORD *object, int *buffer);
static int ContainerDecodeCodec(DWORD *object, int *buffer);
static DWORD *CursorBootstrap(DWORD *v39);

//  OutIteratorAdvance / OutIteratorCloseout -- the out-iterator slot advance /
//  the deep close-out for the +0x1C string-collection deep replay
//  (forward declarations; defined further down the file next to the
//  SyncBankStringCollection helpers).
static int *OutIteratorAdvance(DWORD *v39, int *byref);
static DWORD *OutIteratorCloseout(DWORD *v39, int *v34, DWORD *selfBlock, int a4, DWORD *a5, int a6);


//  SyncStringMemberReplay  (sub_72CE80, 0x72CE80 - 0x72D0AA)  -- the +0x1C
//  string-collection member sync (a1 = the object as the stack arg, a2 =
//  the container's +0x1C slot on the stack, stdcall).  Outer structure
//  faithful: the +0x20 self/free chain (BankStringCollectionReset --
//  implemented), the object flag-byte codec (ObjectFlagCodec -- the vt[3] slot [remaining stub])
//  and the
//  0x5B010000 sentinel check, the impl-side phase (BankStringImplPhase -- implemented-
//  with-stubs), the cursor bootstrap (sub_728270 -- implemented as CursorBootstrap)
//  + the CreateBankStringElement insert loop (the out-slot write via
//  OutIteratorAdvance -- the deep sub_72AD70 cursor-advance step,
//  CursorTreeInsertHinted -- implemented), the +0x10/+0x14 guard walk
//  (invalid-param guards faithfully kept, the out-slot write via
//  OutIteratorAdvance -- implemented), the deep close-out
//  (OutIteratorCloseout -- implemented-with-stubs) and the tail
//  container-decode codec (sub_724C40 -- ContainerDecodeCodec -- the vt[3] dispatch [remaining stub]).  Returns the flag
//  byte at [object + 4] (0 when the sentinel is not confirmed).  [NOT
//  byte-identical] placement-dependent (the E8 calls to CreateBankStringElement /
//  LHAlloc / LHFree + the __security_cookie prologue).
static int SyncStringMemberReplay(DWORD *object, const void *containerMember)
{
    DWORD *a2 = (DWORD *)containerMember;

    //  the +0x20 self/free chain (BankStringCollectionReset -- implemented)
    (void)BankStringCollectionReset(a2);

    //  the object flag-byte codec (ObjectFlagCodec -- the vt[3] slot [remaining stub])
    int v19 = 0;
    if (*(BYTE *)((char *)object + 4) != 0)
        *(BYTE *)((char *)object + 4) = (BYTE)ObjectFlagCodec(object, &v19);

    //  the 0x5B010000 sentinel check -- the deep replay only proceeds when the
    //  codec wrote the sentinel marker
    if (v19 != (int)0x5B010000)
        return 0;

    //  the impl-side phase (BankStringImplPhase -- implemented-with-stubs)
    if (*(BYTE *)((char *)object + 4) != 0)
    {
        int v4 = BankStringImplPhase(object, a2);
        *(BYTE *)((char *)object + 4) = (BYTE)v4;
        if (v4 != 0)
            *(BYTE *)((char *)object + 4) = (BYTE)ObjectFlagCodec(object, &v19);
    }

    //  the element-replay count (0x5B010000 in this build -- dead)
    int v5 = v19;
    if (v19 != 0)
    {
        //  the cursor array (the self-ref tag block + the 24-byte cursor block)
        DWORD v39[8] = { 0 };
        CursorBootstrap(v39);

        //  the out byref {payload, 0}
        DWORD v17[2] = { 0, 0 };

        do
        {
            --v5;
            //  the +0x1C element insert (CreateBankStringElement -- implemented)
            void *bankStringElement = CreateBankStringElement(a2);
            //  the +0x20 payload-write codec (PayloadWriteCodec -- implemented)
            (void)PayloadWriteCodec((BYTE *)object, (int)&v19);

            if (*(BYTE *)((char *)object + 4) != 0)
            {
                //  the flag-byte re-check (ObjectFlagCodec -- the vt[3] slot [remaining stub])
                int v7 = (int)ObjectFlagCodec(object, (int *)((char *)bankStringElement + 8));
                *(BYTE *)((char *)object + 4) = (BYTE)v7;
                if (v7 != 0)
                    *(BYTE *)((char *)object + 4) = (BYTE)ObjectFlagCodec(object, (int *)((char *)bankStringElement + 4));
            }

            int v8 = (int)((DWORD *)bankStringElement)[2];
            //  the old payload free (LHFree -- implemented)
            void *oldPayload = (void *)((DWORD *)bankStringElement)[3];
            if (oldPayload != 0)
                LHFree(oldPayload);
            ((DWORD *)bankStringElement)[0] = 1;
            //  the new payload block (LHAlloc -- implemented)
            DWORD v9 = (DWORD)LHAlloc((unsigned int)v8);
            ((DWORD *)bankStringElement)[3] = v9;

            //  the slot-3 thiscall dispatch on the object handle
            DWORD v10 = *object;
            v17[0] = v9;
            v17[1] = 0;
            int v16 = (int)((DWORD *)bankStringElement)[2];
            ((void (__thiscall *)(DWORD, DWORD *, int))F3_VT((void *)v10)[3])(v10, v17, v16);

            //  the out-iterator slot write (OutIteratorAdvance -- the deep
            //  sub_72AD70 cursor-advance step, CursorTreeInsertHinted --
            //  implemented)
            int *v11 = OutIteratorAdvance(v39, &v19);
            if (v11 != 0)
                *(DWORD *)v11 = (DWORD)bankStringElement;
        } while (v5 != 0);

        //  the +0x1C guard walk (the container's [+0x10, +0x14) range) -- the
        //  deep step is [remaining stub]
        int v12 = (int)a2[4];
        if (v12 > (int)a2[5])
            F3InvalidParam();
        int *v13 = (int *)a2[1];
        while (1)
        {
            int v19b = (int)a2[5];
            if ((int)a2[4] > v19b)
                F3InvalidParam();
            if (v13 == 0 || v13 != (int *)a2[1])
                F3InvalidParam();
            if (v12 == v19b)
                break;
            int v14;
            if (v13 != 0)
                v14 = (int)*v13;
            else
            {
                F3InvalidParam();
                v14 = 0;
            }
            if (v12 >= *(DWORD *)(v14 + 16))
                F3InvalidParam();
            *(DWORD *)(v12 + 4) = *(DWORD *)OutIteratorAdvance(v39, (int *)(v12 + 4));
            int v15;
            if (v13 != 0)
                v15 = (int)*v13;
            else
            {
                F3InvalidParam();
                v15 = 0;
            }
            if (v12 >= *(DWORD *)(v15 + 16))
                F3InvalidParam();
            v12 += 12;
        }

        //  the deep close-out (OutIteratorCloseout -- implemented-with-stubs)
        (void)OutIteratorCloseout(v39, (int *)v17, (DWORD *)v39[0], 0, (DWORD *)v39[0], 0);
        //  the close-out frees the cursor block and the self tag block
        if (v39[6] != 0)
            LHFree((void *)v39[6]);
        if (v39[0] != 0)
            LHFree((void *)v39[0]);
    }

    //  the tail container-decode codec (sub_724C40 -- ContainerDecodeCodec -- the vt[3] dispatch [remaining stub])
    if (*(BYTE *)((char *)object + 4) != 0)
        *(BYTE *)((char *)object + 4) = (BYTE)ContainerDecodeCodec(object, (int *)((char *)a2 + 0x38));
    return *(BYTE *)((char *)object + 4);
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
//
// Static here: engine/gamemain_banks.cpp carries the external definition the
// header declares (the CVirtualFileSystem archive vector in
// engine/gamemain_vfs.cpp links against that one).
static F3WString *SpeechBankWideAssign(F3WString *dst, const F3WString *src,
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

//  ObjectFlagCodec  (0x4C5CF0 - 0x4C5D4F)  -- the object-flag codec: reads the
//  flag byte at [object + 5]; when it is zero, dispatches the object's vtable
//  slot 3 (thiscall -- the inner object as this, the {buffer, 0} byref as
//  arg_2 and 4 as arg_3) and returns (result == 0); when it is non-zero,
//  dispatches the same slot, byte-swaps the first 4 bytes of the out-buffer
//  via sub_4C6770's behavior, and returns (result == 0).  Returns the bool
//  result as an int (the callers store it at [object + 4]).  The vt[3] slot
//  is a [remaining stub]: the object's vtable is a fake hardcoded address
//  (0x1BF79AC) rather than the real CBasicStream vtable, so the deep chain it
//  would drive (CBasicStreamRead sub_18A64F0 -- the block copy --
//  CBasicStreamRefillPayload sub_18A62D0 / the StreamCopyFns table) is not
//  reached here even though those are now implemented -- the dispatch is inert
//  (the out-buffer is left untouched and the slot is treated as having
//  succeeded, result = 0).  [NOT byte-identical] the indirect vt[3] call
//  (FF D0) and the E8 byte-swap.
int ObjectFlagCodec(DWORD *object, int *buffer)   // non-static: shared with BankFileSystemOpen (gamemain_filesys.cpp)
{
    //  [object + 0] is the inner object (the vt[3] this) -- inert dispatch
    //  (see the header), kept as a (void) placeholder.
    DWORD v3 = *(DWORD *)object;
    (void)v3;
    bool flagZero = *(BYTE *)((char *)object + 5) == 0;
    //  the vt[3] slot dispatch -- [remaining stub]: inert (see the header)
    int result = 0;
    if (flagZero)
        return result == 0;
    //  sub_4C6770 -- the byte-swap of the first 4 bytes of *buffer
    BYTE *b = (BYTE *)buffer;
    BYTE t0 = b[0], t1 = b[1], t2 = b[2], t3 = b[3];
    b[0] = t3; b[1] = t2; b[2] = t1; b[3] = t0;
    return result == 0;
}


//  ContainerDecodeCodec  (sub_724C40, 0x724C40 - 0x724CD3)  -- the container-decode codec:
//  reads the byte at [object + 5]; when it is zero, dispatches the object's
//  vtable slot 3 (thiscall -- the inner object as this, the {buffer, 0}
//  byref as arg_2 and 4 as arg_3) and returns (result == 0); when it is
//  non-zero, dispatches the same slot, byte-swaps the first 4 bytes of the
//  buffer via sub_4C6770's behavior, and returns (result == 0).  Returns the bool
//  result as an int.  The vt[3] dispatch is a [remaining stub]: the object's
//  vtable is a fake hardcoded address (0x1BF79AC) rather than the real
//  CBasicStream vtable, so the deep chain (CBasicStreamRead sub_18A64F0 -- the
//  block copy -- CBasicStreamRefillPayload sub_18A62D0 / the StreamCopyFns
//  table) is not reached here -- the dispatch is inert (the out-buffer is left
//  untouched by the slot and the slot is treated as having succeeded,
//  result = 0).  [NOT byte-identical] the indirect vt[3] call
//  (FF D0) and the __security_cookie prologue.
static int ContainerDecodeCodec(DWORD *object, int *buffer)
{
    //  [object + 0] is the inner object (the vt[3] this) -- inert dispatch
    //  (see the header), kept as a (void) placeholder.
    DWORD v3 = *(DWORD *)object;
    (void)v3;
    bool flagZero = *(BYTE *)((char *)object + 5) == 0;
    //  the vt[3] slot dispatch -- [remaining stub]: inert (see the header)
    int result = 0;
    if (flagZero)
        return result == 0;
    //  sub_4C6770 -- the byte-swap of the first 4 bytes of *buffer
    BYTE *b = (BYTE *)buffer;
    BYTE t0 = b[0], t1 = b[1], t2 = b[2], t3 = b[3];
    b[0] = t3; b[1] = t2; b[2] = t1; b[3] = t0;
    return result == 0;
}


//  WideStringFill  (sub_436370, 0x436370 - 0x4363DC) -- the wide-string fill
//  helper: write the word `value` (zero in this build) into the wide-string
//  data at [offset, offset + count).  The original is thiscall + retn 0Ch (the
//  string in ECX, the offset / count / value word on the stack): a single-word
//  write when the count is 1, else a 4-byte-splat DWORD fill ((a5 << 16) | a5)
//  with a 2-byte tail splat -- always zero-filling the new-word gap in this
//  build (the splat value is always 0).  [NOT byte-identical] the indirect
//  data-pointer load + the thiscall `retn 0Ch`.
static void WideStringFill(BYTE *object, unsigned int offset, unsigned int count,
                           WORD value)
{
    BYTE *data;
    if (*(DWORD *)(object + 0x18) < 8u)   // cap < 8 -> inline data
        data = object + 4;
    else
        data = *(BYTE **)(object + 4);    // external data
    if (count == 1)
    {
        *(WORD *)(data + 2 * offset) = value;
        return;
    }
    for (unsigned int i = 0; i < count; ++i)
        *(WORD *)(data + 2 * (offset + i)) = value;
}


//  WideStringInsert  (sub_726740, 0x726740 - 0x7267F1) -- the wide-string
//  insert / grow step: grow the string by `delta` words (the original's 1.5x
//  over-allocation via SpeechBankWideResize when the capacity is insufficient),
//  zero-fill the new-word gap [old count, new count), update the count, and
//  write the terminator word at the new count.  The two overflow guards (the
//  -1 - old overflow and the 0x7FFFFFFE cap) are the original's invalid-parameter
//  throws (inert in this build).  The no-op path (delta <= 0) returns the
//  object unchanged.  [NOT byte-identical] placement-dependent (the
//  SpeechBankWideResize call + the sub_436370 fill + the thiscall `retn 8`).
static DWORD *WideStringInsert(DWORD *object, unsigned int delta)
{
    unsigned int old = *(DWORD *)((char *)object + 0x14);
    if ((DWORD)(0xFFFFFFFFu - old) <= delta)   // (-1 - old) <= delta (unsigned)
        F3InvalidParam();                       // the original's sub_15196EA
    if (delta == 0)
        return object;                          // the original's no-op path
    unsigned int newCount = old + delta;
    if (newCount > 0x7FFFFFFEu)
        F3InvalidParam();                       // the original's overflow guard
    unsigned int cap = *(DWORD *)((char *)object + 0x18);
    if (cap < newCount)
        SpeechBankWideResize((F3WString *)object, newCount);
    if (newCount != 0)
        WideStringFill((BYTE *)object, old, newCount - old, 0);
    *(DWORD *)((char *)object + 0x14) = newCount;
    BYTE *data;
    if (*(DWORD *)((char *)object + 0x18) < 8u)
        data = (BYTE *)object + 4;               // inline
    else
        data = *(BYTE **)((char *)object + 4);   // external
    *(WORD *)(data + 2 * newCount) = 0;          // the terminator
    return object;
}


//  WideStringErase  (sub_435A80, 0x435A80 - 0x435B16) -- the wide-string erase
//  step: erase `erase` words starting at word index `offset` (a negative count
//  erases to the end of the string), shifting the tail in place via memmove_s,
//  updating the count, and writing the terminator word at the new count.  The
//  invalid-param guard (count < offset) is the original's sub_1519722 (inert in
//  this build).  [NOT byte-identical] placement-dependent (the _memmove_s call
//  + the thiscall `retn 8`).
static DWORD *WideStringErase(DWORD *object, unsigned int offset,
                              unsigned int erase)
{
    unsigned int count = *(DWORD *)((char *)object + 0x14);
    if (count < offset)
        F3InvalidParam();                       // the original's sub_1519722
    unsigned int remaining = count - offset;
    if (remaining < erase)
        erase = remaining;                      // v5 = min(remaining, erase)
    if (erase == 0)
        return object;                          // the original's no-op path
    unsigned int cap = *(DWORD *)((char *)object + 0x18);
    BYTE *data;
    if (cap < 8u)
        data = (BYTE *)object + 4;               // inline
    else
        data = *(BYTE **)((char *)object + 4);   // external
    if (remaining > erase)
        memmove_s(data + 2 * offset, 2u * (cap - offset),
                  data + 2 * offset + 2 * erase, 2u * (remaining - erase));
    unsigned int newCount = count - erase;
    *(DWORD *)((char *)object + 0x14) = newCount;
    *(WORD *)(data + 2 * newCount) = 0;          // the terminator
    return object;
}


//  PayloadWrite  (sub_7245D0, 0x7245D0 - 0x724688) -- the payload-word writer:
//  writes the payload out through the object's vtable slot 3 (thiscall -- the
//  inner object as this, the {data, 0} byref as arg_2 and 2 or 2 * count as
//  arg_3).  When the flag byte at [object + 5] is non-zero, loops `count`
//  times, dispatches the slot per word, and byte-swaps each written word;
//  when it is zero, dispatches the slot once with the full 2 * count byte
//  payload.  The vt[3] slot is a [remaining stub] (the fake vtable, so the
//  now-implemented block-copy chain -- CBasicStreamRead sub_18A64F0 /
//  CBasicStreamRefillPayload sub_18A62D0 / the StreamCopyFns table -- is not
//  reached): inert, the bytes at `data` are only touched by the byte-swap loop.  [NOT
//  byte-identical] the indirect vt[3] call (FF D0) + the __security_cookie
//  prologue.
static bool PayloadWrite(BYTE *object, BYTE *data, int count)
{
    if (*(BYTE *)(object + 5) != 0)
    {
        for (int i = 0; i < count; ++i)
        {
            //  the vt[3] slot dispatch -- [remaining stub]: inert
            BYTE *d = data + 2 * i;
            WORD w = (WORD)(d[0] | (d[1] << 8));
            d[0] = (BYTE)(w >> 8);
            d[1] = (BYTE)(w & 0xFF);
        }
        return true;
    }
    //  the vt[3] slot dispatch (full payload) -- [remaining stub]: inert
    return true;
}


//  PayloadSync  (sub_7282F0, 0x7282F0 - 0x728372) -- the +0x94 payload sync
//  step: when the flag byte ([object + 4]) is non-zero, re-checks it via
//  ObjectFlagCodec (the object-flag codec -- the vt[3] slot [remaining stub]),
//  then either grows the container by the delta via WideStringInsert (when the
//  new count exceeds the current count) or erases the excess via
//  WideStringErase (when the new count is smaller), then writes the payload
//  through PayloadWrite.  Returns the flag byte at [object + 4].  [NOT
//  byte-identical] placement-dependent (the ObjectFlagCodec call + the
//  WideStringInsert / WideStringErase calls + the __security_cookie
//  prologue).  IDA: sub_7282F0 -> PayloadSync (renamed).
static int PayloadSync(DWORD *object, DWORD *buffer)
{
    BYTE *obj = (BYTE *)object;
    int v6 = 0;                                   // the codec out-buffer slot
    if (*(BYTE *)(obj + 4) != 0)
    {
        int r = ObjectFlagCodec(object, &v6);     // the vt[3] slot [remaining stub]: inert
        *(BYTE *)(obj + 4) = (BYTE)r;
    }
    unsigned int old = *(DWORD *)((char *)buffer + 0x14);   // the current count
    unsigned int newCount = (unsigned int)v6 - 1u;
    if (newCount > old)
        WideStringInsert(buffer, newCount - old);          // the insert / grow step
    else
        WideStringErase(buffer, newCount, 0xFFFFFFFFu);    // the erase step (to the end)
    BYTE *data;
    if (*(DWORD *)((char *)buffer + 0x18) < 8u)
        data = (BYTE *)buffer + 4;                          // inline
    else
        data = *(BYTE **)((char *)buffer + 4);              // external
    (void)PayloadWrite(obj, data, v6);
    return *(BYTE *)(obj + 4);
}


//  NameMapInsertHinted  (sub_5AA950, 0x5AA950 - 0x5AAB12) -- the name-map
//  hinted insert (the +0x94 replay's insert step) is implemented in
//  engine/namemap.cpp together with its whole callee chain (sub_5AB750 /
//  sub_5AB4F0 / sub_5ACBB0 / sub_5AC7C0 / sub_5AAD40).  See namemap.h.


// ============================================================
//  The +0x74 payload-sync chain (sub_72D0B0 / sub_72BD10) and the 4-byte-slot
//  myvector helper family (sub_473510 / sub_473460 / sub_473B80 / sub_474080 /
//  sub_473CC0 / sub_474AE0 / sub_4486D0 / sub_4EE0A0 / sub_4EE590) -- the
//  4-byte twin family of the 12-byte Vect* helpers further down this file
//  (VectInsertSlot / VectFillN / VectShiftRange ...) and the 8-byte SehVec*
//  helpers in engine/gamemain_videos.cpp.  The vector block layout: +0x00 the
//  self-ref / pool word, +0x0C the array start, +0x10 the fill (end) pointer,
//  +0x14 the capacity end.  Every function carries its original IDA address.
// ============================================================

//  VecCopySpan  (sub_474AE0, 0x474AE0 - 0x474B14) -- the memmove_s copy-span
//  helper: copies the (a2 - Source) >> 2 dwords at Source into Destination
//  (the span [Source, a2)) and returns Destination + 4 * count (the memmove
//  is skipped when count <= 0).  stdcall, 3 stack args (the callee cleans --
//  `retn 0Ch`).  [NOT byte-identical] placement-dependent (the E8 call to
//  _memmove_s).  IDA: sub_474AE0 -> VecCopySpan.
static char *VecCopySpan(char *Source, int a2, char *Destination)
{
    int count = (a2 - (int)Source) >> 2;
    char *result = &Destination[4 * count];
    if (count > 0)
        memmove_s(Destination, 4 * count, Source, 4 * count);
    return result;
}

//  VecFillSpan  (sub_4486D0, 0x4486D0 - 0x4486FC) -- the count-fill helper:
//  writes *val into the count dwords at dst (the loop only runs when count >
//  0) and returns dst + 4 * count regardless of the sign of count.  stdcall,
//  3 stack args (`retn 0Ch`).  BYTE-IDENTICAL via naked asm (no calls, no
//  globals, only short conditionals).  IDA: sub_4486D0 -> VecFillSpan.
static __declspec(naked) DWORD *VecFillSpan(DWORD *dst, int count, const DWORD *val)
{
    __asm
    {
        push    esi
        mov     esi, [esp + 0Ch]        ; count
        push    edi
        mov     edi, [esp + 0Ch]        ; dst
        mov     eax, esi
        mov     ecx, edi
        test    esi, esi
        jbe     skip
        mov     edx, [esp + 14h]        ; val
        push    ebx
    loopBody:
        mov     ebx, [edx]
        mov     [ecx], ebx
        dec     eax
        add     ecx, 4
        test    eax, eax
        ja      loopBody
        pop     ebx
    skip:
        lea     eax, [edi + esi * 4]
        pop     edi
        pop     esi
        ret     0Ch
    }
}

//  VecShiftSpan  (sub_432E70 twin) -- the memmove_s shift-back helper:
//  shifts the span [Source, a2) back into [a3 - 4 * count, a3) (count =
//  (a2 - Source) >> 2; skipped when count <= 0) and returns a3 - 4 * count.
//  The original 0x432E70 is SpeechBankShiftRange in engine/gamemain_banks.cpp
//  (static there, re-implemented here as a static twin).  stdcall, 3 stack
//  args.  [NOT byte-identical] placement-dependent (the E8 call to
//  _memmove_s).
static int VecShiftSpan(void *Source, int a2, int a3)
{
    int count = (a2 - (int)Source) >> 2;
    int result = a3 - 4 * count;
    if (count > 0)
        memmove_s((void *)(a3 - 4 * count), 4 * count, Source, 4 * count);
    return result;
}

//  VecFillTo  (sub_432E50 twin) -- the range-fill helper: writes *a3 into
//  every dword slot [a1, a2) (a1 == a2 is a no-op) and returns a2.  The
//  original 0x432E50 is SpeechBankFillRange in engine/gamemain_banks.cpp
//  (static there, re-implemented here as a static twin).  stdcall, 3 stack
//  args.  [NOT byte-identical] placement-dependent.
static DWORD *VecFillTo(DWORD *a1, DWORD *a2, const DWORD *a3)
{
    DWORD *result = a1;
    for (; result != a2; ++result)
        *result = *a3;
    return result;
}

//  VecAllocDwords  (0x4330B0 twin) -- the internal-buffer allocator:
//  LHAlloc(4 * count); throws std::bad_alloc when the size overflows
//  (0xFFFFFFFF / count < 4).  The original 0x4330B0 is AudioBankVecAlloc in
//  engine/luavm.cpp (static there, re-implemented here as a static twin; the
//  callers push a dead second zero arg the original ignores).
static DWORD *VecAllocDwords(unsigned int count)
{
    if (count != 0 && 0xFFFFFFFFu / count < 4u)
        throw std::bad_alloc();             // the original throws stdext::bad_alloc
    return (DWORD *)LHAlloc(4u * count);
}

//  the "vector<T> too long" throw of the original's sub_448710 -- the code
//  reuses the VectTooLongThrow emulation defined further down this file
//  (sub_728AD0, the same length_error record).
static __declspec(noreturn) void VectTooLongThrow(void);

//  VecInsertFill  (sub_473CC0, 0x473CC0 - 0x473EBC) -- the vector insert
//  core: the 4-byte-slot twin of VectInsertSlot (sub_729970, further down
//  this file) and SpeechBankVectorGrow (sub_42FD30, engine/gamemain_banks.cpp).
//  thiscall + `retn 10h` (the vector block in ECX, 4 stack args), declared
//  object-first; the original's first stack arg (a2 = the base pointer) is
//  dead.  (obj = the vector block: +0x0C start, +0x10 fill, +0x14 capacity
//  end; Source = the insertion point; count dwords of *fillVal are inserted
//  at Source.)  Fires the "vector<T> too long" throw (the original's
//  sub_448710 -- reused as VectTooLongThrow) and the bad_alloc throw (the
//  original's AudioBankVecAlloc, 0x4330B0), and frees the old buffer through
//  the heap-table free slot (dword_2075B24 + 0x10 == LHFree) on the grow
//  path.  [NOT byte-identical] placement-dependent (the E8 calls + the
//  __security_cookie prologue + the high-VA heap-table slot).  The return
//  value is dead at every in-scope caller.  IDA: sub_473CC0 -> VecInsertFill.
static int VecInsertFill(int *obj, int a2, char *Source, unsigned int count, int *fillVal)
{
    (void)a2;
    int *start = obj + 3;              // +0x0C the array start
    int *fill = obj + 4;               // +0x10 the fill (end) pointer
    int *capEnd = obj + 5;             // +0x14 the capacity end
    int capacity = 0;
    if (*start != 0)
        capacity = (*capEnd - *start) >> 2;
    if ((int)count != 0)
    {
        int used = (*fill - *start) >> 2;
        if (0x3FFFFFFF - used < (int)count)
            VectTooLongThrow();                    // the original's sub_448710
        if (capacity >= used + (int)count)
        {
            // === the fits path: insert in place over the existing array
            int fillOld = *fill;
            int bytes = 4 * (int)count;
            DWORD fillWord = *fillVal;
            if ((fillOld - (int)Source) >> 2 >= (int)count)
            {
                // === branch A (the insertion point is far enough back):
                // extend the array by the insert bytes (the copy of the
                // trailing 4 bytes... the [fill-4c, fill) span duplicated to
                // [fill, fill+4c)), shift the [Source, fill-4c) tail forward
                // around the insertion point and fill the hole.
                *fill = (int)VecCopySpan((char *)(fillOld - bytes), fillOld, (char *)fillOld);
                (void)VecShiftSpan(Source, fillOld - bytes, fillOld);
                return (int)VecFillTo((DWORD *)Source, (DWORD *)((int)Source + bytes), &fillWord);
            }
            // === branch B (the insertion point is at the tail): shift the
            // [Source, fill) tail forward by the insert bytes, fill the gap
            // with the fill value and extend the fill pointer.
            (void)VecCopySpan(Source, fillOld, (char *)(fillOld + bytes));
            (void)VecFillSpan((DWORD *)fillOld, (int)count - ((fillOld - (int)Source) >> 2), &fillWord);
            *fill = fillOld + bytes;
            return (int)VecFillTo((DWORD *)Source, (DWORD *)fillOld, &fillWord);
        }
        // === the deep-grow path (the capacity is too small): a new buffer,
        // the head [start, Source) copied to its front, the insert span
        // filled, the tail [Source, fill) copied after it, the old buffer
        // freed through the heap table and the block re-bound.
        int newCap = 0;
        int usedHalf = used >> 1;
        if (0x3FFFFFFF - usedHalf >= used)
            newCap = used + usedHalf;
        if (newCap < used + (int)count)
            newCap = used + (int)count;
        DWORD *buf = VecAllocDwords((unsigned int)newCap);
        int idx = ((int)Source - *start) >> 2;     // the insertion index
        (void)VecFillSpan(buf + idx, (int)count, (const DWORD *)fillVal);
        (void)VecCopySpan((char *)*start, (int)Source, (char *)buf);
        (void)VecCopySpan((char *)Source, *fill, (char *)(buf + idx + (int)count));
        int newUsed = ((int)(*fill - *start) >> 2) + (int)count;
        if (*start != 0)
            LHFree((void *)(DWORD)*start);        // the heap-table free slot [dword_2075B24+0x10]
        *start = (int)buf;                        // the new array start
        *capEnd = (int)(buf + newCap);            // the new capacity end
        *fill = (int)(buf + newUsed);             // the new fill
        return 0;                                 // the original's dead return value
    }
    return 0;                                     // the dead path (count == 0)
}

//  VecCursorBump  (sub_474080, 0x474080 - 0x4740C8) -- the bump-cursor
//  advance: pair = {block, cursor}; the original validates
//  cursor + 4 * count against the block header (block[0]: +0x0C the lower
//  bound, +0x10 the upper bound) with the __invalid_parameter_noinfo guards
//  (the guards fall through -- the cursor is bumped regardless) and advances
//  the cursor by 4 * count.  thiscall + `retn 4`, declared object-first.
//  [NOT byte-identical] placement-dependent (the E8 invalid-parameter calls).
//  IDA: sub_474080 -> VecCursorBump.
static DWORD *VecCursorBump(DWORD *pair, int count)
{
    DWORD *block = (DWORD *)pair[0];
    if (block == 0)
        F3InvalidParam();
    block = (DWORD *)pair[0];                    // the original reloads the block
    DWORD *hdr = (block != 0) ? (DWORD *)block[0] : 0;
    int newCursor = (int)pair[1] + 4 * count;
    if ((unsigned int)newCursor > (unsigned int)hdr[4])
        F3InvalidParam();
    DWORD *hdr2 = (block != 0) ? (DWORD *)block[0] : 0;
    if ((unsigned int)newCursor < (unsigned int)hdr2[3])
        F3InvalidParam();
    pair[1] = (DWORD)newCursor;
    return pair;
}

//  VecCursorRange  (sub_473B80, 0x473B80 - 0x473BD1) -- the cursor-range
//  grab: copies the {base, cursor} pair, advances the cursor by 4 * count
//  (VecCursorBump) and writes the advanced pair into the out.  thiscall +
//  `retn 8`, declared object-first; returns the out.  [NOT byte-identical]
//  placement-dependent (the E8 calls + the __security_cookie prologue).
//  IDA: sub_473B80 -> VecCursorRange.
static DWORD *VecCursorRange(DWORD *pairIn, DWORD *out, int count)
{
    DWORD tmp[2];
    tmp[0] = pairIn[0];
    tmp[1] = pairIn[1];
    VecCursorBump(tmp, count);
    out[0] = tmp[0];
    out[1] = tmp[1];
    return out;
}

//  VecFrontCompact  (sub_473510, 0x473510 - 0x4735AC) -- the front-erase /
//  compact helper: validates mid and Source against the block's
//  [+0x0C, +0x10] span (the __invalid_parameter_noinfo guards fall through),
//  writes the {base, mid} pair into the out, and -- when mid != Source --
//  memmove_s-copies the trailing span [Source, +0x10) down onto mid and
//  re-binds +0x10 to mid + 4 * count.  The a3 / a5 stack args (both the
//  base pointer at the call sites) are dead.  thiscall + `retn 14h`,
//  declared object-first; returns the out.  [NOT byte-identical]
//  placement-dependent (the E8 invalid-parameter / _memmove_s calls + the
//  stack realignment prologue).  IDA: sub_473510 -> VecFrontCompact.
DWORD *VecFrontCompact(DWORD *vec, DWORD *out, int a3, int mid, int a5, char *Source)   // non-static: shared with the BankFileSystemClone leaf family (gamemain_filesys.cpp)
{
    (void)a3;
    (void)a5;
    *out = 0;
    if (vec == 0 || (unsigned int)mid < (unsigned int)vec[3] || (unsigned int)mid > (unsigned int)vec[4])
        F3InvalidParam();
    out[0] = (DWORD)vec[0];
    out[1] = (DWORD)mid;
    if ((unsigned int)(DWORD)Source < (unsigned int)vec[3] || (unsigned int)(DWORD)Source > (unsigned int)vec[4])
        F3InvalidParam();
    if (out[0] == 0 || out[0] != (DWORD)vec[0])
        F3InvalidParam();
    if (out[1] != (DWORD)(DWORD)Source)
    {
        int count = ((int)(DWORD)vec[4] - (int)(DWORD)Source) >> 2;
        char *newEnd = (char *)out[1] + 4 * count;
        if (count > 0)
            memmove_s((void *)out[1], 4 * count, Source, 4 * count);
        vec[4] = (DWORD)newEnd;
    }
    return out;
}

//  VecResize  (sub_473460, 0x473460 - 0x473510) -- the vector resize:
//  shrinks to count elements (the VecCursorRange + VecFrontCompact pair --
//  the fill pointer re-bound to start + 4 * count) when count < the current
//  count, or grows by inserting count - size copies of the fill value at the
//  tail (VecInsertFill) when count > it.  thiscall + `retn 8`, declared
//  object-first.  [NOT byte-identical] placement-dependent (the E8 calls +
//  the stack realignment prologue).  IDA: sub_473460 -> VecResize.
static unsigned int VecResize(DWORD *vec, unsigned int count, int fillVal)
{
    DWORD *start = (DWORD *)vec[3];
    DWORD *fill = (DWORD *)vec[4];
    unsigned int size = ((int)fill - (int)start) >> 2;
    if (count <= size)
    {
        if (count < size)
        {
            if (start > fill)
                F3InvalidParam();
            DWORD byref = vec[0];
            if (vec[3] > vec[4])
                F3InvalidParam();
            DWORD pair[2] = { vec[0], (DWORD)start };
            DWORD range[2];
            VecCursorRange(pair, range, (int)count);
            DWORD compactOut[2];
            VecFrontCompact(vec, compactOut, byref, (int)range[1], byref, (char *)fill);
        }
        return size;
    }
    if (start > fill)
        F3InvalidParam();
    return (unsigned int)VecInsertFill((int *)vec, vec[0], (char *)fill, count - size, &fillVal);
}

//  VecPushBackGrow  (sub_4EE590, 0x4EE590 - 0x4EE624) -- the push_back grow
//  path: when the (fill - start) span is not 4-byte aligned, validates the
//  fill against the pool word (the __invalid_parameter_noinfo guards fall
//  through) and computes the insertion index; inserts one element at the
//  cursor (VecInsertFill), re-validates and re-binds the {pool, start} pair
//  and writes the advanced cursor pair into the value slot (VecCursorRange).
//  thiscall + `retn 10h`, declared object-first; returns the value slot.
//  [NOT byte-identical] placement-dependent (the E8 calls + the stack
//  realignment prologue).  IDA: sub_4EE590 -> VecPushBackGrow.
static DWORD *VecPushBackGrow(DWORD *vec, int *val, DWORD *fill, DWORD cursor, int *outUnused)
{
    DWORD *start = (DWORD *)vec[3];
    int index = 0;
    if ((((int)vec[4] - (int)start) & ~3) != 0)
    {
        if (start > fill)
            F3InvalidParam();
        if (fill == 0 || (DWORD)fill != cursor)
            F3InvalidParam();
        index = ((int)cursor - (int)start) >> 2;
    }
    VecInsertFill((int *)vec, (int)fill, (char *)cursor, 1, outUnused);
    start = (DWORD *)vec[3];                     // the fill re-read after the grow
    if (start > (DWORD *)vec[4])
        F3InvalidParam();
    DWORD pair[2] = { cursor, (DWORD)start };
    VecCursorRange(pair, (DWORD *)val, index);
    return (DWORD *)val;
}

//  VecPushBack  (sub_4EE0A0, 0x4EE0A0 - 0x4EE108) -- the push_back: writes
//  *val at the fill pointer and advances it when the vector is not full
//  (capacity = (+0x14 - start) >> 2), else takes the grow path
//  (VecPushBackGrow).  thiscall + `retn 4`, declared object-first; returns
//  the value slot.  [NOT byte-identical] placement-dependent (the E8 calls +
//  the stack realignment prologue).  The 8-byte twin of SehVecPushBack
//  (sub_625E20, engine/gamemain_videos.cpp).  IDA: sub_4EE0A0 -> VecPushBack.
static DWORD *VecPushBack(DWORD *vec, int *val)
{
    DWORD *start = (DWORD *)vec[3];
    int capacity = 0;
    if (start != 0)
        capacity = ((int)(DWORD *)vec[5] - (int)start) >> 2;
    DWORD *fill = (DWORD *)vec[4];
    int used = ((int)fill - (int)start) >> 2;
    if (used < capacity)
    {
        *fill = *val;
        vec[4] = (DWORD)((char *)fill + 4);
        return (DWORD *)val;
    }
    if (start > fill)
        F3InvalidParam();
    int unused;
    return VecPushBackGrow(vec, val, fill, vec[0], &unused);
}

//  SubNodePayloadSync  (sub_72BD10, 0x72BD10 - 0x72BDC3+)  -- the +0x74
//  payload sync (the shared decode-and-sync core; also called from the
//  sub_72C1E0 wrapper and the CBankFileSystem clone sub_1804D50, both still
//  [remaining stubs]): resets the vector block at +4 of the out buffer
//  (VecFrontCompact -- the fill re-bound to the start), decodes the element
//  count via ObjectFlagCodec (the flag byte at [object + 4]), then either
//  push_back-decodes that many elements into the vector (the loop, gated by
//  the flag byte at [object + 5]) or resizes the vector to the count (the
//  fill-value-zero path, VecResize), and finally dispatches the inner
//  object's vtable slot 3 (thiscall -- the {start, 0} byref + the byte
//  count).  Returns (result == 0).  stdcall + `retn 8` (the object as
//  arg_0, the vector block as arg_4).  [NOT byte-identical] placement-
//  dependent (the E8 calls + the __security_cookie prologue).  IDA:
//  sub_72BD10 -> SubNodePayloadSync.
int SubNodePayloadSync(DWORD *object, DWORD *vec)   // non-static: shared with the BankFileSystemClone leaf family (gamemain_filesys.cpp)
{
    //  the vector reset (the fill re-bound to the start -- the original's
    //  duplicated start/end guards fall through)
    DWORD *start = (DWORD *)vec[3];
    DWORD *end = (DWORD *)vec[4];
    if ((unsigned int)start > (unsigned int)end)
        F3InvalidParam();
    if ((unsigned int)start > (unsigned int)end)
        F3InvalidParam();
    DWORD compactOut[2];
    VecFrontCompact(vec, compactOut, (int)vec[0], (int)start, (int)vec[0], (char *)end);

    //  the element count decode (the flag byte at [object + 4])
    int count = 0;
    if (*(BYTE *)((char *)object + 4) != 0)
        *(BYTE *)((char *)object + 4) = (BYTE)ObjectFlagCodec(object, &count);
    int remaining = count;
    if (remaining == 0)
        return *(BYTE *)((char *)object + 4);

    if (*(BYTE *)((char *)object + 5) != 0)
    {
        // === the push_back decode loop
        do
        {
            --remaining;
            if (*(BYTE *)((char *)object + 4) != 0)
                *(BYTE *)((char *)object + 4) = (BYTE)ObjectFlagCodec(object, &count);
            int elem = count;
            VecPushBack(vec, &elem);
        }
        while (remaining != 0);
        return *(BYTE *)((char *)object + 4);
    }

    // === the resize path (the fill value 0)
    VecResize(vec, (unsigned int)remaining, 0);
    DWORD *head = (DWORD *)vec[0];
    if (head == 0)
        F3InvalidParam();
    DWORD *hdr = (DWORD *)head[0];               // the original derefs through the null head (reads 0x0)
    if ((unsigned int)start >= (unsigned int)hdr[4])
        F3InvalidParam();

    //  the vt[3] dispatch on the inner object (the {start, 0} byref + the
    //  byte count) -- the slot is a [remaining stub] (inert; result 0)
    DWORD byref[2] = { (DWORD)start, 0 };
    DWORD inner = object[0];
    int result = ((int (__thiscall *)(DWORD, DWORD *, int))F3_VT((void *)inner)[3])(inner, byref, 4 * remaining);
    return result == 0;
}

//  SubNodePayloadSyncChecked  (sub_72D0B0, 0x72D0B0 - 0x72D104)  -- the
//  +0x74 object-flag codec cousin: when the flag byte at [object + 4] is
//  non-zero, re-checks it via the container decode codec (sub_724C40 /
//  ContainerDecodeCodec -- the vt[3] slot [remaining stub]) and, when that
//  reports success, via SubNodePayloadSync (sub_72BD10 -- implemented) over
//  the +4 dwords of the out buffer.  Returns the flag byte at [object + 4].
//  stdcall + `retn 8`.  [NOT byte-identical] placement-dependent (the E8
//  calls + the __security_cookie prologue).  IDA: sub_72D0B0 ->
//  SubNodePayloadSyncChecked.
static int SubNodePayloadSyncChecked(DWORD *object, DWORD *buffer)
{
    if (*(BYTE *)((char *)object + 4) != 0)
    {
        int flag = ContainerDecodeCodec(object, (int *)buffer);
        *(BYTE *)((char *)object + 4) = (BYTE)flag;
        if (flag != 0)
            *(BYTE *)((char *)object + 4) = (BYTE)SubNodePayloadSync(object, buffer + 1);
    }
    return *(BYTE *)((char *)object + 4);
}


//  DecodeSubNodeFlagBuffer  (sub_72D700, 0x72D700 - 0x72D77B)  -- the +0x74
//  object-flag decode step: writes the zeroed +0x00/+0x1C/+0x20 slots of the
//  out buffer (buffer[0] = 0, buffer[4] = 0, buffer[5] = 0, buffer[6] = 0 -- the
//  buffer[2] / buffer[3] slots are NOT written), LHAlloc(4) the self-referencing
//  4-byte block into the +0x04 slot (buffer[1] = the block, *block = buffer + 1),
//  and when the flag byte at [object + 4] is non-zero, re-checks it via
//  SubNodePayloadSyncChecked (sub_72D0B0 -- the object-flag codec cousin --
//  [implemented]).  [NOT byte-identical]
//  placement-dependent (the E8 calls to LHAlloc / SubNodePayloadSyncChecked +
//  the security-cookie prologue).  Returns the out buffer.
static DWORD *DecodeSubNodeFlagBuffer(DWORD *object, DWORD *buffer)
{
    buffer[0] = 0;
    DWORD *block = (DWORD *)LHAlloc(4);
    if (block != 0)
        *block = (DWORD)(buffer + 1);
    buffer[1] = (DWORD)block;
    buffer[4] = 0;
    buffer[5] = 0;
    buffer[6] = 0;
    if (*(BYTE *)((char *)object + 4) != 0)
        *(BYTE *)((char *)object + 4) = (BYTE)SubNodePayloadSyncChecked(object, buffer);
    return buffer;
}


//  VectHashNone / FindOrInsertNameBufferSlot are defined later in the file;
//  forward-declare them for the +0x58 member replay below.
static DWORD *VectHashNone(DWORD *out);
static DWORD *FindOrInsertNameBufferSlot(DWORD *this_, DWORD *a2);


//  SlotTableMemmove  (sub_724740, 0x724740 - 0x724789) -- the 12-byte
//  slot-table memmove: copies the 12-byte slots in [a1, a2) into
//  [a3, a3 + 12 * ((a2 - a1) / 12)) and returns the destination end pointer
//  (a3 + 12 * ((a2 - a1) / 12)).  [NOT byte-identical] reimplemented in
//  C++ -- the original copies the 8-byte head of each slot with an SSE
//  movq and the 4-byte tail with a plain mov, and computes the slot count
//  through the fast (a2 - a1) / 12 division idiom (imul + sar + shr + add +
//  lea); neither was re-emitted byte-for-byte.  cdecl, 3 stack args
//  (a1 = source start, a2 = source end, a3 = destination start), result in
//  EAX.  The sole caller is SlotVectorReplay (sub_727430).
static int SlotTableMemmove(int a1, int a2, int a3)
{
    int result = a3 + 12 * ((a2 - a1) / 12);
    if (a1 != a2)
    {
        int v5 = a3 - a1;
        int v3 = a1;
        do
        {
            *(DWORD *)(v5 + v3)      = *(DWORD *)v3;
            *(DWORD *)(v5 + v3 + 4)  = *(DWORD *)(v3 + 4);
            *(DWORD *)(v5 + v3 + 8)  = *(DWORD *)(v3 + 8);
            v3 += 12;
        }
        while (v3 != a2);
    }
    return result;
}


//  SlotVectorReplay  (sub_727430, 0x727430 - 0x7274B8) -- the +0x58 vector
//  replay: the block's slot range [this[3], this[4]) is re-anchored to the
//  current position.  The preamble validates the range pair (this[3] > a4 is
//  rejected; a4 > this[4] is rejected -- the original calls
//  __invalid_parameter_noinfo on both guards and on the null/nullptr case);
//  the out-buffer is rewritten (out[0] = this[0] = block[1], the head
//  pointer; out[1] = a4, the current slot address); the end address is
//  re-validated (this[3] > a6 is rejected); and -- when the current address
//  differs from the end address -- the block's word[4] is rewritten with the
//  replay's end pointer (the 12-byte slot-table memmove via SlotTableMemmove
//  -- the current address is in range, so the copy never runs and the end
//  pointer collapses to the current address).  Returns the out-buffer.
//  [NOT byte-identical] placement-dependent (the __invalid_parameter_noinfo
//  guards + the E8 call to SlotTableMemmove).  thiscall: obj in ECX, five
//  stack args (out-buffer, the unused head/count arg, the current slot
//  address, the unused head-pointer arg, the end slot address), result in
//  EAX (the out-buffer pointer).
static DWORD *SlotVectorReplay(DWORD *obj, DWORD *out, int a3, unsigned int a4, int a5, unsigned int a6)
{
    (void)a3; (void)a5;
    unsigned int v7;
    unsigned int v8;
    int v9;

    *out = 0;
    if (obj == 0 || (v7 = a4, *(obj + 3) > a4) || a4 > *(obj + 4))
    {
        F3InvalidParam();
        v7 = a4;
    }
    v8 = a6;
    *out = *obj;
    out[1] = v7;
    if (*(obj + 3) > a6 || a6 > *(obj + 4))
    {
        F3InvalidParam();
        v8 = a6;
    }
    if (*out == 0 || *out != *obj)
        F3InvalidParam();
    v9 = (int)out[1];
    if ((unsigned int)v9 != v8)
        *(obj + 4) = (DWORD)SlotTableMemmove((int)v8, (int)*(obj + 4), v9);
    return out;
}


//  SlotDispatchCodec  (sub_4C7190, 0x4C7190 - 0x4C71CE)  -- the vt[3]
//  dispatch for the {out, 0} out-buffer: reads the flag byte at [object +
//  5] (both branches of the check produce the identical {out, 0} buffer),
//  dispatches the inner object's vtable slot 3 (thiscall -- the inner
//  object as this, the {out, 0} byref as arg_2 and 1 as arg_3) and returns
//  (result == 0).  The vt[3] slot is a [remaining stub]: the object's vtable
//  is a fake hardcoded address (0x1BF79AC) rather than the real CBasicStream
//  vtable, so the deep chain (CBasicStreamRead sub_18A64F0 -- the block copy --
//  CBasicStreamRefillPayload sub_18A62D0 / the StreamCopyFns table) is not
//  reached -- the dispatch is inert (result = 0).  [NOT byte-identical] the indirect vt[3] call (FF D0) and the
//  __stdcall retn 8.
static int SlotDispatchCodec(DWORD *object, BYTE *out)
{
    (void)out;
    //  [object + 0] is the inner object (the vt[3] this) -- inert dispatch
    //  (see the header), kept as a (void) placeholder.
    DWORD v3 = *(DWORD *)object;
    (void)v3;
    //  the vt[3] slot dispatch -- [remaining stub]: inert (see the header)
    int result = 0;
    return result == 0;
}


//  FlagByteRecheck  (sub_4C71E0, 0x4C71E0 - 0x4C721C)  -- the flag-byte
//  re-check helper: when the flag byte at [object + 4] is non-zero,
//  re-checks it via SlotDispatchCodec (the vt[3] slot [remaining stub]) and
//  stores the bool result at [object + 4].  thiscall + retn 4: the object
//  in ECX, the out-byte on the stack; the return value (the object pointer)
//  is discarded by the callers.  [NOT byte-identical] the E8 call to
//  SlotDispatchCodec and the __security_cookie prologue.
static DWORD *FlagByteRecheck(DWORD *object, BYTE *out)
{
    if (*(BYTE *)((char *)object + 4) != 0)
        *(BYTE *)((char *)object + 4) = (BYTE)SlotDispatchCodec(object, out);
    return object;
}


//  SlotOutBufferWordMutate  (sub_727AC0, 0x727AC0 - 0x727B59)  -- the +0x58
//  word-mutation step: when the flag byte at [object + 4] is non-zero,
//  re-checks it via ObjectFlagCodec (the vt[3] slot [remaining stub]);
//  stores the codec's out-buffer (v5) into the buffer's word 0; applies
//  the three staged word-mutations of the buffer's word 1 -- each stage
//  re-checks the flag byte via FlagByteRecheck (the SlotDispatchCodec vt[3]
//  slot [remaining stub]) and XORs the staged mask ((1x, 4x and 16x of the
//  byte with the 3 / 0xC / 0x10 masks)); returns the flag byte at
//  [object + 4].  thiscall + retn 4: the out-buffer (the hash/count pair
//  from VectHashNone) in ECX, the reload object as the stack arg.
//  [NOT byte-identical] the E8 calls to ObjectFlagCodec / FlagByteRecheck
//  and the __security_cookie prologue.
static int SlotOutBufferWordMutate(BYTE *buffer, DWORD *object)
{
    int v5 = 0;
    BYTE v4 = 0;   // the out-byte the vt[3] slot writes (inert in this build -- untouched)

    if (*(BYTE *)((char *)object + 4) != 0)
        *(BYTE *)((char *)object + 4) = (BYTE)ObjectFlagCodec(object, &v5);

    //  the buffer's word 0 -- the codec's out-buffer
    *(DWORD *)buffer = (DWORD)v5;

    //  the three staged word-mutations of the buffer's word 1
    //  stage 1 -- the mask 3 (the 1x staged byte)
    FlagByteRecheck(object, &v4);
    *(DWORD *)(buffer + 4) ^= (*(DWORD *)(buffer + 4) ^ (DWORD)v4) & 3u;

    //  stage 2 -- the mask 0xC (the 4x staged byte)
    FlagByteRecheck(object, &v4);
    *(DWORD *)(buffer + 4) ^= (*(DWORD *)(buffer + 4) ^ (DWORD)(4u * v4)) & 0xCu;

    //  stage 3 -- the mask 0x10 (the 16x staged byte)
    FlagByteRecheck(object, &v4);
    *(DWORD *)(buffer + 4) ^= (*(DWORD *)(buffer + 4) ^ (DWORD)(16u * v4)) & 0x10u;

    return *(BYTE *)((char *)object + 4);
}


//  SyncNameBufferSlotMemberReplay  (sub_72B9A0, 0x72B9A0 - 0x72BA90)  -- the
//  +0x58 member sync (a1 = the object as the stack arg, a2 = the container's
//  +0x58 slot on the stack, stdcall).  The preamble checks the count/capacity
//  pair (block[4] <= block[5] -- the original checks it twice, once per
//  invalid-parameter guard; merged into one); the +0x58 vector replay
//  (SlotVectorReplay -- implemented) writes out[0] = the head pointer (block[1])
//  and out[1] = the current slot address (block[4]); when the flag byte at
//  [object + 4] is non-zero, it is re-checked via ObjectFlagCodec (the
//  object-flag codec -- [remaining stub]) -- out[1] is the insert count.  When
//  the count is non-zero, the loop runs: the count is decremented, the flag
//  byte is re-checked (the same ObjectFlagCodec -- the vt[3] slot [remaining]),
//  the hash is computed via VectHashNone (0x7285F0 -- [implemented]), the flag
//  byte is re-checked via SlotOutBufferWordMutate (the word-mutation step --
//  [implemented]) and the key is written through FindOrInsertNameBufferSlot
//  (0x72B400 -- [implemented]) before the count hits zero.  The loop is
//  dormant in this build (the container's +0x58 slot is not populated by
//  InitBankContainer -- block[4] == block[5] == 0, so the `v2 == 0` gate
//  skips it), matching the SyncSubNodeMemberReplay / SyncNameMapMemberReplay
//  precedent.  [NOT byte-identical] placement-dependent (the E8 calls to
//  VectHashNone / FindOrInsertNameBufferSlot + the __security_cookie prologue).
//  Returns the final flag byte at [object + 4].
static int SyncNameBufferSlotMemberReplay(DWORD *object, const void *containerMember)
{
    char *obj = (char *)object;                 // the reload object (arg_0)
    DWORD *block = (DWORD *)containerMember;    // the container's +0x58 slot (arg_4)
    DWORD out[2];                               // out-buffer: out[0] = the base pointer, out[1] = the count
    out[0] = 0;
    out[1] = 0;

    //  The preamble: the count/capacity pair check (the original checks the
    //  same pair twice -- once per invalid-parameter guard; merged into one).
    if ((unsigned int)block[4] > (unsigned int)block[5])
        F3InvalidParam();

    //  SlotVectorReplay -- the +0x58 vector replay: the original writes
    //  out[0] = this[0] (the head pointer, block[1]) and out[1] = the current
    //  slot address (block[4]), then -- when the current address differs from
    //  the end address -- rewrites the block's word[5] with the replay's end
    //  pointer (the 12-byte slot-table memmove via SlotTableMemmove).
    out[0] = block[1];                          // out[0] = the head pointer (block[1])
    SlotVectorReplay(block + 1, out, block[1], block[4], block[1], block[5]);

    //  The flag-byte re-check (ObjectFlagCodec -- the vt[3] slot [remaining stub]).
    if (*(BYTE *)(obj + 4) != 0)
        *(BYTE *)(obj + 4) = (BYTE)ObjectFlagCodec(object, (int *)out);

    //  The loop variables: out[1] = the current slot address (0 in this
    //  build -- the container's +0x58 slot is not populated by
    //  InitBankContainer).
    int v2 = (int)out[1];
    if (v2 == 0)
        return *(BYTE *)(obj + 4);

    //  The insert loop -- dormant in this build (out[1] is 0), so the gate
    //  above guarantees this body never runs.  The body below is the
    //  original loop for shape parity: the count is decremented, the flag
    //  byte is re-checked via ObjectFlagCodec (the same object-flag codec --
    //  [remaining stub]), the hash is computed via VectHashNone
    //  ([implemented]), the flag byte is re-checked via SlotOutBufferWordMutate
    //  ([implemented]) and the key is written through
    //  FindOrInsertNameBufferSlot ([implemented]) before the count hits zero.
    DWORD v9[2];
    v9[0] = (DWORD)v2;                          // [0] = the count
    v9[1] = (DWORD)block;                       // [1] = the block pointer
    for (;;)
    {
        --v2;
        if (*(BYTE *)(obj + 4) != 0)
            *(BYTE *)(obj + 4) = (BYTE)ObjectFlagCodec(object, (int *)&v2);
        VectHashNone(&out[0]);                  // the hash over the out-buffer (clobbers out[0]/out[1])
        if (*(BYTE *)(obj + 4) != 0)
            *(BYTE *)(obj + 4) = (BYTE)SlotOutBufferWordMutate((BYTE *)out, object);
        v9[0] = (DWORD)v2;                      // the count (the key buffer)
        DWORD *v6 = FindOrInsertNameBufferSlot((DWORD *)block, v9);
        if (v6 != 0)
        {
            v6[0] = out[0];                     // the hash (the key)
            v6[1] = out[1];                     // the masked second word
        }
        if (v2 == 0)
            break;
    }

    return *(BYTE *)(obj + 4);
}


//  SyncSubNodeMemberReplay  (sub_72D9C0, 0x72D9C0 - 0x72DAB4)  -- the +0x74
//  (SubNode) member sync (a1 = the object as the stack arg, a2 = the
//  container's +0x74 slot on the stack, stdcall).  The preamble frees the
//  whole tree (SubNodeFreeSubtree over the sentinel's parent = the root),
//  self-loops the sentinel (parent / left / right = the sentinel) and zeroes
//  the count (the same shape as the SubNodeEraseRange fast path).  When the
//  flag byte at [object + 4] is non-zero, it is re-checked via ObjectFlagCodec (the
//  object-flag codec -- [remaining stub]); the buffer's first dword (v3) is
//  the insert count.  When the count is non-zero, the loop runs: the count is
//  decremented, the decode step runs (DecodeSubNodeFlagBuffer -- [implemented]) and the
//  out-iterator is advanced (SubNodeInsertHinted -- [implemented], the exported
//  sub_72D520 from engine/subnode.cpp, + SubNodeIterNext) before the count hits
//  zero.  The loop is dormant in this build (the insert count is 0 while
//  ObjectFlagCodec is a [remaining stub], so the `v3 == 0` gate skips it),
//  matching the SyncNameMapMemberReplay precedent.
//  [NOT byte-identical] placement-dependent (the E8 calls to SubNodeFreeSubtree
//  / SubNodeIterNext + the __security_cookie prologue).  Returns the final
//  flag byte at [object + 4].
static int SyncSubNodeMemberReplay(DWORD *object, const void *containerMember)
{
    char *obj = (char *)object;                      // the reload object (arg_0)
    DWORD *tree = (DWORD *)containerMember;           // the container's +0x74 slot
    char *sentinel = (char *)tree[6];                 // the sentinel node (tree + 0x18)
    DWORD v18[2];                                     // the flag-byte out buffer (BYREF)
    v18[0] = 0;
    v18[1] = 0;

    //  The preamble: free the whole tree (the sentinel's parent = the root),
    //  then self-loop the sentinel and zero the count.
    SubNodeFreeSubtree((void *)tree, *(void **)(sentinel + 4));
    *(void **)(sentinel + 4) = (void *)sentinel;      // sentinel.parent = sentinel
    *(DWORD *)(tree + 7) = 0;                         // count = 0 (tree + 0x1C)
    *(void **)(sentinel) = (void *)sentinel;          // sentinel.left = sentinel
    *(void **)(sentinel + 8) = (void *)sentinel;      // sentinel.right = sentinel

    //  The flag-byte re-check (ObjectFlagCodec -- the vt[3] slot [remaining stub]).
    if (*(BYTE *)(obj + 4) != 0)
        *(BYTE *)(obj + 4) = (BYTE)ObjectFlagCodec(object, (int *)v18);

    //  The loop variables: v3 = the insert count from the flag-byte buffer,
    //  v5 = the head word (tree + 0x00), v6 = the current node (starts at the
    //  sentinel).
    int v3 = (int)v18[0];                            // the insert count (0 with the stub leaves)
    if (v3 == 0)
        return *(BYTE *)(obj + 4);

    //  The insert loop -- dormant in this build: the insert count is 0
    //  while ObjectFlagCodec is a [remaining stub], so the `v3 == 0` gate
    //  above guarantees this body never runs.  The body below is the
    //  original loop for shape parity; the real out-iterator advance would
    //  run SubNodeIterNext over an empty tree (F3InvalidParam) had it
    //  executed, which is why it stays gated off.  The decode step is
    //  [implemented] and the insert step is [implemented] (the exported
    //  SubNodeInsertHinted, sub_72D520), matching the
    //  SyncNameMapMemberReplay precedent.
    int v5 = (int)tree[0];                           // the head word (tree + 0x00)
    int v6 = (int)(void *)sentinel;                  // the current node (starts at the sentinel)
    for (;;)
    {
        --v3;
        DWORD v11[7];                 // the decode buffer (BYREF) -- 7 dwords
        //  The decode step (DecodeSubNodeFlagBuffer -- [implemented]) writes the
        //  buffer and returns it (the same buffer).
        DWORD *v7 = DecodeSubNodeFlagBuffer(object, v11);
        //  The insert step (SubNodeInsertHinted -- [implemented], sub_72D520)
        //  writes the out-iterator {tag, node} into the out buffer (v18, the
        //  original's arg_1) and returns it; the value is the decode buffer
        //  ({key = 0, the payload vector block}).
        DWORD *out = (DWORD *)SubNodeInsertHinted(tree, v18, (void *)v5, (void *)v6, (void *)v7);
        DWORD it[2];
        it[0] = out[0];
        it[1] = out[1];
        SubNodeIterNext(it);
        //  The original's two bare LHFree() calls after the iterator advance
        //  are dead code: the flag buffer's +16/+20 slots are zeroed by
        //  DecodeSubNodeFlagBuffer every iteration, so neither branch is taken (no heap
        //  pointer is ever freed).
        if (v3 == 0)
            break;
        v6 = (int)(void *)it[1];                     // the current node (the next in-order)
        v5 = (int)(void *)it[0];                     // the tag
    }

    return *(BYTE *)(obj + 4);
}


//  SyncNameMapMemberReplay  (sub_72BA90, 0x72BA90 - 0x72BBB3)  -- the +0x94
//  (NameMap) member sync (a1 = the object as the stack arg, a2 = the
//  container's +0x94 slot on the stack, stdcall).  The preamble frees the
//  whole tree (NameMapFreeSubtree over the sentinel's parent = the root),
//  self-loops the sentinel (parent / left / right = the sentinel) and zeroes
//  the count (the same shape as the NameMapEraseRange fast path).  When the
//  flag byte at [object + 4] is nonzero, it is re-checked via ObjectFlagCodec (the
//  object-flag codec -- [remaining stub]); the buffer's first dword (v6) is
//  the insert count.  When the count is nonzero, the loop runs: the flag byte
//  is re-read, the count decremented, and the decode / payload steps run
//  (sub_724C40 (ContainerDecodeCodec) / sub_7282F0 (PayloadSync) -- implemented-with-stubs) before the out-iterator is
//  advanced and (never in this build, the count is 0 with the stub leaves)
//  the heap buffer is freed.  The insert step itself (NameMapInsertHinted,
//  sub_5AA950) is implemented in engine/namemap.cpp, but the flag-byte count
//  stays 0 with the stub decode leaves, so the loop is dormant, matching the
//  SyncNameMapCollection / SyncSubNodeMemberReplay precedent.
//  [NOT byte-identical] placement-dependent
//  (the E8 calls to NameMapFreeSubtree / NameMapIterNext + the __security_cookie
//  prologue).  Returns the final flag byte at [object + 4].
static int SyncNameMapMemberReplay(DWORD *object, const void *containerMember)
{
    char *obj = (char *)object;                      // the reload object (arg_0)
    DWORD *tree = (DWORD *)containerMember;           // the container's +0x94 slot
    char *sentinel = (char *)tree[6];                 // the sentinel node (tree + 0x18)
    DWORD v22[2];                                     // the out-iterator buffer (BYREF)
    v22[0] = 0;
    v22[1] = 0;

    //  The preamble: free the whole tree (the sentinel's parent = the root),
    //  then self-loop the sentinel and zero the count.
    NameMapFreeSubtree((void *)tree, *(void **)(sentinel + 4));
    *(void **)(sentinel + 4) = (void *)sentinel;      // sentinel.parent = sentinel
    *(DWORD *)(tree + 7) = 0;                         // count = 0 (tree + 0x1C)
    *(void **)(sentinel) = (void *)sentinel;          // sentinel.left = sentinel
    *(void **)(sentinel + 8) = (void *)sentinel;      // sentinel.right = sentinel

    //  The flag-byte re-check (ObjectFlagCodec -- the vt[3] slot [remaining stub]).
    if (*(BYTE *)(obj + 4) != 0)
        *(BYTE *)(obj + 4) = (BYTE)ObjectFlagCodec(object, (int *)v22);

    //  The loop variables: v5 = sentinel, v7 = the head word (tree + 0x00),
    //  v6 = the insert count from the flag-byte buffer.
    int v6 = (int)v22[0];                            // the insert count (0 with the stub leaves)
    if (v6 == 0)
        return *(BYTE *)(obj + 4);

    //  The insert loop -- dormant in this build: the flag-byte count is 0
    //  with the stub decode leaves, so the `v6 == 0` gate above guarantees
    //  this body never runs.  The body below is the original loop for shape
    //  parity; the real out-iterator advance would run NameMapIterNext over
    //  an empty tree (F3InvalidParam) had it executed, which is why it stays
    //  gated off.  The insert step (NameMapInsertHinted) is implemented, but
    //  the decode / payload steps are still [remaining stubs], matching the
    //  SyncNameMapCollection / SyncSubNodeMemberReplay precedent.
    DWORD v5 = (DWORD)(void *)sentinel;
    DWORD v7 = tree[0];
    for (;;)
    {
        int v8 = *(BYTE *)(obj + 4);
        v6--;
        //  the payload container (the +0x94 member's payload slot) -- the
        //  second argument to PayloadSync in the original (an uninitialized
        //  stack slot in this build); initialized as an empty SSO string.
        F3WString payloadContainer;
        payloadContainer.d0 = 0;
        payloadContainer.u.buf[0] = 0;
        payloadContainer.len = 0;
        payloadContainer.cap = 7;
        payloadContainer.e1 = payloadContainer.e2 = 0;
        int v14 = 0;
        if (v8 != 0)
        {
            int v9 = ContainerDecodeCodec(object, &v14);
            *(BYTE *)(obj + 4) = (BYTE)v9;
            if (v9 != 0)
                *(BYTE *)(obj + 4) = (BYTE)PayloadSync(object, (DWORD *)&payloadContainer);
        }
        DWORD *out = (DWORD *)NameMapInsertHinted(tree, v22, (void *)v7,
                                                  (void *)v5, &v14);
        DWORD it[2];
        it[0] = out[0];
        it[1] = out[1];
        NameMapIterNext(it);
        //  The original's `if (v18 >= 8) LHFree(v16)` is dead code: v18 is
        //  assigned 7 at the top of every iteration and never incremented,
        //  so the branch is never taken (no heap pointer is ever freed).
        if (v6 == 0)
            break;
        v5 = it[1];
        v7 = it[0];
    }

    return *(BYTE *)(obj + 4);
}


//  SyncReloadedEntryObject  (sub_721840, 0x721840 - 0x7218E1)  -- the
//  critical-section-guarded member sync over the just-reloaded container:
//  CsGuardAcquire on container + 0xB4, then the +0x1C / +0x58 / +0x74 /
//  +0x94 member chain (SyncStringMemberReplay / SyncNameBufferSlotMemberReplay /
//  SyncSubNodeMemberReplay / SyncNameMapMemberReplay -- the +0x1C member is
//  implemented-with-stubs; the +0x58 / +0x74 / +0x94 members are
//  implemented-with-stubs), each returning a byte stored back at [v6+4] and
//  stopping the chain on zero.
//  Returns the final byte at [v6+4].
//  The original is thiscall (the container in ECX, the out pointer on the
//  stack).  [NOT byte-identical] placement-dependent (the E8 calls to the
//  member-sync leaves + CsGuardAcquire / CsGuardRelease).
static char SyncReloadedEntryObject(void *container, DWORD *object, BYTE *flag)
{
    F3CsGuard guard;
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)((char *)container + 0xB4), 0);
    if (*flag != 0)
    {
        //  sub_72CE80 -- the +0x1C (string) member sync -- [implemented-with-stubs]
        *flag = (BYTE)SyncStringMemberReplay(object, (const char *)container + 0x1C);
        if (*flag != 0)
        {
            //  sub_72B9A0 -- the +0x58 member sync -- [implemented-with-stubs]
            *flag = (BYTE)SyncNameBufferSlotMemberReplay(object, (const char *)container + 0x58);
            if (*flag != 0)
            {
                //  sub_72D9C0 -- the +0x74 (SubNode) member sync -- [implemented-with-stubs]
                *flag = (BYTE)SyncSubNodeMemberReplay(object, (const char *)container + 0x74);
                if (*flag != 0)
                {
                    //  sub_72BA90 -- the +0x94 (NameMap) member sync -- [implemented-with-stubs]
                    *flag = (BYTE)SyncNameMapMemberReplay(object, (const char *)container + 0x94);
                }
            }
        }
    }
    CsGuardRelease(&guard);
    return (char)*flag;
}


//  ReloadBankContainerEntry  (0x721F60 - 0x72202A)  -- the "reload the
//  container over the reloaded entry" step: takes the freshly-built bank
//  container (this, ECX) and the reloaded entry (the stack arg), dispatches
//  the entry's vtable slot 7 (thiscall), runs the reload chain
//  (sub_18A6660 -- LHAlloc(72) + the 72-byte object build + the reloaded
//  object's vt[1] AddRef), then -- when it produced a reloaded object --
//  dispatches its slot 1 (AddRef), sets the flag byte at [v8+4] (= 1), runs
//  the self-wrapper (sub_4C7540 -- the 4-byte wrapper block + the 24-byte
//  self-ref block init), runs the SEH-guarded member sync
//  (SyncReloadedEntryObject -- the +0x1C member [implemented-with-stubs], the
//  +0x58 / +0x74 / +0x94 members [implemented-with-stubs]) and the self-ref collection
//  iteration (sub_4C8020 -- the release chain), releases the entry (slot 2)
//  and the reloaded object (slot 2), and returns the member-sync result byte.
//  The original is thiscall + retn 4 (the container in ECX, the entry as
//  the stack arg, callee-cleanup retn 4).  [NOT byte-identical]
//  placement-dependent (the E8 calls + the __security_cookie prologue).
static char ReloadBankContainerEntry(void *container, int entry)
{
    if (entry == 0)
        return 0;

    //  the entry's vtable slot 7 (thiscall) -- the entry's int dispatch
    DWORD v2 = (DWORD)((int(__thiscall *)(void *))F3_VT((void *)entry)[7])((void *)entry);

    //  the reload chain (sub_18A6660) -- entry != 0 -> LHAlloc(72) -> the
    //  72-byte object build (BuildReloadedObject) -> the reloaded object's
    //  vt[1] dispatch (the second vt[1] below is the caller's dispatch).
    DWORD v7 = 0;
    if (entry != 0)
    {
        void *buffer = LHAlloc(72);
        if (buffer != 0)
        {
            v7 = (DWORD)BuildReloadedObject((char *)buffer, (void *)entry, v2);
            if (v7 != 0)
                ((void (WINAPI *)(void *))F3_VT((void *)v7)[1])((void *)v7);   // the reloaded object's vt[1]
        }
    }

    if (v7 == 0)
        return 0;

    DWORD v8 = v7;

    //  the reloaded object's vt[1] -- the caller's AddRef dispatch
    ((void (WINAPI *)(void *))F3_VT((void *)v7)[1])((void *)v7);

    //  the 32-byte self-ref block: the +0x00 word is the wrapper block, the
    //  +0x18 word is the 24-byte self-ref block, the +0x1C word is cleared.
    //  The flag byte read by the member sync (byte at [v8+4] in the
    //  original) and the second flag byte (dead) are both stored as 1.
    DWORD block[8];
    memset(block, 0, sizeof(block));
    BYTE flagV9 = 1;      // the flag byte read by the member sync
    SelfWrapperInit(block);   //  sub_4C7540 -- the wrapper + the 24-byte init
    BYTE flagV10 = 1;     // the second flag byte (dead in the original)

    //  the critical-section-guarded member sync (sub_721840) -- the flag
    //  byte at [v8+4] (flagV9) is stored before the sync
    char v5 = SyncReloadedEntryObject(container, (DWORD *)&v8, &flagV9);

    //  sub_4C8020 (SelfRefCollectionIterate) -- the self-ref collection
    //  iteration over the 32-byte self-ref block: validate the wrapper,
    //  collapse the self-referencing walk, run the release chain (the free
    //  of the self-ref block + the wrapper block)
    SelfRefCollectionIterate(block);

    //  the reloaded object (v8 = v7) -- the vt[2] release dispatch
    if (v8 != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)v8)[2])((void *)v8);
    //  the reloaded object (v7) -- the vt[2] release dispatch
    if (v7 != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)v7)[2])((void *)v7);
    (void)flagV10;
    return v5;
}

//  sub_728270  (0x728270 - 0x7282E1)  -- the cursor bootstrap for the +0x1C
//  string-collection deep replay.  Takes the 8-word cursor array v39 (the
//  self-ref tag block + the 24-byte cursor block) as the this arg.  Allocates
//  the 4-byte self tag block (the block's content = &v39) into v39[0] and the
//  24-byte cursor block (words 0/1/2 = the cursor, byte 20 = 1, byte 21 = 1)
//  into v39[6]; writes v39[7] = 0.  The two stack args (a2/a3) are unused (the
//  original's spill slots).  [NOT byte-identical] placement-dependent (the
//  LHAlloc calls).
static DWORD *CursorBootstrap(DWORD *v39)
{
    DWORD *selfBlock = (DWORD *)LHAlloc(4);
    if (selfBlock != 0)
        *selfBlock = (DWORD)(void *)v39;

    v39[0] = (DWORD)selfBlock;

    DWORD *cursor = (DWORD *)LHAlloc(24);
    if (cursor != 0)
    {
        //  words 0/1/2 = the cursor (self-reference), byte 20 = 1, byte 21 = 1
        *cursor = (DWORD)(void *)cursor;
        *(DWORD *)(cursor + 4) = (DWORD)(void *)cursor;
        *(DWORD *)(cursor + 8) = (DWORD)(void *)cursor;
        ((BYTE *)cursor)[20] = 1;
        ((BYTE *)cursor)[21] = 1;
    }

    v39[6] = (DWORD)cursor;
    v39[7] = 0;
    return v39;
}

//  CursorTreeInsertHinted -- forward declaration (the deep out-iterator
//  advance, sub_72AD70; defined just after OutIteratorAdvance).
static void *CursorTreeInsertHinted(void *obj, void *out, void *tag,
                                    void *node, void *value);

//  OutIteratorAdvance  (sub_72B820, 0x72B820 - 0x72B8E0)  -- the out-iterator
//  slot advance for the +0x1C string-collection deep replay.  Outer structure
//  faithful: the cursor-chain walk (the byte-21 re-check -- dead in this build
//  since CursorBootstrap writes byte 21 = 1), the self-ref tag-block validation
//  + the invalid-parameter guard, the deep out-iterator advance (CursorTree-
//  InsertHinted, sub_72AD70 -- the cursor insert/link walk over CursorTree-
//  InsertNode / CursorTreeIterPrev / CursorSentinelWalk / CursorTreeIterEqual /
//  CursorTreeInsertKeyValue -- all implemented), the
//  post-advance cursor validation + the invalid-parameter guard, and the
//  return of the out-slot address (v7 + 4).  The original is thiscall (the
//  cursor array in ECX, the out byref as the stack arg, retn 4) with a
//  __security_cookie prologue.  [NOT byte-identical] placement-dependent (the
//  E8 calls + the __security_cookie prologue).
static int *OutIteratorAdvance(DWORD *obj, int *a2)
{
    DWORD *v2 = (DWORD *)a2;
    int *v4 = (int *)obj[6];                     // the 24-byte cursor block
    int *v5 = (int *)v4[1];                       // cursor word 1 (= the cursor)
    int v6 = *((BYTE *)v5 + 21) == 0;              // the byte-21 check
    int *v7 = v4;
    DWORD *v8;
    DWORD *v9;
    int *v13 = (int *)obj[6];
    DWORD v11[2];
    DWORD v12o[2];                                // the {tag, node} out iterator

    v11[0] = (DWORD)a2;                           // the byref

    if (v6)
    {
        do
        {
            if ((unsigned int)v5[3] >= (unsigned int)*a2)
            {
                v7 = v5;
                v5 = (int *)*v5;
            }
            else
            {
                v5 = (int *)v5[2];
            }
        } while (*((BYTE *)v5 + 21) == 0);
    }

    v8 = (DWORD *)obj[0];                        // the self-ref tag block

    if (v8 == 0)
    {
        F3InvalidParam();
        v2 = (DWORD *)v11[0];
    }

    if (v7 == v13 || (unsigned int)(*v2) < (unsigned int)v7[3])
    {
        v11[0] = *v2;
        v11[1] = 0;
        v9 = (DWORD *)CursorTreeInsertHinted(obj, v12o, v8, v7, v11);
        v8 = (DWORD *)v9[0];
        v7 = (int *)v9[1];
    }

    if (v8 != 0)
        v8 = (DWORD *)*v8;
    else
        F3InvalidParam();

    if (v7 == (int *)v8[6])
        F3InvalidParam();

    return v7 + 4;
}

// ============================================================
//  The cursor-tree insert family (sub_724290 / sub_7223C0 /
//  sub_728EE0 / sub_72A190 / sub_72AD70) -- the second compilation of
//  the MSVC _Rb_tree insert / iterate primitives, the twins of the
//  engine/namemap.cpp name-map cluster (NameMapIterPrev / NameMap-
//  IterEqual / NameMapInsertNode / NameMapInsertKeyValue /
//  NameMapInsertHinted) over the same 24-byte cursor node
//  ({left +0, parent +4, right +8, key +0xC, object +0x10, color +0x14,
//  sentinel flag +0x15}) and the {head +0, sentinel +0x18, count +0x1C}
//  tree object documented at the top of engine/banktree.cpp.  Every
//  function carries its original IDA address and a `[NOT byte-identical]`
//  note (the E8 relative calls + the __security_cookie prologue rule out
//  a naked-asm match).
// ============================================================

//  Forward declarations for the cursor-tree helpers defined further down
//  this file (CursorSentinelWalk at 0x724320, CursorTreeRotateLeft at
//  0x724170, CursorTreeRotateRight at 0x722A50).
static void CursorSentinelWalk(DWORD *pair);
static void CursorTreeRotateLeft(char *obj, char *x);
static void CursorTreeRotateRight(char *obj, char *x);

//  CursorTreeIterPrev  (sub_724290, 0x724290 - 0x724319)  -- the cursor-tree
//  in-order predecessor for a {tag, node} iterator.
//  [NOT byte-identical] placement-dependent (the E8 call to
//  __invalid_parameter_noinfo).
//
//  void CursorTreeIterPrev(void *iter)  -- thiscall + retn in the original
//  (the iterator pair in ECX).
//
//  The NameMapIterPrev (0x5AC7C0) twin over the cursor node (the sentinel
//  flag at +0x15): the rightmost node of the node's left subtree when that
//  subtree exists, otherwise the ancestor chain top for which the node sits
//  in a left subtree (climbing while the current node is its parent's left
//  child); decrementing the sentinel (the end iterator) yields the tree's
//  rightmost node.  F3InvalidParam fires on a null tag and on a sentinel
//  result of the sentinel-decrement path.
static void CursorTreeIterPrev(void *iter)
{
    char *it = (char *)iter;
    if (*(void **)it == 0)
        F3InvalidParam();
    char *node = *(char **)(it + 4);

    if (*(BYTE *)(node + 0x15) != 0)              // the sentinel: --end()
    {
        node = *(char **)(node + 8);              // the rightmost
        *(void **)(it + 4) = node;
        if (*(BYTE *)(node + 0x15) != 0)
            F3InvalidParam();
        return;
    }

    char *left = *(char **)node;
    if (*(BYTE *)(left + 0x15) == 0)              // a real left subtree
    {
        char *cur = left;
        for (;;)
        {
            char *right = *(char **)(cur + 8);
            if (*(BYTE *)(right + 0x15) != 0)     // the rightmost
                break;
            cur = right;
        }
        *(void **)(it + 4) = cur;
        return;
    }

    //  No left subtree: climb the ancestor chain.
    char *anc = *(char **)(node + 4);
    if (*(BYTE *)(anc + 0x15) == 0)
    {
        for (;;)
        {
            if (*(void **)(it + 4) != *(void **)anc)    // not a left child
                break;
            *(void **)(it + 4) = anc;
            anc = *(char **)(anc + 4);
            if (*(BYTE *)(anc + 0x15) != 0)             // the sentinel
                break;
        }
    }
    if (*(BYTE *)(*(char **)(it + 4) + 0x15) != 0)
        F3InvalidParam();
    *(void **)(it + 4) = anc;
}

//  CursorTreeIterEqual  (sub_7223C0, 0x7223C0 - 0x7223E9)  -- the cursor-tree
//  iterator comparison.
//  [NOT byte-identical] placement-dependent (the E8 call to
//  __invalid_parameter_noinfo).
//
//  int CursorTreeIterEqual(void *a, void *b)  -- thiscall + retn 4 in the
//  original (iterator `a` in ECX, iterator `b` on the stack).
//
//  The NameMapIterEqual (0x5AAD40) twin: both tags must be non-null and
//  equal (F3InvalidParam otherwise); the result is whether the two node
//  words match.
static int CursorTreeIterEqual(void *a, void *b)
{
    if (*(void **)a == 0 || *(void **)a != *(void **)b)
        F3InvalidParam();
    return *(void **)((char *)a + 4) == *(void **)((char *)b + 4) ? 1 : 0;
}

//  CursorTreeInsertNode  (sub_728EE0, 0x728EE0 - 0x729129)  -- the cursor-tree
//  node insert + red-black rebalance.
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc /
//  CursorTreeRotateLeft / CursorTreeRotateRight + the __security_cookie
//  prologue; the original also inlines the right-side grandparent rotation
//  while calling the rotate helper for the left side).
//
//  void *CursorTreeInsertNode(void *obj, void *out, int leftHint,
//                             void *parent, void *value)
//  -- thiscall + `retn 0x10` in the original (the tree object in ECX, four
//  stack args), declared object-first per the project convention.
//
//  The NameMapInsertNode (0x5AB750) twin over the cursor node.  Refuses the
//  insert with std::length_error("map/set<T> too long") when the count
//  reaches 0x7FFFFFE (the original builds a stdext::length_error through the
//  CRT source-string builder + the global STL report handler and std::_Throw;
//  the reachable path never trips it, so the plain throw is equivalent).
//  Otherwise: allocate the 24-byte node through LHAlloc, fill it red with
//  the sentinel as both the left and right child and `parent` as its parent,
//  copy the {key, object} value pair, bump the count, then link it -- as the
//  root / leftmost / rightmost when `parent` is the sentinel, else as
//  `parent`'s left child when `leftHint` is nonzero or right child otherwise
//  (keeping the sentinel's leftmost / rightmost words in sync).  Then the
//  MSVC insert fixup: while the current node's parent is red, an all-red
//  uncle case recolors and climbs to the grandparent, otherwise the near
//  nephew is rotated into line and the grandparent rotated, and finally the
//  root (the sentinel's parent) is recolored black.  Writes the {head, node}
//  iterator into `out` and returns it.
static void *CursorTreeInsertNode(void *obj, void *out, int leftHint,
                                  void *parent, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    char *par  = (char *)parent;

    if (*(DWORD *)(m + 0x1C) >= 0x7FFFFFEu)
        throw std::length_error("map/set<T> too long");

    char *node = (char *)LHAlloc(24);
    if (node != 0)
    {
        *(void **)node          = sent;                       // left
        *(void **)(node + 4)    = par;                        // parent
        *(void **)(node + 8)    = sent;                       // right
        *(DWORD *)(node + 0xC)  = *(DWORD *)value;            // key
        *(DWORD *)(node + 0x10) = *(DWORD *)((char *)value + 4);   // object
        *(BYTE *)(node + 0x14)  = 0;                          // red
        *(BYTE *)(node + 0x15)  = 0;                          // a real node
    }

    *(DWORD *)(m + 0x1C) = *(DWORD *)(m + 0x1C) + 1;    // ++count

    if (par == sent)
    {
        *(void **)(sent + 4) = node;                    // the new root
        *(void **)sent      = node;                     // the new leftmost
        *(void **)(sent + 8) = node;                    // the new rightmost
    }
    else if (leftHint != 0)
    {
        *(void **)par = node;                           // parent->left
        if (par == *(void **)sent)
            *(void **)sent = node;                      // the new leftmost
    }
    else
    {
        *(void **)(par + 8) = node;                     // parent->right
        if (par == *(void **)(sent + 8))
            *(void **)(sent + 8) = node;                // the new rightmost
    }

    //  The MSVC red-black insert fixup.
    char *X = node;
    while (*(BYTE *)(*(char **)(X + 4) + 0x14) == 0)    // the parent is red
    {
        char *p  = *(char **)(X + 4);                   // the parent
        char *gp = *(char **)(p + 4);                   // the grandparent
        int isLeft = (*(void **)gp == p) ? 1 : 0;
        char *uncle = isLeft ? *(char **)(gp + 8) : *(char **)gp;

        if (*(BYTE *)(uncle + 0x14) == 0)               // the uncle is red
        {
            *(BYTE *)(uncle + 0x14) = 1;                // black
            *(BYTE *)(gp + 0x14)    = 0;                // the grandparent red
            X = gp;                                     // climb and repeat
            continue;
        }
        if (isLeft)
        {
            if (X == *(void **)(p + 8))                 // an inner nephew
            {
                X = p;
                CursorTreeRotateLeft((char *)obj, X);
            }
            p  = *(char **)(X + 4);
            gp = *(char **)(p + 4);
            *(BYTE *)(p  + 0x14) = 1;                   // the parent black
            *(BYTE *)(gp + 0x14) = 0;                   // the grandparent red
            CursorTreeRotateRight((char *)obj, gp);
        }
        else
        {
            if (X == *(void **)p)                       // an inner nephew
            {
                X = p;
                CursorTreeRotateRight((char *)obj, X);
            }
            p  = *(char **)(X + 4);
            gp = *(char **)(p + 4);
            *(BYTE *)(p  + 0x14) = 1;
            *(BYTE *)(gp + 0x14) = 0;
            CursorTreeRotateLeft((char *)obj, gp);
        }
    }
    *(BYTE *)(*(char **)(*(char **)(m + 0x18) + 4) + 0x14) = 1;   // the root is black

    *(void **)((char *)out + 4) = node;
    *(void **)(out) = *(void **)m;
    return out;
}

//  CursorTreeInsertKeyValue  (sub_72A190, 0x72A190 - 0x72A280)  -- the
//  cursor-tree full find-or-insert (the MSVC debug lower-bound descent).
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  CursorTreeInsertNode / CursorTreeIterPrev + the __security_cookie
//  prologue).
//
//  void *CursorTreeInsertKeyValue(void *obj, void *out, void *value)
//  -- thiscall + `retn 8` in the original (the tree object in ECX, the out
//  pair and the value on the stack), declared object-first.
//
//  The NameMapInsertKeyValue (0x5AB4F0) twin.  `out` is the 12-byte
//  {iterator, inserted} pair.  Descends from the root while the current node
//  is real, tracking the last real node (the insert parent) and the side the
//  key belongs on (left while key < node->key); an empty tree leaves the
//  sentinel as the parent.  When the key sorts left of the parent and the
//  parent is the tree's leftmost, the new node is linked as the parent's
//  left child; otherwise the iterator steps back to the parent's predecessor
//  (CursorTreeIterPrev) and, when that predecessor's key is already >= the
//  key, the insert is refused (inserted = 0, the iterator on the
//  predecessor).  A key sorting right of the parent is refused when the
//  parent's key is already >= the key, else linked as the parent's right
//  child.  Every accepted insert goes through CursorTreeInsertNode
//  (inserted = 1).
static void *CursorTreeInsertKeyValue(void *obj, void *out, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    DWORD *op  = (DWORD *)out;
    void *head = *(void **)m;
    unsigned int key = *(unsigned int *)value;

    char *hint = *(char **)(sent + 4);                  // the root
    int leftHint = 1;
    if (*(BYTE *)(hint + 0x15) == 0)                    // a non-empty tree
    {
        char *cur = hint;
        for (;;)
        {
            hint = cur;
            leftHint = (key < *(unsigned int *)(cur + 0x0C)) ? 1 : 0;
            cur = *(char **)(leftHint ? cur : cur + 8);
            if (*(BYTE *)(cur + 0x15) != 0)             // the sentinel: done
                break;
        }
    }

    if (leftHint)                                       // key < hint->key
    {
        void *it[2];
        it[0] = head;
        it[1] = hint;
        if (head == 0)
            F3InvalidParam();
        if (hint == *(char **)sent)                     // the parent is the leftmost
        {
            CursorTreeInsertNode(obj, it, 1, hint, value);
            op[0] = *(DWORD *)it;
            op[4] = *(DWORD *)((char *)it + 4);
            op[8] = 1;
            return out;
        }
        CursorTreeIterPrev(it);                         // step back to the predecessor
        if (*(unsigned int *)((char *)it[1] + 0x0C) >= key)
        {
            op[0] = *(DWORD *)it;
            op[4] = *(DWORD *)((char *)it + 4);
            op[8] = 0;
            return out;
        }
        CursorTreeInsertNode(obj, it, leftHint, hint, value);
        op[0] = *(DWORD *)it;
        op[4] = *(DWORD *)((char *)it + 4);
        op[8] = 1;
        return out;
    }

    if (*(unsigned int *)(hint + 0x0C) >= key)          // the parent already covers the key
    {
        op[0] = (DWORD)head;
        op[4] = (DWORD)hint;
        op[8] = 0;
        return out;
    }
    {
        void *it[2];
        it[0] = head;
        it[1] = hint;
        CursorTreeInsertNode(obj, it, leftHint, hint, value);
        op[0] = *(DWORD *)it;
        op[4] = *(DWORD *)((char *)it + 4);
        op[8] = 1;
        return out;
    }
}

//  CursorTreeInsertHinted  (sub_72AD70, 0x72AD70 - 0x72AF1D)  -- the
//  cursor-tree hinted insert (the deep out-iterator advance; the target of
//  this task).
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  CursorTreeInsertNode / CursorTreeIterPrev / CursorSentinelWalk /
//  CursorTreeIterEqual / CursorTreeInsertKeyValue + the __security_cookie
//  prologue).
//
//  void *CursorTreeInsertHinted(void *obj, void *out, void *tag,
//                               void *node, void *value)
//  -- thiscall + `retn 0x10` in the original (the tree object in ECX, four
//  stack args), declared object-first.  Inserts the {key, object} `value`
//  into the cursor tree at the position hinted by the `{tag, node}`
//  iterator and writes the resulting `{head, node}` iterator into `out`
//  (returning it).
//
//  The NameMapInsertHinted (0x5AA950) twin, with one structural difference
//  in the final link-at-the-successor step: this instantiation checks the
//  *successor's* right child (a real right child links the new node as the
//  successor's right child, the sentinel as its left child), while
//  NameMapInsertHinted checks the *hint node's* right child (the sentinel
//  links as the hint's right child, a real child as the successor's left
//  child).  Both are ported faithfully from their own disassembly.
//
//  Fast paths that link the new node directly (all through
//  CursorTreeInsertNode): an empty tree (the count at +0x1C is 0) links it
//  as the root; a leftmost hint whose key is smaller links it as the new
//  leftmost; an end hint whose key is larger than the tree's rightmost links
//  it as the new rightmost.  An interior hint steps its iterator back
//  (CursorTreeIterPrev) when its key is larger -- linking at the predecessor
//  (or at the hint's left) -- and forward (CursorSentinelWalk, the
//  NameMapIterNext twin) when its key is smaller, linking at the successor
//  per the variant above.  Everything else falls through to the full
//  find-or-insert CursorTreeInsertKeyValue (the lower-bound descent), whose
//  pair result is copied into `out` with the inserted flag dropped.  Every
//  branch validates the iterator tag against the tree head first
//  (F3InvalidParam on a null / foreign tag).
static void *CursorTreeInsertHinted(void *obj, void *out, void *tag,
                                    void *node, void *value)
{
    char *m    = (char *)obj;
    char *sent = *(char **)(m + 0x18);
    DWORD *op  = (DWORD *)out;
    char *np   = (char *)node;
    void *head = *(void **)m;
    unsigned int key = *(unsigned int *)value;

    if (*(DWORD *)(m + 0x1C) == 0)                      // an empty tree
        return CursorTreeInsertNode(obj, out, 1, sent, value);

    if (tag == 0 || tag != head)
        F3InvalidParam();

    if (np == *(char **)sent)                           // the hint is the leftmost
    {
        if (key >= *(unsigned int *)(np + 0x0C))
            goto full;                                  // the lower-bound path
        return CursorTreeInsertNode(obj, out, 1, np, value);
    }

    if (tag == 0 || tag != head)                        // the re-validation
        F3InvalidParam();

    if (np == sent)                                     // the hint is the end
    {
        char *rightmost = *(char **)(sent + 8);
        if (*(unsigned int *)(rightmost + 0x0C) >= key)
            goto full;
        return CursorTreeInsertNode(obj, out, 0, rightmost, value);
    }

    {
        unsigned int nodeKey = *(unsigned int *)(np + 0x0C);
        if (nodeKey > key)
        {
            void *it[2];
            char *pred;
            it[0] = tag;
            it[1] = np;
            CursorTreeIterPrev(it);                     // step back
            pred = (char *)it[1];
            if (*(unsigned int *)(pred + 0x0C) >= key)  // the predecessor covers the key
                goto full;
            if (*(BYTE *)(*(char **)(pred + 8) + 0x15) == 0)   // pred->right is real
                return CursorTreeInsertNode(obj, out, 0, pred, value);
            return CursorTreeInsertNode(obj, out, 1, np, value);
        }
        if (nodeKey < key)
        {
            void *it[2];
            void *endIt[2];
            char *succ;
            it[0]    = tag;
            it[1]    = np;
            endIt[0] = head;
            endIt[1] = sent;
            CursorSentinelWalk((DWORD *)it);            // step forward
            succ = (char *)it[1];
            if (CursorTreeIterEqual(it, endIt) != 0 ||  // the node is the maximum
                key < *(unsigned int *)(succ + 0x0C))
            {
                //  the link-at-the-successor step (this instantiation's
                //  variant -- see the header comment)
                if (*(BYTE *)(*(char **)(succ + 8) + 0x15) == 0)   // succ->right is real
                    return CursorTreeInsertNode(obj, out, 0, succ, value);
                return CursorTreeInsertNode(obj, out, 1, succ, value);
            }
        }
    }

full:
    //  The full find-or-insert path (the lower-bound descent + link).
    {
        void *pair[2];
        void *r = CursorTreeInsertKeyValue(obj, pair, value);
        op[0] = *(DWORD *)r;
        op[4] = *(DWORD *)((char *)r + 4);
        return out;
    }
}

//  CursorListFree  (sub_725900, 0x725900 - 0x725932)  -- the cursor-list free
//  walk: the original is __stdcall with one stack arg (the node).  When the
//  node's byte 0x15 is 0, it recursively frees the child chain (word 2 =
//  [node + 8]) and then frees the current node, walking the "next" pointer
//  (*node = word 0) until the next node's byte 0x15 is non-zero.  [NOT
//  byte-identical] placement-dependent (the E8 calls to sub_725900 / LHFree +
//  the recursion).
static void CursorListFree(DWORD *node)
{
    DWORD *edi = node;
    if (*((BYTE *)edi + 0x15) != 0)
        return;
    DWORD *esi = node;
    for (;;)
    {
        CursorListFree((DWORD *)esi[2]);   // the child chain (word 2)
        esi = (DWORD *)esi[0];              // the next node (word 0)
        LHFree(edi);                        // free the current node
        edi = esi;
        if (*((BYTE *)esi + 0x15) != 0)
            break;
    }
}

//  CursorSentinelWalk  (sub_724320, 0x724320 - 0x724382)  -- the sentinel
//  walk: thiscall (the out pointer in ECX, retn).  Given pair[0] (the cursor
//  node, read each call) and pair[1] (the current sentinel value), it
//  rewrites pair[1] with the sentinel-walked node: when the byte 0x15 of
//  pair[1] is non-zero it is a hard invalid-parameter (no-op stand-in);
//  otherwise it re-reads pair[1], walks its word-0 "next" chain ([cur + 4])
//  until the node's byte 0x15 is non-zero (or the self-tag-block head word
//  equals pair[1]'s word-2 link), and stores the result back in pair[1].
//  [NOT byte-identical] placement-dependent (the F3InvalidParam stand-in).
static void CursorSentinelWalk(DWORD *pair)
{
    if (*pair == 0)
        F3InvalidParam();
    DWORD *v2 = (DWORD *)pair[1];
    if (*((BYTE *)v2 + 0x15) != 0)
    {
        F3InvalidParam();                   // the original tail-jumps to __invalid_parameter_noinfo
        return;
    }
    DWORD *v3 = (DWORD *)*((char *)v2 + 8);
    if (*((BYTE *)v3 + 0x15) != 0)
    {
        //  the first-node walk (pair[1]'s word-2 link is non-self-referencing)
        DWORD *cur = (DWORD *)*((char *)v2 + 4);
        for (;;)
        {
            if (*((BYTE *)cur + 0x15) != 0)
            {
                pair[1] = (DWORD)cur;
                return;
            }
            DWORD *v2_cur = (DWORD *)pair[1];
            if (v2_cur != (DWORD *)*((char *)cur + 8))
            {
                pair[1] = (DWORD)cur;
                return;
            }
            pair[1] = (DWORD)cur;
            cur = (DWORD *)*((char *)cur + 4);
        }
    }
    else
    {
        //  the v3 walk (pair[1]'s word-2 link is self-referencing)
        DWORD *cur2 = (DWORD *)*v3;
        if (*((BYTE *)cur2 + 0x15) != 0)
        {
            pair[1] = (DWORD)v3;
            return;
        }
        DWORD *ecx = v3;
        while (*((BYTE *)cur2 + 0x15) == 0)
        {
            ecx = cur2;
            cur2 = (DWORD *)*ecx;
        }
        pair[1] = (DWORD)ecx;
    }
}

// =============================================================
//  The cursor-tree family (0x722xxx - 0x729xxx).
//
//  The 0x72xxxx "cursor" collection reuses the exact same 24-byte
//  {left, parent, right, key, object, color, sentinel-flag} red-black node
//  and the same 24-byte tree object (head / sentinel / count) documented at
//  the top of engine/banktree.cpp -- but it is a *second, independent*
//  compilation of the same template (the game emitted two copies of the
//  erase / rotate / leftmost / rightmost / iter-next / free-subtree code, one
//  per collection).  BankTreeEraseNode (0x623630, 806 B) and CursorTreeErase
//  Node (sub_729210, 0x729210, 806 B) have byte-for-byte identical
//  pseudocode modulo the helper addresses, as do BankTreeLeftmost /
//  BankTreeRightmost / BankTreeRotateLeft / BankTreeRotateRight /
//  BankTreeIterNext / BankTreeFreeSubtree and their 0x72xxxx twins
//  (sub_722BC0 / sub_722BA0 / sub_724170 / sub_722A50 / CursorSentinelWalk /
//  CursorListFree).  The 0x61Exxx-0x62xxxx copies live in engine/banktree.cpp;
//  the 0x72xxxx copies live here, next to their caller OutIteratorCloseout
//  (sub_72A280, the BankTreeEraseRange twin).
// =============================================================

//  CursorTreeThrowOutOfRange -- the invalid-iterator guard.  The original
//  builds the "invalid map/set<T> iterator" message through F3AStringAssign
//  + sub_401BD0 (the CRT source-string builder) and routes it through the
//  global STL report handler (dword_1DDCFC8) + std::_Throw; that path is only
//  reached on a sentinel node, which the game never passes here, so a plain
//  std::out_of_range throw is functionally equivalent (the banktree.cpp
//  BankTreeThrowOutOfRange precedent).
static __declspec(noreturn) void CursorTreeThrowOutOfRange(void)
{
    throw std::out_of_range("invalid map/set<T> iterator");
}

//  CursorTreeLeftmost  (sub_722BC0, 0x722BC0 - 0x722BDB)  -- leftmost node of
//  the subtree rooted at `node`.
//  [NOT byte-identical] placement-dependent (the walk loop's relative
//  self-branch; no calls, but the loop is not a single jump).
//
//  void *CursorTreeLeftmost(void *node)   -- cdecl, one arg, returns the node
//
//  Walks the left child (+0x00) links, stopping at the last non-sentinel node
//  (the sentinel is flagged by its +0x15 byte).  The BankTreeLeftmost (0x61E950)
//  twin for the cursor-tree family.
static void *CursorTreeLeftmost(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *left = (char *)*(void **)cur;
        if (*(BYTE *)(left + 0x15) != 0)          // the sentinel
            break;
        cur = left;
    }
    return cur;
}

//  CursorTreeRightmost  (sub_722BA0, 0x722BA0 - 0x722BBC)  -- rightmost node
//  of the subtree rooted at `node`.
//  [NOT byte-identical] placement-dependent (the walk loop's relative
//  self-branch).
//
//  void *CursorTreeRightmost(void *node)   -- cdecl, one arg
//
//  Mirror of CursorTreeLeftmost over the right child (+0x08).  The
//  BankTreeRightmost (0x61E930) twin.
static void *CursorTreeRightmost(void *node)
{
    char *cur = (char *)node;
    for (;;)
    {
        char *right = (char *)*(void **)(cur + 8);
        if (*(BYTE *)(right + 0x15) != 0)         // the sentinel
            break;
        cur = right;
    }
    return cur;
}

//  CursorTreeRotateRight  (sub_722A50, 0x722A50 - 0x722AA2)  -- rotate-right.
//  [NOT byte-identical] placement-dependent (refs the tree's sentinel at
//  obj+0x18 for the root update).
//
//  void CursorTreeRotateRight(char *obj, char *x)   -- thiscall + retn 4
//
//  Standard MSVC _Rb_tree rotate-right of node `x` (y = x->left): y takes x's
//  place, x becomes y's right child.  The BankTreeRotateRight (0x61E990) twin;
//  also shared by CursorTreeInsertNode (sub_728EE0, the insert fix-up).
static void CursorTreeRotateRight(char *obj, char *x)
{
    char *Y = (char *)*(void **)x;                // y = x->left
    char *yr = (char *)*(void **)(Y + 8);         // y->right

    *(void **)x = yr;                             // x->left = y->right
    if (*(BYTE *)(yr + 0x15) == 0)
        *(void **)(yr + 4) = x;                   // y->right->parent = x

    char *xp = (char *)*(void **)(x + 4);         // x->parent
    *(void **)(Y + 4) = xp;                       // y->parent = x->parent

    char *sent = (char *)*(void **)(obj + 0x18);
    if (x == *(void **)(sent + 4)) {              // x was the root
        *(void **)(sent + 4) = Y;                 // root = y
        *(void **)(Y + 8) = x;                    // y->right = x
        *(void **)(x + 4) = Y;                    // x->parent = y
    } else if (x == *(void **)(xp + 8)) {         // x was the right child
        *(void **)(xp + 8) = Y;                   // parent->right = y
        *(void **)(Y + 8) = x;                    // y->right = x
        *(void **)(x + 4) = Y;                    // x->parent = y
    } else {                                      // x was the left child
        *(void **)xp = Y;                         // parent->left = y
        *(void **)(Y + 8) = x;                    // y->right = x
        *(void **)(x + 4) = Y;                    // x->parent = y
    }
}

//  CursorTreeRotateLeft  (sub_724170, 0x724170 - 0x7241BE)  -- rotate-left.
//  [NOT byte-identical] placement-dependent (refs the tree's sentinel at
//  obj+0x18 for the root update).
//
//  void CursorTreeRotateLeft(char *obj, char *x)   -- thiscall + retn 4
//
//  Mirror of CursorTreeRotateRight (y = x->right).  The BankTreeRotateLeft
//  (0x620910) twin; also shared by CursorTreeInsertNode (sub_728EE0).
static void CursorTreeRotateLeft(char *obj, char *x)
{
    char *Y = (char *)*(void **)(x + 8);          // y = x->right
    char *yl = (char *)*(void **)Y;               // y->left

    *(void **)(x + 8) = yl;                       // x->right = y->left
    if (*(BYTE *)(yl + 0x15) == 0)
        *(void **)(yl + 4) = x;                   // y->left->parent = x

    char *xp = (char *)*(void **)(x + 4);         // x->parent
    *(void **)(Y + 4) = xp;                       // y->parent = x->parent

    char *sent = (char *)*(void **)(obj + 0x18);
    if (x == *(void **)(sent + 4)) {              // x was the root
        *(void **)(sent + 4) = Y;                 // root = y
        *(void **)Y = x;                          // y->left = x
        *(void **)(x + 4) = Y;                    // x->parent = y
    } else if (x == *(void **)(xp)) {             // x was the left child
        *(void **)xp = Y;                         // parent->left = y
        *(void **)Y = x;                          // y->left = x
        *(void **)(x + 4) = Y;                    // x->parent = y
    } else {                                      // x was the right child
        *(void **)(xp + 8) = Y;                   // parent->right = y
        *(void **)Y = x;                          // y->left = x
        *(void **)(x + 4) = Y;                    // x->parent = y
    }
}

//  CursorTreeEraseNode  (sub_729210, 0x729210 - 0x729536)  -- erase one
//  cursor-tree red-black node.
//  [NOT byte-identical] placement-dependent (the relative calls to the
//  iterator-advance / leftmost / rightmost / rotate helpers and LHFree) and
//  refs the high-VA exception machinery (dword_1DDCFC8, the std::out_of_range /
//  logic_error vtables, F3AStringAssign / sub_401BD0 / std::_Throw) -- the
//  invalid-iterator throw is simplified to a std::out_of_range.
//
//  void *CursorTreeEraseNode(char *obj, void *out, void *tag, char *node)
//
//  Original: thiscall + `retn 0xC` (obj in ECX, the erase `tag`/`node` pair on
//  the stack, and the 8-byte {tag, node} out-iterator scratch in the caller's
//  frame -- OutIteratorCloseout discards it).  Structurally identical to
//  BankTreeEraseNode (0x623630), 806 B for 806 B.  `node` must not be the
//  sentinel (std::out_of_range otherwise).  It advances the {tag, node}
//  iterator to the in-order successor (CursorSentinelWalk), unlinks the node
//  from the tree (splicing the successor into its place -- and relinking the
//  successor's own right subtree when the node had two children), updates the
//  sentinel's leftmost / rightmost pointers, rebalances when the removed node
//  was black, frees the node through the heap, decrements the tree's count
//  (+0x1C), and writes {head, successor} to the out-iterator (returned).
static void *CursorTreeEraseNode(char *obj, void *out, void *tag, char *node)
{
    char *sent = (char *)*(void **)(obj + 0x18);  // the sentinel head node

    if (*(BYTE *)(node + 0x15) != 0)
        CursorTreeThrowOutOfRange();              // throws; does not return

    char *N = node;                               // the original node (ebp)

    // Advance the {tag, node} iterator to the in-order successor.  The
    // original keeps the pair on the caller's stack (arg_4 / arg_8, 4 bytes
    // apart) and advances arg_8 in place, then re-reads it; here it is staged
    // in an adjacent 2-dword local so the successor lands in `node` (used for
    // out[1]).
    {
        void *it[2];
        it[0] = tag;
        it[1] = node;
        CursorSentinelWalk((DWORD *)it);
        node = (char *)it[1];                     // node <- successor
    }

    // Register-style locals mirroring the original's working registers.
    char *eax = 0, *ecx = 0, *esi = 0, *edi = 0;
    char *left = 0, *right = 0;

    // ---- pick the node `edi` to splice in / relink, and relink the tree ----
    ecx = (char *)*(void **)N;                    // N->left
    if (*(BYTE *)(ecx + 0x15) != 0) {             // N->left is the sentinel
        edi = (char *)*(void **)(N + 8);          // edi = N->right
        goto splice;
    }
    if (*(BYTE *)((char *)*(void **)(N + 8) + 0x15) != 0) {   // N->right is the sentinel
        edi = ecx;                                // edi = N->left
        goto splice;
    }
    // N has both children: the successor `S` moves into N's position.
    eax = (char *)node;                           // S (the advanced node)
    edi = (char *)*(void **)(eax + 8);            // S->right
    if (eax == N)                                 // degenerate (S == N)
        goto splice;
    goto relink_s;

splice:
    esi = (char *)*(void **)(N + 4);              // esi = N->parent
    if (*(BYTE *)(edi + 0x15) == 0)               // splice in a real child
        *(void **)(edi + 4) = esi;                // (edi)->parent = N->parent

    // relink `edi` into N's position
    if (*(void **)(sent + 4) == N)                // N was the root
        *(void **)(sent + 4) = edi;
    else if (*(void **)(esi) == N)                // N was the left child
        *(void **)esi = edi;
    else                                          // N was the right child
        *(void **)(esi + 8) = edi;

    // update the sentinel's leftmost / rightmost pointers
    if (*(void **)(sent) == N) {
        if (*(BYTE *)(edi + 0x15) != 0)
            *(void **)(sent) = esi;
        else
            *(void **)(sent) = CursorTreeLeftmost(edi);
    }
    if (*(void **)(sent + 8) == N) {
        if (*(BYTE *)(edi + 0x15) != 0)
            *(void **)(sent + 8) = esi;
        else
            *(void **)(sent + 8) = CursorTreeRightmost(edi);
    }
    goto rebalance;

relink_s:
    // S (=eax) takes N's spot; S's old position is spliced into S->right.
    *(void **)(ecx + 4) = eax;                    // (N->left)->parent = S
    ecx = (char *)*(void **)N;                    // N->left
    *(void **)eax = ecx;                          // S->left = N->left
    if (eax != *(void **)(N + 8)) {               // S is not directly N->right
        esi = (char *)*(void **)(eax + 4);        // esi = S->parent
        if (*(BYTE *)(edi + 0x15) == 0)
            *(void **)(edi + 4) = esi;            // (S->right)->parent
        *(void **)esi = edi;                      // (S->parent)->left = S->right
        *(void **)(eax + 8) = *(void **)(N + 8);  // S->right = N->right
        *(void **)((char *)*(void **)(N + 8) + 4) = eax;   // (N->right)->parent = S
        // esi stays = S->parent (the node above the erased node)
    } else {
        esi = eax;                                // esi = S (S is N->right)
    }

    // relink S (in N's spot) against N's parent
    {
        char *Nparent = (char *)*(void **)(N + 4);
        if (*(void **)(sent + 4) == N)            // N was the root
            *(void **)(sent + 4) = eax;
        else if (*(void **)(Nparent) == N)
            *(void **)Nparent = eax;
        else
            *(void **)(Nparent + 8) = eax;
        *(void **)(eax + 4) = Nparent;            // S->parent = N->parent
    }

    // S takes N's color (N is freed below)
    {
        unsigned char c = *(BYTE *)(N + 0x14);
        *(BYTE *)(N + 0x14) = *(BYTE *)(eax + 0x14);
        *(BYTE *)(eax + 0x14) = c;
    }
    goto rebalance;

rebalance:
    if (*(BYTE *)(N + 0x14) != 1)                 // N was red -> no fix-up
        goto free_node;
    if (edi == *(void **)(sent + 4))              // edi is the root
        goto rebalance_done;
    for (;;)
    {
        if (*(BYTE *)(edi + 0x14) != 1)           // edi is red
            goto rebalance_done;

        // ---- the sibling is `eax` (the other child of `esi` = N->parent) ----
        eax = (char *)*(void **)esi;              // esi->left
        if (edi != eax)
            goto edi_right;

        // edi == esi->left: the sibling is esi->right
        eax = (char *)*(void **)(esi + 8);
        if (*(BYTE *)(eax + 0x14) == 0) {         // sibling is red
            *(BYTE *)(eax + 0x14) = 1;
            *(BYTE *)(esi + 0x14) = 0;
            CursorTreeRotateLeft(obj, esi);
            eax = (char *)*(void **)(esi + 8);
        }
        if (*(BYTE *)(eax + 0x15) != 0)           // sibling is the sentinel
            goto advance;
        left = (char *)*(void **)eax;
        right = (char *)*(void **)(eax + 8);
        if (*(BYTE *)(left + 0x14) == 1 && *(BYTE *)(right + 0x14) == 1) {
            *(BYTE *)(eax + 0x14) = 0;            // both children black
            goto advance;
        }
        if (*(BYTE *)(left + 0x14) != 1) {        // left red (right black)
            *(BYTE *)(left + 0x14) = 1;
            *(BYTE *)(eax + 0x14) = 0;
            CursorTreeRotateRight(obj, eax);
            eax = (char *)*(void **)(esi + 8);
        }
        // right is red: recolor and rotate-left, then done
        {
            unsigned char c = *(BYTE *)(esi + 0x14);
            *(BYTE *)(eax + 0x14) = c;
        }
        *(BYTE *)(esi + 0x14) = 1;
        eax = (char *)*(void **)(eax + 8);
        *(BYTE *)(eax + 0x14) = 1;
        CursorTreeRotateLeft(obj, esi);
        goto rebalance_done;

edi_right:
        // edi == esi->right: the sibling is esi->left
        if (*(BYTE *)(eax + 0x14) == 0) {         // sibling is red
            *(BYTE *)(eax + 0x14) = 1;
            *(BYTE *)(esi + 0x14) = 0;
            CursorTreeRotateRight(obj, esi);
            eax = (char *)*(void **)esi;
        }
        if (*(BYTE *)(eax + 0x15) != 0)           // sibling is the sentinel
            goto advance;
        left = (char *)*(void **)eax;
        right = (char *)*(void **)(eax + 8);
        if (*(BYTE *)(left + 0x14) == 1 && *(BYTE *)(right + 0x14) == 1) {
            *(BYTE *)(eax + 0x14) = 0;            // both children black
            goto advance;
        }
        if (*(BYTE *)(left + 0x14) == 1) {        // left black (right red)
            *(BYTE *)(right + 0x14) = 1;
            *(BYTE *)(eax + 0x14) = 0;
            CursorTreeRotateLeft(obj, eax);
            eax = (char *)*(void **)esi;
        }
        // left is red: recolor and rotate-right, then done
        {
            unsigned char c = *(BYTE *)(esi + 0x14);
            *(BYTE *)(eax + 0x14) = c;
        }
        *(BYTE *)(esi + 0x14) = 1;
        eax = (char *)*(void **)eax;
        *(BYTE *)(eax + 0x14) = 1;
        CursorTreeRotateRight(obj, esi);
        goto rebalance_done;

advance:
        edi = esi;                                // climb to the parent
        esi = (char *)*(void **)(esi + 4);
        if (edi == *(void **)(sent + 4))          // reached the root
            goto rebalance_done;
        continue;                                 // re-test at the new level

rebalance_done:
        *(BYTE *)(edi + 0x14) = 1;                // mark the node black
    }

free_node:
    LHFree((void *)N);                            // free the erased node
    {
        unsigned int count = *(DWORD *)(obj + 0x1C);
        if (count > 0)
            *(DWORD *)(obj + 0x1C) = count - 1;
    }
    *(void **)((char *)out + 4) = node;           // out[1] = successor
    *(void **)out = *(void **)obj;                // out[0] = head
    return out;
}

//  OutIteratorCloseout  (sub_72A280, 0x72A280 - 0x72A363)  -- the deep close-out
//  for the +0x1C string-collection deep replay.  thiscall (the cursor array in
//  ECX, the out struct + the args on the stack, retn 14h) with a __security_cookie
//  prologue.  Faithful outer structure: the self-ref tag-block validation + the
//  invalid-parameter guard, the good path (a4 == *obj[6] and a6 == obj[6]:
//  free the cursor-block chain via CursorListFree, publish the cursor block
//  (words 0/1/2 = the cursor), zero obj[7], and write the out struct
//  {*this, *obj[6]}), and the sentinel-walk + path-copy loop (the a4/a6
//  mismatch: the byte-21 cursor guard, the sentinel walk (CursorSentinelWalk --
//  implemented), the erase step (CursorTreeEraseNode -- implemented), until
//  a4 == a6, then write the out struct {*this, a4}).  [NOT byte-identical]
//  placement-dependent (the E8 calls to CursorListFree / CursorTreeEraseNode /
//  LHFree + the __security_cookie prologue).
static DWORD *OutIteratorCloseout(DWORD *obj, int *outStruct, DWORD *a3, int a4, DWORD *a5, int a6)
{
    DWORD *A = (DWORD *)obj[6];                 // this[6] (the 24-byte cursor block)
    DWORD *C = (DWORD *)obj[0];                 // *this (the self-ref tag block)

    if (a3 == 0 || a3 != C)
        F3InvalidParam();

    if (a4 == (int)*A)
    {
        //  the good-path entry guards (the a5 self-ref + the a6 == cursor-block
        //  check)
        if (a5 == 0 || a5 != C)
            F3InvalidParam();
        if (a6 == (int)A)
        {
            //  the good path
            CursorListFree((DWORD *)A[1]);
            A[1] = (DWORD)A;
            obj[7] = 0;
            A[0] = (DWORD)A;
            A[2] = (DWORD)A;
            ((DWORD *)outStruct)[0] = 0;
            ((DWORD *)outStruct)[1] = (DWORD)A;
            ((DWORD *)outStruct)[0] = (DWORD)C;
            return (DWORD *)outStruct;
        }
    }

    //  the else path (a4 != *obj[6], or a6 != obj[6]): the sentinel-walk +
    //  path-copy loop.  pair[0] = a3 (the cursor node), pair[1] = a4 (the
    //  current sentinel value) -- the original passes pair (&a3) to the
    //  sentinel walk, which rewrites pair[1] in place.
    {
        DWORD pair[2] = { (DWORD)a3, (DWORD)a4 };
        BYTE buf[8];
        for (;;)
        {
            DWORD *a3Cur = (DWORD *)pair[0];
            if (a3Cur == 0 || a3Cur != a5)
                F3InvalidParam();
            DWORD a4Cur = pair[1];
            if (a4Cur == (DWORD)a6)
                break;
            CursorSentinelWalk(pair);                                   // rewrites pair[1]
            CursorTreeEraseNode((char *)obj, buf, (void *)a3Cur, (char *)a4Cur);
        }
        ((DWORD *)outStruct)[0] = (DWORD)C;
        ((DWORD *)outStruct)[1] = (DWORD)pair[1];
        return (DWORD *)outStruct;
    }
}

//  sub_72C5F0 -- the +0x1C string-collection member replay (thiscall, the impl
//  block in ECX, the stack container's block on the stack).  Two-phase deep
//  replay: the phase-1 walk (the container's [+0x28, +0x2C) range) builds the
//  16-byte payload-carrying element blocks from the container's elements and
//  inserts them into the impl's collection (the fast path -- the cursor slot
//  write + the cursor advance; the full path -- BankStringInsertWorker,
//  implemented in gamemain_videos.cpp); the phase-2 walk (the container's
//  [+0x10, +0x14) range) replays each element via the impl tree.  Both walks
//  are dormant in this build (InitBankStringCollection zeroes the container's
//  +0x28/+0x2C and +0x10/+0x14 words, so the walks exit at the first break
//  check, matching the SyncSubNodeCollection / SyncNameMapCollection
//  precedent -- the outer structure and the invalid-param guards are faithful,
//  the deep steps are [remaining stubs]).  [NOT byte-identical]
//  placement-dependent (the E8 calls to LHAlloc / memcpy_s / BankStringInsertWorker
//  + the __security_cookie prologue).
static int SyncBankStringCollection(char *obj, DWORD *a2)
{
    //  the out byref ({tag block, new cursor}) -- published by the phase-1
    //  insert path and passed to the tail's close-out (OutIteratorCloseout)
    int v34[2] = { 0 };

    //  the cursor array (the self-ref tag block + the 24-byte cursor block)
    DWORD v39[8] = { 0 };

    //  sub_728270 -- the cursor bootstrap
    CursorBootstrap(v39);

    DWORD *this_ = (DWORD *)obj;    //  the impl block (ECX)

    int *v3 = (int *)a2[10];
    if ((unsigned int)v3 > (unsigned int)a2[11])
        F3InvalidParam();

    DWORD *v4 = (DWORD *)a2[7];
    int *v5 = v3;
    DWORD *v37 = v4;
    int *v38 = v3;

    //  phase-1 walk: the container's [+0x28, +0x2C) range -- build the 16-byte
    //  element blocks from the container's elements and insert them into the
    //  impl's collection.
    while (1)
    {
        int v6 = a2[11];
        if ((unsigned int)a2[10] > (unsigned int)v6)
            F3InvalidParam();
        if (v4 == 0 || v4 != (DWORD *)a2[7])
            F3InvalidParam();
        if ((unsigned int)v5 >= (unsigned int)v6)
            break;
        int v7;
        if (v4 != 0)
            v7 = (int)*v4;
        else
        {
            F3InvalidParam();
            v7 = 0;
        }
        if ((unsigned int)v5 >= *(DWORD *)(v7 + 16))
            F3InvalidParam();

        DWORD *v8 = (DWORD *)*v5;      // the element block
        int v36 = *v5;                 // the element word 0 (the byref)

        DWORD *v9 = (DWORD *)LHAlloc(16);
        DWORD *v10 = v9;
        if (v9 != 0)
        {
            int v11 = (int)*v8;        // the element's word 0
            *v9 = (DWORD)*v8;          // the new block's word 0 = the element's word 0
            int v12 = *(DWORD *)((char *)v8 + 4);   // the element's word 1
            v10[1] = v12;
            int v13 = *(DWORD *)((char *)v8 + 8);   // the element's word 2
            v10[2] = v13;
            if (v11 != 1)
                v13 = v12;
            void *v14 = LHAlloc((unsigned int)v13);
            v10[3] = (DWORD)v14;
            memcpy_s(v14, (unsigned int)v13, *(const void *const *)((char *)v8 + 12), (unsigned int)v13);
        }
        else
        {
            v10 = 0;
        }

        int v35 = (int)v10;
        DWORD *v16 = this_ + 7;        // the impl's +0x1C self-tag slot
        int *v15 = OutIteratorAdvance(v39, &v36);
        if (v15 != 0)
            *v15 = (int)v10;
        int v17 = v16[3];
        int v18 = 0;
        if (v17 != 0)
            v18 = (int)((v16[5] - v17) >> 2);
        DWORD *v19 = (DWORD *)v16[4];
        if (((int)((int)v19 - v17) >> 2) >= v18)
        {
            if ((unsigned int)v17 > (unsigned int)v19)
                F3InvalidParam();
            //  the full path -- the insert chain worker (implemented)
            BankStringInsertWorker((void *)v16, (void **)v34, (DWORD)*v16, (DWORD)v19, (DWORD)&v35);
        }
        else
        {
            *v19 = (DWORD)v10;
            v16[4] = (unsigned int)(v19 + 1);           // the cursor advance by one element
        }

        int v20;
        if (v37 != 0)
            v20 = (int)*v37;
        else
        {
            F3InvalidParam();
            v20 = 0;
        }
        if ((unsigned int)v38 >= *(DWORD *)(v20 + 16))
            F3InvalidParam();
        v5 = ++v38;
        v4 = v37;
    }

    //  phase-2 walk: the container's [+0x10, +0x14) range -- replay each
    //  element via the impl tree (the deep step is [remaining stub]).
    int *v21 = (int *)a2[4];
    if ((unsigned int)v21 > (unsigned int)a2[5])
        F3InvalidParam();
    int *v22 = (int *)a2[1];
    while (1)
    {
        int *v23 = (int *)a2[5];
        if ((unsigned int)a2[4] > (unsigned int)v23)
            F3InvalidParam();
        if (v22 == 0 || v22 != (int *)a2[1])
            F3InvalidParam();
        if (v21 == v23)
            break;
        int v24;
        if (v22 != 0)
            v24 = *v22;
        else
        {
            F3InvalidParam();
            v24 = 0;
        }
        if ((unsigned int)v21 >= *(DWORD *)(v24 + 16))
            F3InvalidParam();
        int v35 = *v21;
        int v25;
        if (v22 != 0)
            v25 = *v22;
        else
        {
            F3InvalidParam();
            v25 = 0;
        }
        if ((unsigned int)v21 >= *(DWORD *)(v25 + 16))
            F3InvalidParam();
        int v26 = v21[2];
        int v36 = v21[1];
        int v27 = 0;
        int *v15b = OutIteratorAdvance(v39, &v36);
        if (v15b != 0)
            v27 = *v15b;
        int *v28 = BankEntryFindOrInsert((int *)this_, &v35);
        if (v28 != 0)
        {
            *v28 = v27;
            v28[1] = v26;
        }
        int v29;
        if (v22 != 0)
            v29 = *v22;
        else
        {
            F3InvalidParam();
            v29 = 0;
        }
        if ((unsigned int)v21 >= *(DWORD *)(v29 + 16))
            F3InvalidParam();
        v21 += 3;
    }

    //  the deep close-out (OutIteratorCloseout -- implemented-with-stubs) and the tail
    (void)OutIteratorCloseout(v39, (int *)v34, (DWORD *)v39[0], 0, (DWORD *)v39[0], 0);
    //  the close-out frees the cursor block and the self tag block
    if (v39[6] != 0)
        LHFree((void *)v39[6]);
    if (v39[0] != 0)
        LHFree((void *)v39[0]);
    return 0;
}


//  sub_720250 -- the +0x74 SubNode-collection member replay (usercall hybrid:
//  the container tree object in EDI, the impl block on the stack).  Walks the
//  container's SubNode tree in-order from the leftmost node (the sentinel's
//  left link) to the sentinel, and for each node extracts its key (the payload
//  word at node + 0x0C) and replays it into the impl's tree (the deep
//  +0x74 replay -- sub_72D7A0 / sub_72A800 -- remains a [remaining stub],
//  matching the SyncNameMapCollection find-or-insert precedent: the outer
//  walk and the iterator advance are faithful, the deep insert/replay is not
//  ported).  The original is usercall hybrid (the container tree object in
//  EDI, the impl block on the stack) with a __security_cookie prologue.
//  [NOT byte-identical] placement-dependent (the E8 calls + the __security_cookie
//  prologue).
static void SyncSubNodeCollection(char *obj, DWORD *a2)
{
    (void)a2;                                    // the impl block -- see the deep stub note

    DWORD *head = (DWORD *)*(void **)(char *)obj;              // tree + 0x00: the head node
    DWORD *sentinel = (DWORD *)*(void **)((char *)obj + 0x18);   // tree + 0x18: the sentinel node

    //  the out-iterator {tag, node} -- tag = the head node block (never
    //  modified by the advance), node = the current node (the sentinel's
    //  left link at the start).
    DWORD it[2];
    it[0] = (DWORD)head;
    it[1] = *(DWORD *)(char *)sentinel;

    for (;;)
    {
        DWORD node = it[1];
        if (it[0] == 0)
            F3InvalidParam();                  // the null-tag guard
        if (node == (DWORD)sentinel)
            break;                              // the end of the tree

        //  the alias guards -- dead in the reachable path (the node is never
        //  the sentinel here; the break above handles it), preserved for
        //  structural fidelity.
        if (it[0] != 0)
        {
            DWORD treeObj = *(DWORD *)it[0];      // head[0] = the tree object
            if (node == *(DWORD *)((char *)treeObj + 0x18))
                F3InvalidParam();
        }

        //  the node's key (payload word at +0x0C) -- passed by address to the
        //  deep replay leaves.  The deep chain is a [remaining stub]: the
        //  replay itself is not ported (see the header comment), so the walk
        //  does the iterator advance only.
        (void)*(DWORD *)((char *)node + 0x0C);

        if (it[0] != 0)
        {
            DWORD treeObj = *(DWORD *)it[0];
            if (node == *(DWORD *)((char *)treeObj + 0x18))
                F3InvalidParam();
        }

        //  advance the out-iterator to its in-order successor (in place).
        SubNodeIterNext(it);
    }
}


//  VectHashNone  (sub_7285F0, 0x7285F0 - 0x728673) -- the "NONE" hash + mask.
//  thiscall (this = the 8-byte {hash, masked} hash result in ECX).  Writes
//  [this] = hash, [this + 4] &= 0xFFFFFFE0, returns this.  The [this + 4]
//  word is left uninitialized on entry (the original reuses a local); here
//  we pass a fresh zeroed output so the result is deterministic.
//  [NOT byte-identical] placement-dependent (the F3AStringAssign call).
static DWORD *VectHashNone(DWORD *out)
{
    F3AString str;
    memset(&str, 0, sizeof(str));
    str.cap = 15;
    str.len = 0;
    str.u.buf[0] = 0;
    F3AStringAssign(&str, "NONE", 4);
    unsigned int hash = 0x811C9DC5u;
    const unsigned char *p = (const unsigned char *)str.u.buf;
    unsigned char c = *p;
    if (c != 0)
    {
        do
        {
            hash = hash * 0x1000193u;
            hash ^= c;
            p++;
            c = *p;
        }
        while (c != 0);
    }
    out[0] = hash;
    out[1] &= 0xFFFFFFE0u;
    return out;
}


//  VectSearchFirst  (sub_725BF0, 0x725BF0 - 0x725C41) -- the binary search
//  helper.  cdecl, 3 stack args (a1 = start, a2 = end, a3 = &key).  Searches
//  the 12-byte slots in [a1, a2) for the key at a3 -- returns the slot
//  pointer where the key was found (or the insertion position).
//  [NOT byte-identical] placement-dependent (the __security_cookie prologue).
static int VectSearchFirst(int a1, int a2, DWORD *a3)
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


//  VectFillRange  (sub_7259E0, 0x7259E0 - 0x7259F5) -- the fill helper.
//  cdecl, 3 stack args (a1 = start, a2 = end, a3 = &pattern).  Fills the
//  12-byte slots [a1, a2) with the pattern at a3 -- returns a2.
//  [NOT byte-identical] placement-dependent (the __security_cookie prologue).
static int VectFillRange(int a1, int a2, const DWORD *a3)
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


//  VectFillN  (sub_7274C0, 0x7274C0 - 0x7274E8) -- the count-fill helper.
//  stdcall, 3 stack args (a1 = start, a2 = count, a3 = &pattern).  Fills the
//  a2 slots at [a1, a1 + 12 * a2) with the pattern at a3 (the slot at
//  address 0 is skipped); returns a1 + 12 * a2.
//  [NOT byte-identical] placement-dependent.
static int VectFillN(int a1, int a2, const DWORD *a3)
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


//  VectShiftRange  (sub_727630, 0x727630 - 0x727647) -- the shift helper.
//  stdcall, 3 stack args (a1 = start, a2 = end, a3 = dest).  Shifts the
//  slots [a1, a2) into [a3, a3 + 12 * ((a2 - a1) / 12)) -- returns the end
//  of the destination region.
//  [NOT byte-identical] placement-dependent.
static int VectShiftRange(int a1, int a2, int a3)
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


//  VectRemoveBack  (sub_724B30, 0x724B30 - 0x724B8B) -- the remove-shift
//  helper (the sub_726A00 tail-call into sub_724B30).  cdecl, 3 stack args
//  (a1 = start, a2 = end, a3 = dest).  Shifts the slots [a1, a2) back into
//  [a3 - 12 * ((a2 - a1) / 12), a3) -- returns the start of the destination
//  region.
//  [NOT byte-identical] placement-dependent.
static int VectRemoveBack(int a1, int a2, int a3)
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


//  VectAllocSlots  (sub_722D50, 0x722D50 - 0x722D78) -- the LHAlloc wrapper.
//  cdecl, one stack arg (a1 = the slot count).  Returns LHAlloc(12 * a1)
//  (LHAlloc(0) when a1 == 0); throws std::bad_alloc() when the 12 * a1
//  would overflow.  [NOT byte-identical] placement-dependent (the
//  dword_1DDCFC8 hook + the vftable dispatch + std::_Throw).
static DWORD *VectAllocSlots(unsigned int a1)
{
    unsigned int v1 = a1;
    if (a1 != 0)
    {
        if (0xFFFFFFFFu / a1 < 0xC)
            throw std::bad_alloc();
    }
    else
    {
        v1 = 0;
    }
    return (DWORD *)LHAlloc(12 * v1);
}


//  VectTooLongThrow  (sub_728AD0, 0x728AD0 - 0x728B62) -- the "vector<T> too
//  long" throw.  noreturn.  Builds the length_error record {"vector<T> too
//  long"} -- throws std::length_error("vector<T> too long").  [NOT
//  byte-identical] placement-dependent (the dword_1DDCFC8 hook + the vftable
//  dispatch + std::_Throw -- not modeled here; the same emulation the
//  sibling SpeechBankThrowVectorTooLong helper uses).
static __declspec(noreturn) void VectTooLongThrow(void)
{
    throw std::length_error("vector<T> too long");
}


//  VectInsertSlot  (sub_729970, 0x729970 - 0x729BD5) -- the vector insert
//  path.  thiscall (this = the +0x58 vector block in ECX; the block's
//  words: [0] = the base pointer, [3] = the start slot pointer, [4] = the
//  end slot pointer, [5] = the capacity slot pointer), cdecl stack args
//  (a2 = the base pointer, a3 = the insertion position, a4 = the number of
//  slots to insert, a5 = the 12-byte insertion payload).  Fires the
//  "vector<T> too long" throw when the array would overflow.
//  [NOT byte-identical] placement-dependent (the E8 calls + the
//  __security_cookie prologue).
static int VectInsertSlot(int *this_, int a2, int a3, unsigned int a4, DWORD *a5)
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
            VectTooLongThrow();
        if (v7 >= v9 + a4)
        {
            // no growth needed — the capacity is enough
            v16 = *(__int64 *)a5;
            v17 = a5[2];
            if ((v8 - a3) / 12 >= a4)
            {
                this_[4] = VectShiftRange(v8 - 12 * a4, v8, v8);
                VectRemoveBack(a3, v8 - 12 * a4, v8);
                return VectFillRange(a3, a3 + 12 * a4, (DWORD *)&v16);
            }
            else
            {
                VectShiftRange(a3, v8, 12 * a4 + a3);
                VectFillN(this_[4], a4 - (this_[4] - a3) / 12, (DWORD *)&v16);
                this_[4] += 12 * a4;
                return VectFillRange(a3, this_[4] - 12 * a4, (DWORD *)&v16);
            }
        }
        else
        {
            // growth — allocate a bigger block, shift, fill, free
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
            v11 = (int)VectAllocSlots(v10);
            v12 = (a3 - this_[3]) / 12;
            VectFillN(v11 + 12 * v12, a4, (DWORD *)a5);
            VectShiftRange(this_[3], a3, v11);
            VectShiftRange(a3, this_[4], v11 + 12 * (a4 + v12));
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


//  VectOutIterator  (sub_725400, 0x725400 - 0x725464) -- the out iterator.
//  thiscall (this = a pointer to the 2-word {base, start} struct in ECX).
//  Writes a2[1] = the target slot pointer, *a2 = the base pointer, returns
//  a2.  [NOT byte-identical] placement-dependent (the __security_cookie
//  prologue + the invalid-parameter stand-in).
static DWORD *VectOutIterator(DWORD *this_, DWORD *a2, int a3)
{
    DWORD *v3 = (DWORD *)this_[0];
    int v4 = (int)this_[1];
    int v5 = 0;
    if (this_[0] != 0)
    {
        v5 = *v3;
    }
    else
    {
        F3InvalidParam();
    }
    int v6 = v4 + 12 * a3;
    int v7 = (v3 != 0) ? *v3 : 0;
    if (v6 > *(DWORD *)(v5 + 16) || v6 < *(DWORD *)(v7 + 12))
        F3InvalidParam();
    a2[1] = (DWORD)v6;
    *a2 = (DWORD)v3;
    return a2;
}


//  VectFindOrInsertSlot  (sub_72AAE0, 0x72AAE0 - 0x72AB85) -- the find-or-
//  insert wrapper.  thiscall (this = the +0x58 vector block in ECX), cdecl
//  stack args (a2 = the out pointer (the hash struct — repurposed as the
//  out), a3 = the base pointer, a4 = the insertion position, a5 = the
//  12-byte insertion payload).  [NOT byte-identical] placement-dependent
//  (the E8 calls + the __security_cookie prologue).
static DWORD *VectFindOrInsertSlot(DWORD *this_, DWORD *a2, DWORD a3, DWORD a4, DWORD *a5)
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
    VectInsertSlot((int *)this_, a3, a4, 1, a5);
    if (this_[3] > this_[4])
        F3InvalidParam();
    {
        DWORD out[2];   // the {base, start} struct for the out-iterator
        out[0] = this_[0];
        out[1] = this_[3];
        VectOutIterator(out, a2, v7);
    }
    return a2;
}


//  FindOrInsertNameBufferSlot  (sub_72B400, 0x72B400 - 0x72B559) -- the +0x58
//  vector find-or-insert helper.  thiscall (this = the +0x58 vector block in
//  ECX; the block's words: [0] = the base pointer, [1] = the base pointer
//  (via this + 1), [3] = the start slot pointer, [4] = the end slot
//  pointer, [5] = the capacity slot pointer), cdecl stack arg (a2 = a
//  pointer to the in-element's word0 — the key).  The hash struct returned
//  by VectHashNone is repurposed as the out pointer for the insert path.
//  [NOT byte-identical] placement-dependent (the E8 calls + the
//  __security_cookie prologue).
static DWORD *FindOrInsertNameBufferSlot(DWORD *this_, DWORD *a2)
{
    // the first hash call — repurposed as the out pointer for the insert path
    DWORD hashOut[2];
    memset(hashOut, 0, sizeof(hashOut));
    VectHashNone(hashOut);

    DWORD v5 = this_[5];          // the END (impl word 5)
    DWORD v8 = this_[4];          // the START (impl word 4)
    if (v8 > v5)
        F3InvalidParam();
    if (v8 > v5)
        F3InvalidParam();

    DWORD v9 = this_[1];          // the base pointer (impl word 1)
    DWORD searchResult = VectSearchFirst((int)v8, (int)v5, a2);
    DWORD v11 = this_[5];         // the END (same as v5)
    if (this_[4] > (unsigned int)v11)
        F3InvalidParam();
    if (v9 == 0)
        F3InvalidParam();

    if (searchResult != v11 && *(DWORD *)searchResult == *a2)
    {
        // the found path — the slot's first word matches the key
        if ((unsigned int)searchResult >= *(DWORD *)((char *)v9 + 16))
            F3InvalidParam();
        return (DWORD *)((char *)searchResult + 4);
    }

    // the insert path — the key is not in the array
    {
        DWORD out[2];   // the {base, start} struct for the out-iterator
        out[0] = this_[0];
        out[1] = this_[3];
        DWORD *v18 = VectFindOrInsertSlot(this_, hashOut, v9, (DWORD)searchResult, a2);
        int v19 = *(int *)v18;
        int v20 = 0;
        if (*(int *)v18 != 0)
            v20 = *(int *)v19;
        if (*(int *)(v18 + 1) >= *(int *)((char *)v20 + 16))
            F3InvalidParam();
        return (DWORD *)((char *)*(int *)(v18 + 1) + 4);
    }
}


//  SyncNameBufferSlot  (sub_71FD20, 0x71FD20 - 0x71FDF6) -- the +0x58 member
//  replay (cdecl, both blocks on the stack).  Walks the container's slots
//  [v2, v4) in order; for each slot, replays it into the impl's vector
//  (find-or-insert by key, writing the slot's words 1 and 2 into the
//  impl's matching slot).  [NOT byte-identical] placement-dependent (the E8
//  calls + the __security_cookie prologue).
static void SyncNameBufferSlot(const char *a1, DWORD *a2)
{
    int *v2 = (int *)a2[4];
    if ((unsigned int)v2 > (unsigned int)a2[5])
        F3InvalidParam();
    int *v3 = (int *)a2[1];
    for (;;)
    {
        int *v4 = (int *)a2[5];
        if ((unsigned int)a2[4] > (unsigned int)v4)
            F3InvalidParam();
        if (v3 == 0 || v3 != (int *)a2[1])
            F3InvalidParam();
        if (v2 == v4)
            break;
        int v5;
        if (v3 != 0)
            v5 = *v3;
        else
        {
            F3InvalidParam();
            v5 = 0;
        }
        if ((unsigned int)v2 >= *(DWORD *)(v5 + 16))
            F3InvalidParam();
        DWORD v9 = *v2;
        int v6;
        if (v3 != 0)
            v6 = *v3;
        else
        {
            F3InvalidParam();
            v6 = 0;
        }
        if ((unsigned int)v2 >= *(DWORD *)(v6 + 16))
            F3InvalidParam();
        DWORD *v7 = FindOrInsertNameBufferSlot((DWORD *)a1, &v9);
        *v7 = v2[1];
        v7[1] = v2[2];
        int v8;
        if (v3 != 0)
            v8 = *v3;
        else
        {
            F3InvalidParam();
            v8 = 0;
        }
        if ((unsigned int)v2 >= *(DWORD *)(v8 + 16))
            F3InvalidParam();
        v2 += 3;
    }
}


//  SpeechBankWideAssign (sub_435B20) is defined later in the file; forward
//  declare it for the +0x94 member replay below.
extern F3WString *SpeechBankWideAssign(F3WString *dst, const F3WString *src,
                                       unsigned int offset, unsigned int count);


//  sub_5AA1A0 -- the impl's name-map tree find-or-insert (the +0x94 member
//  sync's deep step).  The deep dependency chain (sub_5AAB20 /
//  NameMapInsertHinted (sub_5AA950) -> NameMapInsertNode (sub_5AB750) /
//  NameMapInsertKeyValue (sub_5AB4F0) / NameMapIterPrev (sub_5AC7C0) /
//  NameMapIterEqual (sub_5AAD40) / NameMapNodeConstruct (sub_5ACBB0) -- the
//  tree find-or-insert with red-black rebalance + the "too long" exception
//  path) is all implemented in engine/namemap.cpp now, including sub_5AA1A0
//  itself (NameMapTreeFindOrInsert) and its sub_5AAB20 hint search, so this
//  wrapper just forwards: it returns the destination node's payload pointer
//  (node + 0x10), inserting a default-constructed entry when the key is new.
static void *NameMapTreeSyncFindOrInsert(const char *obj, unsigned int key)
{
    return NameMapTreeFindOrInsert((void *)obj, key);
}


//  sub_720010 -- the +0x94 NameMap-collection member replay (cdecl; the impl's
//  +0x94 slot as the int arg, the container's +0x94 slot as the _DWORD **).
//  The replay: walk the container's NameMap tree in order from the leftmost
//  node while the current node is not the sentinel.  For each node, extract its
//  key (node + 0x0C), find-or-create the corresponding node in the impl's tree
//  (sub_5AA1A0 -- [remaining stub]), and copy the container's node payload
//  (node + 0x10) into the impl's destination payload
//  (SpeechBankWideAssign, offset 0, count 0xFFFFFFFF).  The iterator advances
//  via NameMapIterNext; the walk exits when the current node is the sentinel
//  (the end of the tree).  The invalid-iterator guard (null tag ->
//  __invalid_parameter_noinfo) is preserved.
//  [NOT byte-identical] placement-dependent (the E8 calls to sub_5AA1A0 /
//  SpeechBankWideAssign / NameMapIterNext + the __security_cookie prologue).
static void SyncNameMapCollection(const char *a1, DWORD **a2)
{
    (void)a1;
    DWORD *tree = (DWORD *)a2;                    // the container's tree object
    DWORD sentinel = tree[6];                     // the container's sentinel slot

    //  the out-iterator {tag, node} -- tag = the head node block (the container's
    //  tree's +0x00), node = the leftmost node (the sentinel's left).
    DWORD it[2];
    it[0] = tree[0];                              // the head node block pointer
    it[1] = *(DWORD *)sentinel;                   // the leftmost node

    for (;;)
    {
        DWORD current = it[1];
        if (it[0] == 0)
            F3InvalidParam();                     // the null-tag guard
        if (current == sentinel)
            break;                                // the end of the tree

        DWORD key = *(DWORD *)((char *)current + 0x0C);   // the node's key

        void *dst = NameMapTreeSyncFindOrInsert(a1, key);
        if (dst != 0)
            SpeechBankWideAssign((F3WString *)dst,
                                 (const F3WString *)((char *)current + 0x10),
                                 0, 0xFFFFFFFFu);

        //  advance the out-iterator (the in-order successor).
        NameMapIterNext(it);
    }
}


//  SyncImplWithBankContainer  (0x7217B0 - 0x721833)  -- the deep "sync the
//  impl's bank container with the just-built stack container" step:
//  CsGuardAcquire the impl's +0xB4 critical section, then replay the +0x1C /
//  +0x74 / +0x58 / +0x94 members (SyncBankStringCollection /
//  SyncSubNodeCollection / SyncNameBufferSlot / SyncNameMapCollection),
//  CsGuardRelease, return 1.  The original is thiscall + retn 4 (the impl in
//  ECX, the stack container on the stack) with a __security_cookie
//  prologue.  [NOT byte-identical] placement-dependent (the E8 calls + the
//  __security_cookie prologue).  SyncNameBufferSlot (0x71FD20) is implemented
//  (its find-or-insert chain: VectHashNone / VectSearchFirst /
//  VectFillRange / VectFillN / VectShiftRange / VectRemoveBack /
//  VectAllocSlots / VectTooLongThrow / VectInsertSlot / VectOutIterator /
//  VectFindOrInsertSlot / FindOrInsertNameBufferSlot); SyncSubNodeCollection
//  (0x720250) is implemented (the outer in-order walk + the SubNodeIterNext
//  iterator advance; its deep +0x74 insert/replay chain sub_72D7A0 / sub_72A800
//  remains a [remaining stub]); SyncBankStringCollection (sub_72C5F0, outer two-
//  phase walk + the element build + the fast/full insert paths with the deep
//  OutIteratorAdvance (sub_72B820 -- outer faithful, the deep sub_72AD70 cursor-
//  advance step (CursorTreeInsertHinted) implemented) / sub_72B660 (BankEntryFindOrInsert
//  -- implemented in gamemain_videos.cpp) / OutIteratorCloseout steps) is now
//  implemented; only the SyncNameMapCollection find-or-insert
//  step (sub_5AA1A0) remains a no-op stub.
static char SyncImplWithBankContainer(int impl, void *container)
{
    F3CsGuard guard;
    CsGuardAcquire(&guard, (CRITICAL_SECTION *)((char *)impl + 0xB4), 0);
    SyncBankStringCollection((char *)impl + 0x1C, (DWORD *)((char *)container + 0x1C));
    SyncSubNodeCollection((char *)container + 0x74, (DWORD *)((char *)impl + 0x74));
    SyncNameBufferSlot((char *)impl + 0x58, (DWORD *)((char *)container + 0x58));   // sub_71FD20 (implemented)
    SyncNameMapCollection((char *)impl + 0x94, (DWORD **)((char *)container + 0x94));
    CsGuardRelease(&guard);
    return 1;
}


static char ReloadTextBookBank(int entry, int container)
{
    void *collection = GetVfsArchiveCollection();                 // sub_180D9B0
    F3WString name;
    F3WStringFromAnsi(&name, "language\\text\\book.babel");       // sub_5AF180 + sub_4357C0
    void *outEntry = 0;
    VfsReloadFileEntry(collection, &outEntry, (void *)entry, &name);   // sub_180D220
    if (name.cap >= 8)                                            // the cap >= 8 LHFree idiom
        LHFree((void *)name.u.ptr);
    if (outEntry != 0)
    {
        char buf[0xF0];
        InitBankContainer(buf, 50, 0x4000);                       // sub_7201B0
        ReloadBankContainerEntry(buf, (int)outEntry);             // sub_721F60 (implemented; the +0x1C member-sync leaf [implemented-with-stubs], the +0x58 / +0x74 / +0x94 members [implemented-with-stubs] + the self-ref iteration [remaining stubs])
        SyncImplWithBankContainer(container, buf);                // sub_7217B0 (implemented; SyncNameBufferSlot [implemented] + SyncSubNodeCollection [implemented-with-stub] + SyncNameMapCollection [implemented-with-stub] + SyncBankStringCollection [implemented-with-stub])
        DestroyBankContainer(buf);                                // sub_626EF0
        if (outEntry != 0)
            ((void (WINAPI *)(void *))F3_VT(outEntry)[2])(outEntry);   // the entry's vtable slot 2 (stdcall)
    }
    return 1;
}


//  RegisterBankContainer  (0x719D70 - 0x719D9D)  -- register the bank
//  container with the global file subsystem: the collection mount
//  (FileSubsysMountCollection (0x1801620) with the ReloadTextBookBank
//  callback), and when the mount produced an entry, dispatch its vtable slot 2
//  (thiscall, the entry also as the stack arg).  Returns the dispatch (or the
//  entry pointer).
//  [NOT byte-identical] placement-dependent (the E8 calls + the entry vtable
//  dispatch).
extern int RegisterBankContainer(int impl)
{
    void *fs = GetFileSubsystem(0);
    void *out = 0;
    FileSubsysMountCollection(fs, &out, (unsigned char (__cdecl *)(int, int))ReloadTextBookBank, impl);
    if (out != 0)
    {
        void **vt = (void **)(*(void **)out);
        return (int)((int(__thiscall *)(void *, int))vt[2])(out, (int)out);
    }
    return (int)out;
}


// 0x20FD138 (dword_20FD138): the data-archive shared slot -- the slot the
// MountAnimsBank publish (SetSharedSlot / CopySharedSlot / ReleaseSharedSlot)
// writes the "data\\" archive into.  Sibling of the dword_1DBE2CC settings
// base (g_unk_1DBE2CC).
static F3SharedBuffer *g_dword_20FD138 = 0;


// 0x1DBD0E8 (unk_1DBD0E8): the 4-byte global the GlobalVfsRegistration
// thunk reads -- the original types it as char ** (the slot stores a pointer
// to the ANSI string the registration converts).  Left null in this build
// (the caller never sets it), so the registration always takes its default
// (empty) string path.
static char **g_unk_1DBD0E8 = 0;


//  the forward declarations for the deep leaves (declared later in the file)
//  RecordArrayAppend  (sub_56FB30, 0x56FB30 - 0x56FBA8) -- the record-array
//  append helper: takes the array record (this = &record + 0x2C for the
//  speech-bank record, this = &outblock + 0x28 for the out block) and the out
//  slot for the record's new value (&v10).  Writes the new value into the
//  array slot the write position points at (slot = [this+0x10]), AddRefs it
//  through its vtable slot 1 (offset 4, stdcall), then advances the write
//  position.  The overflow path -- the record-array growth chain
//  (sub_571B10 -> sub_5733C0 / sub_573B10 -> sub_573600 / sub_574870 /
//  sub_575950 / sub_5759A0 / sub_576340 / sub_571C40, with the dword_2075B24
//  heap-table free slot) -- is [remaining stub], out of scope.  The growth
//  chain is dead in this build (the bank handle is 0, so the slot-10 dispatch
//  block -- and with it the call site -- never fires).
//  The original is a __thiscall function with one stack arg (the out slot).
static DWORD RecordArrayAppend(DWORD *rec, DWORD *outSlot)
{
    unsigned int v3 = rec[3];                          // the count
    unsigned int v5raw = rec[4];                       // the write position
    unsigned int result;
    //  the capacity value (the SAR idiom: arithmetic shift on the signed difference)
    if (v3 != 0)
        result = (unsigned int)((int)(rec[5] - v3) >> 2);
    else
        result = 0;
    unsigned int *v5 = (unsigned int *)v5raw;
    //  the overflow path fires when the write position stays at/past capacity
    unsigned int gap = (unsigned int)((int)(v5raw - v3) >> 2);
    if (gap >= result)
    {
        //  overflow path -- the record-array growth chain (sub_571B10) is out
        //  of scope.  [remaining stub]
        return 0;
    }
    if (v5 != 0)
    {
        result = *outSlot;
        *v5 = *outSlot;
        if (result != 0)
            result = (unsigned int)((int (__stdcall *)(unsigned int))F3_VT((void *)result)[1])(result);   // the slot's vt[1] (AddRef)
    }
    rec[4] = (DWORD)(v5 + 1);
    return result;
}


extern void *GetVfsArchiveCollection(void);

extern void *VfsEntryLoad(void *collection, void **out, int a2, F3WString *path);

extern void *LookupBnk(void *out, void *queryObj, void *nameBuf, int flags);

extern F3SharedBuffer **GetArchiveSlot(F3SharedBuffer **out);


//  sub_61B730 (0x61B730 - 0x61B851) -- AnimsBankMount: the per-entry
//  "fable2_anims.bnk" mount callback: takes the file-entry handle and the
//  64-byte out block, resolves the archive slot, registers the entry against
//  the wide outblock (the GetVfsArchiveCollection / VfsEntryLoad / sub_1806060
//  / GetArchiveSlot / LHFree / vtable-dispatch chain), and writes the
//  wide-outblock record over the caller's 64-byte out block.  The bank
//  lookup (sub_1806060, implemented in engine/gamemain_filesys.cpp) is itself
//  real and its BankFileSystemOpen chain (sub_1805950 + its ~12 leaf helpers)
//  and the 1,655 B CBankFileSystem clone ctor sub_1804D40 (with the clone's
//  leaf family) are implemented; the record-array append (RecordArrayAppend, sub_56FB30)
//  is implemented for the happy path (the overflow growth chain stays
//  [remaining stub]).  In this build the archive slot is null and the
//  bank handle is 0, so the whole slot-10 dispatch block is dormant (identical
//  to the no-op tail the original falls through to).
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  GetVfsArchiveCollection / GetArchiveSlot / LHFree / the stubbed leaves +
//  the __security_cookie prologue).
//  IDA renamed sub_61B730 -> AnimsBankMount.
extern unsigned char AnimsBankMount(int entry, int out)
{
    //  the 36-byte resolved wide string the per-entry load builds (the out
    //  block -- a separate block from the caller's path block)
    F3WString dest;
    memset(&dest, 0, sizeof(dest));
    //  the path = the caller's 64-byte out block (the wide string from
    //  OutBlockInit -- the per-entry load's source)
    F3WString *src = (F3WString *)out;

    GetVfsArchiveCollection();                                     // the collection

    //  the per-entry VFS load: hash the path, look the entry up in the
    //  collection, and write the resolved wide string into the dest block.
    VfsEntryLoad(GetVfsArchiveCollection(), (void **)&dest, entry, src);   // sub_180D3F0

    //  sub_1806060: the handle comes back through the out slot and the
    //  original dereferences the returned slot (0x61B76F: `mov esi,[eax]`)
    //  -- v2 is the handle itself, never the slot address.
    DWORD slotOut = 0;
    LookupBnk((void *)&slotOut, (void *)(DWORD)entry, (void *)&dest,
              (DWORD)((DWORD *)out)[0x24 / 4]);
    DWORD v2 = slotOut;
    DWORD v10 = v2;

    if (v2 != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)v2)[1])((void *)v2);   // the bank handle's slot 1 (AddRef)
    if (slotOut != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)slotOut)[2])((void *)slotOut);   // the slot's slot 2 (Release)

    if (v2 != 0)
    {
        DWORD v3 = (DWORD)(*GetArchiveSlot((F3SharedBuffer **)&slotOut));   // sub_180AC90

        //  the wide-string name block (v6): pre-seed the empty SSO layout
        //  (cap 7 / len 0 / SSO word 0).
        BYTE nameBlock[36];
        memset(nameBlock, 0, sizeof(nameBlock));
        *(WORD *)(nameBlock + 0x04) = 0;
        ((DWORD *)nameBlock)[0x14 / 4] = 0;                            // len = 0
        ((DWORD *)nameBlock)[0x18 / 4] = 7;                            // cap = 7

        //  the slot-10 ("add archive") thiscall dispatch on the archive
        //  manager -- dead in this build (the archive slot is null, the
        //  success path is never reached).  Faithful reproduction.
        typedef void (__thiscall *F3ArchiveAddArchiveFn)(void *this_, DWORD handle,
                                                         F3WString *name, int f1, int f2);
        F3ArchiveAddArchiveFn fn = (F3ArchiveAddArchiveFn)F3_VT((void *)(DWORD)v3)[10];
        fn((void *)(DWORD)v3, v2, (F3WString *)nameBlock, 2, 1);

        if (((DWORD *)nameBlock)[0x18 / 4] >= 8)
            LHFree((void *)((DWORD *)nameBlock)[0x04 / 4]);

        //  reset to the empty SSO layout
        ((DWORD *)nameBlock)[0x14 / 4] = 0;
        ((DWORD *)nameBlock)[0x18 / 4] = 7;
        *(WORD *)(nameBlock + 0x04) = 0;

        if (slotOut != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)slotOut)[2])((void *)slotOut);   // the slot's slot 2 (Release)

        RecordArrayAppend((DWORD *)((BYTE *)out + 0x28), &v10);              // sub_56FB30
        if (v10 != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)v10)[2])((void *)v10);   // the record's slot 2 (Release)
    }

    //  the tail: the original reads the 36-byte out block's cap field
    //  (+0x18) and frees the block's +0x04 pointer when it is >= 8 -- the
    //  same idiom as OutBlockDtor.
    if (dest.cap >= 8)
        LHFree((void *)dest.u.ptr);

    return 1;
}



//  SpeechBankWideAssign (sub_435B20) is defined later in the file; forward
//  declare it for the out-block init and the record build below.
extern F3WString *SpeechBankWideAssign(F3WString *dst, const F3WString *src,
                                       unsigned int offset, unsigned int count);


//  OutBlockInit  (0x625D10 - 0x625D82)  -- the 64-byte out-block init: the
//  36-byte F3WString wide-string build folded into the out block.  Pre-seeds
//  the +0x14 (len) / +0x18 (cap) / +0x04 (SSO buf word) fields, assigns the
//  source wide string into the block (SpeechBankWideAssign, the string-assign
//  core -- the original's thiscall this=ctx, src/offset/count on the stack),
//  then copies the source's e1/e2 words (+0x1C / +0x20), stores the third
//  stack arg (a3) at +0x24, builds the 4-byte self-ref wrapper block at +0x28
//  (LHAlloc(4): the wrapper holds &block.selfRef, the block's selfRef = the
//  wrapper; NULL -> selfRef = 0), zeroes +0x34 / +0x38 / +0x3C, and returns
//  the block.  [NOT byte-identical] placement-dependent (the E8 calls to
//  SpeechBankWideAssign / LHAlloc).
extern F3WString *OutBlockInit(F3WString *obj, const F3WString *src, int a3)
{
    DWORD *this_ = (DWORD *)obj;
    this_[0x18 / 4] = 7;                            // +0x18 = 7 (cap pre-seed)
    this_[0x14 / 4] = 0;                            // +0x14 = 0 (len pre-seed)
    *(WORD *)((BYTE *)this_ + 0x04) = 0;            // +0x04 = 0 (word, SSO buf)

    SpeechBankWideAssign(obj, src, 0, 0xFFFFFFFFu);

    this_[0x1C / 4] = src->e1;                      // +0x1C = the source's e1
    this_[0x20 / 4] = src->e2;                      // +0x20 = the source's e2
    this_[0x24 / 4] = a3;                           // +0x24 = a3

    BYTE *selfRefBlock = (BYTE *)obj + 0x28;
    void *blk = LHAlloc(4);
    if (blk != 0)
    {
        *(void **)blk = selfRefBlock;               // the wrapper holds &obj.selfRef
        *(void **)selfRefBlock = blk;               // the block's selfRef = blk
    }
    else
    {
        *(void **)selfRefBlock = 0;
    }

    this_[0x34 / 4] = 0;                             // +0x34 = 0
    this_[0x38 / 4] = 0;                             // +0x38 = 0
    this_[0x3C / 4] = 0;                             // +0x3C = 0
    return obj;
}


//  GlobalZeroInit  (0x18E3860 - 0x18E38DD)  -- the global-zero-init: memsets the
//  0x200000-byte region at dword_1E63030, sets dword_1E2F028 = &dword_1E63030,
//  dword_1E63030/34 = 0, dword_1E63038 = 0x200000, memsets 0x4000 at dword_1E3F030
//  and 0x20000 at unk_1E43030, links the self-referential 32-byte pointers from
//  &unk_1E4304C up to &dword_1E6302C (*result = result + 4, step 0x20), sets
//  dword_1E2F024 = &unk_1E43030, and returns the final result pointer.
//  [NOT byte-identical] placement-dependent (the three E8 calls to _memset + the
//  absolute ops on the high-VA globals g_dword_1E63030 / g_dword_1E3F030 /
//  g_unk_1E43030 / g_dword_1E2F024 / g_dword_1E2F028).
static DWORD g_dword_1E63030[0x200000 / 4] = {0};   // 0x1E63030 -- the 2MB region

static DWORD g_dword_1E3F030[0x4000 / 4]  = {0};   // 0x1E3F030 -- the 16KB region

static DWORD g_unk_1E43030[0x20000 / 4]   = {0};   // 0x1E43030 -- the 128KB region

static DWORD g_dword_1E2F024 = 0;                   // 0x1E2F024 -- dword_1E2F024

static DWORD g_dword_1E2F028 = 0;                   // 0x1E2F028 -- dword_1E2F028


static int GlobalZeroInit(void)
{
    // memset the 2MB region at dword_1E63030 (0x1E63030..0x1E83030)
    memset(g_dword_1E63030, 0, 0x200000u);

    // dword_1E2F028 = &dword_1E63030
    g_dword_1E2F028 = (DWORD)g_dword_1E63030;

    // dword_1E63030 = 0, dword_1E63034 = 0, dword_1E63038 = 0x200000
    g_dword_1E63030[0] = 0;
    g_dword_1E63030[1] = 0;
    g_dword_1E63030[2] = 0x200000u;

    // memset the 16KB region at dword_1E3F030 (args pushed before the stores, called after)
    memset(g_dword_1E3F030, 0, 0x4000u);

    // memset the 128KB region at unk_1E43030 (0x1E43030..0x1E63030)
    memset(g_unk_1E43030, 0, 0x20000u);

    // self-referential links: result = &unk_1E4304C;
    // do { *result = result + 4; result += 0x20; } while (result < &dword_1E6302C)
    BYTE *result = (BYTE *)g_unk_1E43030 + 0x1C;      // &unk_1E4304C (offset 0x1C into the region)
    BYTE *end = (BYTE *)g_unk_1E43030 + 0x1FFFC;       // &dword_1E6302C (offset 0x1FFFC into the region)
    do
    {
        *(DWORD *)result = (DWORD)(result + 4);
        result += 0x20;                                 // 32-byte step per entry
    }
    while (result < end);

    // dword_1E2F024 = &unk_1E43030
    g_dword_1E2F024 = (DWORD)g_unk_1E43030;

    return (int)(DWORD)result;
}


//  InitGlobalsOnce  (0x18EBEB0 - 0x18EBEC6)  -- the one-shot global-init thunk:
//  reads byte_2075F28; when it is clear, runs the global-zero-init
//  (GlobalZeroInit) once, then sets byte_2075F28 = 1.  The return value
//  is the init's result (the final result pointer; the caller ignores it).
//  [NOT byte-identical] placement-dependent (the E8 call to the init callee +
//  the absolute store/load of the high-VA flag byte g_byte_2075F28).
static int InitGlobalsOnce(void)
{
    int result = 0;
    if (g_byte_2075F28 == 0)
        result = GlobalZeroInit();
    g_byte_2075F28 = 1;
    return result;
}


//  GlobalVfsRegistration  (0x18ED640 - 0x18EDA79)  -- the global VFS
//  registration thunk: LHAlloc(84) + VirtualFileSystemCtor (the 84-byte VFS
//  object), publish it in the 0x20FD080 slot (the previous holder's release is
//  dormant here -- the fresh VFS carries a placeholder vtable), build the
//  ANSI string from the caller's slot (defaulting to an empty string), build
//  the 68-byte record (sub_56E2A0, implemented below), free the source
//  wide-string buffer (the cap >= 8 LHFree idiom), mount the file-subsystem
//  collection over the record (FileSubsysMountCollection with the
//  SpeechBankMountCallback (sub_18EC4D0, implemented below) callback), and
//  release the record's heap buffer.
//  The vt[6] collection-iterator loop and the vt[4] per-entry dispatch are
//  dormant in this build (the fresh VFS carries a placeholder vtable, so
//  they cannot be safely performed), as is the per-entry refcount chain
//  (MemoryFileReleaseStreamMember / sub_18DD8A0 / sub_18DC400 / sub_575680 / sub_570D30 /
//  sub_56E380).
//  [NOT byte-identical] placement-dependent (the E8 calls to LHAlloc /
//  VirtualFileSystemCtor / F3WStringFromAnsi / FileSubsysMountCollection /
//  LHFree + the __security_cookie prologue).
extern void *VirtualFileSystemCtor(void *obj);


static DWORD g_dword_20FD080 = 0;   // 0x20FD080 -- the published VFS object

static BYTE  g_byte_2122F24 = 0;     // 0x2122F24 -- the legacy-streaming flag

static DWORD g_dword_2122F20 = 0;    // 0x2122F20 -- the per-entry counter

static DWORD g_dword_20FD164 = 0;    // 0x20FD164 -- the collection range begin

static DWORD g_dword_20FD168 = 0;    // 0x20FD168 -- the collection range end


//  sub_56E2A0 (0x56E2A0 - 0x56E323) -- the 68-byte record builder: the wide
//  string is copied into the record (as an F3WString at +0x00), the e1/e2
//  words ride along (+0x1C / +0x20), +0x24 = 1, +0x28 = the VFS object, a
//  4-byte self-ref wrapper block is allocated at +0x2C, and the +0x38 / +0x3C
//  / +0x40 words are zeroed.  The original's vt[1] dispatch on the VFS object
//  is dormant in this build (the fresh VFS carries a placeholder vtable).
static void SpeechBankRecordBuild(F3WString *src, BYTE *rec, DWORD vfsObj)
{
    DWORD *r = (DWORD *)rec;
    r[0x18 / 4] = 7;                               // +0x18 = 7 (the cap word pre-seed)
    r[0x14 / 4] = 0;                               // +0x14 = 0
    *(WORD *)((BYTE *)rec + 0x04) = 0;             // +0x04 = 0 (word)
    SpeechBankWideAssign((F3WString *)rec, src, 0, 0xFFFFFFFFu);
    r[0x1C / 4] = src->e1;                         // +0x1C = the source's e1
    r[0x20 / 4] = src->e2;                         // +0x20 = the source's e2
    r[0x24 / 4] = 1;                               // +0x24 = 1
    r[0x28 / 4] = vfsObj;                          // +0x28 = the VFS object
    // (the original's vt[1] dispatch on vfsObj -- dormant here: placeholder vtable)
    BYTE *selfRefBlock = (BYTE *)rec + 0x2C;
    void *blk = LHAlloc(4);
    if (blk != 0)
    {
        *(void **)blk = selfRefBlock;              // the wrapper holds &rec.selfRef
        *(void **)selfRefBlock = blk;              // the record's selfRef = blk
    }
    else
    {
        *(void **)selfRefBlock = 0;
    }
    r[0x38 / 4] = 0;                               // +0x38 = 0
    r[0x3C / 4] = 0;                               // +0x3C = 0
    r[0x40 / 4] = 0;                               // +0x40 = 0
}


//  SpeechBankMountCallback  (sub_18EC4D0, 0x18EC4D0 - 0x18EC5C7)  -- the per-entry
//  mount callback for the speech-bank table pass (the FileSubsysMountCollection
//  callback for the SpeechBankRecordMount collection mount over the 68-byte
//  speech-bank record): takes the file-entry handle and the 68-byte record,
//  resolves the archive slot via the GetVfsArchiveCollection / VfsEntryLoad /
//  sub_1806060 / sub_56FB30 chain, and dispatches the vt-10 ("add archive")
//  thiscall method on the record's +0x28 VFS object (this = the VFS object, the
//  bank handle, the SSO wide-string name block, 2, 1), then releases the
//  record's array (sub_56FB30) and returns 1.  Contrast with AnimsBankMount
//  (sub_61B730): the archive manager slot is taken from the record's +0x28 VFS
//  object directly (not GetArchiveSlot), the SSO wide-string name block is NOT
//  reset after the slot-10 dispatch, the slot's slot-2 release is NOT repeated
//  after the dispatch, and the record-array append's this = &record + 0x2C
//  (not +0x28).  The bank lookup (sub_1806060, implemented in
//  engine/gamemain_filesys.cpp) is itself real but its BankFileSystemOpen
//  chain (sub_1805950 + its ~15 leaves) stays a [remaining stub]; the
//  record-array append (sub_56FB30) is implemented for the happy path (the
//  overflow growth chain stays [remaining stub]).  In this build the bank handle is 0 so the
//  whole slot-10 dispatch block is dormant (identical to the no-op tail the
//  original falls through to).
//  The original is a cdecl function with a __security_cookie prologue, this
//  in ECX for the slot-10 dispatch.  [NOT byte-identical] placement-dependent
//  (the E8 calls to GetVfsArchiveCollection / LookupBnk / LHFree / the stubbed
//  leaves + the __security_cookie prologue).
//  IDA renamed sub_18EC4D0 -> SpeechBankMountCallback.
static unsigned char SpeechBankMountCallback(int entry, int record)
{
    //  the 36-byte resolved wide string the per-entry load builds (the out
    //  block -- a separate block from the record's path slot)
    F3WString dest;
    memset(&dest, 0, sizeof(dest));
    //  the path = the record's wide string (the per-entry load's source)
    F3WString *src = (F3WString *)record;

    GetVfsArchiveCollection();                                     // the collection

    //  the per-entry VFS load: hash the path, look the entry up in the
    //  collection, and write the resolved wide string into the dest block.
    VfsEntryLoad(GetVfsArchiveCollection(), (void **)&dest, entry, src);   // sub_180D3F0

    //  sub_1806060: the handle comes back through the out slot and the
    //  original dereferences the returned slot (0x18EC50F: `mov edi,[eax]`)
    //  -- v2 is the handle itself, never the slot address.
    DWORD slotOut = 0;
    LookupBnk((void *)&slotOut, (void *)(DWORD)entry, (void *)&dest,
              (DWORD)((DWORD *)record)[0x24 / 4]);
    DWORD v2 = slotOut;
    DWORD v10 = v2;

    if (v2 != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)v2)[1])((void *)v2);   // the bank handle's slot 1 (AddRef)
    if (slotOut != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)slotOut)[2])((void *)slotOut);   // the slot's slot 2 (Release)

    if (v2 != 0)
    {
        //  the record's +0x28 VFS object (the vt-10 dispatch this) -- dead
        //  in this build (the VFS object is dormant, the success path is
        //  never reached).  Faithful reproduction.
        DWORD v3 = (DWORD)((DWORD *)record)[0x28 / 4];

        //  the wide-string name block (v6): pre-seed the empty SSO layout
        //  (cap 7 / len 0 / SSO word 0).
        BYTE nameBlock[36];
        memset(nameBlock, 0, sizeof(nameBlock));
        *(WORD *)(nameBlock + 0x04) = 0;
        ((DWORD *)nameBlock)[0x14 / 4] = 0;                            // len = 0
        ((DWORD *)nameBlock)[0x18 / 4] = 7;                            // cap = 7

        //  the slot-10 ("add archive") thiscall dispatch on the VFS object --
        //  dead in this build (the VFS object is null, the success path is
        //  never reached).  Faithful reproduction.
        typedef void (__thiscall *F3ArchiveAddArchiveFn)(void *this_, DWORD handle,
                                                         F3WString *name, int f1, int f2);
        F3ArchiveAddArchiveFn fn = (F3ArchiveAddArchiveFn)F3_VT((void *)(DWORD)v3)[10];
        fn((void *)(DWORD)v3, v2, (F3WString *)nameBlock, 2, 1);

        if (((DWORD *)nameBlock)[0x18 / 4] >= 8)
            LHFree((void *)((DWORD *)nameBlock)[0x04 / 4]);

        RecordArrayAppend((DWORD *)((BYTE *)record + 0x2C), &v10);              // sub_56FB30
        if (v10 != 0)
            ((void (WINAPI *)(void *))F3_VT((void *)v10)[2])((void *)v10);   // the record's slot 2 (Release)
    }

    //  the tail: the original reads the 36-byte out block's cap field
    //  (+0x18) and frees the block's +0x04 pointer when it is >= 8 -- the
    //  same idiom as OutBlockDtor.
    if (dest.cap >= 8)
        LHFree((void *)dest.u.ptr);

    return 1;
}


//  CollectionRangeSlotSwap  (sub_5775F0, 0x5775F0 - 0x577714)  -- the
//  refcounted shared-object swap of two 8-byte collection-range slots:
//  exchanges the shared-object pointer (the slot's +4 word, i.e. the value the
//  +4 word holds -- a pointer to the shared object) between the two slots and
//  rebalances the two objects' refcounts (the object's +4 word), dispatching
//  the shared object's vtable slot 1 (offset 4, thiscall: the object as the
//  argument, no stack args) when a refcount reaches zero.  This is the deep
//  leaf of CollectionRangeKeySwap / CollectionRangePartition.
//  [NOT byte-identical] placement-dependent (the __security_cookie prologue,
//  the InterlockedIncrement / InterlockedDecrement IAT slots and the
//  vtable-slot-1 destructor dispatch).
static void CollectionRangeSlotSwap(volatile DWORD **a1, volatile DWORD **a2)
{
    typedef void (__thiscall *F3DestroyFn)(void *this_);
    if (a2 == a1)
        return;
    volatile DWORD *v2 = *a2;                                // the shared object at slot a2
    if (v2 != 0)
        InterlockedIncrement((volatile LONG *)(v2 + 1));     // refcount(v2) + 1
    volatile DWORD *v3 = *a2;
    if (*a2 != *a1)
    {
        if (v3 != 0)
        {
            if (InterlockedDecrement((volatile LONG *)(v3 + 1)) == 0)
                (*(F3DestroyFn)F3_VT((void *)v3)[1])((void *)v3);
            *a2 = 0;
        }
        volatile DWORD *v4 = *a1;
        *a2 = *a1;
        if (v4 != 0)
            InterlockedIncrement((volatile LONG *)(v4 + 1));
    }
    volatile DWORD *v5 = *a1;
    if (*a1 != v2)
    {
        if (v5 != 0)
        {
            if (InterlockedDecrement((volatile LONG *)(v5 + 1)) == 0)
                (*(F3DestroyFn)F3_VT((void *)v5)[1])((void *)v5);
            *a1 = 0;
        }
        *a1 = v2;
        if (v2 != 0)
            InterlockedIncrement((volatile LONG *)(v2 + 1));
    }
    if (v2 != 0)
    {
        if (InterlockedDecrement((volatile LONG *)(v2 + 1)) == 0)
            (*(F3DestroyFn)F3_VT((void *)v2)[1])((void *)v2);
    }
}


//  CollectionRangeKeySwap  (sub_5770C0, 0x5770C0 - 0x577133)  -- the 3-slot
//  key permutation of the 8-byte collection-range slots (a3 / a5 / a7 = the
//  three 8-byte slot pointers; the keys at slot +0 and the shared-object
//  pointers at slot +4): walks the three slots and, whenever the +0 key at a
//  slot is smaller than the +0 key at the slot before it, swaps the keys of
//  the two slots and swaps their shared-object pointers (through
//  CollectionRangeSlotSwap).  The slots are re-checked after each swap.
//  [NOT byte-identical] placement-dependent (the __security_cookie prologue,
//  the CollectionRangeSlotSwap E8 call).
static void CollectionRangeKeySwap(int a1, int a2, char *a3, int a4, char *a5, int a6, char *a7)
{
    (void)a1; (void)a2; (void)a4; (void)a6;
    char *v7 = a5;
    DWORD v8 = *(DWORD *)a5;
    char *v9 = a3;
    if (*(DWORD *)a5 < *(DWORD *)a3 && a5 != a3)
    {
        *(DWORD *)a5 = *(DWORD *)a3;
        *(DWORD *)a3 = v8;
        CollectionRangeSlotSwap((volatile DWORD **)(a3 + 4), (volatile DWORD **)(a5 + 4));
        v7 = a5;
        v9 = a3;
    }
    if (*(DWORD *)a7 < *(DWORD *)v7 && a7 != v7)
    {
        DWORD v10 = *(DWORD *)a7;
        *(DWORD *)a7 = *(DWORD *)v7;
        *(DWORD *)v7 = v10;
        CollectionRangeSlotSwap((volatile DWORD **)(v7 + 4), (volatile DWORD **)(a7 + 4));
        v7 = a5;
        v9 = a3;
    }
    DWORD v11 = *(DWORD *)v7;
    if (*(DWORD *)v7 < *(DWORD *)v9 && v7 != v9)
    {
        *(DWORD *)v7 = *(DWORD *)v9;
        *(DWORD *)v9 = v11;
        CollectionRangeSlotSwap((volatile DWORD **)(v9 + 4), (volatile DWORD **)(v7 + 4));
    }
}


//  CollectionRangeMiddlePartition  (sub_576C60, 0x576C60 - 0x576D8C)  -- the
//  middle-partition leaf: partitions the [a3, a7) slot range around the
//  midpoint slot at a5.  When the range is small (<= 40 slots) it runs one
//  CollectionRangeKeySwap over the whole range; otherwise it derives the row
//  count v8 = (v7 + 1) / 8 (v7 = the slot count) and partitions the range in
//  four bands through four CollectionRangeKeySwap calls (the final row [a3,
//  a3 + 16*v8), the midpoint band [a5 - 8*v8, a5 + 8*v8), the end band
//  [a7 - 16*v8, a7), and the middle row [a3 + 8*v8, a7 - 8*v8)).  The return
//  value (the eax leftover of the last call) is ignored by the caller.
//  [NOT byte-identical] placement-dependent (the __security_cookie prologue,
//  the CollectionRangeKeySwap E8 calls).
static int CollectionRangeMiddlePartition(int a1, int a2, char *a3, int a4, char *a5, int a6, char *a7)
{
    (void)a1; (void)a2; (void)a4; (void)a6;
    int v7 = (a7 - a3) >> 3;
    if (v7 <= 40)
    {
        CollectionRangeKeySwap(a1, a2, a3, a4, a5, a6, a7);
        return 0;
    }
    int v8 = (v7 + 1) / 8;
    int v9 = 16 * v8;
    int v10 = 8 * v8;
    CollectionRangeKeySwap(a1, a2, a3, a2, (char *)(8 * v8 + a3), a2, (char *)(16 * v8 + a3));
    CollectionRangeKeySwap(a1, a4, (char *)(a5 - v10), a4, a5, a4, (char *)(v10 + a5));
    CollectionRangeKeySwap(a1, a6, (char *)(a7 - v9), a6, (char *)(a7 - v10), a6, a7);
    CollectionRangeKeySwap(a1, a2, (char *)(a3 + v10), a4, a5, a6, (char *)(a7 - v10));
    return 0;
}


//  CollectionRangePartition  (sub_576640, 0x576640 - 0x5768C5)  -- the 4-word
//  out-struct partition of the [a4, a6) range: splits the range at its midpoint
//  through CollectionRangeMiddlePartition, then walks the equal-key run around
//  the midpoint (reordering the slots' +0 keys and the +4 shared-object
//  pointers through CollectionRangeSlotSwap) to find the left/right halves of
//  the partition.  Writes out = {a3, left, a3, right} (the left/right halves as
//  slot pointers) and returns out.
//  [NOT byte-identical] placement-dependent (the E8 calls to
//  CollectionRangeMiddlePartition / CollectionRangeSlotSwap + the
//  __security_cookie prologue).
static DWORD *CollectionRangePartition(DWORD *out, int a2, int a3, char *a4, int a5, char *a6)
{
    char *v6 = &a4[8 * (((a6 - a4) >> 3) / 2)];
    CollectionRangeMiddlePartition(a2, a3, a4, a3, v6, a5, a6 - 8);
    char *v7 = v6 + 8;
    char *i;
    unsigned int v8;
    for (i = v6 + 8; a4 < v6; v6 -= 8)
    {
        v8 = *((DWORD *)v6 - 2);
        if (*(DWORD *)v6 > v8)
            break;
        if (*(DWORD *)v6 < v8)
            break;
    }
    unsigned int v9;
    char *v26, *v12, *v15, *v10, *v11, *v18, *v19, *v23;
    int v13, v16, v17, v20, v21, v22, v24;
    bool v14;
    if (v7 < a6)
    {
        v9 = *(DWORD *)v6;
        do
        {
            if (v9 > *(DWORD *)v7)
                break;
            if (v9 < *(DWORD *)v7)
                break;
            v7 += 8;
        } while (v7 < a6);
        i = v7;
    }
    v10 = v6;
    v11 = v7;
    char *v28 = v6;
    while (1)
    {
        while (1)
        {
            for (; v11 < a6; v11 += 8)
            {
                if (*(DWORD *)v11 <= *(DWORD *)v6)
                {
                    if (*(DWORD *)v11 < *(DWORD *)v6)
                        break;
                    v12 = v7;
                    v7 += 8;
                    i = v7;
                    if (v12 != v11)
                    {
                        v13 = *(DWORD *)v12;
                        *(DWORD *)v12 = *(DWORD *)v11;
                        *(DWORD *)v11 = (DWORD)v13;
                        CollectionRangeSlotSwap((volatile DWORD **)(v12 + 4), (volatile DWORD **)(v11 + 4));
                        v7 = i;
                        v10 = v28;
                    }
                }
            }
            v14 = (v10 == a4);
            if (v10 > a4)
            {
                v15 = v10 - 8;
                v26 = v10 - 8;
                do
                {
                    if (*(DWORD *)v6 <= *(DWORD *)v15)
                    {
                        if (*(DWORD *)v6 < *(DWORD *)v15)
                            break;
                        v6 -= 8;
                        if (v6 != v15)
                        {
                            v16 = *(DWORD *)v6;
                            *(DWORD *)v6 = *(DWORD *)v15;
                            *(DWORD *)v15 = (DWORD)v16;
                            CollectionRangeSlotSwap((volatile DWORD **)(v6 + 4), (volatile DWORD **)(v15 + 4));
                            v7 = i;
                            v10 = v28;
                            v15 = v26;
                        }
                    }
                    v10 -= 8;
                    v15 -= 8;
                    v28 = v10;
                    v26 = v15;
                } while (a4 < v10);
                v14 = (v10 == a4);
            }
            if (v14)
                break;
            v10 -= 8;
            v28 = v10;
            if (v11 == a6)
            {
                v6 -= 8;
                if (v10 != v6)
                {
                    v21 = *(DWORD *)v10;
                    *(DWORD *)v10 = *(DWORD *)v6;
                    *(DWORD *)v6 = (DWORD)v21;
                    CollectionRangeSlotSwap((volatile DWORD **)(v10 + 4), (volatile DWORD **)(v6 + 4));
                    v7 = i;
                    v10 = v28;
                }
                v7 -= 8;
                i = v7;
                if (v6 != v7)
                {
                    v22 = *(DWORD *)v6;
                    *(DWORD *)v6 = *(DWORD *)v7;
                    *(DWORD *)v7 = (DWORD)v22;
                    CollectionRangeSlotSwap((volatile DWORD **)(v6 + 4), (volatile DWORD **)(v7 + 4));
                    v7 = i;
                    v10 = v28;
                }
            }
            else
            {
                v23 = v11;
                v11 += 8;
                if (v23 != v10)
                {
                    v24 = *(DWORD *)v23;
                    *(DWORD *)v23 = *(DWORD *)v10;
                    *(DWORD *)v10 = (DWORD)v24;
                    CollectionRangeSlotSwap((volatile DWORD **)(v23 + 4), (volatile DWORD **)(v10 + 4));
                    v7 = i;
                    v10 = v28;
                }
            }
        }
        if (v11 == a6)
            break;
        if (v7 != v11 && v6 != v7)
        {
            v17 = *(DWORD *)v6;
            *(DWORD *)v6 = *(DWORD *)v7;
            *(DWORD *)v7 = (DWORD)v17;
            CollectionRangeSlotSwap((volatile DWORD **)(v6 + 4), (volatile DWORD **)(v7 + 4));
            v7 = i;
            v10 = v28;
        }
        v18 = v11;
        v19 = v6;
        v7 += 8;
        v11 += 8;
        v6 += 8;
        i = v7;
        if (v19 != v18)
        {
            v20 = *(DWORD *)v19;
            *(DWORD *)v19 = *(DWORD *)v18;
            *(DWORD *)v18 = (DWORD)v20;
            CollectionRangeSlotSwap((volatile DWORD **)(v19 + 4), (volatile DWORD **)(v18 + 4));
            v7 = i;
            v10 = v28;
        }
    }
    out[3] = (DWORD)v7;
    out[1] = (DWORD)v6;
    *out = (DWORD)a3;
    out[2] = (DWORD)a3;
    return out;
}


//  CollectionRangeWalk  (sub_575FD0, 0x575FD0 - 0x576138)  -- the tail tree-walk
//  over the 0x20FD164/0x20FD168 collection range: a recursive two-way partition
//  over the a1 8-byte slots (a4 = begin, a6 = end) -- the range is split at its
//  midpoint (CollectionRangePartition), and the larger half is re-entered
//  recursively (the a3/v14 and a4/v15 out-struct words) until the remaining
//  range shrinks to the small-range threshold (result <= 32), at which point
//  the remaining range is consumed (CollectionRangeConsume, sub_576EC0 -- the
//  refcount/dispatch tail).  When the walk runs out of slots (a1 <= 0), the
//  final small range is tail-consumed (CollectionRangeConsumeTail,
//  sub_576E70) after a second-stage per-half population (CollectionRangePopulate,
//  sub_576DE0) runs when the remaining span still exceeds 8 bytes.  Returns the
//  remaining-range size in slots (or the consumed value from sub_576EC0 when the
//  threshold is reached).
//  CollectionRangeConsume (sub_576EC0, sub_576480, sub_5774B0, sub_5775A0,
//  sub_577280) is implemented (below) -- the full per-step re-dispatch chain is
//  reproduced faithfully: CollectionRangeMoveSlot (the sub_576480 usercall leaf
//  -- the {key + shared-object pointer} pair move with the refcount rebalance
//  and the vtable-slot-1 thiscall dispatch), CollectionRangeReDispatchInner
//  (the sub_5775A0 inner loop -- the per-step move over the span down to the
//  loop end), CollectionRangeReDispatch (the sub_5774B0 usercall worker -- the
//  +0/+4 out-struct write and the inner-loop dispatch) and
//  CollectionRangeReDispatchWrapper (the sub_577280 cdecl wrapper -- forwards
//  the six args to the worker).  CollectionRangePopulate
//  (sub_576DE0) is implemented (below) too, with its sub_577160 worker documented
//  as a [remaining stub] (the sub_576480 / sub_577380 chains it dispatches are
//  out of scope).  CollectionRangeConsumeTail (sub_576E70) is implemented (below),
//  with its sub_577430 worker documented as a [remaining stub] (the sub_574D10
//  chain it dispatches is out of scope).  CollectionRangePartition (sub_576640) and
//  its deep leaves (sub_576C60 / sub_5770C0 / sub_5775F0) are implemented.
//  [NOT byte-identical] placement-dependent (the E8 calls to the leaves
//  + the recursion + the __security_cookie prologue).
static int CollectionRangeWalk(int a1, int a2, int a3, int a4, int a5, int a6);

//  CollectionRangeMoveSlot  (sub_576480, 0x576480 - 0x576506)  -- the usercall
//  leaf: copies the {key + shared-object pointer} pair at the source slot (a1)
//  into the destination slot (a2), rebalancing the two slots' shared objects'
//  refcounts (InterlockedDecrement at [v+4] on the destination's shared object
//  when it differs from the source's, InterlockedIncrement at the source's
//  shared object when non-null) and dispatching the destination shared object's
//  vtable slot 1 (offset 4, thiscall: the shared object as the this argument)
//  when its refcount reaches zero.  Returns the destination slot.
//  [NOT byte-identical] placement-dependent (the InterlockedDecrement /
//  InterlockedIncrement IAT slots + the vtable-slot-1 thiscall dispatch + the
//  __security_cookie prologue).
static unsigned int *CollectionRangeMoveSlot(unsigned int *a1, unsigned int *a2)
{
    typedef void (__thiscall *F3DestroyFn)(unsigned int this_);
    *a2 = *a1;
    unsigned int v3 = (unsigned int)a2[1];
    if (v3 != (unsigned int)a1[1])
    {
        if (v3 != 0)
        {
            if (InterlockedDecrement((volatile LONG *)(v3 + 4)) == 0)
                ((F3DestroyFn)F3_VT((void *)v3)[1])(v3);
            a2[1] = 0;
        }
        unsigned int v4 = (unsigned int)a1[1];
        a2[1] = (DWORD)v4;
        if (v4 != 0)
            InterlockedIncrement((volatile LONG *)(v4 + 4));
    }
    return a2;
}


//  CollectionRangeReDispatchInner  (sub_5775A0, 0x5775A0 - 0x5775E2)  -- the
//  usercall inner loop: walks the slot span down by 8 bytes each step from the
//  loop counter (loopInit = the 4th stack arg, a8 of the caller) to the loop
//  end (loopEnd = the 2nd stack arg, a6 of the caller), dispatching the
//  per-step CollectionRangeMoveSlot move at (v7 - 8) and rebalancing the two
//  slots' shared objects' refcounts, then writes the {wordStored, pointer}
//  pair to the out-struct.  The original MUTATES the stack slots of a5 and a7
//  in place (the loop counter and the slot pointer are overwritten in the
//  caller's argument frame) -- that mutation is not observable in this build
//  (the caller passes both args by value), so the writes are omitted.
//  [NOT byte-identical] placement-dependent (the E8 call to
//  CollectionRangeMoveSlot + the loop).
static unsigned int *CollectionRangeReDispatchInner(unsigned int *out, int loopEnd, int loopInit, int wordStored, unsigned int *pointer)
{
    int v7 = loopInit;

    if (loopEnd != loopInit)
    {
        for (;;)
        {
            int v9 = v7 - 8;
            pointer = pointer - 2;
            CollectionRangeMoveSlot((unsigned int *)(v7 - 8), pointer);
            v7 = v9;
            if (loopEnd == v9)
                break;
        }
    }

    *out = (DWORD)wordStored;
    out[1] = (DWORD)pointer;
    return out;
}


//  CollectionRangeReDispatch  (sub_5774B0, 0x5774B0 - 0x577534)  -- the usercall
//  worker: writes the +0 word of the out-struct = a9 (the 8th stack arg) and
//  the +4 word = a10 - 8 * ((a8 - a6) >> 3), then runs the sub_5775A0 inner loop
//  over the span with its 6 stack args = (a5, a6, a7, a8, a9, a10).  Returns
//  the out-struct pointer.  [NOT byte-identical] placement-dependent (the E8
//  call to CollectionRangeReDispatchInner + the __security_cookie prologue).
static DWORD *CollectionRangeReDispatch(DWORD *out, int a2, int a3, int a4, int a5, int a6, int a7, int a8, int a9, int a10)
{
    out[1] = (DWORD)(a10 - 8 * ((a8 - a6) >> 3));
    out[0] = (DWORD)a9;
    //  the original forwards the address of a stack-local 8-byte struct (the
    //  "out-struct" of the sub_5775A0 call) -- a separate stack slot, NOT the
    //  caller's out-struct, so the two never clobber each other.  That local
    //  is dead in this build (the caller never reads it), so the struct write
    //  is performed on a local copy and discarded.
    unsigned int localStruct[2];
    CollectionRangeReDispatchInner(localStruct, a6, a8, a9, (unsigned int *)(DWORD)a10);
    (void)localStruct;
    return out;
}


//  CollectionRangeReDispatchWrapper  (sub_577280, 0x577280 - 0x5772C7)  -- the
//  cdecl wrapper: forwards its six args (a1..a6) to the sub_5774B0 usercall
//  worker over the refcounted shared-object chain.  Returns the out-struct
//  pointer.  [NOT byte-identical] placement-dependent (the E8 call to
//  CollectionRangeReDispatch + the __security_cookie prologue).  The original
//  passes the out-pointer in ecx (the caller sets it to the address of a stack
//  local); that register transfer is reproduced here as an explicit parameter.
static DWORD CollectionRangeReDispatchWrapper(int a1, int a2, int a3, int a4, int a5, int a6, DWORD *out)
{
    CollectionRangeReDispatch(out, 0, 0, 0, a1, a2, a3, a4, a5, a6);
    return (DWORD)out;
}


//  CollectionRangeConsume  (sub_576EC0, 0x576EC0 - 0x576FEE)  -- the
//  remaining-range consumer: walks the [a3, a5) slot range, refcounts the
//  per-entry shared objects (InterlockedIncrement at [v+4]), runs the
//  re-dispatch chain (CollectionRangeMoveSlot / CollectionRangeReDispatchWrapper)
//  and decrements the refcount back (InterlockedDecrement).  Returns the value
//  left in the eax leftover of the final CollectionRangeMoveSlot call (the slot
//  pointer of the last slot processed), or the range end when the threshold is
//  reached.
//  [NOT byte-identical] placement-dependent (the E8 calls to the leaves + the
//  recursion + the __security_cookie prologue).
static int CollectionRangeConsume(int a1, int a2, unsigned int *a3, int a4, unsigned int *a5)
{
    (void)a1; (void)a4;
    DWORD outStruct[2] = { 0, 0 };
    unsigned int *v5 = a3;
    int result = (int)a5;
    if (a3 != a5)
    {
        int v7 = a2;
        unsigned int *v8 = a3 + 2;
        int v16 = a2;
        if (a3 + 2 != a5)
        {
            for (;;)
            {
                unsigned int v9 = v8[1];
                unsigned int v10 = *v8;
                unsigned int v13 = *v8;
                unsigned int v14 = v9;
                if (v9 != 0)
                    InterlockedIncrement((volatile LONG *)(v9 + 4));
                if (v10 >= *v5)
                {
                    unsigned int *iLast = 0;
                    for (unsigned int *i = v8 - 2; v10 < *i; i -= 2)
                    {
                        CollectionRangeMoveSlot(i, i + 2);
                        iLast = i;
                    }
                    result = (int)CollectionRangeMoveSlot((unsigned int *)&v13, iLast != 0 ? iLast : v8);
                    v7 = v16;
                }
                else
                {
                    CollectionRangeReDispatchWrapper(a2, (int)v5, v7, (int)v8, v7, (int)(v8 + 2), outStruct);
                    result = (int)CollectionRangeMoveSlot((unsigned int *)&v13, a3);
                }
                unsigned int v12 = v14;
                if (v14 != 0)
                {
                    result = InterlockedDecrement((volatile LONG *)(v14 + 4));
                    if (result == 0)
                        result = ((int (__thiscall *)(unsigned int))F3_VT((void *)v12)[1])(v12);
                    v14 = 0;
                }
                v8 += 2;
                if (v8 == a5)
                    break;
                v5 = a3;
            }
        }
    }
    return result;
}


//  CollectionRangePopulateWorker  (sub_577160, 0x577160 - 0x57724A)  -- the
//  usercall worker dispatched once per 8-byte step of the
//  CollectionRangePopulate iteration over the [a3, a5) span: a recursive
//  2-slot-per-step walk over the shared objects of the slots (a2 = the total
//  slot count, a3 = the caller's a1, a4 = the caller's a2, a5 = the caller's
//  a3), with the per-entry refcount rebalance and the vtable-slot-1 thiscall
//  dispatch at the tail.  Deep dependency chain (sub_576480, sub_577380 and the
//  leaves behind them) -- out of scope.  Stub.  [remaining stub]
static int CollectionRangePopulateWorker(int a1, int a2, int a3, int a4, int a5)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5;
    return 0;
}


//  CollectionRangePopulate  (sub_576DE0, 0x576DE0 - 0x576E6C)  -- the
//  second-stage per-half population: iterates the middle of the [a3, a5) span
//  down from ((a5 - a3) >> 3) / 2 (i.e. (result >> 1), result = the total slot
//  count) to 0, bumping the refcount of each entry's shared object
//  (InterlockedIncrement at [v+4]) and dispatching the sub_577160 worker.
//  The worker's deep chain (sub_577160, sub_576480, sub_577380) is out of
//  scope, so it is a documented no-op stub.  [NOT byte-identical]
//  placement-dependent (the E8 calls to the worker + the loop + the
//  __security_cookie prologue).  The original stores the word-0/word-1 pair
//  of each slot to a stack buffer that is never read (dead); that write is
//  omitted.  The original also re-stores the incremented refcount to another
//  dead local (never read) -- omitted as well.
static int CollectionRangePopulate(int a1, int a2, int a3, int a4, int a5)
{
    int result = ((a5 - a3) >> 3) - ((a5 - a3) >> 31);
    int i = result >> 1;

    if (i <= 0)
        return result;

    for (;;)
    {
        --i;
        int word1 = *(DWORD *)(a3 + 8 * i + 4);

        if (word1 != 0)
            InterlockedIncrement((volatile LONG *)(word1 + 4));

        int r = CollectionRangePopulateWorker(i, result, a1, a2, a3);

        if (i <= 0)
            return r;
    }
}


//  CollectionRangeTailWorker  (sub_577430, 0x577430 - 0x577473)  -- the tail
//  worker: dispatched once per 8-byte step of the CollectionRangeConsumeTail
//  iteration over the [a3, a5) span.  Deep dependency chain (sub_574D10 and the
//  leaves behind it) -- out of scope.  Stub.  [remaining stub]
static int CollectionRangeTailWorker(int a1, int a2, int a3, int a4, int a5)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5;
    return 0;
}


//  CollectionRangeConsumeTail  (sub_576E70, 0x576E70 - 0x576EB9)  -- the tail
//  consume: iterates the [a3, a5) span down to the 8-byte threshold, dispatching
//  the CollectionRangeTailWorker for each step.  The worker's deep chain
//  (sub_574D10) is out of scope, so the worker is a documented no-op stub.
//  [NOT byte-identical] placement-dependent (the E8 call to the worker + the
//  loop; no __security_cookie prologue in this function).  The original also
//  re-writes the a5 argument slot with the decremented value each iteration;
//  that write is not observable in this build (the caller passes a5 by value).
static int CollectionRangeConsumeTail(int a1, int a2, int a3, int a4, int a5)
{
    int v5 = a5;
    int result = (a5 - a3) >> 3;

    while (result > 1)
    {
        CollectionRangeTailWorker(a1, a2, a3, a4, v5);
        v5 -= 8;
        result = (v5 - a3) >> 3;
    }
    return result;
}


//  CollectionRangeWalk (sub_575FD0, 0x575FD0 - 0x576138)  -- the tail tree-walk
//  over the 0x20FD164/0x20FD168 collection range (see above).  Faithful
//  reproduction of the recursive structure with the deep leaves stubbed.
//  [NOT byte-identical] placement-dependent (the E8 calls to the four deep
//  leaves + the recursion + the __security_cookie prologue).
static int CollectionRangeWalk(int a1, int a2, int a3, int a4, int a5, int a6)
{
    int v6 = a6;
    int v7 = a4;
    int result = (a6 - a4) >> 3;

    //  the initial small-range test (result <= 32): the small range is
    //  consumed directly by the refcount/dispatch tail.
    if (result <= 32)
        goto label_7;

    while (a1 > 0)
    {
        int out0 = 0, out1 = 0, out2 = 0, out3 = 0;
        DWORD *out = (DWORD *)&out0;
        //  the 4-word out-struct partition of the [v7, v6) range
        CollectionRangePartition(out, a2, a3, (char *)v7, a5, (char *)v6);
        int v12 = out0;                      // the left-half wrap (out[0])
        int v13 = out1;                      // the left-half pointer (out[1])
        int v14 = out2;                      // the right-half wrap (out[2])
        int v15 = out3;                      // the right-half pointer (out[3])
        int v10 = v13;                       // the left-half pointer
        int v11 = v15;                       // the right-half pointer

        a1 = a1 / 2 / 2 + a1 / 2;

        if ((int)((v13 - a4) & 0xFFFFFFF8u) >= (int)((a6 - v15) & 0xFFFFFFF8u))
        {
            //  the left half is larger: re-enter from the left partition
            CollectionRangeWalk(a1, a2, v14, v15, a5, a6);
            v7 = a4;                        // the range stays anchored at a4
            a5 = v12;
            v6 = v10;                       // the left-half pointer
            a6 = v10;
        }
        else
        {
            //  the right half is larger: re-enter from the right partition
            CollectionRangeWalk(a1, a2, a3, a4, v12, v13);
            v6 = a6;
            v7 = v11;
            a3 = v14;
            a4 = v11;
        }

        result = (v6 - v7) >> 3;

        //  the small-range re-test: once the remaining span is small enough,
        //  consume it directly.
        if (result <= 32)
            goto label_7;
    }

    //  the walk ran out of slots (a1 <= 0): the final range is tail-consumed
    if ((int)((v6 - v7) & 0xFFFFFFF8u) > 8)
    {
        CollectionRangePopulate(a2, a3, v7, a5, v6);
        v6 = a6;
        v7 = a4;
    }

    return CollectionRangeConsumeTail(a2, a3, v7, a5, v6);

label_7:
    if (result > 1)
        return CollectionRangeConsume(a2, a3, (unsigned int *)v7, a5, (unsigned int *)v6);
    return result;
}


static int GlobalVfsRegistration(char ***a1)
{
    // 1. the 0x84-byte VFS object ctor
    char *v1 = (char *)LHAlloc(84);                       // 0x84 = 84
    void *v2 = 0;
    if (v1 != 0)
    {
        v2 = VirtualFileSystemCtor(v1);
        // (The two vt[1] dispatches on the fresh VFS -- the AddRef pair --
        //  are dormant in this build: the fresh VFS carries a placeholder
        //  vtable, so they are not performed.)
    }

    // 2. release the previous holder -- dormant (placeholder vtable)
    if (g_dword_20FD080 != 0)
    {
        // (the original dispatches the previous holder's vtable slot 2 --
        //  dormant: placeholder vtable in this build)
    }
    g_dword_20FD080 = (DWORD)v2;
    // (the vt[2] dispatch on the fresh VFS -- dormant here)

    // 3. the ANSI string (the slot is always null in this build -> default)
    char **slot = (char **)*a1;                           // *a1 = the slot content (char **)
    const char *src = (slot != 0) ? *slot : "";             // **a1 = the ANSI string
    F3WString str;
    F3WStringFromAnsi(&str, src);

    // 4. the 68-byte record build (sub_56E2A0)
    BYTE rec[68];
    memset(rec, 0, sizeof(rec));
    SpeechBankRecordBuild(&str, rec, g_dword_20FD080);

    // 5. the source wide-string buffer (the cap >= 8 LHFree idiom)
    if (str.cap >= 8)
        LHFree((void *)str.u.ptr);

    // 6. the file-subsystem mount collection (SpeechBankMountCallback -- implemented)
    void *fs = GetFileSubsystem(0);                       // sub_1801C20
    void *entry = 0;
    FileSubsysMountCollection(fs, &entry,
                              (unsigned char (__cdecl *)(int, int))SpeechBankMountCallback,
                              (int)rec);                  // sub_1801620
    if (entry != 0)
        ((void (WINAPI *)(void *))F3_VT(entry)[2])(entry);   // the entry's vtable slot 2 (stdcall)

    // 7. the vt[6] collection-iterator loop -- dormant in this build: the
    //    fresh VFS carries a placeholder vtable, so the original's vt[6]
    //    dispatch (the collection iterator) cannot be performed safely.  The
    //    per-entry vt[4] walk and the per-entry refcount chain are all
    //    dormant for the same reason; the mount callback (SpeechBankMountCallback)
    //    runs against the dormant archive slot.

    // 8. the tail tree-walk (CollectionRangeWalk, sub_575FD0) over the empty
    //  collection range
    CollectionRangeWalk((g_dword_20FD168 - g_dword_20FD164) >> 3, 0, 0,
                        g_dword_20FD164, 0, g_dword_20FD168);

    // 9. the collection release -- skipped (the collection is unavailable)

    // 10. release the record's heap buffer (the cap >= 8 LHFree idiom)
    DWORD recCap = ((DWORD *)rec)[0x18 / 4];               // +0x18 = the record's cap
    if (recCap >= 8)
        LHFree((void *)((DWORD *)rec)[0x04 / 4]);          // +0x04 = the record's data ptr

    return 0;                                              // the LHFree result (opaque)
}


//  BankCacheRangeRelease (0x573390) is defined below this block (the
//  bank-cache slot helper cluster); forward-declare it for the release idiom.
extern void BankCacheRangeRelease(DWORD *start, DWORD *end);


//  OutBlockDtor  (0x6240F0 - 0x624153)  -- the 64-byte out-block destructor:
//  releases the bank-cache range at +0x34 (BankCacheRangeRelease over
//  [+0x34, +0x38)) and frees the range pointer, frees the 4-byte self-ref
//  wrapper block at +0x28, zeroes +0x34/+0x38/+0x3C, frees the +0x04 field
//  when +0x18 is >= 8, then resets +0x14=0 / +0x18=7 / +0x04=0 (word).
//  The original is a thiscall function -- ECX = obj, returns eax (the last
//  LHFree call result, opaque; kept as 0 here).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  BankCacheRangeRelease / LHFree).
extern int OutBlockDtor(void *obj)
{
    DWORD *this_ = (DWORD *)obj;
    DWORD v2 = this_[0x34 / 4];                 // [this+0x34]
    if (v2 != 0)
    {
        BankCacheRangeRelease((DWORD *)v2, (DWORD *)this_[0x38 / 4]);
        LHFree((void *)this_[0x34 / 4]);        // re-read [this+0x34] after the release
    }

    DWORD selfRefBlock = this_[0x28 / 4];       // [this+0x28] (the 4-byte self-ref wrapper)
    this_[0x34 / 4] = 0;
    this_[0x38 / 4] = 0;
    this_[0x3C / 4] = 0;
    LHFree((void *)selfRefBlock);

    if (this_[0x18 / 4] >= 8)
    {
        DWORD w = this_[0x04 / 4];              // the disasm loads a full dword at +0x04
        LHFree((void *)w);
    }

    this_[0x14 / 4] = 0;
    this_[0x18 / 4] = 7;
    *(WORD *)((BYTE *)this_ + 0x04) = 0;         // the word store (mov [edi+4], dx)

    return 0;                                    // the LHFree result (opaque)
}


//  MountAnimsBank  (0x61B860 - 0x61B91A)  -- mount the "fable2_anims.bnk" bank
//  and register the "data\\" archive over the engine: the wide-string build
//  (OutBlockInit), the file-subsystem FileSubsysMountCollection (0x1801620)
//  mount with the AnimsBankMount callback, the entry vtable slot
//  2 dispatch, the one-shot InitGlobalsOnce registration, the "data\\" shared-slot
//  publish into dword_20FD138 (SetSharedSlot / CopySharedSlot /
//  ReleaseSharedSlot), the GlobalVfsRegistration registration, and the out-block dtor
//  (OutBlockDtor).  [NOT byte-identical] placement-dependent (the E8 calls to the
//  wide-string build / FileSubsysMountCollection / InitGlobalsOnce / SetSharedSlot /
//  CopySharedSlot / ReleaseSharedSlot / GlobalVfsRegistration / OutBlockDtor + the
//  __security_cookie prologue).
extern int MountAnimsBank(void *obj)
{
    (void)obj;

    F3WString ws;
    F3WStringFromAnsi(&ws, "fable2_anims.bnk");                 // sub_5AF180 + sub_4357C0

    char outblock[64];                                           // the 64-byte out block (v6)
    OutBlockInit((F3WString *)outblock, &ws, 0);                  // 0x625D10 -> OutBlockInit

    if (ws.cap >= 8)                                              // the cap >= 8 LHFree idiom
        LHFree((void *)ws.u.ptr);

    void *fs = GetFileSubsystem(0);                               // sub_1801C20
    void *entry = 0;                                               // the mount out slot (v3)
    FileSubsysMountCollection(fs, &entry,
                              (unsigned char (__cdecl *)(int, int))AnimsBankMount,
                              (int)outblock);                    // sub_1801620
    if (entry != 0)
        ((void (WINAPI *)(void *))F3_VT(entry)[2])(entry);        // the entry's vtable slot 2 (stdcall)

    InitGlobalsOnce();                                             // InitGlobalsOnce

    F3SharedBuffer *slot = 0;
    SetSharedSlot(&slot, "data\\", -1);                          // sub_1A01CC0
    CopySharedSlot(&g_dword_20FD138, &slot);                       // sub_1A01270
    ReleaseSharedSlot(&slot);                                      // sub_1A01320

    GlobalVfsRegistration(&g_unk_1DBD0E8);                          // sub_18ED640 -> GlobalVfsRegistration

    return OutBlockDtor(outblock);
}


// sub_17FDE20 (0x17FDE20 - 0x17FDE5D) -- release the legacy-file object:
// re-store the CLegacyMemoryFile vtable, release the +8 file handle through
// vtable slot 2 (vt[2]), null +8, release the +4 wide path slot
// (ReleaseSharedSlotWide), swap the vtable to LHFile::CAFile, and return the
// ReleaseSharedSlotWide result.  (The original's second vtable-slot-2 block
// is unreachable -- +8 is nulled immediately after the first dispatch, so the
// re-read of +8 can never be non-null -- so it is omitted.)  [NOT
// byte-identical] placement-dependent (the E8 calls) + the high-VA vtable refs.
LONG ReleaseLegacyMemoryFile(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0] = (DWORD)g_CLegacyMemoryFileVtable;
    if (o[2] != 0)
        ((void (WINAPI *)(void *))F3_VT((void *)o[2])[2])((void *)o[2]);
    o[2] = 0;
    LONG r = ReleaseSharedSlotWide((F3SharedBuffer **)(o + 1));
    o[0] = (DWORD)g_CAFileVtable;
    return r;
}


// 0x20FC310 (dword_20FC310): the wide-load state slot -- a 4-byte length word
// at +4 (the wide-load block: NULL pre-init, a F3SharedBuffer * in this build).
static F3SharedBuffer *g_dword_20FC310 = 0;

// 0x1DB1114 (dword_1DB1114): the 4-byte element published by WideLoadStream
// (the byte-swapped stream word).
static DWORD g_dword_1DB1114 = 0;

// 0x1DB113C (dword_1DB113C): the owner-list container -- self-referencing:
// +0 = &container, +4 = the head node (cleared to the container itself after
// the OwnerListDestroy pass), +8 = &container.  28 bytes with the +0x18/+0x19
// flag bytes set like the original's LHAlloc(28) container blocks (0x1A57CB0):
// OwnerListDestroy stops at the +0x19 (byte 25) sentinel, so without it the
// self-referencing +8 child made the destroy walk recurse into itself forever
// (crash #25: stack overflow c00000fd on the Permanent Bank Mounter).
static DWORD g_dword_1DB113C[7] = { 0, 0, 0, 0, 0, 0, 0x0101 };

// 0x1DB1140 (dword_1DB1140): the wide-load flag -- 0 while the container is
// armed, written 0 by WideLoadStream.
static DWORD g_dword_1DB1140 = 0;

// 0x1DB1148 (dword_1DB1148): the wide-load validation marker variable.  The
// original packs the marker variable and the dispatch2 container (0x1DB1160)
// adjacently in the .data section -- the marker variable's [+0x18] slot IS the
// dispatch2 container's +0 slot.  Modeled here as one 9-dword region (the
// marker variable at +0, the validation container pointer at +0x18, and the
// wide-load flag at +0x1C).
static DWORD g_dword_1DB1148[9] = { 0 };

// 0x1DB1160 (dword_1DB1160): the dispatch2 +0 slot (aliases +0x18) -- the
// global at 0x1DB1160 whose value is the validation container pointer (the
// 28-byte self-referencing heap block allocated at init).
static DWORD *g_dword_1DB1160 = g_dword_1DB1148 + 6;

// 0x1DB1164 (dword_1DB1164): the dispatch2 +4 slot (aliases +0x1C) -- the
// wide-load flag.
static DWORD *g_dword_1DB1164 = g_dword_1DB1148 + 7;

// the marker block: the 4-byte self-referencing block (the original
// LHAlloc(4) at init; [0] = the marker variable's address).
static DWORD g_markerBlock[1] = { 0 };

// the validation container: the 28-byte self-referencing heap block (the
// original LHAlloc(28) at init -- static here; the wide-load flow is dormant
// in this build, the original allocates it via LHAlloc at startup).
static DWORD g_validationContainer[7] = { 0 };

// InitWideLoadValidation  (sub_1A57DA0) -- build the marker block (4 bytes,
// self-ref), the marker variable (the block pointer), and the validation
// container (28 bytes, self-ref + the 0x19 sentinel flag + the +0x18 head
// slot).  The original runs this at process startup (before the wide-load
// containers); here it is called from the wide-load work path.
static void InitWideLoadValidation(void)
{
    g_markerBlock[0] = (DWORD)&g_dword_1DB1148[0];        // the marker block's [0] = &marker var
    g_dword_1DB1148[0] = (DWORD)g_markerBlock;             // the marker variable = the marker block pointer
    g_validationContainer[0] = (DWORD)g_validationContainer;
    g_validationContainer[1] = (DWORD)g_validationContainer;
    g_validationContainer[2] = (DWORD)g_validationContainer;
    g_validationContainer[6] = 1;                          // the head slot
    *(BYTE *)((BYTE *)g_validationContainer + 25) = 1;    // the 0x19 sentinel flag
    g_dword_1DB1160[0] = (DWORD)g_validationContainer;     // the dispatch2 +0 slot = the validation container pointer
    g_dword_1DB1164[0] = 0;                                // the wide-load flag
}

// 0x1DB11A8 (dword_1DB11A8): the owner-list container for
// WideLoadElementDispatch3 -- self-referencing: +0 = &container, +4 = the head
// node (cleared to the container itself / written 0 as the flag slot
// dword_1DB11AC by WideLoadElementDispatch3), +8 = &container.  The original
// passes [container+4] (the head node) as OwnerListDestroy's stack arg and the
// 0x1DB1190 global's address in ecx -- the ecx owner is propagated to the
// recursion but never read inside the body, so it is unrepresented here.
// 28 bytes with the +0x18/+0x19 flag bytes set (crash #25: the +0x19 sentinel
// stops the OwnerListDestroy walk at the self-referencing container).
static DWORD g_dword_1DB11A8[7] = { 0, 0, 0, 0, 0, 0, 0x0101 };

// 0x1DB116C (dword_1DB116C): the WideLoadElementDispatch4 owner slot -- the
// address passed in ecx as the `this` owner to OwnerListDestroy.  The ecx owner
// is propagated to the recursion but never read inside the body, so it is
// unrepresented here (same pattern as g_dword_1DB1160 / g_dword_1DB11A8).
// NOTE: the wide-load element factory (sub_190F9D0) also passes 0x1DB116C in
// EDI as the OwnerListValidate owner and reads the same slot as the emitter
// family's marker variable -- see g_dword_1DB116C below.

// 0x1DB1184 (dword_1DB1184): the owner-list container for
// WideLoadElementDispatch4 -- self-referencing: +0 = &container, +4 = the head
// node (cleared to the container itself after the OwnerListDestroy pass), +8 =
// &container.  28 bytes with the +0x18/+0x19 flag bytes set (crash #25: the
// +0x19 sentinel stops the OwnerListDestroy walk at the self-referencing
// container).
static DWORD g_dword_1DB1184[7] = { 0, 0, 0, 0, 0, 0, 0x0101 };

// 0x1DB1188 (dword_1DB1188): the wide-load flag for WideLoadElementDispatch4
// -- 0 while the container is armed, written 0 by WideLoadElementDispatch4.
static DWORD g_dword_1DB1188 = 0;

// 0x1D9E208 (dword_1D9E208): the trailing float published by ReadMarkerFloat
// (the movss store target -- the 4-byte swapped word, reinterpreted as a float).
static DWORD g_dword_1D9E208 = 0;


// 0x403AF0 (SharedBufferBlocksEqual) -- the counted-buffer equality helper
// (sub_403AF0): the +4 lengths are equal and the data strings compare equal
// (the generic _strcmp byte-wise C string compare).  Replicated here (the
// original's call target) because the XLip module's copy is static to it.
static int BlocksEqual(F3SharedBuffer *a, F3SharedBuffer *b)
{
    return (a->length == b->length) && (strcmp(a->data, b->data) == 0);
}


//  BuildWideLoadBlock  (0x1893EB0 - 0x1893FAE)  -- build the wide-load block
//  over the wide-load state slot.  The original is __thiscall + retn 8 (the
//  `this` object in ECX, the out-slot pointer and the size as the two stack
//  args, result in EAX) with the __security_cookie prologue:
//
//      SetSharedSlot(&v9, "\r\n", -1);        // the temp block (byte_1BCE6FC)
//      v10 = 0;
//      v8  = &NFile::CMemoryDataOutputStream::`vftable';
//      v12 = nullptr; v13 = nullptr; v14 = 0; v15 = 0;
//      sub_1893DA0(this, &v8, a3);              // the deep stream-object build
//      v4 = v8[4];                              // vt[4] of the CMemoryDataOutputStream
//      LOBYTE(v7) = 0;                          //   vftable -> sub_1893710
//      v4(&v8, &v7, 1);                         // thiscall dispatch, this = &v8
//      v5 = v12;
//      if (v13 == v12) v5 = &v11;               // the dormant-path publish
//      SetSharedSlot(a2, v5, -1);              // publish into the out slot
//      if (v12 != nullptr) (dword_2075B24 + 16)(v12);   // free the data buffer
//      v12 = nullptr; v13 = nullptr; v14 = 0;
//      if (v9 != nullptr) {
//          if (InterlockedDecrement(v9 + 3) <= 0 && v9 != nullptr)
//              SharedBufferFree(v9);           // the temp block
//          v9 = nullptr;
//      }
//      InterlockedDecrement(&g_Addend);
//      return a2;
//
//  The stream-object build (sub_1893DA0) and its full chain (sub_4640F0 /
//  sub_464050 / sub_1893710 / sub_5C7220 + the StreamBufferRead refill loop +
//  memcpy/memset) is out of scope and left as the documented [remaining stub].
//  In this build the stream object therefore stays null, so:
//    - the trailing SetSharedSlot publishes null (the dormant-path behavior the
//      wide-load consumer, WideLoadStream, relies on) rather than the
//      original's &v11 -- its low byte is zeroed by the skipped vt[4]
//      dispatch, so the original publishes an empty string; this build avoids
//      the uninitialized-stack-read / alloc-free cycle available only on the
//      dead path (a real stream-object build always leaves v13 != v12);
//    - the vt[4] (sub_1893710) thiscall dispatch the original runs over the
//      frame-locals is skipped -- it dereferences `this` = &v8 at this+3/+5/+6/+8
//      and calls sub_5C7220, a chain that is not modeled in this build;
//    - the heap-table free of v12 is a no-op (v12 is null).
//  [NOT byte-identical] placement-dependent (the E8 calls to SetSharedSlot /
//  SharedBufferFree / the InterlockedDecrement IAT slot).
static F3SharedBuffer **BuildWideLoadBlock(F3SharedBuffer **out, int a2)
{
    (void)a2;    // the size consumed by the stream-object build (sub_1893DA0) -- [remaining stub]

    // the temp "\r\n" block (the first SetSharedSlot of the original;
    // the .rdata literal at 0x1BCE6FC)
    F3SharedBuffer *tmp = 0;
    SetSharedSlot(&tmp, "\r\n", -1);

    // the stream-object build (sub_1893DA0) -- [remaining stub]
    // In this build the stream object stays null: the built block (the out-slot
    // src) and the stream's heap data buffer are both null.
    char *data_ptr = 0;    // the built block (v12) -- null in this build

    // publish the built block into the out slot (the trailing SetSharedSlot)
    SetSharedSlot(out, data_ptr, -1);

    // free the stream's data buffer through the heap table (the original:
    // (dword_2075B24 + 16)(v12)) -- a no-op: v12 is null in this build.
    if (data_ptr != 0)
        LHFree(data_ptr);

    // release the temp block (InterlockedDecrement at +12, SharedBufferFree on zero)
    if (tmp != 0)
    {
        if (InterlockedDecrement(&tmp->refcount) <= 0 && tmp != 0)
            SharedBufferFree(tmp);
        tmp = 0;
    }

    InterlockedDecrement(&g_Addend);
    return out;
}


//  StreamBufferRead  (0x1891540 - 0x189162D)  -- the internal stream-buffer
//  reader over the 40-byte NFile::CFileDataInputStream object: copies up to
//  a3 bytes from the internal read buffer (+0x0C buffer pointer / +0x14 byte
//  count) into a2, draining the window as it copies.  When the buffer is
//  empty (+0x14 <= 0) it first consults the request-check slot (vt[8], the
//  request must fit the +0x24 buffer size) and drains everything that fits
//  in the first copy; on the non-empty path it dispatches the refill slot
//  (vt[7], which rewrites the +0x0C buffer pointer and the +0x14 byte count
//  through the out-params) and copies the refilled bytes in a loop, advancing
//  the data pointer / shrinking the count / accumulating the +0x04 counter
//  each iteration.  When the request-check slot returns 0 the give-up slot
//  (vt[9]) is invoked and the object's +0x04/+0x14/+0x0C/+0x10 fields are
//  reset (+0x04 accumulates the request as "v7 + previous count") / the
//  function returns 0.  The function returns 0 on the success path (after
//  the copy satisfied the request) and a negative / zero remainder otherwise;
//  callers ignore the return value.  [NOT byte-identical] placement-dependent
//  (the E8 memcpy / vtable dispatches / the recursion).
static int StreamBufferRead(void *this_, void *a2, int a3)
{
    DWORD *o = (DWORD *)this_;
    void **vt = (void **)(DWORD)o[0];                       // the vtable
    char *dst = (char *)a2;
    int v6 = (int)o[5];                                     // +0x14: the remaining buffer bytes
    int v7;                                                 // the remaining request
    if (v6 <= 0)
    {
        v7 = a3;
    }
    else
    {
        int v13 = a3 - v6;
        memcpy(a2, (void *)o[3], v6);                       // the current buffer contents
        o[3] = (DWORD)((BYTE *)o[3] + v6);                  // +0x0C: advance the data pointer
        o[5] = (DWORD)((int)o[5] - v6);                     // +0x14: drain
        o[1] += v6;                                         // +0x04: the counter
        dst = (char *)a2 + v6;
        v7 = v13;
        a3 = v13;
    }

    // vt[7]/vt[8]/vt[9] (0x1891260 / 0x1891040 / 0x1891230) live in
    // g_CFileDataInputStreamVtable (engine/gamemain_banks.cpp), where every
    // slot takes the object as its first argument and is WINAPI (stdcall), so
    // they are dispatched with stdcall pointers here rather than the original's
    // __thiscall casts.
    int result = (int)((int (WINAPI *)(DWORD *, int))vt[8])(o, v7);
    if ((BYTE)result != 0)
    {
        if (v7 > 0)
        {
            while (1)
            {
                o[4] = o[1];                                // +0x10 = +0x04
                ((void (WINAPI *)(DWORD *, DWORD *, int *))vt[7])(o, (DWORD *)((BYTE *)o + 12), (int *)&o[5]);
                int *v10 = (int *)&o[5];
                if ((int)o[5] >= v7)
                    v10 = &a3;
                int v11 = *v10;                              // the bytes to consume
                if (v11 <= 0)
                {
                    // [deviation] The original spins here forever when a refill
                    // yields nothing: v10 is &o[5], the refill put 0 bytes in the
                    // window, so v11 == 0, `result = a3 - 0` stays positive and the
                    // loop re-refills the same empty window for ever.  That happens
                    // whenever the backing file has no content -- +0x08 (the length
                    // CLegacyMemoryFileGetLength reports) is 0, so
                    // FileDataInputStreamRefill clamps to 0 and ReadChunk reads 0.
                    // Harmless in the original binary, where the Permanent Bank
                    // Mounter is fire-and-forget and the game does not wait for it;
                    // once GameThread joins that thread (crash #9) the spin became
                    // a hang -- the mounter never finished, so the join never
                    // returned and the whole engine sat frozen with the window up
                    // (crash #22: the window never pumped -> not responding, black
                    // screen).  Nothing can be consumed, so stop.
                    o[4] = o[1];                             // +0x10 = +0x04
                    result = a3;
                    break;
                }
                if (*v10 > (int)o[5])
                {
                    // the recursive consume (dead path: *v10 > o[5] is never
                    // true in this layout -- v10 is either &o[5] with *v10 ==
                    // o[5], or &a3 with o[5] >= a3).
                    StreamBufferRead(o, dst, v11);
                }
                else
                {
                    memcpy(dst, (void *)o[3], v11);
                    o[3] = (DWORD)((BYTE *)o[3] + v11);      // +0x0C: advance
                    o[5] = (DWORD)((int)o[5] - v11);         // +0x14: drain
                    o[1] += v11;                             // +0x04: the counter
                }
                result = a3 - v11;
                dst += v11;
                a3 = result;
                if (result <= 0)
                    break;
                v7 = a3;
            }
        }
    }
    else
    {
        int v14 = (int)o[1];                                 // +0x04: the counter snapshot
        ((void (WINAPI *)(DWORD *, char *, int))vt[9])(o, dst, v7);
        o[1] = (DWORD)(v7 + v14);                            // +0x04: accumulate the request
        o[5] = 0;                                            // +0x14
        o[3] = 0;                                            // +0x0C
        o[4] = 0;                                            // +0x10
        return 0;
    }
    return result;
}


//  ReadMarkerFloat  (0x19230E0 - 0x1923264)  -- the wide-load dispatch-chain
//  magic-marker float reader over the 40-byte stream object: reads the first
//  4-byte element through the +0x14 count / +0x0C data-pointer / +0x04 counter
//  window (the StreamBufferRead refill when the window holds fewer than 4
//  bytes), byte-swaps the word on the +0x18 flag, and -- when the swapped word
//  equals the 0xBAADF00D magic -- reads a second element, byte-swaps it on the
//  +0x18 flag (a byte0<->byte3 / byte1<->byte2 swizzle with byte3 kept at the
//  raw byte1, matching the original's register-swap quirk), and -- when the
//  swapped word is non-zero -- reads a third element, byte-swaps it on the +0x18
//  flag (a full bswap), and publishes the swapped 4-byte word as a float into
//  dword_1D9E208.  When the first word is not the magic marker, the vtable slot
//  1 (offset 4, thiscall with one stack arg) is dispatched with the slot 2
//  (offset 8) result as the stack arg, and the slot-1 result's low byte is
//  returned.  In the magic path the return is the low byte of the final EAX:
//  the second/third element's raw byte1 (when the +0x18 flag is set) or the
//  low byte of the buffer pointer + 4 / the StreamBufferRead return value (when
//  the flag is clear); the only caller ignores the return.  [NOT byte-identical]
//  placement-dependent (the E8 StreamBufferRead call / the two vtable dispatches
//  + the high-VA globals g_dword_1D9E208).
static int ReadMarkerFloat(void *obj)
{
    DWORD *o = (DWORD *)obj;
    void **vt = F3_VT(obj);

    // NOTE: stdcall casts, not the original's __thiscall -- this build's
    // CFileDataInputStream vtable slots are all stdcall (the object goes on
    // the stack; see the g_CFileDataInputStreamVtable convention note).  The
    // original's slot 2 is a 4-byte thiscall (`mov eax,[ecx+4]; retn`), but
    // FileDataInputStreamCounter here is `mov eax,[esp+4]; mov eax,[eax+4];
    // retn 4`: a thiscall dispatch left ECX holding the object and the stack
    // empty, so the callee read the caller's saved-EDI slot (0) and faulted
    // on [0+4] (crash #23).
    int v1 = (int)((int (__stdcall *)(void *))vt[2])(obj);    // vt[2] (the +0x08 slot)

    // --- the first read (element consumption) ---
    DWORD raw = 0;
    int v2 = (int)o[5];                                       // +0x14: the remaining count
    if (v2 < 4)
    {
        StreamBufferRead(o, &raw, 4);
    }
    else
    {
        raw = *(DWORD *)o[3];                                  // +0x0C: the first 4-byte word
        o[3] = (DWORD)((BYTE *)o[3] + 4);                      // +0x0C: advance the data pointer
        o[5] = (DWORD)(v2 - 4);                                // +0x14: shrink the count
        o[1] += 4;                                             // +0x04: bump the counter
    }

    BYTE flag = *(BYTE *)((BYTE *)o + 24);                     // +0x18: the byte-swap flag
    DWORD swapped = raw;
    if (flag != 0)
    {
        BYTE e0 = (BYTE)raw;
        BYTE e1 = (BYTE)(raw >> 8);
        BYTE e2 = (BYTE)(raw >> 16);
        BYTE e3 = (BYTE)(raw >> 24);
        swapped = (DWORD)e3 | ((DWORD)e2 << 8) | ((DWORD)e1 << 16) | ((DWORD)e0 << 24);
    }

    if (swapped != 0xBAADF00DUL)
    {
        // --- the non-magic path: vt[1] (the +0x04 slot) with v1 as the stack arg ---
        // stdcall like the vt[2] dispatch above -- StreamWindowAdvance takes
        // (stream, a2) as two stack arguments in this build.
        int v5 = (int)((int (__stdcall *)(void *, int))vt[1])(obj, v1);
        return (int)((char)v5);
    }

    // --- the magic path: the second read ---
    DWORD raw2 = 0;
    DWORD orig2;
    int v3 = (int)o[5];                                       // +0x14: the remaining count
    if (v3 < 4)
    {
        orig2 = (DWORD)StreamBufferRead(o, &raw2, 4);
    }
    else
    {
        raw2 = *(DWORD *)o[3];
        o[3] = (DWORD)((BYTE *)o[3] + 4);
        o[5] = (DWORD)(v3 - 4);
        o[1] += 4;
        orig2 = (DWORD)o[3];                                   // the buffer pointer + 4
    }

    DWORD swapped2 = raw2;
    if (flag != 0)
    {
        // the byte0<->byte3 / byte1<->byte2 swizzle with byte3 kept at raw byte1
        BYTE r0 = (BYTE)raw2;
        BYTE r1 = (BYTE)(raw2 >> 8);
        BYTE r2 = (BYTE)(raw2 >> 16);
        BYTE r3 = (BYTE)(raw2 >> 24);
        (void)r0;
        swapped2 = (DWORD)r3 | ((DWORD)r2 << 8) | ((DWORD)r1 << 16) | ((DWORD)r1 << 24);
    }

    DWORD ret = orig2;
    if (flag != 0)
        ret = (orig2 & ~0xFFu) | (DWORD)((raw2 >> 8) & 0xFFu);   // EAX's low byte = raw byte1

    if (swapped2 == 0u)
        return (int)((char)(ret & 0xFFu));                     // the third read is skipped

    // --- the third read ---
    DWORD raw3 = 0;
    DWORD orig3;
    int v4 = (int)o[5];                                       // +0x14: the remaining count
    if (v4 < 4)
    {
        orig3 = (DWORD)StreamBufferRead(o, &raw3, 4);
    }
    else
    {
        raw3 = *(DWORD *)o[3];
        o[3] = (DWORD)((BYTE *)o[3] + 4);
        o[5] = (DWORD)(v4 - 4);
        o[1] += 4;
        orig3 = (DWORD)o[3];
    }

    DWORD swapped3 = raw3;
    if (flag != 0)
    {
        BYTE e0 = (BYTE)raw3;
        BYTE e1 = (BYTE)(raw3 >> 8);
        BYTE e2 = (BYTE)(raw3 >> 16);
        BYTE e3 = (BYTE)(raw3 >> 24);
        swapped3 = (DWORD)e3 | ((DWORD)e2 << 8) | ((DWORD)e1 << 16) | ((DWORD)e0 << 24);
    }

    g_dword_1D9E208 = swapped3;                                // the movss store (4-byte float)

    DWORD ret3 = orig3;
    if (flag != 0)
        ret3 = (orig3 & ~0xFFu) | (DWORD)((raw3 >> 8) & 0xFFu);

    return (int)((char)(ret3 & 0xFFu));
}

static void OwnerListDestroy(void *head);   // the owner-list destroyer (defined below)

//  WideLoadElementConsume  (sub_1904B30, 0x1904B30 - 0x1904B99)  -- the
//  per-element consumer over the 40-byte NFile::CFileDataInputStream object:
//  consumes a single 4-byte element through the +0x14 count / +0x0C data
//  pointer / +0x04 counter window (the StreamBufferRead refill when the window
//  holds fewer than 4 bytes), byte-swaps the word on the +0x18 flag, and
//  writes the swapped word into the caller's out slot (when non-null).  The
//  original is __usercall + retn with the __security_cookie prologue (this in
//  ESI, the out slot in EDI, the result in EAX).
//  [NOT byte-identical] placement-dependent (the E8 StreamBufferRead call).
static DWORD WideLoadElementConsume(void *this_, DWORD *outSlot)
{
    DWORD *o = (DWORD *)this_;
    int v2 = (int)o[5];                                             // +0x14: the remaining count
    DWORD raw;
    if (v2 < 4)
    {
        DWORD out = 0;
        (void)StreamBufferRead(o, &out, 4);                        // the window refill
        raw = out;
    }
    else
    {
        raw = *(DWORD *)o[3];                                      // +0x0C: the first word
        o[3] = (DWORD)((BYTE *)o[3] + 4);                          // +0x0C: advance the data pointer
        o[1] += 4;                                                 // +0x04: bump the counter
        o[5] = (DWORD)(v2 - 4);                                    // +0x14: shrink the count
    }

    DWORD swapped = raw;
    if (*(BYTE *)((BYTE *)o + 24) != 0)
    {
        BYTE e0 = (BYTE)raw;
        BYTE e1 = (BYTE)(raw >> 8);
        BYTE e2 = (BYTE)(raw >> 16);
        BYTE e3 = (BYTE)(raw >> 24);
        swapped = (DWORD)e3 | ((DWORD)e2 << 8) | ((DWORD)e1 << 16) | ((DWORD)e0 << 24);
    }

    if (outSlot != 0)
        *outSlot = swapped;
    return swapped;
}

//  WideLoadElementBuild  (0x19056A0 - 0x190571E)  [remaining stub, deep chain out of
//  scope] -- the per-element build: validates the built pair through the owner-list
//  chain (OwnerListValidate), and -- on success -- LHAlloc's a 0x50-byte block
//  (0x50 = 80) and hands it to sub_1905630 (the self-referencing block builder), then
//  builds the self-referencing destructor block via sub_54AD70, arms the lpAddend
//  via sub_1913CF0, stores the built block (a1[0]) and the lpAddend (a1[1]) in the
//  out slot, and releases the lpAddend through the InterlockedIncrement /
//  InterlockedDecrement-to-zero idiom (sub_535860).  Returns the out slot (a1).  The
//  original is __userpurge + retn (the first stack arg an int*, the word a 4-byte
//  stack arg, the 2-DWORD out pair in *a1) with the __security_cookie prologue.
//  [NOT byte-identical] placement-dependent (the E8 calls to OwnerListValidate /
//  LHAlloc / sub_1905630 / sub_54AD70 / sub_1913CF0 / sub_535860 + the
//  InterlockedIncrement IAT slot + the high-VA globals g_dword_1DB1124 / g_dword_1DB113C).
//  In this build the deep chain (OwnerListValidate / sub_1905630 / sub_54AD70 /
//  sub_1913CF0 / SlotRefRelease / sub_1A2BB40 / sub_535860) is not modeled for this
//  sibling build, so the built block and the lpAddend stay null and the caller
//  skips the vtable dispatch (the original dispatches the slot at +0x18 of the built
//  block; with the stub chain there is no block).
static void WideLoadElementBuild(DWORD *outSlot, DWORD word, DWORD *lpAddendOut)
{
    (void)word;
    //  [remaining stub, deep chain out of scope] -- the owner-list chain
    //  (OwnerListValidate) is not modeled for this sibling build, so the validation
    //  never completes and the invalid-parameter path applies: the built block and
    //  the lpAddend stay null and the release (sub_535860) never runs.
    *outSlot = 0;                                                  // a1[0]: the built block
    *lpAddendOut = 0;                                              // a1[1]: the lpAddend
}

//  WideLoadElementDispatch  (0x1913F40 - 0x1914088)  -- the wide-load dispatch-
//  chain element consumer/dispatcher over the 40-byte NFile::CFileDataInputStream
//  object: the owner-list cleanup pass (the OwnerListDestroy destroyer over the
//  container's head node + the self-referencing container re-arm), the 4-byte
//  element consumption (the +0x14 count / +0x0C data pointer / +0x04 counter
//  window, with the StreamBufferRead refill when the window holds fewer than
//  4 bytes), the byte-swapped count on the +0x18 flag, and the per-element
//  build-and-dispatch loop (the sub_1904B30 element consume + the WideLoadElementBuild
//  build + the vtable slot-0x18 dispatch with (this, 1, 1) + the lpAddend
//  refcount release).  The original is __thiscall + retn with the
//  __security_cookie prologue (this in ECX, result in EAX).  In this build
//  the per-element build (WideLoadElementBuild) and the dispatch chain are
//  [remaining stub]s, so the loop reduces to the per-element consume + the
//  stubbed build (outBlock = 0, lpAddend = 0) and never reaches the vtable
//  dispatch; the owner-list cleanup is implemented (OwnerListDestroy).
//  [NOT byte-identical] placement-dependent (the E8 calls to OwnerListDestroy /
//  StreamBufferRead / sub_1904B30 / WideLoadElementBuild + the InterlockedDecrement IAT
//  slot + the high-VA globals g_dword_1DB113C / g_dword_1DB1140).
static LONG WideLoadElementDispatch(void *this_)
{
    DWORD *o = (DWORD *)this_;

    // --- the owner-list cleanup pass (OwnerListDestroy) ---
    OwnerListDestroy((void *)g_dword_1DB113C[1]);                 // the owner-list cleanup pass

    // --- re-arm the self-referencing container + clear the wide-load flag ---
    g_dword_1DB113C[1] = (DWORD)g_dword_1DB113C;                    // +4 = &container
    g_dword_1DB1140 = 0;
    g_dword_1DB113C[0] = (DWORD)g_dword_1DB113C;                    // +0 = &container
    g_dword_1DB113C[2] = (DWORD)g_dword_1DB113C;                    // +8 = &container

    // --- the first consume (the +0x14 counter window) ---
    int v2 = (int)o[5];                                            // +0x14: the remaining count
    if (v2 < 4)
    {
        DWORD first = 0;
        (void)StreamBufferRead(o, &first, 4);                       // the window refill
    }
    else
    {
        o[3] = (DWORD)((BYTE *)o[3] + 4);                           // +0x0C: data ptr + 4
        o[1] += 4;                                                  // +0x04 += 4
        o[5] = (DWORD)(v2 - 4);                                     // +0x14 -= 4
    }

    // --- the second consume (the word read) ---
    int v3 = (int)o[5];                                            // +0x14: the remaining count
    DWORD rawWord;
    if (v3 < 4)
    {
        rawWord = 0;
        (void)StreamBufferRead(o, &rawWord, 4);                     // the window refill
    }
    else
    {
        rawWord = *(DWORD *)o[3];                                   // +0x0C: the first word
        o[1] += 4;                                                  // +0x04 += 4
        o[3] = (DWORD)((BYTE *)o[3] + 4);                           // +0x0C: advance the data pointer
        o[5] = (DWORD)(v3 - 4);                                     // +0x14 -= 4
    }

    // --- the flag-swizzle (byte-swap the word on the +0x18 flag) ---
    DWORD swappedWord = rawWord;
    if (*(BYTE *)((BYTE *)o + 24) != 0)
    {
        BYTE e0 = (BYTE)rawWord;
        BYTE e1 = (BYTE)(rawWord >> 8);
        BYTE e2 = (BYTE)(rawWord >> 16);
        BYTE e3 = (BYTE)(rawWord >> 24);
        swappedWord = (DWORD)e3 | ((DWORD)e2 << 8) | ((DWORD)e1 << 16) | ((DWORD)e0 << 24);
    }

    DWORD result = swappedWord;
    if (result > 0)
    {
        for (int i = (int)result; i != 0; --i)
        {
            // --- the per-element consume (sub_1904B30) ---
            DWORD newWord = WideLoadElementConsume(o, 0);

            // --- the per-element build (WideLoadElementBuild) ---
            // In this build the build chain is [remaining stub, deep chain out of
            // scope]: the built block and the lpAddend both stay null, so the
            // dispatch path below is unreachable.
            DWORD outputBlock = 0;                                  // a1[0]
            DWORD lpAddend = 0;                                     // a1[1]
            WideLoadElementBuild(&outputBlock, newWord, &lpAddend); // [remaining stub]

            if (lpAddend != 0)
            {
                // --- the vtable dispatch at slot +0x18 (this, 1, 1) ---
                // [remaining stub] -- only reachable when WideLoadElementBuild builds a
                // block (the deep dispatch chain is not modeled in this build).

                // --- the lpAddend release (the InterlockedDecrement-to-zero ->
                // destructor + heap-table free idiom) ---
                DWORD oldResult = (DWORD)InterlockedDecrement((volatile LONG *)lpAddend);
                if (oldResult == 0)
                {
                    ((void (__cdecl *)(DWORD))*(DWORD *)((BYTE *)lpAddend + 4))(*(DWORD *)((BYTE *)lpAddend + 8));
                    LHFree((void *)lpAddend);
                }
                result = oldResult;
            }
        }
    }

    return (LONG)result;
}


//  helpers for the wide-load validation walk + the per-element build (the
//  WideLoadElementBuild2 chain -- the owner-list validation chain over the
//  28-byte self-referencing validation container, the 64-byte block init +
//  96-byte sub-block init, the 12-byte lpAddend build, the
//  self-referencing publish step, and the release tail).

//  the vftable markers -- the original points at the binary's vtables, which
//  are not present in this build (cosmetic markers; the blocks' first words).
static DWORD g_vftable_CMaterialTimeline = 0;   // the CMaterialTimeline vftable (placeholder)
static DWORD g_vftable_CDeltaMaterial = 0;       // the CDeltaMaterial vftable (placeholder)

//  BlockDestructor -- the destructor fn for the built block's lpAddend
//  (sub_51DCC0 -- the same shape for the 96-byte sub-block's destructor,
//  sub_543B80).  The original thiscalls the payload's vftable slot 0 with arg 1.
static int WideBlockDestructor(DWORD payload)
{
    if (payload != 0)
    {
        void (__thiscall *slot0)(DWORD, int) =
            (void (__thiscall *)(DWORD, int))(void *)((void **)(*(void **)payload))[0];
        slot0(payload, 1);
    }
    return 0;
}
static int SubBlockDestructor(DWORD payload)   // sub_543B80 -- identical body
{
    return WideBlockDestructor(payload);
}

//  BlockRefRelease -- the release of a 12-byte lpAddend block (sub_51D550 /
//  sub_535C20 -- identical shape): decrement the refcount, call the destructor
//  and the heap-table free on zero, then clear both slots of the out pair.
static void BlockRefRelease(DWORD *pair)
{
    DWORD lp = pair[1];
    if (lp != 0)
    {
        if (InterlockedDecrement((volatile LONG *)lp) == 0)
        {
            void (*destructor)(DWORD) = (void (*)(DWORD))*(DWORD *)((BYTE *)lp + 4);
            destructor(*(DWORD *)((BYTE *)lp + 8));
            LHFree((void *)lp);
        }
    }
    pair[0] = 0;
    pair[1] = 0;
}

//  SlotRefRelease -- sub_535C20 (the trivial slot release -- the identical
//  shape to BlockRefRelease, kept as the named handle for the publish's
//  zeroed temp).
static void SlotRefRelease(DWORD *pair)
{
    BlockRefRelease(pair);
}

//  WideBlockRefBuild -- the 12-byte lpAddend build over the built block
//  (sub_51D5D0): release the OLD lpAddend (decrement, destructor + heap-table
//  free on zero), zero the pair's [1] slot, set the pair's [0] to the block,
//  then allocate the 12-byte block (refcount 1, destructor fn, payload = the
//  block) and store it in the pair's [1] slot.
static void WideBlockRefBuild(DWORD block, DWORD *pair)
{
    DWORD oldAddend = pair[1];
    if (oldAddend != 0)
    {
        if (InterlockedDecrement((volatile LONG *)oldAddend) == 0)
        {
            void (*destructor)(DWORD) = (void (*)(DWORD))*(DWORD *)((BYTE *)oldAddend + 4);
            destructor(*(DWORD *)((BYTE *)oldAddend + 8));
            LHFree((void *)oldAddend);
        }
    }
    pair[1] = 0;
    pair[0] = block;
    if (block != 0)
    {
        DWORD result = (DWORD)LHAlloc(12);
        if (result != 0)
        {
            ((DWORD *)result)[0] = 1;
            ((DWORD *)result)[1] = (DWORD)(void (*)(DWORD))WideBlockDestructor;
            ((DWORD *)result)[2] = block;
            pair[1] = result;
        }
        else
        {
            pair[1] = 0;
        }
    }
}

//  SubBlockRefBuild -- sub_543930 (the identical pair-build, with the 96-byte
//  sub-block as the payload).  The original is __usercall (a1 in EDI, the pair
//  in ESI); here it is a plain static helper.
static void SubBlockRefBuild(DWORD subBlock, DWORD *pair)
{
    DWORD oldAddend = pair[1];
    if (oldAddend != 0)
    {
        if (InterlockedDecrement((volatile LONG *)oldAddend) == 0)
        {
            void (*destructor)(DWORD) = (void (*)(DWORD))*(DWORD *)((BYTE *)oldAddend + 4);
            destructor(*(DWORD *)((BYTE *)oldAddend + 8));
            LHFree((void *)oldAddend);
        }
    }
    pair[1] = 0;
    pair[0] = subBlock;
    if (subBlock != 0)
    {
        DWORD result = (DWORD)LHAlloc(12);
        if (result != 0)
        {
            ((DWORD *)result)[0] = 1;
            ((DWORD *)result)[1] = (DWORD)(void (*)(DWORD))SubBlockDestructor;
            ((DWORD *)result)[2] = subBlock;
            pair[1] = result;
        }
        else
        {
            pair[1] = 0;
        }
    }
}

//  OwnerListValidate  (sub_548EC0) -- the owner-list validation chain over the
//  28-byte self-referencing validation container: the walk over the head node
//  (the dispatch2 container's +0 slot), writing the 2-DWORD validation pair
//  (the marker block pointer + the head-or-selected node) into *outPair and
//  returning *outPair.  The original is __userpurge + retn (a1 in EDI, the out
//  pair + the word on the stack).
//  [NOT byte-identical] placement-dependent (the E8 __invalid_parameter_noinfo
//  trap).
static void OwnerListValidate(DWORD *markerVar, DWORD *outPair, DWORD *wordSlot)
{
    // edi = the marker variable (at 0x1DB1148); ecx = [edi + 0x18] = the
    // dispatch2 container's +0 slot (the validation container pointer -- the
    // marker variable and the dispatch2 container are packed adjacently).
    DWORD head = *(DWORD *)((BYTE *)markerVar + 24);     // ecx = *(edi + 0x18)
    DWORD selected = head;                               // v4 -- the selected node
    DWORD current = (head != 0) ? *(DWORD *)((BYTE *)head + 4) : 0;  // eax = *(ecx + 4)
    // the walk over the owner list -- never entered in this build (the
    // sentinel flag at +0x19 of the validation container is 1, so the loop
    // exits on the first condition test; the original reads
    // byte(current + 25) == 0 and jumps to the post-loop path).
    // [defensive deviation] a NULL `current` would wild-read (byte(0x19) ---
    // the container is the sentinel node, so the loop never runs).
    while (current != 0 && *(BYTE *)((BYTE *)current + 25) == 0)
    {
        if ((DWORD)*(DWORD *)((BYTE *)current + 12) >= *wordSlot)
        {
            selected = current;
            current = *(DWORD *)current;
        }
        else
        {
            current = *(DWORD *)((BYTE *)current + 8);
        }
    }
    DWORD marker = *markerVar;                          // the marker block pointer
    if (marker == 0)
        F3InvalidParam();
    // the out pair: {marker, head-or-selected}
    if (selected == head || *wordSlot < (DWORD)*(DWORD *)((BYTE *)selected + 12))
    {
        outPair[0] = marker;
        outPair[1] = head;
    }
    else
    {
        outPair[0] = marker;
        outPair[1] = selected;
    }
}

//  WideLoadElementBlockInit  (sub_190CE10) -- the 64-byte block init: the
//  CMaterialTimeline vftable marker + the word + the zero slots + the [9] = 1
//  flag + the 0.0f slots, plus the 96-byte sub-block (the CDeltaMaterial vftable
//  marker + the zero slots) and the 12-byte lpAddend build over the sub-block
//  (sub_543930).  The original is __stdcall + retn (a1 in the first stack arg,
//  the word in the second).
//  [NOT byte-identical] placement-dependent (the E8 LHAlloc calls + the
//  sub_543930 call).
static void WideLoadElementBlockInit(DWORD *block, DWORD word)
{
    // the 64-byte block -- the original leaves the unwritten slots uninitialized
    // (LHAlloc's 64-byte block); the written slots are the ones the original
    // stores.
    block[0]  = g_vftable_CMaterialTimeline;              // the CMaterialTimeline vftable marker
    block[1]  = word;
    block[2]  = 0;
    block[5]  = 0;
    block[6]  = 0;
    block[7]  = 0;
    block[9]  = 1;
    block[10] = 0;
    block[11] = 0;
    block[12] = 0;
    block[13] = 0;
    block[14] = 0;
    block[15] = 0;

    // the 96-byte sub-block (LHAlloc(96)).
    DWORD *subBlock = (DWORD *)LHAlloc(96);
    if (subBlock != 0)
    {
        subBlock[0]  = g_vftable_CDeltaMaterial;          // the CDeltaMaterial vftable marker
        subBlock[6]  = 0;
        subBlock[7]  = 0;
        subBlock[8]  = 0;
        subBlock[11] = 0;
        subBlock[12] = 0;
        subBlock[13] = 0;
    }

    // sub_543930 -- the 12-byte lpAddend build over the sub-block (the esi =
    // &block[10] payload slot).
    SubBlockRefBuild((DWORD)subBlock, block + 10);
}

//  WideLoadElementPublish  (sub_1913440) -- the self-referencing publish step:
//  the InterlockedIncrement/Decrement dance + the destructor/free tail.  The
//  deep chain (sub_1A2BB40 -- sub_548880 / sub_5490C0 / sub_549800 / sub_549B00 /
//  sub_549B80 / sub_535AE0 / sub_535A40 / sub_549620 -- [remaining stub, deep
//  chain out of scope]) publishes the block's [2] slot (+0x08) = off_1DB1144 and
//  the vtable dispatch slot; with the stub the block's [2] slot stays 0 (the
//  init value) and the vtable dispatch is unreachable.
//  [NOT byte-identical] placement-dependent (the E8 InterlockedIncrement /
//  InterlockedDecrement IAT slots + the sub_1A2BB40 call).
static void WideLoadElementPublish(DWORD *pair)
{
    DWORD lp = pair[1];
    if (lp != 0)
    {
        // sub_535C20 on a zeroed temp (a no-op in this build -- the temp slot
        // is zeroed before the call).
        DWORD zeroedPair[2] = { 0, 0 };
        SlotRefRelease(zeroedPair);
        InterlockedIncrement((volatile LONG *)lp);
    }
    // sub_1A2BB40 [remaining stub, deep chain out of scope] -- publishes the
    // block's [2] slot (+0x08) = off_1DB1144 and the vtable dispatch slot.
    if (lp != 0)
    {
        DWORD r = (DWORD)InterlockedDecrement((volatile LONG *)lp);
        if (r == 0)
        {
            void (*destructor)(DWORD) = (void (*)(DWORD))*(DWORD *)((BYTE *)lp + 4);
            destructor(*(DWORD *)((BYTE *)lp + 8));
            LHFree((void *)lp);
        }
    }
}

//  WideLoadElementBuild2  (0x190D070 - 0x190D14E)  -- the wide-load per-element
//  build: validates the owner-list container (OwnerListValidate), builds the
//  64-byte block (WideLoadElementBlockInit -- the CMaterialTimeline vftable
//  marker, the word, the 96-byte sub-block and the 12-byte sub-block lpAddend),
//  builds the 12-byte lpAddend block over the built block (WideBlockRefBuild),
//  publishes the block (WideLoadElementPublish -- deep chain stubbed), takes a
//  reference on the lpAddend block, publishes the {block, lpAddend} pair into
//  the out slot, drops the internal reference (BlockRefRelease) and returns the
//  out slot.  The original is __cdecl + retn (a1 = the out slot, a2 = the word).
//  [NOT byte-identical] placement-dependent (the E8 LHAlloc / OwnerListValidate /
//  WideLoadElementBlockInit / WideBlockRefBuild / WideLoadElementPublish /
//  BlockRefRelease calls + the InterlockedIncrement IAT slot + the high-VA
//  globals g_dword_1DB1148 / g_validationContainer).
static DWORD *WideLoadElementBuild2(DWORD *outSlot, DWORD word)
{
    DWORD marker = g_dword_1DB1148[0];                       // v2 = the marker variable's content (the marker block pointer)
    DWORD va = g_dword_1DB1160[0];                           // v8 = the dispatch2 +0 slot (the validation container pointer)
    DWORD internal[2] = { 0, 0 };                            // the internal pair: [0] = the block ptr, [1] = the lpAddend
    DWORD wordLocal = word;                                  // v7
    DWORD validationPair[2] = { 0, 0 };                      // the validation walk's out pair

    OwnerListValidate(&g_dword_1DB1148[0], validationPair, &wordLocal);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == va)
    {
        DWORD block = (DWORD)LHAlloc(64);                    // v4 = LHAlloc(64)
        if (block != 0)
            WideLoadElementBlockInit((DWORD *)block, word);
        WideBlockRefBuild(block, internal);                  // sub_51D5D0 -- the lpAddend build over the block
        WideLoadElementPublish(internal);                    // sub_1913440 -- the self-referencing publish (deep chain stubbed)
        DWORD lp = internal[1];                              // v5 = the lpAddend
        if (lp != 0)
            InterlockedIncrement((volatile LONG *)lp);
    }
    else
    {
        internal[0] = 0;                                     // the *a1 = 0 path
        internal[1] = 0;                                     // the a1[1] = 0 path
    }

    // publish the {block, lpAddend} pair into the out slot and drop the internal
    // reference (sub_51D550).
    *outSlot = internal[0];
    outSlot[1] = internal[1];
    BlockRefRelease(internal);

    return outSlot;
}

//  WideLoadElementDispatch2  (0x1913690 - 0x19137D8)  -- the wide-load
//  dispatch-chain element consumer/dispatcher over the 40-byte NFile::CFileDataInputStream
//  object (the same per-element consume/build/dispatch shape as
//  WideLoadElementDispatch but with its own owner-list container
//  (0x1DB1160), its own consume/build helpers (sub_190C460 / WideLoadElementBuild2) and
//  the +0x14 vtable slot):
//  the owner-list cleanup pass (OwnerListDestroy -- a no-op in this build: the
//  +4 slot (the flag) is 0, matching the original's stack arg), the
//  self-referencing validation container re-arm (the validation container's
//  [1]/[0]/[2] slots -> &container, the flag at 0x1DB1164 = 0), the 4-byte
//  element consumption (the +0x14 count / +0x0C data pointer / +0x04 counter
//  window, with a second bookkeeping pass and a StreamBufferRead refill when the
//  window holds fewer than 4 bytes), the byte-swapped word on the +0x18 flag
//  (a full bswap), and the per-element build-and-dispatch loop (the sub_190C460
//  element consume -- identical algorithm to WideLoadElementConsume, reused as
//  the static helper WideLoadElementConsume -- and the WideLoadElementBuild2
//  build -- with the deep chain [remaining stub] -- so the built block is
//  allocated, the 12-byte lpAddend is built, the vtable slot +0x14 dispatch at
//  (this, 1, 1) is unreachable, and the lpAddend refcount release runs).  The
//  original is __thiscall + retn with the __security_cookie prologue
//  (this in ECX, result in EAX).
//  [NOT byte-identical] placement-dependent (the E8 calls to OwnerListDestroy /
//  StreamBufferRead / WideLoadElementConsume / WideLoadElementBuild2 + the
//  InterlockedDecrement IAT slot + the high-VA globals g_dword_1DB1160 /
//  g_validationContainer).
static LONG WideLoadElementDispatch2(void *this_)
{
    DWORD *o = (DWORD *)this_;

    // --- the owner-list cleanup pass (OwnerListDestroy) ---
    OwnerListDestroy((void *)g_dword_1DB1160[0]);                   // the owner-list cleanup pass (the +0 slot -- the validation container pointer; the original passes the validation container's [+4] slot -- the self-reference -- as the stack arg)

    // --- re-arm the self-referencing validation container + clear the flag ---
    g_validationContainer[1] = (DWORD)g_validationContainer;        // +4 = &container (the validation container's [1])
    g_dword_1DB1164[0] = 0;                                          // the flag (dword_1DB1164) = 0
    g_validationContainer[0] = (DWORD)g_validationContainer;        // +0 = &container (the validation container's [0])
    g_validationContainer[2] = (DWORD)g_validationContainer;        // +8 = &container (the validation container's [2])

    // --- the first consume (the +0x14 counter window) ---
    int v2 = (int)o[5];                                            // +0x14: the remaining count
    if (v2 < 4)
    {
        DWORD first = 0;
        (void)StreamBufferRead(o, &first, 4);                       // the window refill
    }
    else
    {
        o[3] = (DWORD)((BYTE *)o[3] + 4);                           // +0x0C: data ptr + 4
        o[1] += 4;                                                  // +0x04: bump the counter
        o[5] = (DWORD)(v2 - 4);                                     // +0x14: shrink the count
    }

    // --- the second consume (the word read) ---
    int v3 = (int)o[5];                                            // +0x14: the remaining count
    DWORD rawWord;
    if (v3 < 4)
    {
        rawWord = 0;
        (void)StreamBufferRead(o, &rawWord, 4);                     // the window refill
    }
    else
    {
        rawWord = *(DWORD *)o[3];                                   // +0x0C: the first word
        o[1] += 4;                                                  // +0x04: bump the counter
        o[3] = (DWORD)((BYTE *)o[3] + 4);                           // +0x0C: advance the data pointer
        o[5] = (DWORD)(v3 - 4);                                     // +0x14: shrink the count
    }

    // --- the flag-swizzle (byte-swap the word on the +0x18 flag) ---
    DWORD swappedWord = rawWord;
    if (*(BYTE *)((BYTE *)o + 24) != 0)
    {
        BYTE e0 = (BYTE)rawWord;
        BYTE e1 = (BYTE)(rawWord >> 8);
        BYTE e2 = (BYTE)(rawWord >> 16);
        BYTE e3 = (BYTE)(rawWord >> 24);
        swappedWord = (DWORD)e3 | ((DWORD)e2 << 8) | ((DWORD)e1 << 16) | ((DWORD)e0 << 24);
    }

    DWORD result = swappedWord;
    if (result > 0)
    {
        for (int i = (int)result; i != 0; --i)
        {
            // --- the per-element consume (sub_190C460 -- identical algorithm to
            // WideLoadElementConsume; implemented as the static helper
            // WideLoadElementConsume) ---
            DWORD newWord = WideLoadElementConsume(o, 0);

            // --- the per-element build (WideLoadElementBuild2 -- sub_190D070) ---
            // The build is implemented: the validation container is validated
            // over the owner-list chain (OwnerListValidate), the 64-byte block is
            // allocated and initialized (WideLoadElementBlockInit -- with the
            // 96-byte sub-block + 12-byte sub-block lpAddend), the 12-byte
            // lpAddend block is built over the block (WideBlockRefBuild), the
            // block is published (WideLoadElementPublish -- deep chain stubbed),
            // and the {block, lpAddend} pair is written to the out slot.
            DWORD outPair[2] = { 0, 0 };                            // a1[0] = the block ptr, a1[1] = the lpAddend
            (void)WideLoadElementBuild2(outPair, newWord);
            DWORD lpAddend = outPair[1];                            // a1[1]

            if (lpAddend != 0)
            {
                // --- the vtable dispatch at slot +0x14 (this, 1, 1) ---
                // [remaining stub] -- only reachable when WideLoadElementBuild2
                // builds a block whose +0x14 slot is armed (the publish deep
                // chain is [remaining stub], so the block's vtable slot stays 0
                // and the dispatch is unreachable in this build).

                // --- the lpAddend release (the InterlockedDecrement-to-zero ->
                // destructor + heap-table free idiom) ---
                DWORD oldResult = (DWORD)InterlockedDecrement((volatile LONG *)lpAddend);
                if (oldResult == 0)
                {
                    ((void (__cdecl *)(DWORD))*(DWORD *)((BYTE *)lpAddend + 4))(*(DWORD *)((BYTE *)lpAddend + 8));
                    LHFree((void *)lpAddend);
                }
                result = oldResult;
            }
        }
    }

    return (LONG)result;
}


//  WideLoadElementTripleConsume  (sub_190E200, 0x190E200 - 0x190E34A)  -- the
//  per-element triple-consume for WideLoadElementDispatch4: reads three
//  4-byte words through the +0x14 count / +0x0C data-pointer / +0x04 counter
//  window (the StreamBufferRead refill when the window holds fewer than 4
//  bytes), byte-swaps each word on the +0x18 flag (a full bswap), and writes
//  the three words into the caller's out slot (a1[0..2]).  The original is
//  __usercall with the __security_cookie prologue (this in ESI, the out slot
//  in EDI, the result in EAX).  [NOT byte-identical] placement-dependent
//  (the E8 StreamBufferRead call).
static void WideLoadElementTripleConsume(DWORD *o, DWORD *outWords)
{
    // the first consume (sub_190E200's 1st consume)
    int v2 = (int)o[5];                                            // +0x14: the remaining count
    DWORD raw0 = 0;
    if (v2 < 4)
    {
        (void)StreamBufferRead(o, &raw0, 4);                       // the window refill
    }
    else
    {
        raw0 = *(DWORD *)o[3];                                    // +0x0C: the first word
        o[3] = (DWORD)((BYTE *)o[3] + 4);                          // +0x0C: advance the data pointer
        o[1] += 4;                                                 // +0x04: bump the counter
        o[5] = (DWORD)(v2 - 4);                                    // +0x14: shrink the count
    }
    outWords[0] = raw0;
    if (*(BYTE *)((BYTE *)o + 24) != 0)                            // the +0x18 flag
    {
        BYTE e0 = (BYTE)raw0;
        BYTE e1 = (BYTE)(raw0 >> 8);
        BYTE e2 = (BYTE)(raw0 >> 16);
        BYTE e3 = (BYTE)(raw0 >> 24);
        outWords[0] = (DWORD)e3 | ((DWORD)e2 << 8) | ((DWORD)e1 << 16) | ((DWORD)e0 << 24);
    }

    // the second consume (sub_190E200's 2nd consume)
    int v3 = (int)o[5];
    DWORD raw1 = 0;
    if (v3 < 4)
    {
        (void)StreamBufferRead(o, &raw1, 4);
    }
    else
    {
        raw1 = *(DWORD *)o[3];
        o[3] = (DWORD)((BYTE *)o[3] + 4);
        o[1] += 4;
        o[5] = (DWORD)(v3 - 4);
    }
    outWords[1] = raw1;
    if (*(BYTE *)((BYTE *)o + 24) != 0)
    {
        BYTE e0 = (BYTE)raw1;
        BYTE e1 = (BYTE)(raw1 >> 8);
        BYTE e2 = (BYTE)(raw1 >> 16);
        BYTE e3 = (BYTE)(raw1 >> 24);
        outWords[1] = (DWORD)e3 | ((DWORD)e2 << 8) | ((DWORD)e1 << 16) | ((DWORD)e0 << 24);
    }

    // the third consume (sub_190E200's 3rd consume)
    int v4 = (int)o[5];
    DWORD raw2 = 0;
    if (v4 < 4)
    {
        (void)StreamBufferRead(o, &raw2, 4);
    }
    else
    {
        raw2 = *(DWORD *)o[3];
        o[3] = (DWORD)((BYTE *)o[3] + 4);
        o[1] += 4;
        o[5] = (DWORD)(v4 - 4);
    }
    outWords[2] = raw2;
    if (*(BYTE *)((BYTE *)o + 24) != 0)
    {
        BYTE e0 = (BYTE)raw2;
        BYTE e1 = (BYTE)(raw2 >> 8);
        BYTE e2 = (BYTE)(raw2 >> 16);
        BYTE e3 = (BYTE)(raw2 >> 24);
        outWords[2] = (DWORD)e3 | ((DWORD)e2 << 8) | ((DWORD)e1 << 16) | ((DWORD)e0 << 24);
    }
}

// ============================================================================
//  The wide-load element factory (sub_190F9D0) and its eleven per-kind builders
// ============================================================================
//
//  0x1DB1168 (off_1DB1168): the emitter-family marker block -- the 4-byte
//  self-referencing block whose [0] slot is the marker variable's address.  It
//  is the second argument of the shared publish step (sub_1912B10 / 0x1912B20)
//  and the marker the owner-list validation writes into its out pair.
static DWORD g_dword_1DB1168[1] = { 0 };

// 0x1DB116C (dword_1DB116C): the emitter-family wide-load marker variable --
//  its content is the marker block pointer, and its [+0x18] slot (0x1DB1184)
//  holds the emitter-family validation container pointer that OwnerListValidate
//  walks.  (The same packed marker-variable / container-pointer layout the
//  WideLoadElementDispatch2 family uses at 0x1DB1148 / 0x1DB1160.)  Every
//  emitter-family builder also passes 0x1DB116C itself in EDI as the
//  OwnerListValidate owner -- the same unrepresented-owner pattern as
//  g_dword_1DB1160 / g_dword_1DB11A8 / 0x1DB116C above.
static DWORD g_dword_1DB116C[7] = { 0 };

// The emitter family's container-pointer slot IS 0x1DB1184 -- the same global
// g_dword_1DB1184 above (dword_1DB116C + 0x18), which OwnerListValidate reads
// as the head of the owner-list walk.  It is reused here, not redeclared.

// the emitter-family validation container: the 28-byte self-referencing block
// (the original LHAlloc(28)s it at startup; static here, exactly like
// g_validationContainer -- the wide-load flow is dormant in this build).
static DWORD g_emitterValidationContainer[7] = { 0 };

// EnsureWideElementValidation -- build the emitter-family marker block, the
// marker variable and the validation container.  The original runs this at
// process startup; here it runs lazily from the factory (idempotent, so the
// dormant flow sees the same state).
static int g_wideElementValidationReady = 0;
static void EnsureWideElementValidation(void)
{
    if (g_wideElementValidationReady != 0)
        return;
    g_wideElementValidationReady = 1;
    g_dword_1DB1168[0] = (DWORD)&g_dword_1DB116C[0];              // the marker block's [0] = &marker var
    g_dword_1DB116C[0] = (DWORD)g_dword_1DB1168;                   // the marker variable = the marker block pointer
    g_emitterValidationContainer[0] = (DWORD)g_emitterValidationContainer;
    g_emitterValidationContainer[1] = (DWORD)g_emitterValidationContainer;
    g_emitterValidationContainer[2] = (DWORD)g_emitterValidationContainer;
    g_emitterValidationContainer[6] = 1;                            // the head slot
    *(BYTE *)((BYTE *)g_emitterValidationContainer + 25) = 1;      // the 0x19 sentinel flag (stops the walk)
    g_dword_1DB1184[0] = (DWORD)g_emitterValidationContainer;       // the emitter-family +0x18 slot
}

// the float constants the block inits store (the original loads them from the
// 0x1BDxxxx data table: 0x1BD2A1C = 1.0f, 0x1BD9D5C = 0.1f, 0x1BD7A00 = 32.0f,
// 0x1BDB464 = 25.0f, 0x1BD440C = 0.8f, 0x1BD4A64 = 0.01f).
static const DWORD kFloat_One   = 0x3F800000;                      // 1.0f
static const DWORD kFloat_OneTenth = 0x3DCCCCCD;                   // 0.1f
static const DWORD kFloat_Eight = 0x42000000;                      // 32.0f (the entity's +0xB0 slot)

// the vftable markers the block inits store.  The original stores the real
// NParticleSystem vftable VAs; the vftables themselves are not modeled in this
// build, so these carry the original VA for traceability (the two older
// g_vftable_CMaterialTimeline / g_vftable_CDeltaMaterial placeholders above
// predate this and stay at 0).
static const DWORD g_vftable_CParticleSystemEntityType = 0x1BE6A18;
static const DWORD g_vftable_CParticleEmitterType      = 0x1BE6D10;
static const DWORD g_vftable_CPointEmitterShape        = 0x1BE6A4C;
static const DWORD g_vftable_CSphereEmitterShape       = 0x1BE6A94;
static const DWORD g_vftable_CDiscEmitterShape         = 0x1BE6ADC;
static const DWORD g_vftable_CMeshEmitterShape         = 0x1BE6B24;
static const DWORD g_vftable_CSplineParticleEmitter    = 0x1BE6EF4;
static const DWORD g_vftable_COrbitalEntityType        = 0x1BE6F64;
static const DWORD g_vftable_CParticleAttractorType    = 0x1BE6DA4;
static const DWORD g_vftable_CSplineEntityType         = 0x1BE6F34;
static const DWORD g_vftable_CSplineObject             = 0x1BE7210;
static const DWORD g_vftable_CPointLightEntityType     = 0x1BE6F94;
static const DWORD g_vftable_CSpotLightEntityType      = 0x1BE6FC4;

// the 12-byte lpAddend destructor slots stored by the per-kind pair builds
// (sub_53F980 / sub_53F9A0 / sub_53F9C0 / sub_53F9E0 / sub_552C20 /
// sub_5487B0 / sub_552AE0 / sub_52EFE0 / sub_552D40 / sub_552E60 /
// sub_552970).  The destructor bodies are not modeled in this build, so these
// keep the original code VAs.
static const DWORD kRefDestructor_PointEmitter = 0x53F980;
static const DWORD kRefDestructor_SphereEmitter = 0x53F9A0;
static const DWORD kRefDestructor_DiscEmitter  = 0x53F9C0;
static const DWORD kRefDestructor_MeshEmitter  = 0x53F9E0;
static const DWORD kRefDestructor_Orbital      = 0x552C20;
static const DWORD kRefDestructor_Attractor    = 0x5487B0;
static const DWORD kRefDestructor_SplineEntity = 0x552AE0;
static const DWORD kRefDestructor_ParticleSys  = 0x52EFE0;
static const DWORD kRefDestructor_PointLight   = 0x552D40;
static const DWORD kRefDestructor_SpotLight    = 0x552E60;
static const DWORD kRefDestructor_SplineEmitter = 0x552970;

//  RefPairAssign  (sub_53C190 and its ten same-shaped siblings at sub_53C720 /
//  sub_53CCB0 / sub_53D2D0 / sub_53D300 / sub_53D330 / sub_53D360 /
//  sub_53D390 / sub_52E510 / sub_53D3C0 / sub_53D3F0) -- the 42-byte pair
//  assign: when the destination's lpAddend differs from the source's, release
//  the destination pair (BlockRefRelease, which also clears both slots), then
//  copy both slots and take a reference on the source's lpAddend.  Returns the
//  destination pair.  The original is __usercall (the source pair in EAX, the
//  destination in ECX); here it is a plain static helper.
//  [NOT byte-identical] placement-dependent (the E8 BlockRefRelease call + the
//  InterlockedIncrement IAT slot).
static DWORD *RefPairAssign(DWORD *dst, DWORD *src)
{
    DWORD block = src[0];
    DWORD lpAddend = src[1];
    if (dst[1] != lpAddend)
        BlockRefRelease(dst);
    dst[0] = block;
    dst[1] = lpAddend;
    if (lpAddend != 0)
        InterlockedIncrement((volatile LONG *)lpAddend);
    return dst;
}

//  RefPairBuildWithDestructor  (sub_53EAF0 and its ten same-shaped siblings --
//  sub_53EC40 / sub_53ED90 / sub_53EEB0 / sub_548740 / sub_552A70 /
//  sub_552BB0 / sub_53A6E0 / sub_552CD0 / sub_552DF0 / sub_552900) -- the
//  103-byte pair build: release the pair's old lpAddend, clear the lpAddend
//  slot, point the block slot at `block`, then -- when the block is non-null --
//  build the 12-byte lpAddend block (refcount 1, `destructorFn`, payload = the
//  block) and store it in the lpAddend slot.  Same shape as WideBlockRefBuild,
//  generalised over the destructor.  The original is __usercall (the block in
//  EDI, the pair in ESI); here it is a plain static helper.
//  [NOT byte-identical] placement-dependent (the E8 LHAlloc / LHFree calls +
//  the InterlockedDecrement IAT slot).
static void RefPairBuildWithDestructor(DWORD block, DWORD *pair, DWORD destructorFn)
{
    DWORD oldAddend = pair[1];
    if (oldAddend != 0)
    {
        if (InterlockedDecrement((volatile LONG *)oldAddend) == 0)
        {
            void (*destructor)(DWORD) = (void (*)(DWORD))*(DWORD *)((BYTE *)oldAddend + 4);
            destructor(*(DWORD *)((BYTE *)oldAddend + 8));
            LHFree((void *)oldAddend);
        }
    }
    pair[1] = 0;
    pair[0] = block;
    if (block != 0)
    {
        DWORD result = (DWORD)LHAlloc(12);
        if (result != 0)
        {
            ((DWORD *)result)[0] = 1;
            ((DWORD *)result)[1] = destructorFn;
            ((DWORD *)result)[2] = block;
            pair[1] = result;
        }
        else
        {
            pair[1] = 0;
        }
    }
}

//  ParticleSystemSubObjectInit  (sub_417D30 / 0x417D40)  [remaining stub, deep
//  chain out of scope] -- the +0x20 sub-object init of the particle-system
//  entity base init.  Its return value is OR-ed with -1 by the caller (so the
//  result is unobservable) and the body is not modeled in this build.
static DWORD ParticleSystemSubObjectInit(void *obj)
{
    (void)obj;
    return 0;
}

//  ParticleSystemEntityInit  (sub_190EA50, 0x190EA50 - 0x190EB1B) -- the
//  particle-system entity base init over a freshly LHAlloc'd block: the
//  CParticleSystemEntityType vftable at +0, the payload word at +4, the zero at
//  +8, the {0, 1.0f, 0, 1.0f} vector at +0x10 (the andps over the 0x1BD16A0
//  mask followed by shufps 0x15), the +0x20 sub-object init, and the zero /
//  -1 / 32.0f field tail (the -1 stores come from the caller's
//  `or eax, 0FFFFFFFFh`, so they are unconditionally -1).
//  The original is __userpurge + retn 4 (the block in ESI, the word on the
//  stack, the callee cleans).
//  [NOT byte-identical] placement-dependent (the E8 ParticleSystemSubObjectInit
//  call + the 0x1BD16A0 / 0x1BD2A1C / 0x1BD7A00 data refs).
static DWORD *ParticleSystemEntityInit(DWORD *block, DWORD word)
{
    block[0] = g_vftable_CParticleSystemEntityType;               // the CParticleSystemEntityType vftable
    block[1] = word;                                              // +4: the payload word
    block[2] = 0;                                                 // +8

    // +0x10..+0x1F: andps({1.0f,0,0,0}, {0xFFFFFFFF,0,0,0}) then shufps 0x15
    // -> {0, 1.0f, 0, 1.0f}.
    block[4]  = 0;
    block[5]  = kFloat_One;
    block[6]  = 0;
    block[7]  = kFloat_Eight;                                     // 32.0f

    (void)ParticleSystemSubObjectInit((void *)(block + 8));        // sub_417D40 [remaining stub]

    // the zero tail
    block[26] = 0;                                                // +0x68
    block[27] = 0;                                                // +0x6C
    block[28] = 0;                                                // +0x70
    block[38] = 0;                                                // +0x98
    block[39] = 0;                                                // +0x9C
    block[40] = 0;                                                // +0xA0
    *(BYTE *)((BYTE *)block + 168) = 0;                           // +0xA8 (a byte)
    block[43] = 0;                                                // +0xAC

    // the 32.0f slot
    block[44] = kFloat_Eight;                                     // +0xB0

    // the -1 tail (the `or eax, -1` result)
    block[29] = (DWORD)-1;                                        // +0x74
    block[30] = (DWORD)-1;                                        // +0x78
    block[31] = (DWORD)-1;                                        // +0x7C
    block[32] = (DWORD)-1;                                        // +0x80
    block[33] = (DWORD)-1;                                        // +0x84
    block[34] = (DWORD)-1;                                        // +0x88
    block[35] = (DWORD)-1;                                        // +0x8C
    block[41] = (DWORD)-1;                                        // +0xA4
    block[45] = (DWORD)-1;                                        // +0xB4
    block[46] = (DWORD)-1;                                        // +0xB8

    return block;
}

//  ParticleEmitterInit  (sub_1A273A0, 0x1A273A0 - 0x1A27440) -- the particle
//  emitter base init over a freshly LHAlloc'd block: the entity base init
//  (ParticleSystemEntityInit) with the payload word, then the CParticleEmitterType
//  vftable, the +0xC4 = -1 slot, the 1.0f / 25.0f / 32.0f / 0.8f float slots
//  and the zero / 1 flag tail.
//  The original is thiscall + retn (the block in ECX, the word in EAX).
//  [NOT byte-identical] placement-dependent (the E8 ParticleSystemEntityInit /
//  ParticleSystemSubObjectInit calls + the 0x1BD2A1C / 0x1BD440C / 0x1BDB464 /
//  0x1BD7A00 data refs).
static DWORD *ParticleEmitterInit(DWORD *block, DWORD word)
{
    ParticleSystemEntityInit(block, word);                        // sub_190EA50

    *(BYTE *)((BYTE *)block + 192) = 0;                           // +0xC0 (a byte)
    *(BYTE *)((BYTE *)block + 225) = 0;                           // +0xE1
    *(BYTE *)((BYTE *)block + 226) = 0;                           // +0xE2
    *(BYTE *)((BYTE *)block + 227) = 0;                           // +0xE3
    *(DWORD *)((BYTE *)block + 196) = (DWORD)-1;                  // +0xC4 = -1
    *(DWORD *)((BYTE *)block + 200) = kFloat_One;                 // +0xC8 = 1.0f
    *(DWORD *)((BYTE *)block + 204) = 0x3F4CCCCD;                 // +0xCC = 0.8f
    *(DWORD *)((BYTE *)block + 208) = kFloat_One;                 // +0xD0 = 1.0f
    *(DWORD *)((BYTE *)block + 212) = 0x41C80000;                 // +0xD4 = 25.0f
    *(DWORD *)((BYTE *)block + 216) = kFloat_Eight;               // +0xD8 = 32.0f
    *(DWORD *)((BYTE *)block + 220) = 0;                          // +0xDC = 0.0f (xorps)
    *(BYTE *)((BYTE *)block + 224) = 1;                           // +0xE0 = 1 (a byte)
    block[0] = g_vftable_CParticleEmitterType;                    // the CParticleEmitterType vftable

    return block;
}

//  WideStringHashOf  (sub_180B2F0 / 0x180B300) -- build the 36-byte F3WString
//  from the ANSI literal, hash it (GetWideStringHash) and free the heap buffer
//  when the string is heap-allocated (cap >= 8).  The same idiom the luavm
//  module's KorePushString models.
//  [NOT byte-identical] placement-dependent (the E8 F3WStringFromAnsi /
//  GetWideStringHash / LHFree calls).
static DWORD WideStringHashOf(const char *s)
{
    F3WString temp;
    F3WStringFromAnsi(&temp, s);                                  // sub_4358A0
    int hash = GetWideStringHash(&temp);                          // sub_18A9880
    if (temp.cap >= 8)
        LHFree((void *)temp.u.ptr);
    return (DWORD)hash;
}

// the three empty ANSI literals the light block inits hash (0x1BCE647 /
// 0x1BCE64E / 0x1BCE65A -- each points at the NUL that terminates the
// preceding month-name table entry, so all three hash the empty string).
static const char kWideElementEmptyName[1] = { 0 };

// --- the per-kind block inits -------------------------------------------------

//  PointEmitterBlockInit  (the init inlined in sub_53BC60) -- the 272-byte
//  CShapedStandardParticleEmitterType<CPointEmitterShape> block.
static void PointEmitterBlockInit(DWORD *block, DWORD value)
{
    ParticleEmitterInit(block, value);                            // sub_1A273A0
    *(BYTE *)((BYTE *)block + 240) = 0;                           // +0xF0
    *(BYTE *)((BYTE *)block + 241) = 0;                           // +0xF1
    *(DWORD *)((BYTE *)block + 244) = kFloat_One;                 // +0xF4 = 1.0f
    block[0] = g_vftable_CPointEmitterShape;
}

//  ShapedEmitterBlockInit  (sub_53EB50 / sub_53ECB0 -- the two 76-byte
//  siblings) -- the CShapedStandardParticleEmitterType<CSphereEmitterShape> /
//  <CDiscEmitterShape> block: the emitter base init, the +0xF0/+0xF1 zeroes,
//  the +0xF4 = 1.0f slot, the shape vftable, the +0x104/+0x105 zeroes and the
//  +0x100 = 0.1f slot.
//  [NOT byte-identical] placement-dependent (the E8 ParticleEmitterInit call +
//  the 0x1BD2A1C / 0x1BD9D5C data refs).
static void ShapedEmitterBlockInit(DWORD *block, DWORD value, DWORD shapeVftable)
{
    ParticleEmitterInit(block, value);                            // sub_1A273A0
    *(BYTE *)((BYTE *)block + 240) = 0;                           // +0xF0
    *(BYTE *)((BYTE *)block + 241) = 0;                           // +0xF1
    *(DWORD *)((BYTE *)block + 244) = kFloat_One;                 // +0xF4 = 1.0f
    block[0] = shapeVftable;
    *(BYTE *)((BYTE *)block + 260) = 0;                           // +0x104
    *(BYTE *)((BYTE *)block + 261) = 0;                           // +0x105
    *(DWORD *)((BYTE *)block + 256) = kFloat_OneTenth;            // +0x100 = 0.1f
}

//  MeshEmitterBlockInit  (the init inlined in sub_53CCE0) -- the 272-byte
//  CShapedStandardParticleEmitterType<CMeshEmitterShape> block.
static void MeshEmitterBlockInit(DWORD *block, DWORD value)
{
    ParticleEmitterInit(block, value);                            // sub_1A273A0
    *(BYTE *)((BYTE *)block + 240) = 0;                           // +0xF0
    *(BYTE *)((BYTE *)block + 241) = 0;                           // +0xF1
    *(DWORD *)((BYTE *)block + 244) = kFloat_One;                 // +0xF4 = 1.0f
    block[0] = g_vftable_CMeshEmitterShape;
    *(BYTE *)((BYTE *)block + 256) = 0;                           // +0x100
}

//  SplineParticleEmitterBlockInit  (sub_1A250A0 / 0x1A250B0) -- the 304-byte
//  CSplineParticleEmitterType block over the emitter base init.
//  [NOT byte-identical] placement-dependent (the E8 ParticleEmitterInit /
//  sub_1A06B80 calls + the 0x1BD2A1C data ref).
static void SplineParticleEmitterBlockInit(DWORD *block, DWORD value)
{
    ParticleEmitterInit(block, value);                            // sub_1A273A0
    *(DWORD *)((BYTE *)block + 248) = 0x3F000000;                 // +0xF8 = 0.5f
    block[0] = g_vftable_CSplineParticleEmitter;
    *(DWORD *)((BYTE *)block + 240) = 0;                          // +0xF0
    *(DWORD *)((BYTE *)block + 244) = 1;                          // +0xF4 = 1
    *(DWORD *)((BYTE *)block + 252) = 0;                          // +0xFC
    *(DWORD *)((BYTE *)block + 256) = 0;                          // +0x100
    *(BYTE *)((BYTE *)block + 260) = 0;                           // +0x104
    *(BYTE *)((BYTE *)block + 261) = 0;                           // +0x105
    // sub_1A06B80 [remaining stub, deep chain out of scope]
    *(BYTE *)((BYTE *)block + 296) = 0;                           // +0x128
    *(BYTE *)((BYTE *)block + 289) = 0;                           // +0x121
    *(BYTE *)((BYTE *)block + 288) = 1;                           // +0x120
    *(BYTE *)((BYTE *)block + 297) = 1;                           // +0x129
    *(BYTE *)((BYTE *)block + 298) = 1;                           // +0x12A
}

//  OrbitalEntityBlockInit  (the init inlined in sub_1A235D0) -- the 208-byte
//  COrbitalEntityType block.
static void OrbitalEntityBlockInit(DWORD *block, DWORD value)
{
    ParticleSystemEntityInit(block, value);                       // sub_190EA50
    block[0] = g_vftable_COrbitalEntityType;
    *(BYTE *)((BYTE *)block + 192) = 0;                           // +0xC0
    *(DWORD *)((BYTE *)block + 196) = 0;                          // +0xC4
}

//  ParticleAttractorBlockInit  (the init inlined in sub_1A25F00) -- the
//  208-byte CParticleAttractorType block.
static void ParticleAttractorBlockInit(DWORD *block, DWORD value)
{
    ParticleSystemEntityInit(block, value);                       // sub_190EA50
    block[0] = g_vftable_CParticleAttractorType;
    *(BYTE *)((BYTE *)block + 192) = 0;                           // +0xC0
    *(BYTE *)((BYTE *)block + 193) = 0;                           // +0xC1
}

//  SplinePointPush  (sub_5360E0 / 0x5360F0)  [remaining stub, deep chain out of
//  scope] -- the CSplineObject point-vector push_back (the +8 begin / +12 end /
//  +16 capacity walk with the sub_536330 grow path).  Not modeled in this
//  build; the spline block's point vector stays empty.
static void SplinePointPush(void *vector, const void *point)
{
    (void)vector;
    (void)point;
}

//  SplineEntityBlockInit  (the init inlined in sub_1A24640) -- the 240-byte
//  CSplineEntityType block: the entity base init, the CSplineEntityType vftable,
//  the +0xC0 zero, the +0xC4 CSplineObject vftable, the empty +0xC8 point
//  vector (two SplinePointPush calls over zeroed temps), the +0xDC/+0xDD
//  zeroes, the +0xE0 = 0.01f slot and the +0xE4..+0xE7 zeroes.
//  [NOT byte-identical] placement-dependent (the E8 ParticleSystemEntityInit /
//  SplinePointPush calls + the 0x1BD4A64 data ref).
static void SplineEntityBlockInit(DWORD *block, DWORD value)
{
    DWORD zeroTemp[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };               // the two zeroed push_back temps

    ParticleSystemEntityInit(block, value);                       // sub_190EA50
    block[0] = g_vftable_CSplineEntityType;
    *(BYTE *)((BYTE *)block + 192) = 0;                           // +0xC0

    DWORD *points = (DWORD *)((BYTE *)block + 200);               // +0xC8: the CSplineObject sub-object
    *(DWORD *)((BYTE *)block + 196) = g_vftable_CSplineObject;    // +0xC4
    points[2] = 0;                                                // +0xD0
    points[3] = 0;                                                // +0xD4
    points[4] = 0;                                                // +0xD8

    SplinePointPush((void *)points, (const void *)zeroTemp);      // sub_5360E0 (push_back #1)

    *(BYTE *)((BYTE *)block + 220) = 0;                           // +0xDC
    *(BYTE *)((BYTE *)block + 221) = 0;                           // +0xDD
    *(DWORD *)((BYTE *)block + 224) = 0x3C23D70A;                 // +0xE0 = 0.01f
    *(DWORD *)((BYTE *)block + 228) = 0;                          // +0xE4
    *(BYTE *)((BYTE *)block + 229) = 0;                           // +0xE5
    *(BYTE *)((BYTE *)block + 230) = 0;                           // +0xE6
    *(BYTE *)((BYTE *)block + 231) = 0;                           // +0xE7

    SplinePointPush((void *)points, (const void *)zeroTemp);      // sub_5360E0 (push_back #2)
}

//  PointLightEntityBlockInit  (the init inlined in sub_1903CF0) -- the
//  208-byte CPointLightEntityType block.
static void PointLightEntityBlockInit(DWORD *block, DWORD value)
{
    ParticleSystemEntityInit(block, value);                       // sub_190EA50
    block[0] = g_vftable_CPointLightEntityType;
    *(BYTE *)((BYTE *)block + 192) = 0;                           // +0xC0
    *(DWORD *)((BYTE *)block + 196) = WideStringHashOf(kWideElementEmptyName);
}

//  SpotLightEntityBlockInit  (sub_1903150 / 0x1903160) -- the 208-byte
//  CSpotLightEntityType block.
//  [NOT byte-identical] placement-dependent (the E8 ParticleSystemEntityInit /
//  WideStringHashOf calls).
static void SpotLightEntityBlockInit(DWORD *block, DWORD value)
{
    ParticleSystemEntityInit(block, value);                       // sub_190EA50
    block[0] = g_vftable_CSpotLightEntityType;
    *(BYTE *)((BYTE *)block + 192) = 0;                           // +0xC0
    *(DWORD *)((BYTE *)block + 196) = WideStringHashOf(kWideElementEmptyName);
    *(DWORD *)((BYTE *)block + 200) = WideStringHashOf(kWideElementEmptyName);
    *(BYTE *)((BYTE *)block + 204) = 0;                           // +0xCC
}

//  WideElementPublishAndStore  -- the shared builder tail used by the ten kinds
//  that take it: copy the internal pair into a temp, take a reference on its
//  lpAddend, publish the temp (WideLoadElementPublish / sub_1912B10), release
//  the temp (sub_51D4C0), then store the internal pair into the out slot and
//  take a fresh reference on its lpAddend.
//  [NOT byte-identical] placement-dependent (the E8 WideLoadElementPublish /
//  BlockRefRelease calls + the InterlockedIncrement IAT slot).
static void WideElementPublishAndStore(DWORD *internal, DWORD *outPair)
{
    DWORD temp[2];
    temp[0] = internal[0];
    temp[1] = internal[1];
    if (temp[1] != 0)
        InterlockedIncrement((volatile LONG *)temp[1]);
    WideLoadElementPublish(temp);                                 // sub_1912B10
    BlockRefRelease(temp);                                        // sub_51D4C0

    outPair[0] = internal[0];
    outPair[1] = internal[1];
    if (outPair[1] != 0)
        InterlockedIncrement((volatile LONG *)outPair[1]);
}

// --- the eleven per-kind builders ---------------------------------------------
//
//  Every builder shares one shape (the sub_53BC60 template): snapshot the
//  marker + the container pointer, walk the owner list (OwnerListValidate),
//  trap on a marker mismatch, and -- when the walk lands on the container --
//  LHAlloc the kind's block, run the kind's block init, build the 12-byte
//  lpAddend pair over the block, publish + store, and finally release the
//  internal pair.  When the walk lands elsewhere the out pair stays {0, 0}.
//  [NOT byte-identical] for all eleven (placement-dependent: the E8 calls to
//  OwnerListValidate / LHAlloc / the block init / RefPairBuildWithDestructor /
//  WideElementPublishAndStore / BlockRefRelease + the InterlockedIncrement IAT
//  slot + the high-VA globals g_dword_1DB116C / g_dword_1DB1184).

//  WideElementBuildPointEmitter  (sub_53BC50 / 0x53BC60, 298 bytes) -- the
//  (kind 0, sub-kind 0) builder: the 272-byte point-emitter block.
static void WideElementBuildPointEmitter(DWORD value, DWORD *outPair)
{
    EnsureWideElementValidation();
    DWORD marker = g_dword_1DB116C[0];
    DWORD container = g_dword_1DB1184[0];
    DWORD internal[2] = { 0, 0 };
    DWORD wordSlot = value;
    DWORD validationPair[2] = { 0, 0 };

    OwnerListValidate(&g_dword_1DB116C[0], validationPair, &wordSlot);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == container)
    {
        DWORD block = (DWORD)LHAlloc(272);
        if (block != 0)
            PointEmitterBlockInit((DWORD *)block, value);
        RefPairBuildWithDestructor(block, internal, kRefDestructor_PointEmitter);
        WideElementPublishAndStore(internal, outPair);
    }
    else
    {
        outPair[0] = 0;
        outPair[1] = 0;
    }

    BlockRefRelease(internal);                                    // sub_52E6A0
}

//  WideElementBuildSphereEmitter  (sub_53C1B0 / 0x53C1C0, 255 bytes) -- the
//  (kind 0, sub-kind 1) builder: the 272-byte sphere-emitter block.
static void WideElementBuildSphereEmitter(DWORD value, DWORD *outPair)
{
    EnsureWideElementValidation();
    DWORD marker = g_dword_1DB116C[0];
    DWORD container = g_dword_1DB1184[0];
    DWORD internal[2] = { 0, 0 };
    DWORD wordSlot = value;
    DWORD validationPair[2] = { 0, 0 };

    OwnerListValidate(&g_dword_1DB116C[0], validationPair, &wordSlot);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == container)
    {
        DWORD block = (DWORD)LHAlloc(272);
        if (block != 0)
            ShapedEmitterBlockInit((DWORD *)block, value, g_vftable_CSphereEmitterShape);
        RefPairBuildWithDestructor(block, internal, kRefDestructor_SphereEmitter);
        WideElementPublishAndStore(internal, outPair);
    }
    else
    {
        outPair[0] = 0;
        outPair[1] = 0;
    }

    BlockRefRelease(internal);                                    // sub_52E730
}

//  WideElementBuildDiscEmitter  (sub_53C740 / 0x53C750, 255 bytes) -- the
//  (kind 0, sub-kind 2) builder: the 272-byte disc-emitter block.
static void WideElementBuildDiscEmitter(DWORD value, DWORD *outPair)
{
    EnsureWideElementValidation();
    DWORD marker = g_dword_1DB116C[0];
    DWORD container = g_dword_1DB1184[0];
    DWORD internal[2] = { 0, 0 };
    DWORD wordSlot = value;
    DWORD validationPair[2] = { 0, 0 };

    OwnerListValidate(&g_dword_1DB116C[0], validationPair, &wordSlot);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == container)
    {
        DWORD block = (DWORD)LHAlloc(272);
        if (block != 0)
            ShapedEmitterBlockInit((DWORD *)block, value, g_vftable_CDiscEmitterShape);
        RefPairBuildWithDestructor(block, internal, kRefDestructor_DiscEmitter);
        WideElementPublishAndStore(internal, outPair);
    }
    else
    {
        outPair[0] = 0;
        outPair[1] = 0;
    }

    BlockRefRelease(internal);                                    // sub_52E7C0
}

//  WideElementBuildMeshEmitter  (sub_53CCD0 / 0x53CCE0, 304 bytes) -- the
//  (kind 0, sub-kind 3) builder: the 272-byte mesh-emitter block.
static void WideElementBuildMeshEmitter(DWORD value, DWORD *outPair)
{
    EnsureWideElementValidation();
    DWORD marker = g_dword_1DB116C[0];
    DWORD container = g_dword_1DB1184[0];
    DWORD internal[2] = { 0, 0 };
    DWORD wordSlot = value;
    DWORD validationPair[2] = { 0, 0 };

    OwnerListValidate(&g_dword_1DB116C[0], validationPair, &wordSlot);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == container)
    {
        DWORD block = (DWORD)LHAlloc(272);
        if (block != 0)
            MeshEmitterBlockInit((DWORD *)block, value);
        RefPairBuildWithDestructor(block, internal, kRefDestructor_MeshEmitter);
        WideElementPublishAndStore(internal, outPair);
    }
    else
    {
        outPair[0] = 0;
        outPair[1] = 0;
    }

    BlockRefRelease(internal);                                    // sub_52E850
}

//  WideElementBuildOrbitalEntity  (sub_1A235C0 / 0x1A235D0, 285 bytes) -- the
//  kind-3 builder: the 208-byte orbital-entity block.
static void WideElementBuildOrbitalEntity(DWORD value, DWORD *outPair)
{
    EnsureWideElementValidation();
    DWORD marker = g_dword_1DB116C[0];
    DWORD container = g_dword_1DB1184[0];
    DWORD internal[2] = { 0, 0 };
    DWORD wordSlot = value;
    DWORD validationPair[2] = { 0, 0 };

    OwnerListValidate(&g_dword_1DB116C[0], validationPair, &wordSlot);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == container)
    {
        DWORD block = (DWORD)LHAlloc(208);
        if (block != 0)
            OrbitalEntityBlockInit((DWORD *)block, value);
        RefPairBuildWithDestructor(block, internal, kRefDestructor_Orbital);
        WideElementPublishAndStore(internal, outPair);
    }
    else
    {
        outPair[0] = 0;
        outPair[1] = 0;
    }

    BlockRefRelease(internal);                                    // sub_52E970
}

//  WideElementBuildParticleAttractor  (sub_1A25EF0 / 0x1A25F00, 281 bytes) --
//  the kind-4 builder: the 208-byte particle-attractor block.
static void WideElementBuildParticleAttractor(DWORD value, DWORD *outPair)
{
    EnsureWideElementValidation();
    DWORD marker = g_dword_1DB116C[0];
    DWORD container = g_dword_1DB1184[0];
    DWORD internal[2] = { 0, 0 };
    DWORD wordSlot = value;
    DWORD validationPair[2] = { 0, 0 };

    OwnerListValidate(&g_dword_1DB116C[0], validationPair, &wordSlot);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == container)
    {
        DWORD block = (DWORD)LHAlloc(208);
        if (block != 0)
            ParticleAttractorBlockInit((DWORD *)block, value);
        RefPairBuildWithDestructor(block, internal, kRefDestructor_Attractor);
        WideElementPublishAndStore(internal, outPair);
    }
    else
    {
        outPair[0] = 0;
        outPair[1] = 0;
    }

    BlockRefRelease(internal);                                    // sub_52E9F0
}

//  WideElementBuildSplineEntity  (sub_1A24630 / 0x1A24640, 400 bytes) -- the
//  kind-5 builder: the 240-byte spline-entity block.
static void WideElementBuildSplineEntity(DWORD value, DWORD *outPair)
{
    EnsureWideElementValidation();
    DWORD marker = g_dword_1DB116C[0];
    DWORD container = g_dword_1DB1184[0];
    DWORD internal[2] = { 0, 0 };
    DWORD wordSlot = value;
    DWORD validationPair[2] = { 0, 0 };

    OwnerListValidate(&g_dword_1DB116C[0], validationPair, &wordSlot);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == container)
    {
        DWORD block = (DWORD)LHAlloc(240);
        if (block != 0)
            SplineEntityBlockInit((DWORD *)block, value);
        RefPairBuildWithDestructor(block, internal, kRefDestructor_SplineEntity);
        WideElementPublishAndStore(internal, outPair);
    }
    else
    {
        outPair[0] = 0;
        outPair[1] = 0;
    }

    BlockRefRelease(internal);                                    // sub_52EA90
}

//  WideElementBuildParticleSystem  (sub_190EF60 / 0x190EF70, 226 bytes) -- the
//  kind-6 builder: the 192-byte particle-system block.  The odd one out -- it
//  publishes the internal pair directly (no temp copy, no extra reference) and
//  releases the internal pair through sub_51D4C0.
static void WideElementBuildParticleSystem(DWORD value, DWORD *outPair)
{
    EnsureWideElementValidation();
    DWORD marker = g_dword_1DB116C[0];
    DWORD container = g_dword_1DB1184[0];
    DWORD internal[2] = { 0, 0 };
    DWORD wordSlot = value;
    DWORD validationPair[2] = { 0, 0 };

    OwnerListValidate(&g_dword_1DB116C[0], validationPair, &wordSlot);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == container)
    {
        DWORD block = (DWORD)LHAlloc(192);
        if (block != 0)
            ParticleSystemEntityInit((DWORD *)block, value);      // sub_190EA50 (no vftable override)
        RefPairBuildWithDestructor(block, internal, kRefDestructor_ParticleSys);

        WideLoadElementPublish(internal);                         // sub_1912B10 (direct)
        outPair[0] = internal[0];
        outPair[1] = internal[1];
        if (outPair[1] != 0)
            InterlockedIncrement((volatile LONG *)outPair[1]);
    }
    else
    {
        outPair[0] = 0;
        outPair[1] = 0;
    }

    BlockRefRelease(internal);                                    // sub_51D4D0
}

//  WideElementBuildPointLight  (sub_1903CE0 / 0x1903CF0, 293 bytes) -- the
//  kind-7 builder: the 208-byte point-light block.
static void WideElementBuildPointLight(DWORD value, DWORD *outPair)
{
    EnsureWideElementValidation();
    DWORD marker = g_dword_1DB116C[0];
    DWORD container = g_dword_1DB1184[0];
    DWORD internal[2] = { 0, 0 };
    DWORD wordSlot = value;
    DWORD validationPair[2] = { 0, 0 };

    OwnerListValidate(&g_dword_1DB116C[0], validationPair, &wordSlot);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == container)
    {
        DWORD block = (DWORD)LHAlloc(208);
        if (block != 0)
            PointLightEntityBlockInit((DWORD *)block, value);
        RefPairBuildWithDestructor(block, internal, kRefDestructor_PointLight);
        WideElementPublishAndStore(internal, outPair);
    }
    else
    {
        outPair[0] = 0;
        outPair[1] = 0;
    }

    BlockRefRelease(internal);                                    // sub_52EB20
}

//  WideElementBuildSpotLight  (sub_19031A0 / 0x19031B0, 255 bytes) -- the
//  kind-8 builder: the 208-byte spot-light block.
static void WideElementBuildSpotLight(DWORD value, DWORD *outPair)
{
    EnsureWideElementValidation();
    DWORD marker = g_dword_1DB116C[0];
    DWORD container = g_dword_1DB1184[0];
    DWORD internal[2] = { 0, 0 };
    DWORD wordSlot = value;
    DWORD validationPair[2] = { 0, 0 };

    OwnerListValidate(&g_dword_1DB116C[0], validationPair, &wordSlot);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == container)
    {
        DWORD block = (DWORD)LHAlloc(208);
        if (block != 0)
            SpotLightEntityBlockInit((DWORD *)block, value);
        RefPairBuildWithDestructor(block, internal, kRefDestructor_SpotLight);
        WideElementPublishAndStore(internal, outPair);
    }
    else
    {
        outPair[0] = 0;
        outPair[1] = 0;
    }

    BlockRefRelease(internal);                                    // sub_52EBA0
}

//  WideElementBuildSplineEmitter  (sub_1A254D0 / 0x1A254E0, 255 bytes) -- the
//  kind-9 builder: the 304-byte spline-particle-emitter block.
static void WideElementBuildSplineEmitter(DWORD value, DWORD *outPair)
{
    EnsureWideElementValidation();
    DWORD marker = g_dword_1DB116C[0];
    DWORD container = g_dword_1DB1184[0];
    DWORD internal[2] = { 0, 0 };
    DWORD wordSlot = value;
    DWORD validationPair[2] = { 0, 0 };

    OwnerListValidate(&g_dword_1DB116C[0], validationPair, &wordSlot);
    if (validationPair[0] == 0 || validationPair[0] != marker)
        F3InvalidParam();

    if (validationPair[1] == container)
    {
        DWORD block = (DWORD)LHAlloc(304);
        if (block != 0)
            SplineParticleEmitterBlockInit((DWORD *)block, value);
        RefPairBuildWithDestructor(block, internal, kRefDestructor_SplineEmitter);
        WideElementPublishAndStore(internal, outPair);
    }
    else
    {
        outPair[0] = 0;
        outPair[1] = 0;
    }

    BlockRefRelease(internal);                                    // sub_52E8D0
}

//  WideLoadElementFactory  (sub_190F9D0, 0x190F9D0 - 0x190FB9B, 460 bytes) --
//  the shared per-element build factory of the wide-load dispatch chain.  The
//  three callers (sub_1912C30 / sub_1912D10 / WideLoadElementDispatch4 at
//  0x1912E10) all feed it the three words of the triple-consume
//  (WideLoadElementTripleConsume / sub_190E200): word 0 = the kind (the
//  primary switch), word 2 = the emitter sub-kind (the secondary switch, read
//  only for kind 0) and word 1 = the payload word.  It zero-initialises the
//  out pair, dispatches the per-kind builder and returns the out pair.
//
//  Calling convention: __usercall + retn -- ECX = the kind, EDX = the emitter
//  sub-kind, the payload word as the single stack argument, EDI = the 2-DWORD
//  out pair; EAX (the result) is the out pair itself.
//  [NOT byte-identical] placement-dependent (the E8 calls to the eleven
//  per-kind builders + the high-VA switch jump tables).
static DWORD *WideLoadElementFactory(int kind, int subKind, DWORD value, DWORD *outPair)
{
    outPair[0] = 0;                                               // the built block (a1[0])
    outPair[1] = 0;                                               // the lpAddend (a1[1])

    switch (kind)
    {
    case 0:                                                       // the emitter family -- the secondary switch
        switch (subKind)
        {
        case 0: WideElementBuildPointEmitter(value, outPair); break;
        case 1: WideElementBuildSphereEmitter(value, outPair); break;
        case 2: WideElementBuildDiscEmitter(value, outPair); break;
        case 3: WideElementBuildMeshEmitter(value, outPair); break;
        default: break;                                           // subKind > 3 -> the empty default path
        }
        break;
    case 3:  WideElementBuildOrbitalEntity(value, outPair); break;
    case 4:  WideElementBuildParticleAttractor(value, outPair); break;
    case 5:  WideElementBuildSplineEntity(value, outPair); break;
    case 6:  WideElementBuildParticleSystem(value, outPair); break;
    case 7:  WideElementBuildPointLight(value, outPair); break;
    case 8:  WideElementBuildSpotLight(value, outPair); break;
    case 9:  WideElementBuildSplineEmitter(value, outPair); break;
    default: break;                                               // kinds 1, 2 and > 9 -> the empty default path
    }

    return outPair;
}

//  WideLoadElementDispatch4  (sub_1912E10, 0x1912E10 - 0x1912F63)  -- the wide-
//  load dispatch-chain element consumer/dispatcher over the 40-byte
//  NFile::CFileDataInputStream object (the fourth element-dispatcher sibling of
//  WideLoadElementDispatch / WideLoadElementDispatch2 / WideLoadElementDispatch3,
//  with its own owner-list container 0x1DB1184, its own triple-consume helper
//  (WideLoadElementTripleConsume / sub_190E200) and the shared per-element
//  build factory (WideLoadElementFactory / sub_190F9D0) and the +0x1C vtable
//  slot): the owner-list cleanup pass
//  (the OwnerListDestroy destroyer), the self-referencing container re-arm
//  (0x1DB1184 +4/+0/+8 -> &container, the flag at 0x1DB1188 = 0), the 4-byte
//  element consumption (the +0x14 count / +0x0C data pointer / +0x04 counter
//  window, with a StreamBufferRead refill when the window holds fewer than 4
//  bytes; the first consumed word is discarded and the second word drives the
//  loop counter), the byte-swapped word on the +0x18 flag (a full bswap), and
//  the per-element build-and-dispatch loop (the WideLoadElementTripleConsume
//  triple-consume + the WideLoadElementFactory build -- implemented over the
//  eleven per-kind builder chain, so the kind's block is LHAlloc'd and the
//  12-byte lpAddend is built and published; the vtable slot +0x1C dispatch at
//  (this, 1, 1) runs on the built block) + the lpAddend refcount release:
//  InterlockedDecrement, the destructor call and the heap-table free on zero).
//  The original is __thiscall + retn with the __security_cookie prologue
//  (this in ECX, result in EAX).
//  [NOT byte-identical] placement-dependent (the E8 calls to OwnerListDestroy /
//  StreamBufferRead / WideLoadElementTripleConsume / WideLoadElementFactory +
//  the InterlockedDecrement IAT slot + the high-VA globals g_dword_1DB1184 /
//  g_dword_1DB1188).
static LONG WideLoadElementDispatch4(void *this_)
{
    DWORD *o = (DWORD *)this_;

    // --- the owner-list cleanup pass (OwnerListDestroy) ---
    OwnerListDestroy((void *)g_dword_1DB1184[1]);                 // the head node (the +4 slot)

    // --- re-arm the self-referencing container + clear the flag ---
    g_dword_1DB1184[1] = (DWORD)g_dword_1DB1184;                   // +4 = &container
    g_dword_1DB1188 = 0;                                          // the flag (dword_1DB1188) = 0
    g_dword_1DB1184[0] = (DWORD)g_dword_1DB1184;                  // +0 = &container
    g_dword_1DB1184[2] = (DWORD)g_dword_1DB1184;                  // +8 = &container

    // --- the first consume (the +0x14 counter window) ---
    int v2 = (int)o[5];                                           // +0x14: the remaining count
    if (v2 < 4)
    {
        DWORD first = 0;
        (void)StreamBufferRead(o, &first, 4);                     // the window refill (the word is discarded)
    }
    else
    {
        o[3] = (DWORD)((BYTE *)o[3] + 4);                         // +0x0C: data ptr + 4
        o[1] += 4;                                                // +0x04: bump the counter
        o[5] = (DWORD)(v2 - 4);                                   // +0x14: shrink the count
    }

    // --- the second consume (the driving word) ---
    int v3 = (int)o[5];                                           // +0x14: the remaining count
    DWORD rawWord = 0;
    if (v3 < 4)
    {
        (void)StreamBufferRead(o, &rawWord, 4);                   // the window refill
    }
    else
    {
        rawWord = *(DWORD *)o[3];                                 // +0x0C: the first word
        o[1] += 4;                                                // +0x04: bump the counter
        o[3] = (DWORD)((BYTE *)o[3] + 4);                         // +0x0C: advance the data pointer
        o[5] = (DWORD)(v3 - 4);                                   // +0x14: shrink the count
    }

    // --- the flag-swizzle (byte-swap the word on the +0x18 flag) ---
    DWORD result = rawWord;
    if (*(BYTE *)((BYTE *)o + 24) != 0)                            // the +0x18 flag
    {
        BYTE e0 = (BYTE)rawWord;
        BYTE e1 = (BYTE)(rawWord >> 8);
        BYTE e2 = (BYTE)(rawWord >> 16);
        BYTE e3 = (BYTE)(rawWord >> 24);
        result = (DWORD)e3 | ((DWORD)e2 << 8) | ((DWORD)e1 << 16) | ((DWORD)e0 << 24);
    }

    if (result > 0)
    {
        for (int i = (int)result; i != 0; --i)
        {
            // --- the triple-consume (sub_190E200) ---
            DWORD v12[3];                                         // the three consumed words
            WideLoadElementTripleConsume(o, v12);

            // --- the per-element build (WideLoadElementFactory / sub_190F9D0) ---
            // The three consumed words drive the factory: v12[0] = the kind, the
            // payload word is v12[1] and v12[2] = the emitter sub-kind (read only
            // for kind 0).  The factory LHAlloc's and publishes the kind's block;
            // the vtable slot +0x1C dispatch below runs only when it built one.
            DWORD outPair[2] = { 0, 0 };                          // a1[0] = the block ptr, a1[1] = the lpAddend
            WideLoadElementFactory((int)v12[0], (int)v12[2], v12[1], outPair);

            DWORD lpAddend = outPair[1];                           // a1[1]

            if (lpAddend != 0)
            {
                // --- the vtable dispatch at slot +0x1C (this, 1, 1) ---
                // [remaining stub] -- the factory now builds the kind's block and
                // its 12-byte lpAddend, so the dispatch is reachable whenever the
                // walk lands on the emitter-family validation container; the slot
                // body itself (the built block's vt[7]) is still unmodelled.

                // --- the lpAddend release (the InterlockedDecrement-to-zero ->
                // destructor + heap-table free idiom) ---
                DWORD oldResult = (DWORD)InterlockedDecrement((volatile LONG *)lpAddend);
                if (oldResult == 0)
                {
                    ((void (__cdecl *)(DWORD))*(DWORD *)((BYTE *)lpAddend + 4))(*(DWORD *)((BYTE *)lpAddend + 8));
                    LHFree((void *)lpAddend);
                }
                result = oldResult;
            }
        }
    }

    return (LONG)result;
}


// sub_1912350 (0x1912350 - 0x191234F)  [remaining stub] -- the per-element
// build + dispatch: builds the block (sub_1A174F0, the owner-list chain
// sub_548EC0) and dispatches the built block's vtable slot +0x18 with (this,
// 1, 1, the swapped word 1).  Out of scope -- its deep chain (sub_1A170D0 /
// sub_1912230 / sub_1A174F0 / sub_51AE50 / sub_518760) is not modeled in this
// build, so the built block and the lpAddend both stay null and the vtable
// dispatch is unreachable.
static void sub_1912350(DWORD *outBlock, DWORD word, DWORD *lpAddend)
{
    (void)word;
    *outBlock = 0;                                                 // the built block (a1[0])
    *lpAddend = 0;                                                 // the lpAddend (a1[1])
}


//  WideLoadElementDispatch3  (0x19124C0 - 0x191262D)  -- the wide-load
//  dispatch-chain element consumer/dispatcher over the 40-byte
//  NFile::CFileDataInputStream object (the third element-dispatcher sibling of
//  WideLoadElementDispatch / WideLoadElementDispatch2, with its own owner-list
//  container 0x1DB11A8, its own consume/build helper (sub_1912350) and the
//  +0x18 vtable slot): the owner-list cleanup pass (the OwnerListDestroy
//  destroyer), the self-referencing container re-arm (0x1DB11A8 +4/+0/+8 ->
//  &container, the flag at 0x1DB11AC = 0), the 4-byte element consumption
//  (the +0x14 count / +0x0C data pointer / +0x04 counter window, with a
//  StreamBufferRead refill when the window holds fewer than 4 bytes; the first
//  consumed word is swapped on the +0x18 flag and the second word drives the
//  loop counter), the byte-swapped word on the +0x18 flag (a full bswap), and
//  the per-element build-and-dispatch loop (the sub_1912350 build -- [remaining
//  stub; its deep chain sub_1A170D0 / sub_1912230 / sub_1A174F0 / sub_51AE50 /
//  sub_518760 is not modeled, so the built block and the lpAddend both stay
//  null and the vtable slot +0x18 dispatch at (this, 1, 1, a3=swapped word 1)
//  is unreachable) + the lpAddend refcount release: InterlockedDecrement, the
//  destructor call and the heap-table free on zero).  The original is
//  __usercall with the __security_cookie prologue (this in ESI, result in EAX).
//  [NOT byte-identical] placement-dependent (the E8 calls to OwnerListDestroy /
//  StreamBufferRead / sub_1912350 + the InterlockedDecrement IAT slot + the
//  high-VA globals g_dword_1DB11A8).
static LONG WideLoadElementDispatch3(void *this_)
{
    DWORD *o = (DWORD *)this_;

    // --- the owner-list cleanup pass (OwnerListDestroy) ---
    OwnerListDestroy((void *)g_dword_1DB11A8[1]);                   // the head node (the +4 slot)

    // --- re-arm the self-referencing container + clear the wide-load flag ---
    g_dword_1DB11A8[1] = (DWORD)g_dword_1DB11A8;                    // +4 = &container
    g_dword_1DB11A8[1] = 0;                                         // the flag (dword_1DB11AC) = 0
    g_dword_1DB11A8[0] = (DWORD)g_dword_1DB11A8;                    // +0 = &container
    g_dword_1DB11A8[2] = (DWORD)g_dword_1DB11A8;                    // +8 = &container

    // --- the first consume (the +0x14 counter window) ---
    int v1 = (int)o[5];                                            // +0x14: the remaining count
    DWORD word1 = 0;
    if (v1 < 4)
    {
        (void)StreamBufferRead(o, &word1, 4);                       // the window refill
    }
    else
    {
        word1 = *(DWORD *)o[3];                                    // +0x0C: the first word
        o[3] = (DWORD)((BYTE *)o[3] + 4);                           // +0x0C: data ptr + 4
        o[1] += 4;                                                  // +0x04: bump the counter
        o[5] = (DWORD)(v1 - 4);                                     // +0x14: shrink the count
    }

    DWORD word1Swapped = word1;
    if (*(BYTE *)((BYTE *)o + 24) != 0)                            // the +0x18 flag
    {
        BYTE e0 = (BYTE)word1;
        BYTE e1 = (BYTE)(word1 >> 8);
        BYTE e2 = (BYTE)(word1 >> 16);
        BYTE e3 = (BYTE)(word1 >> 24);
        word1Swapped = (DWORD)e3 | ((DWORD)e2 << 8) | ((DWORD)e1 << 16) | ((DWORD)e0 << 24);
    }

    // --- the second consume (the driving word) ---
    int v6 = (int)o[5];
    DWORD word2 = 0;
    if (v6 < 4)
    {
        (void)StreamBufferRead(o, &word2, 4);                       // the window refill
    }
    else
    {
        word2 = *(DWORD *)o[3];                                    // +0x0C: the first word
        o[3] = (DWORD)((BYTE *)o[3] + 4);                           // +0x0C: data ptr + 4
        o[1] += 4;                                                  // +0x04: bump the counter
        o[5] = (DWORD)(v6 - 4);                                     // +0x14: shrink the count
    }

    DWORD result = word2;
    if (*(BYTE *)((BYTE *)o + 24) != 0)                            // the +0x18 flag
    {
        BYTE e0 = (BYTE)word2;
        BYTE e1 = (BYTE)(word2 >> 8);
        BYTE e2 = (BYTE)(word2 >> 16);
        BYTE e3 = (BYTE)(word2 >> 24);
        result = (DWORD)e3 | ((DWORD)e2 << 8) | ((DWORD)e1 << 16) | ((DWORD)e0 << 24);
    }

    if (result > 0)
    {
        for (int i = (int)result; i != 0; --i)
        {
            // --- the per-element build (sub_1912350) ---
            // In this build the build chain is [remaining stub]: the built block
            // and the lpAddend both stay null, so the vtable dispatch inside
            // sub_1912350 and the lpAddend release below are unreachable.
            DWORD outBlock = 0;                                    // a1[0] (built block)
            DWORD lpAddend = 0;                                    // a1[1]
            sub_1912350(&outBlock, word1Swapped, &lpAddend);       // [remaining stub]

            if (lpAddend != 0)
            {
                // --- the lpAddend release (the InterlockedDecrement-to-zero ->
                // destructor + heap-table free idiom) ---
                DWORD oldResult = (DWORD)InterlockedDecrement((volatile LONG *)lpAddend);
                if (oldResult == 0)
                {
                    ((void (__cdecl *)(DWORD))*(DWORD *)((BYTE *)lpAddend + 4))(*(DWORD *)((BYTE *)lpAddend + 8));
                    LHFree((void *)lpAddend);
                }
            }

            result = 0;
            outBlock = 0;                                          // v15 = 0 (the out slot)
            lpAddend = 0;
        }
    }

    return (LONG)result;
}




//  OwnerListDestroy  (0x5493E0 - 0x549452)  -- the owner-list destroyer
//  [NOT byte-identical] placement-dependent (the relative E8 call to the
//  recursive OwnerListDestroy + the InterlockedDecrement IAT slot) and refs
//  the heap table (dword_2075B24) at its original high VA (the counted-block
//  and node frees go through its +16 slot, i.e. LHFree).
//
//  void OwnerListDestroy(void *head)
//
//  Original: __stdcall (one stack arg, retn 4; ecx propagated to the
//  recursion is dead -- never read inside the body). Destroys the node list at
//  `head` and its +8-linked children (the owner-list chain of the wide-load
//  dispatchers): walks the head node and its +0 next chain; each non-sentinel
//  node (the flag byte at +0x19 must be 0) recurses into its +8 child,
//  captures the counted block at +0x14, advances to the next node (+0), and on
//  zero refcount calls the block's release handler (+4) with the arg at +8 and
//  frees the block through the heap table (+16); clears +0x10 and +0x14, then
//  frees the node itself through the heap table; stops (without freeing) at the
//  sentinel (flag byte at +0x19 set).
//
//  Defensive deviation: the original reads the sentinel byte unconditionally
//  (a NULL head would fault).  This build passes a NULL head before the
//  wide-load container model is implemented (the +4 container slot starts at
//  0), so a NULL head is a no-op here rather than an access violation.
static void OwnerListDestroy(void *head)
{
    if (head == 0)
        return;
    int *v1 = (int *)head;
    int *i = v1;
    while (*(BYTE *)((BYTE *)i + 25) == 0)
    {
        OwnerListDestroy((void *)i[2]);                                 // the +8 child
        int *next = (int *)*i;                                          // the +0 next node
        if (v1[5] != 0 && InterlockedDecrement((volatile LONG *)v1[5]) == 0)
        {
            void **b = (void **)v1[5];
            ((void (*)(DWORD))b[1])((DWORD)b[2]);                       // release handler (+4), arg (+8)
            LHFree((void *)v1[5]);                                      // free the counted block
        }
        v1[4] = 0;                                                      // +0x10
        v1[5] = 0;                                                      // +0x14
        LHFree((void *)v1);                                             // free the node
        v1 = next;
        i = next;
    }
}


//  WideLoadStreamWork  -- the work path of WideLoadStream (the part reached
//  when the freshly-built block still equals the stored one): the 4-byte
//  element consumption (the +0x14 count / +0x0C data pointer / +0x04 counter),
//  the +0x18 flag byte-swap, the dword_1DB1114 publish, the five-dispatch
//  chain, the owner-list cleanup, and the freshly-built block's refcount drop.
static void WideLoadStreamWork(DWORD *o, F3SharedBuffer *v3)
{
    // the wide-load validation container construction (sub_1A57DA0 -- the original
    // runs this at process startup; here the wide-load work path re-asserts it
    // before the dispatch chain runs).
    InitWideLoadValidation();

    DWORD v4 = o[5];                                             // +0x14: the 4-byte element count
    DWORD element;
    if (v4 < 4)
    {
        element = 0;
        StreamBufferRead(o, &element, 4);                             // StreamBufferRead (0x1891540)
    }
    else
    {
        element = *(DWORD *)o[3];                                // +0x0C: the first element (a 4-byte word)
        o[1] += 4;                                               // +0x04: the element counter
        o[3] = (DWORD)((BYTE *)o[3] + 4);                        // +0x0C: the data pointer + 4
        o[5] = v4 - 4;                                           // +0x14: the count
    }

    LONG v8 = (LONG)element;
    if (*(BYTE *)((BYTE *)o + 24) != 0)
    {
        BYTE e0 = (BYTE)element;
        BYTE e1 = (BYTE)(element >> 8);
        BYTE e2 = (BYTE)(element >> 16);
        BYTE e3 = (BYTE)(element >> 24);
        v8 = (LONG)(e3 | (e2 << 8) | (e1 << 16) | ((DWORD)e0 << 24));
    }
    g_dword_1DB1114 = (DWORD)v8;

    ReadMarkerFloat(o);                                          // ReadMarkerFloat
    WideLoadElementDispatch(o);                                  // WideLoadElementDispatch
    WideLoadElementDispatch2(o);                                 // WideLoadElementDispatch2
    WideLoadElementDispatch4(o);                                // WideLoadElementDispatch4
    WideLoadElementDispatch3(o);                                   // WideLoadElementDispatch3

    OwnerListDestroy((void *)g_dword_1DB113C[1]);                // the owner-list cleanup pass
    g_dword_1DB113C[1] = (DWORD)g_dword_1DB113C;                 // +4 = &container
    g_dword_1DB1140 = 0;
    g_dword_1DB113C[0] = (DWORD)g_dword_1DB113C;                 // +0 = &container
    g_dword_1DB113C[2] = (DWORD)g_dword_1DB113C;                 // +8 = &container

    if (v3 != 0 && InterlockedDecrement((volatile LONG *)((BYTE *)v3 + 12)) <= 0)
        SharedBufferFree(v3);
}


//  WideLoadStream  (0x1922280 - 0x19223F2)  -- the wide-load step over the
//  40-byte NFile::CFileDataInputStream object (the dword_20FC310 state read
//  + the BuildWideLoadBlock block build + SharedBufferBlocksEqual + the 4-byte
//  element consumption (StreamBufferRead) + the byte-swap on the +0x18 flag + the
//  five sub-dispatch chain (ReadMarkerFloat / WideLoadElementDispatch / WideLoadElementDispatch2 / WideLoadElementDispatch4 /
//  WideLoadElementDispatch3) + the OwnerListDestroy owner-list cleanup over dword_1DB113C + the
//  freshly-built block's refcount drop).  The original is __thiscall + retn 0
//  (this in ECX, no stack args, result in EAX) and uses the __security_cookie
//  prologue.  The deep dispatch chain is [remaining stub]s in this build, so
//  the function reduces to: read the wide-load state, build the block (stub
//  -> null), take the null-return path (or, when the freshly-built block still
//  equals the stored one, the field-consuming path with a dormant swizzle),
//  and drop the live-slot counter.  [NOT byte-identical] placement-dependent
//  (the E8 calls to BuildWideLoadBlock / StreamBufferRead / the dispatch chain / OwnerListDestroy
//  + the InterlockedDecrement IAT slot + the high-VA globals).
extern LONG WideLoadStream(void *this_)
{
    DWORD *o = (DWORD *)this_;
    LONG v2 = (g_dword_20FC310 != 0) ? (LONG)*(DWORD *)((BYTE *)g_dword_20FC310 + 4) : 0;
    F3SharedBuffer *v9 = 0;
    BuildWideLoadBlock(&v9, v2);                                 // 0x1893EB0
    F3SharedBuffer *v3 = v9;                                     // the built block (for the refcount drop)
    g_dword_1DB1114 = 0;
    if ((F3SharedBuffer *)v9 != g_dword_20FC310)
    {
        if (v9 == 0)
            return InterlockedDecrement(&g_Addend);
        if (g_dword_20FC310 != 0 && BlocksEqual(v9, g_dword_20FC310))
        {
            WideLoadStreamWork(o, v3);                          // the 4-byte consume + dispatch chain
        }
        else
        {
            if (InterlockedDecrement((volatile LONG *)((BYTE *)v3 + 12)) <= 0)
                SharedBufferFree(v3);
        }
        return InterlockedDecrement(&g_Addend);
    }

    WideLoadStreamWork(o, v3);                                   // v9 == stored: the work path directly
    return InterlockedDecrement(&g_Addend);
}



//  FileDataInputStreamDtor  (0x18917A0 - 0x1891801)  -- the NFile::CFileDataInputStream
//  finalize / destructor step.
//  [NOT byte-identical] placement-independent, but refs the heap-table pointer
//  global (0x02075B24) at the original high VA not present in this build.
//
//  int FileDataInputStreamDtor(void *obj)
//
//  Frees the 0x8000-byte read buffer (+0x20) through the heap-table free slot
//  (the +0x24 size word rides along and is nulled too), then -- when the
//  legacy-file object at +0x1C answers non-zero from its vtable slot 10
//  (offset 0x28) -- reads the stream's vtable slot 2 (offset 8, thiscall on
//  the stream) and hands the result to the legacy-file object's vtable slot 5
//  (offset 0x14, thiscall with one stack arg).  Nulls +0x1C / +0x04 / +0x08 /
//  +0x0C / +0x10 / +0x14 and returns the result.  The original body (97 bytes,
//  56 8B F1 ... C3):
//      push esi; mov esi, ecx
//      mov eax, [esi+20h]
//      push edi; xor edi, edi
//      cmp eax, edi
//      jz short loc_18917C1
//      push eax
//      mov eax, dword_2075B24
//      mov ecx, [eax+10h]
//      call ecx           ; the heap-table free slot (+16), with +0x20 as the arg
//      add esp, 4
//      mov [esi+20h], edi
//      mov [esi+24h], edi
//  loc_18917C1:
//      mov ecx, [esi+1Ch]
//      cmp ecx, edi
//      jz short loc_18917EC
//      mov edx, [ecx]         ; legacy-file vftable
//      mov eax, [edx+28h]     ; vt slot 10 (offset 0x28)
//      call eax               ; thiscall: the legacy-file object as `this`
//      test al, al
//      jz short loc_18917EC
//      mov ecx, [esi+1Ch]
//      mov edx, [esi]         ; the stream's vftable
//      mov eax, [edx+8]       ; vt slot 2 (offset 8)
//      push ebx
//      mov ebx, [ecx]         ; the legacy-file vftable
//      mov ecx, esi           ; the stream object as `this`
//      call eax               ; result = vt[2](stream)
//      mov ecx, [esi+1Ch]
//      mov edx, [ebx+14h]     ; vt slot 5 (offset 0x14)
//      push eax               ; the vt[2] result as the stack arg
//      call edx               ; result = vt[5](legacyFile, vt[2](stream))
//      pop ebx
//  loc_18917EC:
//      mov [esi+1Ch], edi
//      mov [esi+4], edi
//      mov [esi+8], edi
//      mov [esi+10h], edi
//      mov [esi+14h], edi
//      mov [esi+0Ch], edi
//      pop edi
//      pop esi
//      retn
//
//  Note: the original returns the free-slot call's int result when the +0x1C
//  branch is skipped (or never reached); the project's heap-table model (the
//  common/ module) is a void free slot, so that return path yields 0.  The
//  second branch's dispatches are reproduced exactly (vtables, slot order,
//  this/stack args, eax as `result`).
// ============================================================
extern int FileDataInputStreamDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    int result = 0;

    int buffer = o[8];                 // +0x20
    if (buffer != 0)
    {
        LHFree((void *)buffer);        // the heap-table free slot (+16)
        o[8] = 0;                      // +0x20
        o[9] = 0;                      // +0x24
    }

    void *legacyFile = (void *)o[7];    // +0x1C
    if (legacyFile != 0)
    {
        int v10 = (int)((int (WINAPI *)(void *))F3_VT(legacyFile)[10])(legacyFile);
        if ((BYTE)v10 != 0)
        {
            int v5 = (int)((int (WINAPI *)(void *))F3_VT(obj)[2])(obj);
            // thiscall like the original (crash #26 family): CLegacyMemoryFileSetCounter
            // is the byte-identical thiscall + `retn 4` form (the file in ECX, one
            // stack arg), so the stdcall cast fed it the vtable as `this` and a
            // second argument it never cleaned -- path D of this dtor is latent in
            // this build (the inner handle is null so vt[10] returns 0), but the
            // dispatch matches the original now.
            result = (int)((int (__thiscall *)(void *, int))F3_VT(legacyFile)[5])(legacyFile, v5);
        }
        else
        {
            result = v10;
        }
    }

    o[1] = 0;                          // +0x04
    o[2] = 0;                          // +0x08
    o[3] = 0;                          // +0x0C
    o[4] = 0;                          // +0x10
    o[5] = 0;                          // +0x14
    o[7] = 0;                          // +0x1C
    return result;
}
