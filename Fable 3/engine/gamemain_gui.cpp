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
static BYTE  g_byte_1C9B959 = 0;     // 0x1C9B959 -- the shared pause-debug byte read by PauseDebugRecvGate (0x6AD1E0) and sub_6AC9C0 [remaining stub]
static DWORD g_dword_1DC257C = (DWORD)-1;  // 0x1DC257C -- the +0x130 time-packet arg ([remaining stub] unknown original value)
static DWORD g_dword_1DC2578 = (DWORD)-1;  // 0x1DC2578 -- the +0x130 time-packet arg ([remaining stub] unknown original value)
static double g_dbl_1C9D838 = 15.0;        // 0x1C9D838 -- the +0x130 engine-time delta (the raw double stored at 0x1C9D838)
static DWORD g_unk_1DC2580 = (DWORD)-1;    // 0x1DC2580 -- the +0x130 packet slot ([remaining stub] unknown original value)
static int   g_unk_1DD35D4 = 0;      // 0x1DD35D4 -- the +0x14 release-block out-slot ([remaining stub] unknown original value)
static float g_f32_1AE4618 = 1.0f;    // 0x1AE4618 -- the CGuiGateCheck float threshold (dword_1AE4618)
static BYTE  g_byte_1DD2D94 = 0xFF;   // 0x1DD2D94 -- the CGuiGateCheck byte constant (unk_1DD2D94, dword low byte)
static BYTE  g_byte_1DD2D95 = 0xFF;   // 0x1DD2D95 -- the CGuiGateCheck byte constant (unk_1DD2D95, dword high byte)
static BYTE  g_byte_1DD2D96 = 0xFF;   // 0x1DD2D96 -- the CGuiGateCheck byte constant (byte_1DD2D96)
static BYTE  g_byte_1DD2D97 = 0xFF;   // 0x1DD2D97 -- the CGuiGateCheck byte constant (byte_1DD2D97)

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

//  The two deep-chain release helpers that are now implemented.  sub_6AE200
//  (the +0x40 slot's inner release dispatch -- [remaining stub]) is the one
//  deep leaf they still call.

//  sub_6AE200 -- the inner handle release dispatch ([remaining stub]).
static DWORD sub_6AE200_stub(DWORD obj)
{
    (void)obj;
    return 0;
}

//  CGuiMaybeReleaseHandle  (0xD9AFA0 - 0xD9AFAD)  -- the guarded handle
//  release for the +0x40 slot (sub_D9AFA0): reads the +3 slot handle, and
//  when it is not already -1 (the double-free guard), keeps the original
//  value, runs the inner release dispatch (sub_6AE200 -- [remaining stub]),
//  then publishes -1 back into the +3 slot.  Returns the pre-dispatch handle.
//  [NOT byte-identical] placement-dependent (the GetCGuiThisObject /
//  sub_6AE200 calls + the slot arithmetic).
static DWORD CGuiMaybeReleaseHandle(DWORD obj)
{
    int result = *(DWORD *)(obj + 0x0C);
    if (result != -1)
    {
        int v3 = *(DWORD *)(obj + 0x0C);
        (void)GetCGuiThisObject();
        result = sub_6AE200_stub(v3);   // sub_6AE200 [remaining stub]
        *(DWORD *)(obj + 0x0C) = -1;
    }
    return (DWORD)result;
}

//  sub_71C3F0 / sub_71C520 -- the startup-gate chain behind CGuiMaybeCoreValue
//  (both [remaining stubs]).
static int sub_71C3F0_stub(void)
{
    return 0;
}

//  sub_71C3F0_stub's callee (the startup-gate value read -- [remaining stub]).
static DWORD sub_71C520_stub(DWORD obj)
{
    (void)obj;
    return 0;
}

//  CGuiMaybeCoreValue  (0x659320 - 0x659339)  -- the VM-core gate value
//  (sub_659320): when the VM is live (VMStateByte() != 0), reads the +0x1C
//  slot of the VM core's +0x0C sub-object, then the DWORD at (+4) of the
//  returned pointer, then the DWORD at (that + 256).  Otherwise, when the
//  startup component gate is open, runs sub_71C3F0 / sub_71C520 over the
//  gate chain (both [remaining stub]).  Returns 0 when the gate is closed.
//  [NOT byte-identical] placement-dependent (the KoreGetVMCore /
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
    {
        int v2 = sub_71C3F0_stub();       // sub_71C3F0 [remaining stub]
        return (int)sub_71C520_stub(v2);  // sub_71C520 [remaining stub]
    }
    return 0;
}

//  The remaining deep-chain release helpers (sub_D73BC0 / sub_84AD90 /
//  sub_6B6190 / sub_D9B560 / sub_D9DA50 / sub_84A390 / sub_D701B0 / sub_6ACBE0 /
//  sub_84A4C0 / sub_18FB200 / sub_D6FD80 / sub_D2F740 / sub_BB1420 / sub_BBD6E0 /
//  sub_7D5330 / sub_7D5650 / nullsub_3625 / nullsub_3626 -- all
//  [remaining stubs]; the bodies are dozens of unimplemented helpers.  The
//  outer call shapes are preserved; the bodies are no-ops.
static DWORD CGuiMaybeReleaseAny(DWORD obj)
{
    (void)obj;
    return 0;
}

//  sub_19D0C00 -- the a2>0 path's usercall (edi = the slot index, a2 on the
//  stack).  [remaining stub] the deep chain (sub_19C0020 / dword_20B6BB8 /
//  sub_19C0350) is not implemented in this build, so this is a documented
//  no-op.
static DWORD sub_19D0C00_stub(DWORD a1, int a2)
{
    (void)a1; (void)a2;
    return 0;
}

//  CGuiMaybeReleaseStep  (sub_19E2430, 0x19E2430 - 0x19E248B) -- the release step for the +0xE4
//  container walk.  cdecl DWORD (int a1, int a2).  When a2 > 0 the usercall
//  sub_19D0C00 runs (the slot index in edi, a2 on the stack) -- [remaining
//  stub].  Otherwise: WorkerWaitAndFlush() (the wait/flush step, the 0x20B68B0
//  critical section), then the 4-slot dword_20B685C walk (a1 in [0, count),
//  the slot non-null, and the element non-null), the vtable[0] thiscall
//  dispatch (this = the slot element, arg 1), and WorkerCommit() (the commit).
//  [NOT byte-identical] placement-dependent (the relative E8 calls to
//  WorkerWaitAndFlush / WorkerCommit + the high-VA globals).
static DWORD CGuiMaybeReleaseStep(DWORD obj, int a2)
{
    if (a2 > 0)
        return sub_19D0C00_stub(obj, a2);   // the a2>0 path -- [remaining stub]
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
//  & 1).  Returns the this object.
static void *CGuiRelease(void *obj, int freeIt)
{
    CGuiTeardown(obj);
    if (freeIt & 1)
        LHFree(obj);
    return obj;
}

//  ================== slot 1: CGuiActivate (sub_6AE100) ==================

//  sub_6AC9C0  (0x6AC9C0 - 0x6ACA44)  -- the full-pause-menu status-packet
//  build reached when the packet's byte[6] is set (the else branch of
//  PauseDebugRecvGate).  Deep chain: sub_9EDBB0 (the CApplicationPacket
//  vftable install over the stack packet), the this+0x10C/this+0x10D field
//  reads, sub_6A8690 (the net-manager packet-manager build -- GetNetManager /
//  CNetManagerGetPacketManager / sub_C0FCD0 / sub_A1A2E0, all [remaining
//  stubs]), and sub_9EDB40 (the CApplicationPacket vftable re-install).
//  [remaining stub] the deep chain is not implemented in this build.
static void sub_6AC9C0_stub(void *obj)
{
    (void)obj;
}

//  PauseDebugRecvGate  (0x6AD1E0 - 0x6AD232)  -- the pause-debug
//  receive-gate body: the this object in ECX (esi), the packet pointer as the
//  single stack arg (a2).  VMStateByte() != 0 runs the KoreGetVMCore VM-core
//  vt[6] thiscall dispatch (*(vtable + 0x18)); if it returns 0 -- or the
//  shared pause-debug byte (byte_1C9B959) is set -- the gate opens and the
//  packet is applied: when the packet's byte[6] is set the full-pause-menu
//  status-packet build runs (sub_6AC9C0 -- [remaining stub]) and 0 is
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
        sub_6AC9C0_stub(obj);   // sub_6AC9C0 [remaining stub]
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

//  sub_6AD7C0  (0x6AD7C0 - 0x6AD887, 203 bytes)  -- the inner pause-debug
//  receive-packet worker behind CGuiPauseDebugRecv2 (sub_6B2770): a stdcall
//  body that builds a 64-byte local record over the a1+4 / a1+8 arguments --
//  the stack-canary pair, the two saved-register words (the caller's buffer /
//  packet+4 / packet+8), the inner {v10} record at +0x10 (the getter-table
//  path: sub_14600B0 init, sub_14600D0, sub_145FE80, the VMStateByte gate +
//  the KoreGetVMCore vt[6] thiscall dispatch, the GetSlotString (sub_1A00C20)
//  hash loop, then sub_18FA0F0 writes the status record / dispatch handle
//  into the caller's 8-byte buffer via the sub_145FD90 tail + the stack-canary
//  check sub_1519C2D) -- and returns the buffer pointer.  [STUB] the deep chain
//  is not implemented in this build (~10 unimplemented callees: sub_14600B0 /
//  sub_14600D0 / sub_145FE80 / sub_674320 / sub_673C50 / sub_18FA0F0 /
//  sub_145FD90 / sub_1519C2D -- sub_1A00C20 GetSlotString is implemented but its
//  operands are out of scope), so this is a documented no-op that zeroes the
//  buffer (v3 = 0 -- the no-dispatch path) and returns the buffer pointer
//  (the original's return value).  The packet manager is 0 in this build, so
//  the handler is never called and only its address is registered.
static int sub_6AD7C0_stub(int *buffer, int a1, int a2)
{
    (void)a1; (void)a2;
    buffer[0] = 0;   // v2 -- the original writes the status record here
    buffer[1] = 0;   // v3 -- the original writes the dispatch handle here (0 = no dispatch)
    return (int)buffer;   // the original returns a1 (the buffer pointer)
}

//  CGuiPauseDebugRecv2  (0x6B2770 - 0x6B27A0, 48 bytes)  -- cdecl
//  int(int a1): the pause-debug receive thunk for the +0x21D-registered
//  packet (0x21D = 541).  Allocates an 8-byte stack buffer (v2 = buffer[0],
//  v3 = buffer[1]), pushes the a1+4 / a1+8 arguments, calls the inner worker
//  (sub_6AD7C0 -- [STUB], the deep chain), then reads the second word (v3):
//  when non-zero it thiscalls vftable[1](v3) (the vftable entry at offset 4,
//  obj in ECX) and returns that result; otherwise it returns the buffer
//  pointer -- the worker's return value.  [NOT byte-identical] the body has
//  the relative E8 call + the 8-byte stack buffer + the thiscall dispatch
//  through the deep sub_6AD7C0 chain ([STUB]).
static int CGuiPauseDebugRecv2(int a1)
{
    int buffer[2];
    int result = sub_6AD7C0_stub(buffer, a1 + 4, a1 + 8);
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

//  sub_6AC8F0  (0x6AC8F0 - 0x6AC9BF, 0xcf bytes)  -- the inner pause-debug
//  receive-packet worker behind CGuiPauseDebugRecv3 (sub_6B0E70): a stdcall
//  body that gates the VM-core work on VMStateByte() -- the KoreGetVMCore
//  VM-core vt[6] thiscall dispatch (v4 = VmCoreSlot1C, SubObjSlot4,
//  sub_6BC790 the packet+8 slot writer), the *(qword *)(a1+0x18) packet-chain
//  path (sub_C1E7C0 wide-string build, AnsiFromWideSlot, the KoreGetVMCore /
//  GetNetManager chain (sub_6A68E0), sub_D56C80, ReleaseSharedSlot), the
//  zero-init (sub_9EDDA0, mov eax,ecx / mov dword ptr [eax],0 / retn) + the
//  sub_9EDDB0 gate (the byte_1C86BD6 / VMStateByte / CoreSlot1C / EntityGate
//  chain) + the second VM-core dispatch, then the sub_9EDE10 result.  The
//  deep chain is not implemented in this build (~9 unimplemented callees:
//  sub_6BC790 / sub_C1E7C0 / sub_6A68E0 / sub_D56C80 / sub_9EDDB0 /
//  sub_9EDE10 / sub_9EDDA0 -- AnsiFromWideSlot and ReleaseSharedSlot are
//  implemented but their operands are out of scope), so this is a documented
//  stub: the VM-not-live path returns VMStateByte()'s result verbatim (0 in
//  this build); the VM-live path returns 0 -- the original's result is
//  unknowable here and not observable (the packet manager is 0, so the
//  handler is never called and only its address is registered).
static int sub_6AC8F0_stub(int a1)
{
    (void)a1;
    int result = VMStateByte();
    if (result != 0)
    {
        //  The deep chain -- [remaining stubs].  Documented deviation: the
        //  original would run the chain and return sub_9EDE10's result;
        //  this build returns 0 (the gate's own result symbol, 0).
        return 0;
    }
    return result;
}

//  CGuiPauseDebugRecv3  (0x6B0E70 - 0x6B0E7F, 15 bytes)  -- cdecl
//  int(int a1, int a2): the pause-debug receive thunk for the +0x1ED-registered
//  packet (0x1ED = 493).  Pushes the first arg (the packet pointer a1), sets
//  ECX = the second arg (a2 -- the original sets it, but the callee chain never
//  reads ECX, so it is documented dead code), and calls the inner worker
//  (sub_6AC8F0 -- [STUB], the deep chain).  Returns the worker's result.
//  [NOT byte-identical] placement-dependent (the relative E8 call + the high-VA
//  VM globals).
static int CGuiPauseDebugRecv3(int a1, int a2)
{
    (void)a2;
    return sub_6AC8F0_stub(a1);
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

//  sub_71C3F0  (0x71C3F0 - 0x71C3F6)  -- returns dword_1DC2868.
static int sub_71C3F0(void)
{
    return (int)g_dword_1DC2868;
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
//  +0x08/+0x0C slot walk.  [NOT byte-identical] placement-dependent; the
//  disassembly is the authoritative source for the exact arithmetic.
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

//  sub_7D67F0  (0x7D67F0 - 0x7D68B0)  -- the pause-debug gate; [remaining stub].
//  The original's body is a ~50-call gate chain (the vt[0x18] core check +
//  the sub-object releases); out of scope here, so this returns 1 (the
//  gate reads as open -- the vt[0x18] != 0 path drives the flag).
static int sub_7D67F0_stub(int a1, int a2, int a3, int a4, int a5, int a6, int a7)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6; (void)a7;
    return 1;
}

//  sub_6ACC40  (0x6ACC40 - 0x6ACD1F)  -- the VM-core-gate helper: when the
//  VM is live, compute the two gate flags (the vt[0x18] core-gate check +
//  the sub_7D67F0 [remaining stub] pair), compare them against
//  [this+0x10C]/[this+0x10D], store them back, and -- when they differ --
//  run the sub_6AC9C0 [remaining stub] chain.  Faithful outer structure;
//  the sub_7D67F0/sub_6AC9C0 bodies are the documented [remaining stubs].
static int sub_6ACC40(char *this_, int a2)
{
    int result = VMStateByte();
    if (result == 0)
        return result;
    int core = KoreGetVMCore();
    char v5 = (int)(*(unsigned __int8 (__thiscall **)(int))(*(DWORD *)core + 0x18))(core) != 0;
    if (v5 == 0)
    {
        v5 = (sub_7D67F0_stub(1, 0, 0, 0, 0, 1, 0) == 0 &&
              sub_7D67F0_stub(2, 0, 0, 0, 0, 1, 0) == 0) ? 1 : 0;
    }
    core = KoreGetVMCore();
    char v7 = (int)(*(unsigned __int8 (__thiscall **)(int))(*(DWORD *)core + 0x18))(core) != 0;
    if (v7 == 0)
    {
        v7 = (sub_7D67F0_stub(1, 1, 0, 0, 0, 1, 0) == 0 &&
              sub_7D67F0_stub(2, 1, 0, 0, 0, 1, 0) == 0) ? 1 : 0;
    }
    result = (v5 != (char)this_[0x10C] || v7 != (char)this_[0x10D] || a2 != 0) ? 1 : 0;
    this_[0x10C] = (BYTE)v5;
    this_[0x10D] = (BYTE)v7;
    if (result != 0)
        sub_6AC9C0_stub((void *)this_);
    return result;
}

//  sub_6ACF00  (0x6ACF00 - 0x6ACF9D)  -- the +0x118-teardown chain; [remaining
//  stub]: sub_D87380 / sub_C14180 / sub_C28C00 / sub_C7BDA0 / sub_849D10 /
//  sub_D827F0 / sub_D82AC0 / sub_D82670 are all unimplemented.
static int sub_6ACF00_stub(void *obj)
{
    (void)obj;
    return 0;
}

//  sub_BBD6E0  (0xBBD6E0 - 0xBBD6F5)  -- the pause-debug object gate; [remaining
//  stub]: the body (sub_DA5D90 + sub_DA5D50) is unimplemented, so this returns
//  1 (the gate reads as "pause-debug is live" -- the +0x120 release block is
//  skipped).  Faithful call shape; the body is a documented no-op.
static int sub_BBD6E0_stub(void *obj)
{
    (void)obj;
    return 1;
}

//  sub_7D40C0  (0x7D40C0 - 0x7D40F8)  -- the +0x130 time-packet build; [remaining
//  stub]: unknown_libname_451 / GetGameEngine / UNSAFE_CurrentVirtualProcessor
//  / sub_720310 are unimplemented.  Returns 0 and leaves the slot untouched.
static int sub_7D40C0_stub(int *a1, int a2)
{
    (void)a1; (void)a2;
    return 0;
}

//  sub_BBD2F0  (0xBBD2F0 - 0xBBD2EC)  -- the +0x130 packet-slot writer; [remaining
//  stub]: sub_1017530 / sub_DA6840 / LHAlloc(12) are not run, so the slot is
//  left untouched.  Returns 0.
static DWORD *sub_BBD2F0_stub(DWORD *slot, int a2, int a3, int a4)
{
    (void)slot; (void)a2; (void)a3; (void)a4;
    return 0;
}

//  sub_849E30  (0x849E30 - 0x849F55)  -- the +0x1C packet-send step; [remaining
//  stub]: the RefSharedSlot / CopySharedSlot / sub_10146D0 / sub_10152C0 /
//  sub_1015300 chain is unimplemented.  Returns 0.
static int sub_849E30_stub(DWORD obj, int a2)
{
    (void)obj; (void)a2;
    return 0;
}

//  sub_673BD0  (0x673BD0 - 0x673BD9)  -- the GetNumBorrowedCores thunk;
//  [remaining stub]: the Concurrency::details::SchedulerProxy body is
//  unimplemented.  Returns 0.
static int sub_673BD0_stub(int core)
{
    (void)core;
    return 0;
}

//  sub_7536B0  (0x7536B0 - 0x753792)  -- the +0x11C release step; [remaining
//  stub]: the deep chain (sub_673C70 / sub_61A240 / sub_732230 / j_GetNetManager_1 /
//  NetManagerSlot10 / NetHeldGate / sub_6743D0 / sub_616310 / sub_753010 /
//  CGuiMaybeCoreValue) is unimplemented.  Returns 0.
static int sub_7536B0_stub(int a2, int a3)
{
    (void)a2; (void)a3;
    return 0;
}

//  sub_6AF270  (0x6AF270 - 0x6AF3E6)  -- the +0xE4 release chain; [remaining
//  stub]: the deep chain (sub_6B4C70 / sub_D6FE10 / sub_6B1B40) is unimplemented.
static void sub_6AF270_stub(void *obj)
{
    (void)obj;
}

//  sub_C0F9C0  (0xC0F9C0 - 0xC0FCxx)  -- the +0x3C per-release step; [remaining
//  stub].
static void sub_C0F9C0_stub(DWORD obj)
{
    (void)obj;
}

//  nullsub_3626  (0x3626)  -- a dead-code no-op; [remaining stub].
static void nullsub_3626_stub(void)
{
}

//  nullsub_3628  (0x3628)  -- a dead-code no-op; [remaining stub].
static void nullsub_3628_stub(DWORD obj)
{
    (void)obj;
}

//  sub_AA1510  (0xAA1510 - 0xAA1515)  -- the 0x8000000 gate; [remaining stub]:
//  sub_AA1140 is unimplemented, so this returns 0 (the gate reads as
//  "closed" -- the else branch runs, matching the original's behavior when
//  the gate bit is clear).
static int sub_AA1510_stub(int a1, int a2)
{
    (void)a1; (void)a2;
    return 0;
}

//  sub_BBD4D0  (0xBBD4D0 - 0xBBD4E1)  -- the release-sub-object read;
//  [remaining stub]: sub_DA6210 is unimplemented, so the out-slot is left
//  untouched and this returns 0.
static int sub_BBD4D0_stub(int *a1)
{
    if (a1 != 0)
        *a1 = 0;
    return 0;
}

//  sub_BBDAE0  (0xBBDAE0 - 0xBBDB0x)  -- the +0x14 release-block build; [remaining
//  stub]: sub_DA6320 / sub_4542A0 are unimplemented.  Returns 0.
static int sub_BBDAE0_stub(int *a1)
{
    (void)a1;
    return 0;
}

//  sub_84A090  (0x84A090 - 0x84Axxx)  -- the packet-send step; [remaining
//  stub]: the deep chain (sub_C27200 / sub_C27300 / sub_10146D0 / sub_7D4650 /
//  sub_10152C0 / sub_10146F0 / sub_DA8840 ...) is unimplemented.
static char sub_84A090_stub(DWORD obj, float a2)
{
    (void)obj; (void)a2;
    return 0;
}

//  sub_849900  (0x849900 - 0x849944)  -- the packet-send step; [remaining stub]:
//  the deep chain (sub_10D63F0 / sub_658E80 / sub_AA1510 / sub_8513A0) is
//  unimplemented.
static int sub_849900_stub(DWORD obj, float a2)
{
    (void)obj; (void)a2;
    return 0;
}

//  sub_BB17C0  (0xBB17C0 - 0xBB1xxx)  -- the __uncaught_exception-gated send;
//  [remaining stub]: the deep chain (sub_BB0FE0 / sub_BBD3A0 / sub_BB0E60 /
//  sub_BB3610 / sub_BB1420 / sub_9EDE10 ...) is unimplemented.
static char sub_BB17C0_stub(DWORD obj, int a2)
{
    (void)obj; (void)a2;
    return 0;
}

//  sub_D7DC40  (0xD7DC40 - 0xD7DCxx)  -- the +0x6C audio-block helper; [remaining
//  stub]: the deep chain (sub_7116E0 / sub_EC5900 / sub_EC5EC0 / sub_412AB0 /
//  sub_13A0C30 ...) is unimplemented.
static void sub_D7DC40_stub(DWORD obj)
{
    (void)obj;
}

//  sub_D7C8B0  (0xD7C8B0 - 0xD7CBxx)  -- the +0x68 audio-block helper; [remaining
//  stub]: the deep chain (sub_7116E0 / sub_EC5EC0 / sub_412AB0 / sub_18F02C0 /
//  RefSharedSlot / sub_1015430 ...) is unimplemented.
static void sub_D7C8B0_stub(DWORD obj)
{
    (void)obj;
}

//  sub_D727E0  (0xD727E0 - 0xD728xx)  -- the +0x44 audio-block helper; [remaining
//  stub]: the deep chain (sub_658EE0 / sub_9EDDB0 / sub_D726B0 / sub_9EDE10 /
//  sub_6CD070 ...) is unimplemented.
static void sub_D727E0_stub(DWORD obj)
{
    (void)obj;
}

//  sub_D72EC0  (0xD72EC0 - 0xD73xxx)  -- the +0x44 release step; [remaining stub]:
//  the deep chain (sub_D701B0 / RefSharedSlot / sub_10154xx / sub_10146F0 /
//  sub_10152C0 / sub_1016AB0 / sub_D95470 ...) is unimplemented.
static char sub_D72EC0_stub(DWORD obj, float a2)
{
    (void)obj; (void)a2;
    return 0;
}

//  sub_DA8DB0  (0xDA8DB0 - 0xDA8Dx)  -- the +0x5C audio-block helper; [remaining
//  stub]: the deep chain (KoreGetVMCore / VmCoreSlot1C / sub_659200 / sub_AADAB0 /
//  sub_D87DD0) is unimplemented.
static void sub_DA8DB0_stub(DWORD obj, float a2)
{
    (void)obj; (void)a2;
}

//  sub_D78F60  (0xD78F60 - 0xD78Fxx)  -- the +0x48 release-block helper; [remaining
//  stub]: sub_BA0860 / sub_D78DD0 are unimplemented.
static void sub_D78F60_stub(DWORD obj)
{
    (void)obj;
}

//  sub_91A200  (0x91A200 - 0x91A347)  -- the +0x44 release-gate; [remaining stub]:
//  the deep chain (sub_DB8DA0 / sub_6BD2F0 / sub_6BD370 / sub_69BE50 ...) is
//  unimplemented.
static int sub_91A200_stub(int obj)
{
    (void)obj;
    return 0;
}

//  sub_D71DD0  (0xD71DD0 - 0xD72xx)  -- the +0x44 release tail; [remaining stub]:
//  the deep chain (sub_B82870 / sub_7D4650 / sub_1019E40 / sub_1A00210 /
//  sub_6CD070 ...) is unimplemented.
static int sub_D71DD0_stub(DWORD obj, int a2)
{
    (void)obj; (void)a2;
    return 0;
}

//  sub_D7A690  (0xD7A690 - 0xD7Bxx)  -- the +0x50 release-block helper; [remaining
//  stub]: the deep chain (sub_D7AB50 / sub_D7AC60 / sub_D7AF80 ...) is
//  unimplemented.
static void sub_D7A690_stub(DWORD obj)
{
    (void)obj;
}

//  The shared net-manager send tail: when the net manager's +0x40 byte is
//  clear and the +0x1C block is live, run sub_6ACB40(this) and the
//  sub_84A090/sub_849900 pair ([remaining stubs]) guarded by the +0x1C block's
//  +4 byte; then the __uncaught_exception-gated sub_BB17C0 call ([remaining
//  stub]).
static void FrameNetManagerSend(char *o, int v57)
{
    if (*(BYTE *)(sub_6835B0(v57) + 4) == 0 && *(DWORD *)*(DWORD *)(o + 0x1C) != 0)
    {
        int v58 = sub_6ACB40(o);
        DWORD obj1C = *(DWORD *)(o + 0x1C);
        if (*(BYTE *)(obj1C + 4) != 0)
            (void)sub_84A090_stub(obj1C, (float)v58);
        (void)sub_849900_stub(obj1C, (float)v58);
    }
    if (__uncaught_exception() != 0)
    {
        float v60 = (float)sub_6ACB40(o);
        sub_BB17C0_stub(*(DWORD *)(o + 0x18), (int)(DWORD)v60);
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

//  The shared tail: nullsub_3628(v61) + sub_D7A690(v50) + GetEngineTime()
//  -> [this+0xA8].  [remaining stubs] for the no-op calls.
static void FrameUpdateTail(char *o)
{
    int v61 = *(DWORD *)(o + 0x28);
    *(BYTE *)(o + 0x94) = 0;
    nullsub_3628_stub(v61);
    sub_D7A690_stub(*(DWORD *)(o + 0x50));
    *(double *)(o + 0xA8) = GetEngineTime();
}

//  CGuiFrameUpdate  (sub_6AF3F0, 0x6AF3F0 - 0x6AFA41) -- slot 2, the
//  big frame update (the ~90-call VM / packet-callback chain).  The faithful
//  outer structure: the VMStateByte/StartupComponentGateByte guard, the
//  +0x118 counter decrement (sub_6ACF00 [remaining stub]), the
//  +0x120/+0x124 block (the +0x112 byte store, the GetEngineTime +
//  dbl_1C9D838 delta, the +0x130 time-packet build [remaining stubs] ->
//  the ReleaseSharedSlotWide pair [remaining stub], the +0x124 store through
//  the inlined sub_9F6DF0, the +0x1C-gated pause-debug block (LHAlloc +
//  sub_C2B4E0 + PauseDebugThunk + EntityInstanceTeardown +
//  PauseDebugThunkRelease -- all implemented, exported from
//  gamemain_net.cpp), the VMStateByte-gated +0x11C counter block
//  (sub_673BD0 / sub_7536B0 [remaining stubs]), the VM-core gate read
//  (sub_658EE0/sub_71C4C0 inline), the +0x114 vtable-gate block
//  (F3InvalidParam on the null/equality paths), the sub_6ACC40
//  (implemented structure -- the vt[0x18] core-gate + sub_7D67F0 [remaining
//  stub]) + CGuiContainerWalk (implemented) tail, and the ReleaseGateByte
//  chain: the StartupComponentGateByte path (the vt[0x34]/vt[0x10]/vt[0x0C]
//  dispatch, GetGameEngine + GetNetManager + NetManagerSlot10 [inline] +
//  sub_6ACB40 [inline] + sub_84A090/sub_849900 [remaining stubs] +
//  __uncaught_exception + sub_BB17C0 [remaining stub] + sub_D78F60 [remaining
//  stub] + nullsub_3626 [remaining stub] + sub_6AF270 [remaining stub] +
//  the vt[0x2C] tail dispatch) and the VMState path (the sub_C0F9C0 [remaining
//  stub] + the sub_6ACAD0 [implemented] + the vt[0x34]/vt[0x10]/vt[0x0C]
//  dispatch + the sub_658E80 [inline] + the sub_AA1510 [remaining stub] gate
//  + the +0x120 block (LHAlloc + the pause-debug block) + the
//  sub_BBD4D0/sub_BBDAE0 [remaining stub] pair + the
//  NetManagerSlot10/sub_6835B0 [inline] + sub_6ACB40 [inline] +
//  sub_84A090/sub_849900 [remaining stubs] + __uncaught_exception +
//  sub_BB17C0 [remaining stub] + the +0x44 v35-block (sub_6B2040 [implemented]
//  + sub_640AC0 [implemented] + sub_91A200 [remaining stub] + sub_D71DD0
//  [remaining stub]) + the sub_D7DC40/sub_D7C8B0 [remaining stubs] + the +0x44
//  block (sub_D727E0 [remaining stub] + sub_D72EC0 [remaining stub]) +
//  sub_D78F60 [remaining stub] + sub_DA8DB0 [remaining stub]) + nullsub_3626
//  + sub_6AF270 [remaining stubs] + the vt[0x2C] tail dispatch, and the shared
//  tail (nullsub_3628 [remaining stub] + sub_D7A690 [remaining stub] +
//  GetEngineTime -> [this+0xA8]).
//  [NOT byte-identical] placement-dependent (the E8 calls + the LHHeap addrs).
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
            int v5 = sub_71C3F0();
            v6 = sub_71C4C0(v5);
        }

        //  the +0x118 counter decrement.
        int v7 = *(DWORD *)(o + 0x118);
        if (v7 >= 0)
        {
            *(DWORD *)(o + 0x118) = v7 - 1;
            if (v7 == 0)
                sub_6ACF00_stub(o);
        }

        //  the +0x120 block (the +0x112 byte store + the engine-time delta +
        //  the +0x130 time-packet build + the +0x124 store + the +0x1C-gated
        //  pause-debug block).  The sub_7D40C0/sub_BBD2F0 paths are [remaining
        //  stubs] -- the ReleaseSharedSlotWide release pair never runs (no
        //  slot is installed), matching the call shape with the block skipped.
        if (*(int *)(o + 0x120) > 0
            && !sub_BBD6E0_stub(*(char **)(*(DWORD *)(o + 0x18) + 0x34))
            && (*(DWORD *)(o + 0x120))-- == 1)
        {
            *(BYTE *)(o + 0x112) = 1;
            double engineTime = GetEngineTime();
            *(double *)(o + 0x130) = engineTime + g_dbl_1C9D838;
            int v63 = 0;
            int v66 = 0;
            (void)sub_7D40C0_stub(&v63, (int)g_dword_1DC257C);
            (void)sub_7D40C0_stub(&v66, (int)g_dword_1DC2578);
            (void)sub_BBD2F0_stub((DWORD *)&g_unk_1DC2580, v66, (int)(o + 0x130), v63);
            //  ReleaseSharedSlotWide(&v66) / ReleaseSharedSlotWide(&v65) --
            //  [remaining stub]: the wide-slot release pair does not run with
            //  the slot block unset.
            *(DWORD *)(o + 0x124) = sub_9F6DF0(v6);
            (void)sub_849E30_stub(*(DWORD *)(o + 0x1C), 1);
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
                    int v17 = KoreGetVMCore();
                    (void)sub_673BD0_stub(v17);
                    (void)sub_7536B0_stub(0, 1);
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
                sub_D78F60_stub(*(DWORD *)(o + 0x48));
                nullsub_3626_stub();
                sub_6AF270_stub(o);
                FrameReleaseGateTailCall(o);
                FrameUpdateTail(o);
                return;
            }

            sub_C0F9C0_stub(*(DWORD *)(o + 0x3C));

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
                (void)sub_658E80(VmCoreSlot1C(KoreGetVMCore()));
                if (sub_AA1510_stub(0, 0x8000000) != 0)
                {
                    int v66_local = 0;
                    if (sub_BBD4D0_stub(&v66_local) != 0 && v66_local == 15)
                        sub_BBDAE0_stub(&g_unk_1DD35D4);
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
                                int v42 = *(DWORD *)(Release + 0xA8);
                                DWORD v65 = 37;
                                int v43;
                                if (v42 != 0)
                                {
                                    int v41_22 = *(DWORD *)(Release + 0x58);
                                    v43 = *(DWORD *)(v41_22 + 8 * *(unsigned __int8 *)(v42 + 37) + 4);
                                }
                                else
                                {
                                    DWORD *v44 = (DWORD *)(Release + 0x50);
                                    DWORD v67 = 0;
                                    (void)sub_640AC0(v44, &v67, &v65);
                                    int *v45 = (int *)v44[3];
                                    int *v46 = (int *)&v67;
                                    if (v46 == v45 || *v46 > 37)
                                        v46 = v45;
                                    v43 = v46[1];
                                }
                                if (sub_91A200_stub(v43) != 0)
                                    sub_D71DD0_stub(*(DWORD *)(o + 0x44), 1);
                            }
                        }
                    }
                }
                else
                {
                    DWORD *NetManager = (DWORD *)GetNetManager();
                    int v49 = NetManagerSlot10(NetManager);
                    FrameNetManagerSend(o, v49);
                    sub_D7DC40_stub(*(DWORD *)(o + 0x6C));
                    sub_D7C8B0_stub(*(DWORD *)(o + 0x68));
                    DWORD d44 = *(DWORD *)(o + 0x44);
                    if (d44 != 0)
                    {
                        sub_D727E0_stub(d44);
                        if (*(DWORD *)d44 != 0)
                        {
                            int v53 = sub_6ACB40(o);
                            sub_D72EC0_stub(d44, (float)v53);
                        }
                    }
                    sub_D78F60_stub(*(DWORD *)(o + 0x48));
                    float f54 = (float)sub_6ACB40(o);
                    sub_DA8DB0_stub(*(DWORD *)(o + 0x5C), f54);
                }
                nullsub_3626_stub();
                sub_6AF270_stub(o);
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
        //  sub_BB1420 [remaining stub], sub_BBD6E0 [remaining stub],
        //  sub_6321F0 (implemented trivial getter), CGuiGateCheck (implemented
        //  faithfully), sub_7D5330 / sub_7D5650 [remaining stubs].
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
        (void)CGuiMaybeReleaseAny(0);                  // sub_7D5650 [remaining stub]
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
            (void)CGuiMaybeReleaseAny(0);              // sub_7D5650 [remaining stub]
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
    //  handle release (sub_6AE200 [remaining stub]).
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
//  sub_6B05A0 / sub_6B4140 / sub_6B4C70 -- all [remaining stubs]) are not
//  implemented in this build; only the free sequence is faithful.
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
        ((void(__thiscall *)(void *))vt[4])(cur);
        if (*(void **)cur != 0)
            ((void(__thiscall *)(void *, int))(void *)((void **)(*(void **)cur))[0])(cur, 1);
        *(void **)(o + 0xB8) = 0;
    }
    void *buf = LHAlloc(0x190);
    void *fresh = (buf != 0) ? InitGuiObject(buf) : 0;
    void *cur2 = *(void **)(o + 0xB8);
    if (cur2 != 0)
        ((void(__thiscall *)(void *, int))(void *)((void **)(*(void **)cur2))[0])(cur2, 1);
    *(void **)(o + 0xB8) = fresh;
    void **vt2 = (void **)(*(void **)fresh);
    return (int)((int(__thiscall *)(void *))vt2[1])(fresh);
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

//  BuildReloadedObject  (sub_18A65B0, 0x18A65B0 - 0x18A66AE)  -- the 72-byte
//  reloaded-object build over the LHAlloc'd buffer: the two vftable installs
//  (the CAddRelQueryImp<...IFileStream...> install, overwritten by the
//  LHVFS::CBasicStream vftable), the entry's +0x08 slot + the entry's vt[1]
//  dispatch, the +0x10/+0x14 zero words, the bitscan for the +0x20 width
//  field (1 << (pos + (value != 1 << pos))), the +0x28/+0x2C -1 words, the
//  +0x30/+0x34 zero words, the +0x38 byte zero, the +0x30 LHAlloc of the
//  width, and the +0x48 buffer store.  The original is userpurge (the buffer
//  in EDI, the args on the stack).  [NOT byte-identical] a plain C++
//  reimplementation -- placement-dependent (the LHAlloc IAT call + the vt[1]
//  dispatch).
static char *BuildReloadedObject(char *buffer, void *entry, unsigned int bitscanValue)
{
    DWORD *p = (DWORD *)buffer;
    p[0]  = 0x1AF5B9C;         // &LHCOMUtils::CAddRelQueryImp<LHVFS::IFileStream, CNULLCompose, CNULLCompose, CNULLCompose>::vftable
    p[1]  = 0;
    p[0]  = 0x1BF79AC;         // &LHVFS::CBasicStream::vftable (overwrites the first install)
    p[2]  = (DWORD)entry;      // +0x08 = the entry
    if (entry != 0)
        ((void (WINAPI *)(void *))F3_VT(entry)[1])(entry);   // the entry's vt[1] (stdcall)
    p[4]  = 0;                  // +0x10 = 0 (a3)
    p[5]  = 0;                  // +0x14 = 0 (a4)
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
static DWORD *SelfRefBlockInit(DWORD *block)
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
static DWORD *SelfWrapperInit(DWORD *block)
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
static int SelfRefCollectionIterate(DWORD *block)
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
//  [remaining stub] -- and the impl-side ElementInsert hand-off via sub_72B660
//  -- [remaining stub]).  Deep dependency chain (ObjectFlagCodec / sub_72B660 --
//  [remaining stubs (the vt[3] slot / the impl-side insert)]).  [NOT byte-identical] placement-dependent (the E8 calls
//  to BankStringClampCapacity / ObjectFlagCodec / sub_72B660 + the
//  __invalid_parameter_noinfo IAT slot).
//  the impl-side insert / flag-byte codec helpers are defined further down the
//  file next to the other +0x1C string-collection helpers -- forward-declare
//  them here.
static int *sub_72B660_stub(DWORD *v32, int *byref);
static int ObjectFlagCodec(DWORD *object, int *buffer);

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
            DWORD *v10 = (DWORD *)sub_72B660_stub((DWORD *)v15, (int *)&v15);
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
static int ObjectFlagCodec(DWORD *object, int *buffer);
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
//  OutIteratorAdvance -- the deep sub_72AD70 cursor-advance step [remaining
//  stub]), the +0x10/+0x14 guard walk (invalid-param
//  guards faithfully kept, the out-slot write via OutIteratorAdvance -- [remaining
//  stub]), the deep close-out (OutIteratorCloseout -- implemented-with-stubs) and the tail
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
            //  sub_72AD70 cursor-advance step [remaining stub])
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
//  (0x1BF79AC) and the deep chain (sub_18A64F0 -- the block copy --
//  sub_18A62D0 / funcs_189C88A / the payload-block copy) is out of scope --
//  the dispatch is inert (the out-buffer is left untouched and the slot is
//  treated as having succeeded, result = 0).  [NOT byte-identical] the
//  indirect vt[3] call (FF D0) and the E8 byte-swap.
static int ObjectFlagCodec(DWORD *object, int *buffer)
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
//  vtable is a fake hardcoded address (0x1BF79AC) and the deep chain
//  (sub_18A64F0 -- the block copy -- sub_18A62D0 / funcs_189C88A / the
//  payload-block copy) is out of scope -- the dispatch is inert (the
//  out-buffer is left untouched by the slot and the slot is treated as having
//  succeeded, result = 0).  [NOT byte-identical] the indirect vt[3] call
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
//  payload.  The vt[3] slot is a [remaining stub] (the fake vtable + the deep
//  block-copy chain -- sub_18A64F0 / sub_18A62D0 / funcs_189C88A): inert, the
//  bytes at `data` are only touched by the byte-swap loop.  [NOT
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


//  sub_5AA950 (0x5AA950 - 0x5AAB10) -- the find-or-insert into the name-map
//  tree (the +0x94 replay's insert step): when the tree's count is 0, inserts
//  the node via sub_5AB750 and returns the out-iterator buffer; otherwise
//  validates the iterator tag against the head word and compares the node
//  against the sentinel's leftmost child, taking the insert / erase path
//  through sub_5AB750 / sub_5AB4F0 / sub_5AC7C0 / sub_5AAD40 (invalid-parameter
//  fires on a null tag).  Deep dependency chain (sub_5AB750 / sub_5AB4F0 /
//  sub_5AC7C0 / sub_5AAD40 / NameMapIterNext -- [remaining stubs]).  [remaining
//  stub]  The flag-byte count is 0 in this build, so the insert step never
//  runs; the out-iterator is left untouched (the null tag would throw
//  F3InvalidParam in NameMapIterNext).
static DWORD *sub_5AA950_stub(DWORD *tree, DWORD *out, DWORD tag, DWORD node, int *payload)
{
    (void)tree; (void)tag; (void)node; (void)payload;
    out[0] = 0;
    out[1] = 0;
    return out;
}


//  sub_72D0B0  (0x72D0B0 - 0x72D104)  -- the +0x74 object-flag codec cousin:
//  when the flag byte at [object + 4] is non-zero, re-checks it via the
//  container decode codec (sub_724C40 / ContainerDecodeCodec -- the vt[3] slot
//  [remaining stub]) and, when that reports success, via sub_72BD10 (the +0x74
//  payload sync -- [remaining stub]; its deep chain sub_473510 / ObjectFlagCodec
//  / sub_4EE0A0 -- [remaining stubs]).  Returns the flag byte at [object + 4].
//  [remaining stub]
static int sub_72D0B0_stub(DWORD *object, DWORD *buffer)
{
    (void)object;
    (void)buffer;
    return 0;
}


//  DecodeSubNodeFlagBuffer  (sub_72D700, 0x72D700 - 0x72D77B)  -- the +0x74
//  object-flag decode step: writes the zeroed +0x00/+0x1C/+0x20 slots of the
//  out buffer (buffer[0] = 0, buffer[4] = 0, buffer[5] = 0, buffer[6] = 0 -- the
//  buffer[2] / buffer[3] slots are NOT written), LHAlloc(4) the self-referencing
//  4-byte block into the +0x04 slot (buffer[1] = the block, *block = buffer + 1),
//  and when the flag byte at [object + 4] is non-zero, re-checks it via sub_72D0B0
//  (the object-flag codec cousin -- [remaining stub]).  [NOT byte-identical]
//  placement-dependent (the E8 calls to LHAlloc / sub_72D0B0 + the security-cookie
//  prologue).  Returns the out buffer.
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
        *(BYTE *)((char *)object + 4) = (BYTE)sub_72D0B0_stub(object, buffer);
    return buffer;
}


//  sub_72D520  (0x72D520 - 0x72D710)  -- the +0x74 find-or-insert chain: the
//  RB-tree find-or-insert (the sub_72C940 rotation-insert helper, the
//  sub_72D190 erase-walk helper, the sub_61E720 / sub_7224F0 node helpers and
//  the _invalid_parameter_noinfo guards).  Deep dependency chain (sub_72C940 /
//  sub_72D190 / sub_61E720 / sub_7224F0 -- [remaining stubs]).  [remaining
//  stub]  The flag-byte count is 0 in this build, so the insert step never
//  runs; the out-iterator is left untouched (the null tag would throw
//  F3InvalidParam in SubNodeIterNext).
static DWORD *sub_72D520_stub(DWORD *tree, DWORD *out, DWORD tag, DWORD node, int *payload)
{
    (void)tree; (void)tag; (void)node; (void)payload;
    out[0] = 0;
    out[1] = 0;
    return out;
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
//  (result == 0).  The vt[3] slot is a [remaining stub]: the object's
//  vtable is a fake hardcoded address (0x1BF79AC) and the deep chain
//  (sub_18A64F0 -- the block copy -- sub_18A62D0 / funcs_189C88A / the
//  payload-block copy) is out of scope -- the dispatch is inert (result =
//  0).  [NOT byte-identical] the indirect vt[3] call (FF D0) and the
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
//  out-iterator is advanced (sub_72D520 -- [remaining stub], SubNodeIterNext)
//  before the count hits zero.  The loop is dormant in this build (the insert
//  step is a [remaining stub] and the count is 0 with the stub leaves, so the
//  `v3 == 0` gate skips it), matching the SyncNameMapMemberReplay precedent.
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

    //  The insert loop -- dormant in this build: the insert step
    //  (sub_72D520 -- the +0x74 find-or-insert chain -- [remaining stub])
    //  is not implemented, so the count is 0 with the stub leaves and
    //  the `v3 == 0` gate above guarantees this body never runs.  The body
    //  below is the original loop for shape parity; the real out-iterator
    //  advance would run SubNodeIterNext over an empty tree (F3InvalidParam)
    //  had it executed, which is why it stays gated off.  The decode and
    //  insert steps are all [remaining stubs], matching the
    //  SyncNameMapMemberReplay precedent.
    int v5 = (int)tree[0];                           // the head word (tree + 0x00)
    int v6 = (int)(void *)sentinel;                  // the current node (starts at the sentinel)
    for (;;)
    {
        int v14 = 0;                  // the payload (BYREF) -- unused with the stub leaves
        --v3;
        DWORD v11[7];                 // the decode buffer (BYREF) -- 7 dwords
        //  The decode step (DecodeSubNodeFlagBuffer -- [implemented]) writes the
        //  buffer and returns it (the same buffer).
        DWORD *v7 = DecodeSubNodeFlagBuffer(object, v11);
        //  The insert step (sub_72D520 -- [remaining stub]) writes the
        //  out-iterator {tag, node} into the out buffer and returns it.
        DWORD *out = sub_72D520_stub(tree, v7, v5, v6, &v14);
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
//  the heap buffer is freed.  The deep insert chain (sub_5AA950 -- [remaining
//  stub]) means the loop is dormant, matching the SyncNameMapCollection /
//  SyncSubNodeMemberReplay precedent.  [NOT byte-identical] placement-dependent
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

    //  The insert loop -- dormant in this build: the insert step
    //  (sub_5AA950 -- the tree find-or-insert chain -- [remaining stub])
    //  is not implemented, so the count is 0 with the stub leaves and
    //  the `v6 == 0` gate above guarantees this body never runs.
    //  The body below is the original loop for shape parity; the real
    //  out-iterator advance would run NameMapIterNext over an empty tree
    //  (F3InvalidParam) had it executed, which is why it stays gated off.
    //  The insert, decode and payload steps are all [remaining stubs],
    //  matching the SyncNameMapCollection / SyncSubNodeMemberReplay
    //  precedent.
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
        DWORD *out = sub_5AA950_stub(tree, v22, v7, v5, &v14);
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

//  sub_72AD70 -- forward declaration (the deep out-iterator advance -- [remaining
//  stub]; defined just after OutIteratorAdvance).
static DWORD *sub_72AD70_stub(BYTE *tagBlock, DWORD *selfTagBlock, int *cursor, DWORD *outStruct);

//  OutIteratorAdvance  (sub_72B820, 0x72B820 - 0x72B8E0)  -- the out-iterator
//  slot advance for the +0x1C string-collection deep replay.  Outer structure
//  faithful: the cursor-chain walk (the byte-21 re-check -- dead in this build
//  since CursorBootstrap writes byte 21 = 1), the self-ref tag-block validation
//  + the invalid-parameter guard, the deep out-iterator advance (sub_72AD70 --
//  the cursor insert/link walk: sub_728EE0 / sub_724290 / sub_724320 /
//  sub_7223C0 / sub_72A190 -- each with its own chain) -- [remaining stub], the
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
    BYTE v12[4];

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
        v9 = sub_72AD70_stub(v12, v8, v7, v11);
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

//  sub_72AD70 -- the deep out-iterator advance (the cursor insert/link walk:
//  sub_728EE0 (the cursor insert/link) / sub_724290 (the sentinel walk) /
//  sub_724320 (the out-iterator codec) / sub_7223C0 (the compare) /
//  sub_72A190 (the find-or-insert) -- each with its own chain) -- [remaining
//  stub].  The deep advance is not ported; the pass-through writes the input
//  struct back unchanged (the self-tag block + the cursor) so the caller's
//  dereferences never crash.
static DWORD *sub_72AD70_stub(BYTE *tagBlock, DWORD *selfTagBlock, int *cursor, DWORD *outStruct)
{
    (void)tagBlock;
    outStruct[0] = (DWORD)selfTagBlock;
    outStruct[1] = (DWORD)cursor;
    return outStruct;
}

//  sub_72B660 -- the impl-side insert for the +0x1C string-collection deep
//  replay.  Deep dependency chain (sub_725D10 (the binary search) / sub_72AC30
//  (the insert) -- each with its own chain) -- out of scope.  [remaining stub]
static int *sub_72B660_stub(DWORD *v32, int *byref)
{
    (void)v32; (void)byref;
    return 0;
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

//  sub_729210 -- the path copy (thiscall, this = ECX, retn 0Ch) -- [remaining
//  stub].  Deep dependency chain (sub_725900 (the cursor-list free) /
//  sub_724320 (the sentinel walk) / sub_722BC0 (the byte-21 codec) /
//  sub_722BA0 (the byte-21 codec) / sub_722A50 (the self-ref walk) /
//  sub_724170 (the self-ref walk) / sub_722A50 / sub_722BC0 / LHFree) -- out
//  of scope; not ported.  The pass-through keeps the caller's dereferences
//  crash-free.
static DWORD *sub_729210_stub(DWORD *thisObj, DWORD *buf, DWORD *a3, int a4)
{
    (void)thisObj; (void)buf; (void)a3; (void)a4;
    return buf;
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
//  implemented), the path-copy step (sub_729210 -- [remaining stub]), until
//  a4 == a6, then write the out struct {*this, a4}).  [NOT byte-identical]
//  placement-dependent (the E8 calls to CursorListFree / sub_729210 / LHFree +
//  the __security_cookie prologue).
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
            sub_729210_stub(obj, (DWORD *)buf, a3Cur, (int)a4Cur);      // [remaining stub]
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
        int *v28 = sub_72B660_stub(this_, &v35);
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
//  sync's deep step).  Out of scope (deep dependency chain: sub_5AAB20 /
//  sub_5AA950 -> sub_5AB750 / sub_5AB4F0 / sub_5AC7C0 / sub_5AAD40 /
//  sub_5ACBB0 -- the tree find-or-insert with red-black rebalance + the
//  "too long" exception path via F3AStringAssign / sub_401BD0 / std::_Throw).
//  Remaining stub.  Returns the destination node's payload pointer (node + 0x10)
//  in the real path; here it returns NULL (the payload copy is skipped, the
//  replay stays dormant).
static void *NameMapTreeSyncFindOrInsert(const char *obj, unsigned int key)
{
    (void)obj; (void)key;
    return 0;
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
//  advance step [remaining stub]) / sub_72B660 / OutIteratorCloseout steps [remaining
//  stubs]) is now implemented; only the SyncNameMapCollection find-or-insert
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

extern void *LookupBnk(void *out, void *cwdSlot, void *nameBuf, int flags);

extern F3SharedBuffer **GetArchiveSlot(F3SharedBuffer **out);


//  sub_61B730 (0x61B730 - 0x61B851) -- AnimsBankMount: the per-entry
//  "fable2_anims.bnk" mount callback: takes the file-entry handle and the
//  64-byte out block, resolves the archive slot, registers the entry against
//  the wide outblock (the GetVfsArchiveCollection / VfsEntryLoad / sub_1806060
//  / GetArchiveSlot / LHFree / vtable-dispatch chain), and writes the
//  wide-outblock record over the caller's 64-byte out block.  The bank
//  lookup stays a [remaining stub] (sub_1806060 -- its deep chain: sub_1805950
//  and its ~15 leaves -- out of scope); the record-array append (RecordArrayAppend,
//  sub_56FB30) is implemented for the happy path (the overflow growth chain
//  stays [remaining stub]).  In this build the archive slot is null and the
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

    DWORD slotOut = 0;
    DWORD v2 = (DWORD)LookupBnk((void *)&slotOut, (void *)(DWORD)entry, (void *)&dest,
                                (DWORD)((DWORD *)out)[0x24 / 4]);   // sub_1806060 [remaining stub]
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
//  (not +0x28).  The bank lookup (sub_1806060 -- its deep chain: sub_1805950
//  and its ~15 leaves -- out of scope) is [remaining stub]; the record-array
//  append (sub_56FB30) is implemented for the happy path (the overflow growth
//  chain stays [remaining stub]).  In this build the bank handle is 0 so the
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

    DWORD slotOut = 0;
    DWORD v2 = (DWORD)LookupBnk((void *)&slotOut, (void *)(DWORD)entry, (void *)&dest,
                                (DWORD)((DWORD *)record)[0x24 / 4]);   // sub_1806060 [remaining stub]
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
// the OwnerListDestroy pass), +8 = &container.
static DWORD g_dword_1DB113C[3] = { 0 };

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
static DWORD g_dword_1DB11A8[3] = { 0 };

// 0x1DB116C (dword_1DB116C): the WideLoadElementDispatch4 owner slot -- the
// address passed in ecx as the `this` owner to OwnerListDestroy.  The ecx owner
// is propagated to the recursion but never read inside the body, so it is
// unrepresented here (same pattern as g_dword_1DB1160 / g_dword_1DB11A8).

// 0x1DB1184 (dword_1DB1184): the owner-list container for
// WideLoadElementDispatch4 -- self-referencing: +0 = &container, +4 = the head
// node (cleared to the container itself after the OwnerListDestroy pass), +8 =
// &container.
static DWORD g_dword_1DB1184[3] = { 0 };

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
                // if (v11 <= 0)
                // {
                //     // [deviation] The original spins here forever when a refill
                //     // yields nothing: v10 is &o[5], the refill put 0 bytes in the
                //     // window, so v11 == 0, `result = a3 - 0` stays positive and the
                //     // loop re-refills the same empty window for ever.  That happens
                //     // whenever the backing file has no content -- +0x08 (the length
                //     // CLegacyMemoryFileGetLength reports) is 0, so
                //     // FileDataInputStreamRefill clamps to 0 and ReadChunk reads 0.
                //     // Harmless in the original binary, where the Permanent Bank
                //     // Mounter is fire-and-forget and the game does not wait for it;
                //     // once GameThread joins that thread (crash #9) the spin became
                //     // a hang -- the mounter never finished, so the join never
                //     // returned and the whole engine sat frozen with the window up.
                //     // Nothing can be consumed, so stop.
                //     o[4] = o[1];                             // +0x10 = +0x04
                //     result = a3;
                //     break;
                // }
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

    int v1 = (int)((int (__thiscall *)(void *))vt[2])(obj);    // vt[2] (the +0x08 slot)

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
        int v5 = (int)((int (__thiscall *)(void *, int))vt[1])(obj, v1);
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

//  sub_190F9D0  (0x190F9D0 - 0x190FB9B)  [remaining stub] -- the per-element
//  build-and-dispatch over the three-word triple-consume: switches the built
//  block's shape on the third consumed word (a2, the primary switch) and the
//  first (a1, the sub-switch), and dispatches the per-case builder (sub_53BC60 /
//  sub_1A235D0 / sub_1A25F00 / sub_1A24640 / sub_190EF70 / sub_1903CF0 /
//  sub_19031B0 / sub_1A254E0 / sub_53C1C0 / sub_53C750 / sub_53CCE0) over the
//  second consumed word (a4).  Out of scope -- its deep chain (sub_53BC60 /
//  sub_1A235D0 / sub_53D330 / sub_53C190 / sub_53C720 / ... / sub_52E6A0 /
//  sub_52E970 / ...) is not modeled in this build, so the built block and the
//  lpAddend both stay null and the vtable slot +0x1C dispatch is unreachable.
static void sub_190F9D0(DWORD *outPair, DWORD word)
{
    (void)word;
    *outPair = 0;                                                  // the built block (a1[0])
    outPair[1] = 0;                                                // the lpAddend (a1[1])
}

//  WideLoadElementDispatch4  (sub_1912E10, 0x1912E10 - 0x1912F63)  -- the wide-
//  load dispatch-chain element consumer/dispatcher over the 40-byte
//  NFile::CFileDataInputStream object (the fourth element-dispatcher sibling of
//  WideLoadElementDispatch / WideLoadElementDispatch2 / WideLoadElementDispatch3,
//  with its own owner-list container 0x1DB1184, its own triple-consume helper
//  (WideLoadElementTripleConsume / sub_190E200) and its own per-element build
//  helper (sub_190F9D0) and the +0x1C vtable slot): the owner-list cleanup pass
//  (the OwnerListDestroy destroyer), the self-referencing container re-arm
//  (0x1DB1184 +4/+0/+8 -> &container, the flag at 0x1DB1188 = 0), the 4-byte
//  element consumption (the +0x14 count / +0x0C data pointer / +0x04 counter
//  window, with a StreamBufferRead refill when the window holds fewer than 4
//  bytes; the first consumed word is discarded and the second word drives the
//  loop counter), the byte-swapped word on the +0x18 flag (a full bswap), and
//  the per-element build-and-dispatch loop (the WideLoadElementTripleConsume
//  triple-consume + the sub_190F9D0 build -- [remaining stub; its deep chain is
//  not modeled, so the built block and the lpAddend both stay null and the
//  vtable slot +0x1C dispatch at (this, 1, 1) is unreachable) + the lpAddend
//  refcount release: InterlockedDecrement, the destructor call and the
//  heap-table free on zero).  The original is __thiscall + retn with the
//  __security_cookie prologue (this in ECX, result in EAX).
//  [NOT byte-identical] placement-dependent (the E8 calls to OwnerListDestroy /
//  StreamBufferRead / WideLoadElementTripleConsume / sub_190F9D0 + the
//  InterlockedDecrement IAT slot + the high-VA globals g_dword_1DB1184 /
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

            // --- the per-element build (sub_190F9D0 -- [remaining stub]) ---
            // The build chain (sub_53BC60 / sub_1A235D0 / sub_53D330 / sub_53C190 /
            // sub_53C720 / ... / sub_52E6A0 / sub_52E970 / ...) is not modeled in
            // this build, so the built block and the lpAddend both stay null and
            // the vtable slot +0x1C dispatch is unreachable.
            DWORD outPair[2] = { 0, 0 };                          // a1[0] = the block ptr, a1[1] = the lpAddend
            sub_190F9D0(outPair, v12[1]);                          // [remaining stub]

            DWORD lpAddend = outPair[1];                           // a1[1]

            if (lpAddend != 0)
            {
                // --- the vtable dispatch at slot +0x1C (this, 1, 1) ---
                // [remaining stub] -- only reachable when sub_190F9D0 builds a
                // block whose +0x1C slot is armed (the build chain is
                // [remaining stub], so the block's vtable slot stays 0 and the
                // dispatch is unreachable in this build).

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
            result = (int)((int (WINAPI *)(void *, int))F3_VT(legacyFile)[5])(legacyFile, v5);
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
