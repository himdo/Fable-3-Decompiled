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

//  The trivial getters sub_71C410 / sub_6321F0 / sub_7D4090 -- the original
//  returns byte_1DC286C (when dword_1DC2868 != 0), byte_1C8B33F, and
//  dword_1DC2558 (the this-object store, set by InitGuiObject).  Implemented
//  as static globals + tiny wrappers.
static DWORD g_dword_1DC2558 = 0;   // 0x1DC2558 -- the this-object store (set by InitGuiObject)
static DWORD g_dword_1DC2868 = 0;   // 0x1DC2868
static BYTE  g_byte_1DC286C = 0;     // 0x1DC286C
static BYTE  g_byte_1C8B33F = 0;     // 0x1C8B33F
static double g_dbl_1C94068 = 1.0;   // 0x1C94068 -- the sub_673C70 time-scale constant ([remaining stub] unknown original value)
static BYTE  g_byte_1DBDBD0 = 0;     // 0x1DBDBD0

static BYTE sub_6321F0(void)
{
    return g_byte_1C8B33F;
}

static BYTE sub_71C410(void)
{
    return (g_dword_1DC2868 != 0) ? g_byte_1DC286C : 0;
}

static DWORD sub_7D4090(void)
{
    return g_dword_1DC2558;
}

//  The deep-chain release helpers (sub_D73BC0 / sub_D9AFA0 / sub_84AD90 /
//  sub_6B6190 / sub_D9B560 / sub_D9DA50 / sub_84A390 / sub_D701B0 / sub_6ACBE0 /
//  sub_84A4C0 / sub_18FB200 / sub_D6FD80 / sub_D2F740 / sub_659320 /
//  sub_BB1420 / sub_BBD6E0 / sub_7D5330 / sub_7D5650 / nullsub_3625 /
//  nullsub_3626 -- all [remaining stubs]; the bodies are dozens of
//  unimplemented helpers.  The outer call shapes are preserved; the bodies
//  are no-ops.
static DWORD CGuiMaybeReleaseAny(DWORD obj)
{
    (void)obj;
    return 0;
}

//  sub_19E2430 (0x19E2430 - 0x19E243D) -- the release step for the +0xE4
//  container walk (the flock/unflock chain -- [remaining stub]).
static DWORD CGuiMaybeReleaseStep(DWORD obj, int a2)
{
    (void)obj; (void)a2;
    return 0;
}

//  sub_B802C0  forward declaration (the +0x38 gate helper -- the defined
//  shape, implemented below the slot functions).
static int sub_B802C0_stub(void *obj);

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

//  The receive/serialize handler stubs the three pause-debug registrations
//  (sub_6B1F90 / sub_6B3690, sub_6B2770 / sub_6B3780, sub_6B0E70 / sub_6B3890 --
//  all unimplemented): plain no-op stubs keeping the exact signatures
//  (int (int) recv; void (int, int, int, int*) ser).
static int  CGuiPauseDebugRecv1(int a1) { (void)a1; return 0; }
static void CGuiPauseDebugSer1(int a1, int a2, int a3, int *a4) { (void)a1; (void)a2; (void)a3; (void)a4; }
static int  CGuiPauseDebugRecv2(int a1) { (void)a1; return 0; }
static void CGuiPauseDebugSer2(int a1, int a2, int a3, int *a4) { (void)a1; (void)a2; (void)a3; (void)a4; }
static int  CGuiPauseDebugRecv3(int a1) { (void)a1; return 0; }
static void CGuiPauseDebugSer3(int a1, int a2, int a3, int *a4) { (void)a1; (void)a2; (void)a3; (void)a4; }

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
//  teardown path runs (sub_B6CAD0 / sub_B6D4E0 / sub_7D4090 / sub_B9FB50 --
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
        (void)sub_7D4090();                         // sub_7D4090 (implemented)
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

//  CGuiFrameUpdate  (sub_6AF3F0, 0x6AF3F0 - 0x6AF3F0+0x654) -- slot 2, the
//  big frame update (the ~90-call VM / packet-callback chain).  The original's
//  outer guard (VMStateByte() != 0 || sub_71C410()) and the entire chain body
//  (sub_658EE0 / sub_658E80 / sub_71C3F0 / sub_71C4C0 / sub_6ACF00 / sub_6321F0
//  / sub_7D40C0 / sub_BBD2F0 / sub_9F6DF0 / sub_849E30 / sub_BBD6E0 / sub_BB17C0
//  / sub_6ACB40 / sub_849900 / sub_84A090 / sub_D7DC40 / sub_D7C8B0 / sub_D727E0
//  / sub_D72EC0 / sub_DA8DB0 / nullsub_3626 / sub_6AF270 / sub_6ACAD0 /
//  sub_6ACC40 / sub_6ACF00 / sub_7536B0 / sub_673BD0 / sub_6AFB80 / sub_7D4090
//  / sub_7D40C0 / sub_7D5330 / sub_7D5650 -- dozens of unimplemented helpers)
//  are [remaining stubs]; the body is a no-op in this build.  [remaining stub]
static void CGuiFrameUpdate(void *obj)
{
    (void)obj;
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
        //  sub_659320 [remaining stub], KoreGetVMCore + VMEntityOfCore +
        //  EntitySubObject + the vt[1] dispatch, sub_7D4090 (implemented),
        //  sub_BB1420 [remaining stub], sub_BBD6E0 [remaining stub],
        //  sub_6321F0 (implemented trivial getter), sub_B802C0 (implemented
        //  trivial shape), sub_7D5330 / sub_7D5650 [remaining stubs].
        double v12 = 1.0 / g_dbl_1C94068;
        *(float *)(o + 0xC0) = (float)(((double)0 - (double)*(float *)(o + 0xC4)) * v12);
        *(float *)(o + 0xC4) = 0.0f;                 // (float)sub_659320() -- stub
        *(DWORD *)(*(DWORD *)(o + 0x20) + 8) = 0;

        int core = KoreGetVMCore();
        int entity = VMEntityOfCore(core);
        int subObj = EntitySubObject((void *)entity);
        int slot4 = (int)(*(int (__thiscall **)(int))(*(DWORD *)subObj + 4))(subObj);
        if (slot4 == 7)
            (void)CGuiMaybeReleaseAny(0);            // sub_7D5330 [remaining stub]
        else
        {
            //  sub_7D4090 (implemented): the this-object store -- the frontend
            //  this back-pointer.
            int mgr = sub_7D4090();
            (void)CGuiMaybeReleaseAny(*(DWORD *)(mgr + 0x18));   // sub_BB1420 [remaining stub]
        }

        //  sub_6321F0 -> the release gate (implemented trivial getter) + the
        //  sub_B802C0 gate (implemented trivial shape).
        if (sub_6321F0() != 0 && sub_B802C0_stub((void *)*(DWORD *)(o + 0x38)) != 0)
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
        //  sub_71C410 (implemented trivial getter) + the +0x20 block zeroing.
        if (sub_71C410() != 0)
        {
            *(DWORD *)(*(DWORD *)(o + 0x20) + 8) = 0;
            //  sub_B802C0/sub_6321F0/the vt[12] dispatch -- [remaining stubs]
            if (sub_6321F0() != 0 && sub_B802C0_stub((void *)*(DWORD *)(o + 0x38)) != 0)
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
//  (sub_D73BC0 / sub_D9AFA0 / sub_84AD90 / sub_6B6190 -- all [remaining
//  stubs]) are documented; the direct LHFree/InterlockedDecrement/dispatch
//  steps are faithful.  [NOT byte-identical] placement-dependent (the E8
//  calls + the LHHeap addrs).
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

    //  +0x40: sub_D9AFA0 [remaining stub].
    CGuiMaybeReleaseAny(*(DWORD *)(o + 0x40));   // sub_D9AFA0 [remaining stub]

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
//  self-ref block chain (the sub_19E2430 [remaining stub] release per step),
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
        //  sub_19E2430(v2[2], 1) -- the release step [remaining stub]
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

//  sub_B802C0  (0xB802C0 - 0xB802F3) -- the +0x38 gate helper (the defined
//  shape -- the original checks *(this) >= 1.0 && the 4-byte flag set at +0xC/
//  +0xD/+0xE/+0xF against the globals byte_1DD2D96/+0xE/+0xD/+0xF; the
//  globals are [remaining stubs], so this returns the first clause alone).
static int sub_B802C0_stub(void *obj)
{
    //  byte_1DD2D94/95/96/97 -- [remaining stub] globals (unknown original
    //  values, never set in this build).  Return the faithful first clause
    //  (the float >= 1.0 gate) alone, with the 4-byte set as documented.
    if (obj == 0)
        return 0;
    return ((float *)obj)[0] >= 1.0f ? 1 : 0;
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


//  sub_72C090  (0x72C090 - 0x72C193)  -- the +0x1C string-collection "replay"
//  preamble (the +0x20 self/free chain): the container member block (this =
//  the +0x1C self-tag slot), the payload-carrying +0x20 insert through
//  sub_7276F0, the +0x28 find-or-insert walk (sub_726B70 -- [remaining stubs]),
//  and the CreateBankStringElement call.  Deep dependency chain (sub_7276F0 /
//  sub_726B70 / CreateBankStringElement -- [remaining stubs]).  [remaining stub]
static DWORD *sub_72C090_stub(DWORD *a2)
{
    (void)a2;
    return 0;
}


//  sub_72BBC0  (0x72BBC0 - 0x72BD60)  -- the +0x1C impl-side phase codec:
//  the +0x1C collection's inner-element codec over the container's range
//  (the +0x20 count/capacity pair, sub_7276F0, sub_72B660 -- [remaining
//  stubs]), the object flag-byte re-check (sub_4C5CF0 -- [remaining stub])
//  and the ElementInsert hand-off.  Deep dependency chain (sub_7276F0 /
//  sub_72B660 -- [remaining stubs]).  [remaining stub]
static int sub_72BBC0_stub(DWORD *object, DWORD *a2)
{
    (void)object; (void)a2;
    return 0;
}


//  sub_726D00  (0x726D00 - 0x726D80)  -- the +0x20 payload-write codec: reads
//  the flag byte at [object + 4] (and the +0x05 slot), dispatches the object's
//  vtable slot 3 (thiscall, the {payload, size} byref on the stack) and stores
//  the bool result at [object + 4].  Deep dependency chain (the object's vt[3]
//  slot -- [remaining stub]).  [remaining stub]
static int sub_726D00_stub(DWORD *object, int *byref)
{
    (void)object; (void)byref;
    return 0;
}


//  the pipeline helpers (sub_4C5CF0_stub / sub_724C40_stub / CursorBootstrap)
//  are defined further down the file; forward-declare them here.
static int sub_4C5CF0_stub(DWORD *object, int *buffer);
static int sub_724C40_stub(DWORD *object, int *buffer);
static DWORD *CursorBootstrap(DWORD *v39);

//  sub_72B820 / sub_72A280 -- the out-iterator slot advance / the deep close-out
//  for the +0x1C string-collection deep replay (forward declarations; defined
//  further down the file next to the SyncBankStringCollection helpers).
static int *sub_72B820_stub(DWORD *v39, int *byref);
static void sub_72A280_stub(DWORD *v39, int *v34, DWORD *selfBlock, int a4, DWORD *a5, int a6);


//  SyncStringMemberReplay  (sub_72CE80, 0x72CE80 - 0x72D0AA)  -- the +0x1C
//  string-collection member sync (a1 = the object as the stack arg, a2 =
//  the container's +0x1C slot on the stack, stdcall).  Outer structure
//  faithful: the +0x20 self/free chain (sub_72C090 -- [remaining stub]), the
//  object flag-byte codec (sub_4C5CF0 -- [remaining stub]) and the
//  0x5B010000 sentinel check, the impl-side phase (sub_72BBC0 -- [remaining
//  stub]), the cursor bootstrap (sub_728270 -- implemented as CursorBootstrap)
//  + the CreateBankStringElement insert loop (the out-slot write via
//  sub_72B820 -- [remaining stub]), the +0x10/+0x14 guard walk (invalid-param
//  guards faithfully kept, the out-slot write via sub_72B820 -- [remaining
//  stub]), the deep close-out (sub_72A280 -- [remaining stub]) and the tail
//  container-decode codec (sub_724C40 -- [remaining stub]).  Returns the flag
//  byte at [object + 4] (0 when the sentinel is not confirmed).  [NOT
//  byte-identical] placement-dependent (the E8 calls to CreateBankStringElement /
//  LHAlloc / LHFree + the __security_cookie prologue).
static int SyncStringMemberReplay(DWORD *object, const void *containerMember)
{
    DWORD *a2 = (DWORD *)containerMember;

    //  the +0x20 self/free chain (sub_72C090 -- [remaining stub])
    (void)sub_72C090_stub(a2);

    //  the object flag-byte codec (sub_4C5CF0 -- [remaining stub])
    int v19 = 0;
    if (*(BYTE *)((char *)object + 4) != 0)
        *(BYTE *)((char *)object + 4) = (BYTE)sub_4C5CF0_stub(object, &v19);

    //  the 0x5B010000 sentinel check -- the deep replay only proceeds when the
    //  codec wrote the sentinel marker
    if (v19 != (int)0x5B010000)
        return 0;

    //  the impl-side phase (sub_72BBC0 -- [remaining stub])
    if (*(BYTE *)((char *)object + 4) != 0)
    {
        int v4 = sub_72BBC0_stub(object, a2);
        *(BYTE *)((char *)object + 4) = (BYTE)v4;
        if (v4 != 0)
            *(BYTE *)((char *)object + 4) = (BYTE)sub_4C5CF0_stub(object, &v19);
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
            //  the +0x20 payload-write codec (sub_726D00 -- [remaining stub])
            (void)sub_726D00_stub(object, &v19);

            if (*(BYTE *)((char *)object + 4) != 0)
            {
                //  the flag-byte re-check (sub_4C5CF0 -- [remaining stub])
                int v7 = (int)sub_4C5CF0_stub(object, (int *)((char *)bankStringElement + 8));
                *(BYTE *)((char *)object + 4) = (BYTE)v7;
                if (v7 != 0)
                    *(BYTE *)((char *)object + 4) = (BYTE)sub_4C5CF0_stub(object, (int *)((char *)bankStringElement + 4));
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

            //  the out-iterator slot write (sub_72B820 -- [remaining stub])
            int *v11 = sub_72B820_stub(v39, &v19);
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
            *(DWORD *)(v12 + 4) = *(DWORD *)sub_72B820_stub(v39, (int *)(v12 + 4));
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

        //  the deep close-out (sub_72A280 -- [remaining stub])
        sub_72A280_stub(v39, (int *)v17, (DWORD *)v39[0], 0, (DWORD *)v39[0], 0);
        //  the close-out frees the cursor block and the self tag block
        if (v39[6] != 0)
            LHFree((void *)v39[6]);
        if (v39[0] != 0)
            LHFree((void *)v39[0]);
    }

    //  the tail container-decode codec (sub_724C40 -- [remaining stub])
    if (*(BYTE *)((char *)object + 4) != 0)
        *(BYTE *)((char *)object + 4) = (BYTE)sub_724C40_stub(object, (int *)((char *)a2 + 0x38));
    return *(BYTE *)((char *)object + 4);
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
        // -- the per-record entry update (deep-chain stub); never executed here.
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
        // the self-assign path (sub_435A80(offset + v5, -1) + sub_435A80(0, offset)):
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
// finalize: release the self-ref wrapper (the 4-byte LHAlloc(4) block) and the
// wide string's heap buffer (if cap >= 8), then reset the string to the empty SSO
// layout.  The wrapper's entry-release loop (sub_6230B0) is a no-op in this build --
// the wrapper's entries are never populated (the per-record entry loop is dead).
static void SpeechBankRecordMountFinalize(F3WString *v34, DWORD *selfRef)
{
    if (selfRef != 0)
    {
        // the wrapper's entries are never populated (the per-record entry loop is
        // dead) -- the original calls sub_6230B0(v2, [v34+0x34]) on the (null) range.
        LHFree((void *)selfRef);   // the self-ref block
    }
    if (v34->cap >= 8)
        LHFree((void *)v34->u.ptr);   // the wide string's heap buffer
    v34->len = 0;
    v34->cap = 7;
    v34->u.buf[0] = 0;
}

// SpeechBankRecordMountReload  (sub_18FAED0, 0x18FAED0 - 0x18FAF7E) -- the reload
// path's per-record dispatch: the +0x1C heap-manager slot + the audio-pack building
// chain (sub_145E6A0 -- the audio-pack builder) plus the shared-slot free path
// (sub_145D520 -- CopySharedSlot).  Deep dependency chain -- out of scope here.
// Stub: returns the null out-slot (the same result the original produces in this
// build -- no provider is ever matched).
static F3SharedBuffer **SpeechBankRecordMountReload(char **recordNameSlot)
{
    (void)recordNameSlot;
    return 0;   // no provider matched (empty archive collection)
}

// SpeechBankRecordMountReloadDispatch  (sub_42D3D0, 0x42D3D0 - 0x42D366) -- the reload
// path's vector-insert dispatch: the +0x14/+0x18/+0x1C record-array steps
// (sub_42E790 -- sub_42FD30 vector insert) and the plain append (*v4 = *a2;
// v1[6] = v4 + 1).  Deep dependency chain (sub_42E790 -- sub_42FD30) -- out of scope.
// Stub: the v1[6] append + the vtable release of the out-slot entry.
static DWORD SpeechBankRecordMountReloadDispatch(F3SharedBuffer **outSlot)
{
    (void)outSlot;
    return 0;
}

// SpeechBankRecordMount  (0x61B990 - 0x61BCB4) -- the per-record "speech.adb" mount +
// entry dispatch (the record-name walk over the [1DBD0F8, 1DBD0FC) table of 36-byte
// records, the name compare, the "speech.adb" shared-slot build + the per-position
// toupper prefix test, the collection mount (FileSubsysMountCollection with the
// sub_61B920 callback), the per-element heap-manager / entry dispatches (dead: the
// begin/end entry iterators are always 0), and the reload path (sub_18FAED0 +
// sub_42D3D0).  Deep dependency chain (sub_145E440 / sub_145E6A0 / sub_625720 /
// sub_42FD30 / sub_145D520) -- the per-element dispatch and the reload path are
// documented stubs.
//  [NOT byte-identical] placement-dependent (the E8 calls + the entry vtable
//  slot-2 dispatch + the __security_cookie prologue).
//  the record-array start/end (0x1DBD0F8 / 0x1DBD0FC) -- the static
//  pair standing in for the globals that live in gamemain_banks.cpp
static DWORD g_dword_1DBD0F8 = 0;   // 0x1DBD0F8
static DWORD g_dword_1DBD0FC = 0;   // 0x1DBD0FC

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

            DWORD *selfRef = (DWORD *)LHAlloc(4);   // the self-ref block
            DWORD *selfRefSlot = selfRef;           // v37 -- the local slot holding the block pointer
            if (selfRef != 0)
                *selfRef = (DWORD)&selfRefSlot;     // the block contains the slot's address
            else
                selfRefSlot = 0;

            F3WString recordWide;                  // v27 -- the record-name wide string
            const char **recordSlot = (const char **)((char *)v1 + 4);   // the record's +4 word
            const char *recordNameStr = (*recordSlot != 0) ? *recordSlot : "";
            F3WStringFromAnsi(&recordWide, recordNameStr);
            SpeechBankWideAssign(&mountWide, &recordWide, 0, 0xFFFFFFFFu);

            // the record-name wide string's heap-buffer free (the original's
            // "if (v28 >= 8) LHFree()" -- the cap/len check against the record-name
            // wide string's capacity)
            if (recordWide.cap >= 8)
                LHFree((void *)recordWide.u.ptr);

            // === the collection mount (FileSubsysMountCollection with sub_61B920)
            void *fs = GetFileSubsystem(0);
            void *outEntry = 0;
            FileSubsysMountCollection(fs, &outEntry,
                                      (unsigned char (__cdecl *)(int, int))SpeechBankRecordMountCallback,
                                      (int)&mountWide);
            if (outEntry != 0)
                ((void (__stdcall *)(void *))F3_VT(outEntry)[2])(outEntry);   // vtable slot 2

            // === the per-element loop -- dead (the begin/end iterators are always 0).
            // The original's head checks are reproduced (the not-allocated case fires
            // the invalid-parameter check).
            if (selfRefSlot == 0)
                F3InvalidParam();                    // the original fires this when the wrapper is null
            else if (selfRefSlot != selfRef)
                F3InvalidParam();

            // === the wide-string finalize (sub_624A10)
            SpeechBankRecordMountFinalize(&mountWide, selfRef);
        }
        else
        {
            // === the reload path (v8 == 0 -- the record name does not prefix-match)
            void *hm = GetHeapManager();            // the 144-byte manager (getter)
            (void)hm;
            // sub_18FAED0(a1: v1 + 1) -- the per-record reload (deep-chain stub:
            // sub_145E6A0 -- the audio-pack building / OpenMemoryFile chain)
            F3SharedBuffer **outEntry = SpeechBankRecordMountReload((char **)((char *)v1 + 4));
            // sub_42D3D0(a1: &v26) -- the reload dispatch (deep-chain stub: the vector
            // insert core via sub_42E790 -- sub_42FD30)
            (void)SpeechBankRecordMountReloadDispatch(outEntry);
        }
    }
}


//  sub_4C5CF0 (0x4C5CF0 - 0x4C5D4F) -- the object-flag codec: reads the byte
//  at [object + 5]; when it is zero, calls the object's vtable slot 3
//  (thiscall, the buffer on the stack) with the flag-byte out-buffer; when it
//  is nonzero, calls the same slot then byte-swaps the first 4 bytes of the
//  buffer via sub_4C6770.  Returns (slot_result == 0) as a bool (stored as a
//  byte by the caller).  Deep dependency chain (the object's vtable slot 3 --
//  [remaining stub]).  [remaining stub]
static int sub_4C5CF0_stub(DWORD *object, int *buffer)
{
    (void)object; (void)buffer;
    return 0;
}


//  sub_724C40 (0x724C40 - 0x724CD3) -- the container-decode codec: reads the
//  byte at [object + 5]; when it is zero, calls the object's vtable slot 3 and
//  returns (result == 0); otherwise calls the slot, byte-swaps the first 4
//  bytes of the buffer (the byte at [buffer + 3] becomes the low byte, etc.),
//  and returns (result != 0) flipped.  Deep dependency chain (the object's
//  vtable slot 3 -- [remaining stub]).  [remaining stub]
static int sub_724C40_stub(DWORD *object, int *buffer)
{
    (void)object; (void)buffer;
    return 0;
}


//  sub_7282F0 (0x7282F0 - 0x72836F) -- the +0x94 payload sync step: when the
//  flag byte ([object + 4]) is nonzero, re-checks it via sub_4C5CF0, then
//  either cancels the excess via sub_726740 or erases the excess via
//  sub_435A80, then writes the payload word via sub_7245D0.  Deep dependency
//  chain (sub_4C5CF0 / sub_726740 / sub_435A80 / sub_7245D0 -- [remaining
//  stubs]).  [remaining stub]
static int sub_7282F0_stub(DWORD *object, DWORD *buffer)
{
    (void)object; (void)buffer;
    return 0;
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


//  sub_72D700  (0x72D700 - 0x72D77B)  -- the +0x74 object-flag decode step:
//  writes the 4 dwords at the out buffer (the zeroed +0x00/+0x16/+0x1C/+0x20
//  slots), LHAlloc(4) the self-referencing 4-byte block into the +0x04 slot,
//  and when the flag byte at [object + 4] is nonzero, re-checks it via
//  sub_72D0B0 (the object-flag codec cousin -- [remaining stub]).  Deep
//  dependency chain (sub_72D0B0 / sub_724C40 / sub_72BD10 -- [remaining stubs]).
//  [remaining stub]
static DWORD *sub_72D700_stub(DWORD *object, DWORD *buffer)
{
    (void)object;
    buffer[0] = 0;
    buffer[1] = 0;
    buffer[2] = 0;
    buffer[3] = 0;
    buffer[4] = 0;
    buffer[5] = 0;
    buffer[6] = 0;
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


//  sub_727430  (0x727430 - 0x7274B8)  -- the +0x58 vector replay: this =
//  the block's word[1] slot (the base-pointer slot, in ECX); the stack args
//  are the out-buffer (2 dwords), the count, the capacity.  The preamble
//  checks the count/capacity pair (block[4] <= block[5] -- the original
//  calls __invalid_parameter_noinfo on both guards), writes the out-buffer
//  words (out[0] = this[0] = block[1], the base pointer; out[1] = the count,
//  block[4]), and -- when the count differs from the capacity -- rewrites the
//  block's word[5] with the replay's end pointer (the 12-byte slot-table
//  memmove via sub_724740 -- [remaining stub]).  Returns the out-buffer.
//  [remaining stub]  -- the end-pointer rewrite / memmove is left dormant in
//  this build; the outer out-buffer writes are the outer-facing shape parity.
static DWORD *sub_727430_stub(DWORD *this_, DWORD *out)
{
    (void)this_;
    out[0] = 0;
    out[1] = 0;
    return out;
}


//  sub_727AC0  (0x727AC0 - 0x727B59)  -- the +0x58 word-mutation step: the
//  flag-byte re-check (sub_4C5CF0 -- [remaining stub]) when [object + 4] is
//  non-zero, then the three staged word-mutations of [object + 4] (the
//  sub_4C71E0 helpers -- [remaining stub], and sub_4C7190 -- [remaining
//  stub]).  Takes the object as the ECX this and the out-buffer on the stack;
//  returns the flag byte from [object + 4].  [remaining stub]
static int sub_727AC0_stub(DWORD *object)
{
    (void)object;
    return 0;
}


//  SyncNameBufferSlotMemberReplay  (sub_72B9A0, 0x72B9A0 - 0x72BA90)  -- the
//  +0x58 member sync (a1 = the object as the stack arg, a2 = the container's
//  +0x58 slot on the stack, stdcall).  The preamble checks the count/capacity
//  pair (block[4] <= block[5] -- the original checks it twice, once per
//  invalid-parameter guard; merged into one); the +0x58 vector replay
//  (sub_727430 -- [remaining stub]) writes out[0] = the base pointer (block[1])
//  and out[1] = the count (block[4]); when the flag byte at [object + 4] is
//  non-zero, it is re-checked via sub_4C5CF0 (the object-flag codec --
//  [remaining stub]) -- out[1] is the insert count.  When the count is
//  non-zero, the loop runs: the count is decremented, the flag byte is
//  re-checked (the same sub_4C5CF0 -- [remaining stub]), the hash is computed
//  via VectHashNone (0x7285F0 -- [implemented]), the flag byte is re-checked
//  via sub_727AC0 (the word-mutation step -- [remaining stub]) and the key is
//  written through FindOrInsertNameBufferSlot (0x72B400 -- [implemented])
//  before the count hits zero.  The loop is dormant in this build (the +0x58
//  vector replay leaves out[1] at 0 with the stub leaves, so the `v2 == 0`
//  gate skips it), matching the SyncSubNodeMemberReplay / SyncNameMapMemberReplay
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

    //  sub_727430 -- [remaining stub]: the +0x58 vector replay.  The original
    //  writes out[0] = this[0] (the base pointer, block[1]) and out[1] = the
    //  count (block[4]), then rewrites the block's word[5] with the replay's
    //  end pointer (the 12-byte slot-table memmove via sub_724740 --
    //  [remaining stub]).  With the stub, the out-buffer is left with only
    //  out[0] = the base pointer and out[1] = 0 -- the loop gate below skips
    //  the body, so the replay stays dormant.
    out[0] = block[1];                          // out[0] = the base pointer (block[1])
    sub_727430_stub(block + 1, out);            // the stub leaves out[0]/out[1] as-is

    //  The flag-byte re-check (sub_4C5CF0 -- [remaining stub]).
    if (*(BYTE *)(obj + 4) != 0)
        *(BYTE *)(obj + 4) = (BYTE)sub_4C5CF0_stub(object, (int *)out);

    //  The loop variables: out[1] = the insert count (0 with the stub leaves).
    int v2 = (int)out[1];
    if (v2 == 0)
        return *(BYTE *)(obj + 4);

    //  The insert loop -- dormant in this build: the count is 0 with the
    //  stub leaves, so the gate above guarantees this body never runs.  The
    //  body below is the original loop for shape parity: the count is
    //  decremented, the flag byte is re-checked via sub_4C5CF0 (the same
    //  object-flag codec -- [remaining stub]), the hash is computed via
    //  VectHashNone ([implemented]), the flag byte is re-checked via
    //  sub_727AC0 ([remaining stub]) and the key is written through
    //  FindOrInsertNameBufferSlot ([implemented]) before the count hits zero.
    DWORD v9[2];
    v9[0] = (DWORD)v2;                          // [0] = the count
    v9[1] = (DWORD)block;                       // [1] = the block pointer
    for (;;)
    {
        --v2;
        if (*(BYTE *)(obj + 4) != 0)
            *(BYTE *)(obj + 4) = (BYTE)sub_4C5CF0_stub(object, (int *)&v2);
        VectHashNone(&out[0]);                  // the hash over the out-buffer (clobbers out[0]/out[1])
        if (*(BYTE *)(obj + 4) != 0)
            *(BYTE *)(obj + 4) = (BYTE)sub_727AC0_stub(object);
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
//  flag byte at [object + 4] is non-zero, it is re-checked via sub_4C5CF0 (the
//  object-flag codec -- [remaining stub]); the buffer's first dword (v3) is
//  the insert count.  When the count is non-zero, the loop runs: the count is
//  decremented, the decode step runs (sub_72D700 -- [remaining stub]) and the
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

    //  The flag-byte re-check (sub_4C5CF0 -- [remaining stub]).
    if (*(BYTE *)(obj + 4) != 0)
        *(BYTE *)(obj + 4) = (BYTE)sub_4C5CF0_stub(object, (int *)v18);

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
        //  The decode step (sub_72D700 -- [remaining stub]) writes the
        //  buffer and returns it (the same buffer).
        DWORD *v7 = sub_72D700_stub(object, v11);
        //  The insert step (sub_72D520 -- [remaining stub]) writes the
        //  out-iterator {tag, node} into the out buffer and returns it.
        DWORD *out = sub_72D520_stub(tree, v7, v5, v6, &v14);
        DWORD it[2];
        it[0] = out[0];
        it[1] = out[1];
        SubNodeIterNext(it);
        //  The original's two bare LHFree() calls after the iterator advance
        //  are dead code: the flag buffer's +16/+20 slots are zeroed by
        //  sub_72D700 every iteration, so neither branch is taken (no heap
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
//  flag byte at [object + 4] is nonzero, it is re-checked via sub_4C5CF0 (the
//  object-flag codec -- [remaining stub]); the buffer's first dword (v6) is
//  the insert count.  When the count is nonzero, the loop runs: the flag byte
//  is re-read, the count decremented, and the decode / payload steps run
//  (sub_724C40 / sub_7282F0 -- [remaining stubs]) before the out-iterator is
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

    //  The flag-byte re-check (sub_4C5CF0 -- [remaining stub]).
    if (*(BYTE *)(obj + 4) != 0)
        *(BYTE *)(obj + 4) = (BYTE)sub_4C5CF0_stub(object, (int *)v22);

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
        int v14 = 0;
        if (v8 != 0)
        {
            int v9 = sub_724C40_stub(object, &v14);
            *(BYTE *)(obj + 4) = (BYTE)v9;
            if (v9 != 0)
                *(BYTE *)(obj + 4) = (BYTE)sub_7282F0_stub(object, (DWORD *)&v14);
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

//  sub_72B820 -- the out-iterator slot advance for the +0x1C string-collection
//  deep replay.  Deep dependency chain (sub_72AD70 -- the cursor advance:
//  sub_728EE0 (the cursor insert/link walk) / sub_724290 (the sentinel walk) /
//  sub_7223C0 (the compare) / sub_72A190 (the find-or-insert) -- each with its
//  own chain) -- out of scope.  [remaining stub]
static int *sub_72B820_stub(DWORD *v39, int *byref)
{
    (void)v39; (void)byref;
    return 0;
}

//  sub_72B660 -- the impl-side insert for the +0x1C string-collection deep
//  replay.  Deep dependency chain (sub_725D10 (the binary search) / sub_72AC30
//  (the insert) -- each with its own chain) -- out of scope.  [remaining stub]
static int *sub_72B660_stub(DWORD *v32, int *byref)
{
    (void)v32; (void)byref;
    return 0;
}

//  sub_72A280 -- the deep close-out for the +0x1C string-collection replay.
//  Deep dependency chain (sub_725900 (the cursor-list free) / sub_724320 (the
//  sentinel walk) / sub_729210 (the path copy)) -- out of scope.  [remaining
//  stub]
static void sub_72A280_stub(DWORD *v39, int *v34, DWORD *selfBlock, int a4, DWORD *a5, int a6)
{
    (void)v39; (void)v34; (void)selfBlock; (void)a4; (void)a5; (void)a6;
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
    //  insert path and passed to the tail's close-out (sub_72A280)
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
        int *v15 = sub_72B820_stub(v39, &v36);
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
        int *v15b = sub_72B820_stub(v39, &v36);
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

    //  the deep close-out (sub_72A280 -- [remaining stub]) and the tail
    sub_72A280_stub(v39, (int *)v34, (DWORD *)v39[0], 0, (DWORD *)v39[0], 0);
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
//  sub_72B820 / sub_72B660 / sub_72A280 steps [remaining stubs]) is now
//  implemented; only the SyncNameMapCollection find-or-insert step (sub_5AA1A0)
//  remains a no-op stub.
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
//  The only remaining deep leaf (CollectionRangeConsume = sub_576EC0) is a
//  [remaining stub] -- its transitive chain (sub_576480 / sub_577280 and the
//  leaves behind it) is out of scope, so the recursive structure is
//  reproduced faithfully with that leaf stubbed.  CollectionRangePopulate
//  (sub_576DE0) is implemented (below) too, with its sub_577160 worker documented
//  as a [remaining stub] (the sub_576480 / sub_577380 chains it dispatches are
//  out of scope).  CollectionRangeConsumeTail (sub_576E70) is implemented (below),
//  with its sub_577430 worker documented as a [remaining stub] (the sub_574D10
//  chain it dispatches is out of scope).  CollectionRangePartition (sub_576640) and
//  its deep leaves (sub_576C60 / sub_5770C0 / sub_5775F0) are implemented.
//  [NOT byte-identical] placement-dependent (the E8 calls to the leaves
//  + the recursion + the __security_cookie prologue).
static int CollectionRangeWalk(int a1, int a2, int a3, int a4, int a5, int a6);

//  CollectionRangeConsume  (sub_576EC0, 0x576EC0 - 0x576FEE)  -- the
//  remaining-range consumer: walks the [a3, a5) slot range, refcounts the
//  per-entry shared objects (_InterlockedIncrement at [v+4]), runs the
//  re-dispatch chain (sub_576480 / sub_577280) and decrements the refcount back
//  (_InterlockedDecrement).  Deep dependency chain (sub_576480, sub_577280) --
//  out of scope.  Stub.  [remaining stub]
static int CollectionRangeConsume(int a1, int a2, unsigned int *a3, int a4, unsigned int *a5)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5;
    return 0;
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

// 0x1DB1160 (dword_1DB1160): the owner-list container for
// WideLoadElementDispatch2 -- self-referencing: +0 = &container, +4 = the head
// node (cleared to the container itself after the OwnerListDestroy pass; the +4
// slot is also the wide-load flag at dword_1DB1164), +8 = &container.
static DWORD g_dword_1DB1160[3] = { 0 };

// 0x1DB11A8 (dword_1DB11A8): the owner-list container for
// WideLoadElementDispatch3 -- self-referencing: +0 = &container, +4 = the head
// node (cleared to the container itself / written 0 as the flag slot
// dword_1DB11AC by WideLoadElementDispatch3), +8 = &container.  The original
// passes [container+4] (the head node) as OwnerListDestroy's stack arg and the
// 0x1DB1190 global's address in ecx -- the ecx owner is propagated to the
// recursion but never read inside the body, so it is unrepresented here.
static DWORD g_dword_1DB11A8[3] = { 0 };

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

    int result = (int)((int (__thiscall *)(DWORD *, int))vt[8])(o, v7);
    if ((BYTE)result != 0)
    {
        if (v7 > 0)
        {
            while (1)
            {
                o[4] = o[1];                                // +0x10 = +0x04
                ((void (__thiscall *)(DWORD *, DWORD *, int *))vt[7])(o, (DWORD *)((BYTE *)o + 12), (int *)&o[5]);
                int *v10 = (int *)&o[5];
                if ((int)o[5] >= v7)
                    v10 = &a3;
                int v11 = *v10;                              // the bytes to consume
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
        ((void (__thiscall *)(DWORD *, char *, int))vt[9])(o, dst, v7);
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

//  sub_19056A0  (0x19056A0 - 0x190571E)  [remaining stub] -- the per-element
//  build: builds the block via the owner-list chain (sub_548EC0) and the
//  LHAlloc-built self-referencing destructor block (sub_54AD70).  Out of scope
//  -- its deep chain (sub_548EC0 / sub_1905630 / sub_54AD70 / sub_1913CF0 /
//  sub_535C20 / sub_1A2BB40 / sub_535860) is not modeled in this build, so the
//  built block stays null, the lpAddend stays null, and the caller skips the
//  vtable dispatch (the original dispatches the slot at +0x18 of the built
//  block; with the stub chain there is no block).
static void sub_19056A0(DWORD *outSlot, DWORD word, DWORD *lpAddendOut)
{
    (void)word;
    *outSlot = 0;                                                  // the built block (a1[0])
    *lpAddendOut = 0;                                              // the lpAddend (a1[1])
}

//  WideLoadElementDispatch  (0x1913F40 - 0x1914088)  -- the wide-load dispatch-
//  chain element consumer/dispatcher over the 40-byte NFile::CFileDataInputStream
//  object: the owner-list cleanup pass (the OwnerListDestroy destroyer over the
//  container's head node + the self-referencing container re-arm), the 4-byte
//  element consumption (the +0x14 count / +0x0C data pointer / +0x04 counter
//  window, with the StreamBufferRead refill when the window holds fewer than
//  4 bytes), the byte-swapped count on the +0x18 flag, and the per-element
//  build-and-dispatch loop (the sub_1904B30 element consume + the sub_19056A0
//  build + the vtable slot-0x18 dispatch with (this, 1, 1) + the lpAddend
//  refcount release).  The original is __thiscall + retn with the
//  __security_cookie prologue (this in ECX, result in EAX).  In this build
//  the per-element build (sub_19056A0) and the dispatch chain are
//  [remaining stub]s, so the loop reduces to the per-element consume + the
//  stubbed build (outBlock = 0, lpAddend = 0) and never reaches the vtable
//  dispatch; the owner-list cleanup is implemented (OwnerListDestroy).
//  [NOT byte-identical] placement-dependent (the E8 calls to OwnerListDestroy /
//  StreamBufferRead / sub_1904B30 / sub_19056A0 + the InterlockedDecrement IAT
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

            // --- the per-element build (sub_19056A0) ---
            // In this build the build chain is [remaining stub]: the built block
            // and the lpAddend both stay null, so the dispatch path below is
            // unreachable.
            DWORD outputBlock = 0;                                  // a1[0]
            DWORD lpAddend = 0;                                     // a1[1]
            sub_19056A0(&outputBlock, newWord, &lpAddend);     // [remaining stub]

            if (lpAddend != 0)
            {
                // --- the vtable dispatch at slot +0x18 (this, 1, 1) ---
                // [remaining stub] -- only reachable when sub_19056A0 builds a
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


//  sub_190D070  (0x190D070 - 0x190D0E5)  [remaining stub] -- the per-element
//  build: builds the block via the owner-list chain (sub_548EC0) and the
//  LHAlloc-built self-referencing destructor block (sub_54AD70).  Out of scope
//  -- its deep chain (sub_548EC0 / sub_190CE10 / sub_51D5D0 / sub_1913440 /
//  sub_51D550) is not modeled in this build, so the built block stays null,
//  the lpAddend stays null, and the caller skips the vtable dispatch (the
//  original dispatches the slot at +0x14 of the built block; with the stub
//  chain there is no block).
static void sub_190D070(DWORD *outSlot, DWORD word, DWORD *lpAddendOut)
{
    (void)word;
    *outSlot = 0;                                                  // the built block (a1[0])
    *lpAddendOut = 0;                                              // the lpAddend (a1[1])
}

//  WideLoadElementDispatch2  (0x1913690 - 0x19137D8)  -- the wide-load
//  dispatch-chain element consumer/dispatcher over the 40-byte NFile::CFileDataInputStream
//  object (the same per-element consume/build/dispatch shape as
//  WideLoadElementDispatch but with its own owner-list container
//  (0x1DB1160), its own consume/build helpers (sub_190C460 / sub_190D070) and
//  the +0x14 vtable slot):
//  the owner-list cleanup pass (OwnerListDestroy), the
//  self-referencing container re-arm (0x1DB1160 +4/+0/+8 -> &container, the flag
//  at 0x1DB1164 = 0), the 4-byte element consumption (the +0x14 count / +0x0C data
//  pointer / +0x04 counter window, with a second bookkeeping pass and a
//  StreamBufferRead refill when the window holds fewer than 4 bytes), the
//  byte-swapped word on the +0x18 flag (a full bswap), and the per-element
//  build-and-dispatch loop (the sub_190C460 element consume -- identical
//  algorithm to WideLoadElementConsume, reused as the static helper
//  WideLoadElementConsume -- and the sub_190D070 build -- [remaining stub; its
//  deep chain sub_548EC0 / sub_190CE10 / sub_51D5D0 / sub_1913440 / sub_51D550 is
//  not modeled, so the built block and the lpAddend both stay null and the vtable
//  slot +0x14 dispatch at (this, 1, 1) is unreachable) + the lpAddend refcount
//  release: InterlockedDecrement, the destructor call and the heap-table free on
//  zero).  The original is __thiscall + retn with the __security_cookie prologue
//  (this in ECX, result in EAX).
//  [NOT byte-identical] placement-dependent (the E8 calls to OwnerListDestroy /
//  StreamBufferRead / WideLoadElementConsume / sub_190D070 + the
//  InterlockedDecrement IAT slot + the high-VA globals g_dword_1DB1160).
static LONG WideLoadElementDispatch2(void *this_)
{
    DWORD *o = (DWORD *)this_;

    // --- the owner-list cleanup pass (OwnerListDestroy) ---
    OwnerListDestroy((void *)g_dword_1DB1160[1]);                 // the owner-list cleanup pass

    // --- re-arm the self-referencing container + clear the wide-load flag ---
    g_dword_1DB1160[1] = (DWORD)g_dword_1DB1160;                    // +4 = &container
    g_dword_1DB1160[1] = 0;                                         // +4 = the flag (dword_1DB1164) = 0
    g_dword_1DB1160[0] = (DWORD)g_dword_1DB1160;                    // +0 = &container
    g_dword_1DB1160[2] = (DWORD)g_dword_1DB1160;                    // +8 = &container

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

            // --- the per-element build (sub_190D070) ---
            // In this build the build chain is [remaining stub]: the built block
            // and the lpAddend both stay null, so the vtable dispatch below is
            // unreachable.
            DWORD outputBlock = 0;                                  // a1[0]
            DWORD lpAddend = 0;                                     // a1[1]
            sub_190D070(&outputBlock, newWord, &lpAddend);     // [remaining stub]

            if (lpAddend != 0)
            {
                // --- the vtable dispatch at slot +0x14 (this, 1, 1) ---
                // [remaining stub] -- only reachable when sub_190D070 builds a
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


static void sub_1912E10(void *this_) { (void)this_; }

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
    sub_1912E10(o);                                              // sub_1912E10 [remaining stub]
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
//  five sub-dispatch chain (ReadMarkerFloat / WideLoadElementDispatch / WideLoadElementDispatch2 / sub_1912E10 /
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
