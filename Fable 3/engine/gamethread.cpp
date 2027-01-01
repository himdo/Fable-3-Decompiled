// Fable 3 — game thread module implementation (GameThread, 0x615380, plus
// its module-private globals, SEH handlers, and stub callees).

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS   // original used _snwprintf
#endif

#include "gamethread.h"
#include "engine.h"               // SetThreadName
#include "framework/framework.h"  // FrameworkInit
#include "common/common.h"        // LHAlloc / LHFree
#include "save/save.h"            // SetSaveGamePath
#include "object_registry.h"      // F3ObjReg / SetDebugTrace / F3ReleaseSehRef
#include "manager.h"              // SetManager / DisposeManager / CManagerWin32Ctor
#include "gameengine.h"           // CGameEngineCtor
#include "gamemain.h"             // RunFrontEnd
#include "netinit.h"              // g_dword_1DC2550/554 + CNetManagerShutdown
#include "xlip.h"                 // ReleaseLipCultures / ReleaseLipRuntime
#include "luavm.h"                // WorkerChannelFlushIndex / ResumeIndex / SetGameflowScriptState
#include "worker.h"               // ClearCurrentThreadId

#include <windows.h>
#include <string.h>
#include <wchar.h>
#include <stdio.h>
#include <process.h>              // _beginthread

// 0x1DBD008: 1 when the shared-memory blob was loaded, 0 otherwise.
static BYTE  g_byte_1DBD008 = 0;
// 0x1DBD010 / 0x1DBD014: the "wrong executable" message-box string keys
// (title / body). Defined + populated in common.cpp (the LocaleInit static
// ctor, which runs before main) and declared in common/common.h (included
// above). See locale_static_ctor_callpath.md.

// Placeholder vtables for the two objects created on the game thread.
static void *g_CFableWindowsDebugHandlerVtable[4] = { 0 };
static void *g_CDebugTraceFableVtable[4]          = { 0 };

// The game buffer (0x6C4 bytes) that the shared-memory blob is loaded into.
// Its original address is 0x1DBD318 (a high-VA data global).
static char g_gameBuffer[0x6C4];

// ---- SEH handlers for the three objects (called when their refcount hits 0) ----
// ============================================================
//  LHFreeHandler  (0x00401D20 - 0x00401D2B)  -- SEH cleanup handler that
//  frees its object on the game heap
//  [NOT byte-identical] placement-independent, but refs the heap table
//  (0x02075B24) at the original high VA not present in this build.
//
//  int LHFreeHandler(int obj)
//
//  Byte-identical to LHFree (0x1A032C0): the 11-byte thunk
//  `mov ecx, dword_2075B24; mov edx, [ecx+10h]; jmp edx` that tail-calls
//  the heap table's free slot. Stored as the `handler` of a 12-byte SEH
//  block ({ refcount, handler, arg }); when the block's refcount hits 0
//  the engine calls handler(arg), freeing `arg` via the game heap.
//  Referenced by GameThread (0x615380, CFableWindowsDebugHandler pair)
//  and by sub_42DE70 (generic object + SEH-block registration).
// ============================================================
static int LHFreeHandler(int arg) { LHFree((void *)arg); return 0; }

// ============================================================
//  JmpLHFree  (0x615870 - 0x615875)  -- 5-byte `jmp LHFree` thunk, stored as
//  the CDebugTraceFable SEH block's handler
//  [NOT byte-identical] placement-dependent: the near `jmp LHFree` is rebased
//  to this build's LHFree (the original displacement 0x013EDA4B targets
//  LHFree at its original VA 0x1A032C0).
//
//  A raw tail jump with no arg handling of its own: the SEH release code
//  pushes the object pointer and calls the handler, so LHFree receives that
//  pointer as its own (cdecl) parameter and frees the CDebugTraceFable via
//  the game heap.
// ============================================================
static int __declspec(naked) JmpLHFree(int)
{
    __asm { jmp LHFree }
}

// ---- other engine callees (stubs for now) -----------------------------------
// ============================================================
//  GetGameBuffer  (0x00619AA0 - 0x00619AA6)  -- getter for the game buffer
//  [NOT byte-identical] placement-independent (no calls / relative jumps),
//  but refs the game buffer at its original high VA (0x01DBD318), not present
//  in this build.
//
//  void *GetGameBuffer(void)
//
//  A 6-byte getter: `mov eax, offset <game buffer>; retn`. GameThread zeroes
//  the buffer and fills it from the shared-memory blob (-=[SMS_<exename>_SMS]=-);
//  the engine read paths (sub_6488A0, sub_9F2770, sub_9F31F0, sub_9F38A0,
//  sub_9F4B50) read fields out of it (e.g. +68, +108, +680, +1728).
// ============================================================
void *GetGameBuffer(void)
{
    return g_gameBuffer;   // originally 0x1DBD318
}

// ---- the post-game component shutdown pump (CGameEngineShutdown) -----------
//
// The CGameEngine's node list (the 12-byte self-linked head block stored at
// +0x14, the count at +0x18, and the iterator pair at +0x1C/+0x20) holds
// 12-byte circular-doubly-linked records {+0: link toward the head (older),
// +4: link away from the head (newer), +8: value}. The values are 16-byte
// CGameComponents; CStartupComponent is the concrete wrapper whose +0x0C
// points at the 152-byte CStartupComponentImplementation.

// 0x1DC2868: the currently published CStartupComponent (set by the ctor,
// cleared by the dtor). The CGameComponent * type is declared below.
typedef struct CGameComponent CGameComponent;
static CGameComponent *g_startupComponent = 0;
// 0x1DBD9E2: debug stall flag -- when set, the shutdown pump sleeps
// 0x2710 ms (10 s) after each component tick.
static BYTE g_byte_1DBD9E2 = 0;
// 0x1DDC884: debug flag armed by the pump's step branch.
static BYTE g_byte_1DDC884 = 0;

// The original's debug-list iterator checks call the CRT's
// __invalid_parameter_noinfo(), which reports to the (unset) invalid-parameter
// handler and returns normally, so the original keeps executing after each
// check. A no-op with the same return path is functionally equivalent here
// (the VS2008 msvcrt import library does not carry the symbol).
static void F3InvalidParam(void) {}

// ============================================================
//  CGameComponent  -- the 16-byte engine component wrapper
//
//  +0x00 vtable   CGameComponent / CStartupComponent vftable
//  +0x04/+0x05    two flag bytes zeroed by CGameComponentCtor
//  +0x08 engine   the CGameEngine that owns the component
//  +0x0C impl     the 152-byte CStartupComponentImplementation
// ============================================================
struct CGameComponent
{
    void *   vtable;
    char     flag04;
    char     flag05;
    char     _pad0[2];
    void *   engine;
    void *   impl;
};

// Single-slot placeholder vtables (unimplemented in this build) for the NTools
// base classes and the CAInputProcess base object.
static void *g_NToolsCBaseClassNonCopyableVtable[1] = { 0 };
static void *g_NToolsCBaseClassVtable[1] = { 0 };
static void *g_CAInputProcessVtable[1] = { 0 };

// Release a vtable object through its vtable slot 0 with a 1 (the original's
// `obj->vtable[0](obj, 1)` dispatch).
static void *F3ReleaseOne(void *o)
{
    void **vt = (void **)*(void **)o;
    return ((void *(*)(void *, int))vt[0])(o, 1);
}

// ============================================================
//  CBaseClassNonCopyableCtor  (0x18984D0 - 0x18984D8)  -- base ctor
//  [NOT byte-identical] placement-dependent: writes the NTools vtable at its
//  original high VA, not present in this build.
//
//  void *CBaseClassNonCopyableCtor(void *obj)
// ============================================================
static void *CBaseClassNonCopyableCtor(void *obj)
{
    *(void **)obj = g_NToolsCBaseClassNonCopyableVtable;   // 0x...CBaseClassNonCopyable::vftable
    return obj;
}

// ============================================================
//  CBaseClassDtor  (0x18984C0 - 0x18984C6)  -- base dtor (vtable store)
//  [NOT byte-identical] placement-dependent: writes the NTools::CBaseClass
//  vtable at its original high VA, not present in this build.
//
//  void CBaseClassDtor(void *obj)
// ============================================================
static void CBaseClassDtor(void *obj)
{
    *(void **)obj = g_NToolsCBaseClassVtable;   // 0x...CBaseClass::vftable
}

// ============================================================
//  CGameComponentDtor  (0xBF8730 - 0xBF874B)  -- the 16-byte wrapper dtor
//  [NOT byte-identical] placement-dependent (relative calls to the base dtor
//  and LHFree).
//
//  void *CGameComponentDtor(void *obj, int freeIt)
// ============================================================
static void *CGameComponentDtor(void *obj, int freeIt)
{
    CBaseClassDtor(obj);
    if (freeIt & 1)
        LHFree(obj);
    return obj;
}

// nullsub_3553 / nullsub_3544 / nullsub_162: no-op component vtable slots.
static void CGameComponentNoop(void) {}

// CGameComponent vftable (0x1B1FB38).
static void *g_CGameComponentVtable[6] = {
    CGameComponentDtor,   // 0xBF8730
    CGameComponentNoop,   // nullsub_3553
    CGameComponentNoop,   // nullsub_3544
    CGameComponentNoop,   // nullsub_162
    CGameComponentNoop,   // nullsub_162
    CGameComponentNoop    // nullsub_162
};

// 0x71E910 -- the 152-byte implementation's dtor body: releases the sub-object
// slots (+0x90 via sub_71DE20, +0x8C, +0x48, +0x20, +0x1C via sub_B6EB90,
// +0x18, +0x14, the two critical sections at +0x70/+0x50), zeroes them all,
// and stores the CAInputProcess vtable (sub_B6A070). Every slot is zero in
// this build, so only the CS deletes and the vtable store are live.
static void CImpl90Release(void *obj)  { (void)obj; }   // sub_71DE20 -- remaining stub
static void CImpl1CRelease(void *obj)  { (void)obj; }   // sub_B6EB90 -- remaining stub

// ============================================================
//  CStartupComponentImplDtorBody  (0x71E910 - 0x71E9C7)  -- impl dtor body
//  [NOT byte-identical] placement-dependent (relative calls to LHFree,
//  sub_71DE20 / sub_B6EB90, the CRT critical-section deletes, and the
//  CAInputProcess vtable store).
//
//  void *CStartupComponentImplDtorBody(void *obj)
// ============================================================
static void *CStartupComponentImplDtorBody(void *impl)
{
    char  *b = (char *)impl;
    void **d = (void **)impl;
    void  *o;

    if ((o = d[36]) != 0)               // +0x90
    {
        CImpl90Release(o);
        LHFree(o);
    }
    d[36] = 0;
    if ((o = d[35]) != 0)               // +0x8C
        F3ReleaseOne(o);
    d[35] = 0;
    DeleteCriticalSection((CRITICAL_SECTION *)(b + 112));
    DeleteCriticalSection((CRITICAL_SECTION *)(b + 80));
    if ((o = d[18]) != 0)               // +0x48
        F3ReleaseOne(o);
    d[18] = 0;
    if ((o = d[8]) != 0)                // +0x20
        F3ReleaseOne(o);
    d[8] = 0;
    if ((o = d[7]) != 0)                // +0x1C
    {
        CImpl1CRelease(o);
        LHFree(o);
    }
    d[7] = 0;
    if ((o = d[6]) != 0)                // +0x18
        F3ReleaseOne(o);
    d[6] = 0;
    if ((o = d[5]) != 0)                // +0x14
        F3ReleaseOne(o);
    d[5] = 0;
    d[0] = g_CAInputProcessVtable;      // sub_B6A070: store the base vtable
    return impl;
}

// ============================================================
//  CStartupComponentImplDtor  (0x71F320 - 0x71F33B)  -- impl dtor
//  [NOT byte-identical] placement-dependent (relative calls to the dtor body
//  and LHFree).
//
//  void *CStartupComponentImplDtor(void *obj, int freeIt)
// ============================================================
static void *CStartupComponentImplDtor(void *obj, int freeIt)
{
    CStartupComponentImplDtorBody(obj);
    if (freeIt & 1)
        LHFree(obj);
    return obj;
}

static void *g_CStartupComponentImplVtable[8] = {
    CStartupComponentImplDtor,  // 0x71F320
    0, 0, 0, 0, 0, 0, 0,        // 0x71E3B0..0x71E4C0, nullsub_4602 -- remaining stubs
};

// ---- CStartupComponentImplRelease (0x71E630): module globals ----
// 0x1DBCFD8: cleared at the top of the release body (rebuild gate).
static BYTE  g_byte_1DBCFD8 = 0;
// 0x1C86B99: the net-side gate byte (three reads in the release body: the
// worker-spawn skip, the +0x48 sub-object rebuild, and the net-resume tail).
static BYTE  g_byte_1C86B99 = 0;
// 0x1DC2828: passed to the +0x14 sub-block initializer (sub_1_7E24C0).
static DWORD g_dword_1DC2828 = 0;
// 0x1DBCFEE: cleared by the +0x48 rebuild branch (the save-game-name
// self-ref gate; gamemain_gui.cpp keeps its own copy).
static BYTE  g_byte_1DBCFEE = 0;
// 0x1DC282C: set to 1 just before the CS leave at the end of the rebuild.
static BYTE  g_byte_1DC282C = 0;
// 0x1DBCFF8: cleared by the net-resume tail.
static DWORD g_dword_1DBCFF8 = 0;
// 0x1DBCFDD: set to 1 by the net-resume tail.
static BYTE  g_byte_1DBCFDD = 0;

// Placeholder vtable for the 84-byte CGameMeshManager the release body
// allocates at impl+0x18 (the original stores 0x1AEF328).
static void *g_CGameMeshManagerVtable[1] = { 0 };

// Cross-module callees used by the release body (defined elsewhere).
extern void *GetPauseDebugInstance(void);   // 0x67E460 -- gamemain_mastering.cpp
extern void  StartWorkerThread(void *obj);  // 0x72FAE0 -- gamemain_net.cpp

// ---- remaining stubs for CStartupComponentImplRelease's callees ----

// sub_B6E9C0 (0xB6E9C0, 262 B) -- thiscall ctor of the fresh 204-byte +0x1C
// sub-object (the input-process family; the teardown-side pair is sub_B6EB80 /
// sub_B6EB90). Returns the object.
static void *CImpl1CCtor(void *obj) { return obj; }

// sub_B6EB80 (0xB6EB80, 446 B) -- the old +0x1C object's pre-free step, run
// right before LHFree.
static void CImpl1CPreFree(void *obj) { (void)obj; }

// sub_61A2D0 (0x61A2D0, 7 B) -- EngineScriptHandleManager_0: returns the
// engine's +0xA8 script-handle-manager object.
void *EngineScriptHandleManager_0(void *engine) { (void)engine; return 0; }

// sub_753790 (0x753790, 229 B) -- thiscall step over that script-handle
// manager object: the busy-flag / NetSaveGame publish cluster.
static void ScriptHandleBusyStep(void *obj) { (void)obj; }

// sub_61A210 (0x61A210, 7 B) -- Concurrency::details::InternalContextBase::
// GetProxy: returns the engine's +0x98 IThreadProxy slot.
static void *EngineGetProxy(void *engine) { (void)engine; return 0; }

// sub_7E2520 (0x7E2520, 61 B) -- thiscall ctor of the fresh 8-byte +0x14 Kore
// state sub-block. Returns the object.
static void *KoreStateBlockCtor(void *obj) { return obj; }

// sub_7E24C0 (0x7E24C0, 8 B) -- thiscall init: the obj+4 inner pointer is
// fed to sub_7E2600 with the dword_1DC2828 argument.
static void KoreStateBlockInit(void *obj, DWORD arg) { (void)obj; (void)arg; }

// sub_7E2430 (0x7E2430, 8 B) -- thiscall step: the obj+4 inner pointer is
// fed to sub_7E2150.
static void KoreStateBlockStep(void *obj) { (void)obj; }

// sub_1896DC0 (0x1896DC0, 228 B) -- thiscall ctor of the fresh 84-byte
// CGameMeshManager (impl+0x18). Result unused by the caller.
static void CGameMeshManagerCtor(void *obj) { (void)obj; }

// sub_67A1D0 (0x67A1D0, 12 B) -- thiscall over the mesh object's +0x34
// sub-object with two shared-slot stack locals (the same address pushed
// twice).
static void MeshSub34Init(void *obj, void *slotA, void *slotB)
{ (void)obj; (void)slotA; (void)slotB; }

// sub_B2BAA0 (0xB2BAA0, 368 B) -- the seed generator whose result feeds
// sub_1896EA0 (the mesh-manager seed step).
static int GetMeshSeed(void) { return 0; }

// sub_1896EA0 (0x1896EA0, 66 B) -- applies the seed to the mesh-manager
// family.
static void MeshSeedSet(int seed) { (void)seed; }

// sub_72F8D0 (0x72F8D0, 66 B) -- the proxy worker's busy check: reads the
// proxy's +4 critical section and returns its RecursionCount under the CS
// guard (0 = idle; the caller then starts the worker thread).
static int ProxyBusyCheck(void *proxy) { (void)proxy; return 0; }

// sub_1_1A00A50 (0x1A00A60, 8 B) -- the EnterCriticalSection wrapper.
static void EnterCsWrapper(CRITICAL_SECTION *cs) { EnterCriticalSection(cs); }

// sub_1_1A00A40 (0x1A00A50, 8 B) -- the LeaveCriticalSection wrapper.
static void LeaveCsWrapper(CRITICAL_SECTION *cs) { LeaveCriticalSection(cs); }

// sub_ED0E60 (0xED0E60, 85 B) -- thiscall ctor of the fresh 12-byte +0x48
// sub-object (the net-side rebuild branch). Returns the object.
static void *CImpl48Ctor(void *obj) { return obj; }

// sub_6B7BC0 (0x6B7BC0, 318 B) -- thiscall ctor of the fresh 40-byte +0x20
// sub-object. Returns the object.
static void *CImpl20Ctor(void *obj) { return obj; }

// sub_B6D4E0 (0xB6D4E0, 171 B) -- CGuiEntitySourceReplace_0: thiscall over
// the fresh +0x1C object with the impl as its argument.
static void CGuiEntitySourceReplace_0(void *obj, void *impl)
{ (void)obj; (void)impl; }

// sub_9FA670 (0x9FA670, 405 B) -- thiscall ctor of the fresh 4980-byte +0x8C
// sub-object. Returns the object.
static void *CImpl8CCtor(void *obj) { return obj; }

// sub_61A240 (0x61A240, 4 B) -- EngineSlot28: returns the engine's +0x28 slot.
// file-local copy (gamemain_gui.cpp exports the real one via
// gamemain_internal.h; this TU keeps its own zero stub).
static int EngineSlot28(int engine) { (void)engine; return 0; }

// sub_732230 (0x732230, 65 B) -- LockGuardedFlag: the engine-lock guard
// check over the +0x28 holder object.
// file-local copy (gamemain_gui.cpp exports the real one via
// gamemain_internal.h; this TU keeps its own zero stub).
static int LockGuardedFlag(int holder) { (void)holder; return 0; }

// sub_733610 (0x733610, 426 B) -- EngineLockWorkerJoinGuarded_0: thiscall
// join guard with the flag argument 1.
static void EngineLockWorkerJoinGuarded_0(int holder, int flag)
{ (void)holder; (void)flag; }

// sub_67CC80 (0x67CC80, 5 B) -- tail-jmp into CApplicationPacketDtor over the
// pause-debug instance (a no-op slot in this build).
static void PauseDebugPacketRelease(void *obj) { (void)obj; }

// sub_683600 (0x683600, 21 B) -- NetSessionClientReady: the session's +0x3C /
// +0x3E byte pair (both non-zero).
static int NetSessionClientReady(void *session) { (void)session; return 0; }

// sub_684640 (0x684640, 44 B) -- the net-session resume step (the +0x3C /
// +0x3D / +0xB8 / +0x3E / +0x94 gate into sub_683D20).
void NetSessionResumeStep(void *session) { (void)session; }

// sub_6A68A0 (0x6A68A0, 4 B) -- NetManagerSlot10: returns the net manager's
// +0x10 session object.
static int NetManagerSlot10(void *obj) { (void)obj; return 0; }

// sub_6A8760 (0x6A8760, 19 B) -- NetClientSideActive: the tail-jmp wrapper
// NetSessionClientReady(NetManagerSlot10(GetNetManager())).
static int NetClientSideActive(void) { return 0; }

// sub_71D2B0 (0x71D2C0, 83 B) -- the _beginthread entry of the worker-spawn
// branch (the impl arrives as its argument).
static void StartupWorkerThreadEntry(void *arg) { (void)arg; }

// ============================================================
//  CStartupComponentImplRelease  (0x71E630 - 0x71E904)  -- impl release/rebuild
//  [NOT byte-identical] placement-dependent (the relative E8 calls throughout
//  plus the high-VA .data globals above and the 0x1AEF328 vtable store).
//
//  int CStartupComponentImplRelease(void *impl)
//
//  Thiscall (the 152-byte impl in ECX), retn, no stack args. Clears the
//  0x1DBCFD8 gate, then rebuilds six sub-object slots in place -- each one
//  allocates the fresh object on the game heap, constructs it, releases the
//  old object through its vtable slot 0 (or the input-process family's
//  sub_B6EB80 + LHFree pair for +0x1C), and stores the new pointer:
//    +0x1C  204 B  input-process family (CImpl1CCtor / CImpl1CPreFree)
//    +0x14  8 B    Kore state sub-block (KoreStateBlock* + dword_1DC2828)
//    +0x18  84 B   CGameMeshManager (vtable store + the seed pair)
//    +0x48  12 B   net-side branch only (g_byte_1C86B99 gate, clears 0x1DBCFEE)
//    +0x20  40 B   (CImpl20Ctor, then CGuiEntitySourceReplace_0 over +0x1C)
//    +0x8C  4980 B (CImpl8CCtor)
//  Between the +0x14 and +0x18 rebuilds it re-stamps the engine's
//  script-handle manager (EngineScriptHandleManager_0 + sub_753790) and the
//  +0x10 concurrency proxy (GetProxy), flushes worker channel 1, and starts
//  the worker thread when the proxy reports idle (ProxyBusyCheck == 0).
//  The +0x48 through +0x8C rebuilds run inside the impl's +0x70 critical
//  section (the Enter/Leave wrappers), with 0x1DC282C set to 1 before the
//  leave; afterwards it takes the engine-lock join-guard step when
//  LockGuardedFlag(EngineSlot28(engine)) is set, releases the pause-debug
//  instance, and round-trips an empty shared slot through
//  SetGameflowScriptState. On the net-side gate (0x1C86B99): when the client
//  session is ready it latches the +0x6C byte and resumes worker channel 1;
//  otherwise it runs the session resume step and clears 0x1DBCFF8 / latches
//  0x1DBCFDD before the same channel-1 resume. The worker-spawn branch at
//  the top (_beginthread(sub_71D2C0, 0x40000, impl), handle -> +0x4C, the
//  +0x68/+0x69/+0x6A byte dance) runs only while 0x1C86B99 is clear and the
//  +0x69 pending flag is set.
//
//  Returns the WorkerChannelResumeIndex tail result; the channel pair is a
//  documented no-op in this build (the channels are never created), so the
//  body returns 0.
// ============================================================
static int CStartupComponentImplRelease(void *impl)
{
    char  *b = (char *)impl;
    void **d = (void **)impl;
    void  *o;
    void  *fresh;

    g_byte_1DBCFD8 = 0;

    // +0x1C: fresh 204-byte input-process object replaces the old one.
    o = LHAlloc(204);
    fresh = (o != 0) ? CImpl1CCtor(o) : 0;
    if ((o = d[7]) != 0)
    {
        CImpl1CPreFree(o);
        LHFree(o);
    }
    d[7] = fresh;

    // Worker-thread spawn: only while the net-side byte is clear and the
    // +0x69 pending flag is set.
    if (g_byte_1C86B99 == 0 && b[0x69] != 0)
    {
        b[0x68] = 0;
        *(void **)(b + 0x4C) = (void *)_beginthread(StartupWorkerThreadEntry, 0x40000u, impl);
        b[0x6A] = 1;
        b[0x69] = 0;
    }

    // Re-stamp the engine's script-handle manager and the +0x10 proxy.
    ScriptHandleBusyStep(EngineScriptHandleManager_0(d[16]));
    d[4] = EngineGetProxy(d[16]);

    // +0x14: fresh 8-byte Kore state sub-block replaces the old one.
    o = LHAlloc(8);
    fresh = (o != 0) ? KoreStateBlockCtor(o) : 0;
    if ((o = d[5]) != 0)
        F3ReleaseOne(o);
    d[5] = fresh;
    KoreStateBlockInit(fresh, g_dword_1DC2828);
    WorkerChannelFlushIndex(1, 0.0);
    KoreStateBlockStep(d[5]);

    // +0x18: fresh 84-byte CGameMeshManager replaces the old one.
    o = LHAlloc(84);
    fresh = 0;
    if (o != 0)
    {
        fresh = o;
        CGameMeshManagerCtor(o);
        *(void **)o = g_CGameMeshManagerVtable;   // 0x1AEF328 in the original
        F3SharedBuffer *meshSlot = 0;             // the same local pushed twice
        MeshSub34Init((char *)o + 0x34, &meshSlot, &meshSlot);
    }
    if ((o = d[6]) != 0)
        F3ReleaseOne(o);
    d[6] = fresh;
    MeshSeedSet(GetMeshSeed());

    // Start the worker thread when the proxy reports idle.
    if (ProxyBusyCheck(d[4]) == 0)
    {
        ClearCurrentThreadId();
        StartWorkerThread(d[4]);
    }

    EnterCsWrapper((CRITICAL_SECTION *)(b + 0x70));

    // +0x48: net-side branch only.
    if (g_byte_1C86B99 != 0)
    {
        o = LHAlloc(12);
        fresh = (o != 0) ? CImpl48Ctor(o) : 0;
        if ((o = d[18]) != 0)
            F3ReleaseOne(o);
        d[18] = fresh;
        g_byte_1DBCFEE = 0;
    }

    // +0x20: fresh 40-byte sub-object, then the GUI entity-source rebind.
    o = LHAlloc(40);
    fresh = (o != 0) ? CImpl20Ctor(o) : 0;
    if ((o = d[8]) != 0)
        F3ReleaseOne(o);
    d[8] = fresh;
    CGuiEntitySourceReplace_0(d[7], impl);

    // +0x8C: fresh 4980-byte sub-object.
    o = LHAlloc(4980);
    fresh = (o != 0) ? CImpl8CCtor(o) : 0;
    if ((o = d[35]) != 0)
        F3ReleaseOne(o);
    d[35] = fresh;

    g_byte_1DC282C = 1;
    LeaveCsWrapper((CRITICAL_SECTION *)(b + 0x70));

    // Engine-lock join guard.
    if (LockGuardedFlag(EngineSlot28((int)d[16])) != 0)
        EngineLockWorkerJoinGuarded_0(EngineSlot28((int)d[16]), 1);

    PauseDebugPacketRelease(GetPauseDebugInstance());

    // Empty-string shared-slot round trip into the gameflow-script state.
    F3SharedBuffer *stateSlot = 0;
    SetSharedSlot(&stateSlot, "", -1);   // 0x1BCE523: the empty string
    SetGameflowScriptState(&stateSlot);
    ReleaseSharedSlot(&stateSlot);

    // Net-resume tail.
    if (g_byte_1C86B99 != 0)
    {
        if (NetClientSideActive() != 0 &&
            NetSessionClientReady((void *)NetManagerSlot10(GetNetManager())) != 0)
        {
            b[0x6C] = 1;
            WorkerChannelResumeIndex(1);
            return 0;
        }
        NetSessionResumeStep((void *)NetManagerSlot10(GetNetManager()));
        g_dword_1DBCFF8 = 0;
        g_byte_1DBCFDD = 1;
    }
    WorkerChannelResumeIndex(1);
    return 0;
}

// The implementation's remaining big method bodies, reached through the
// CStartupComponent vtable slots: the 333-byte second release (0x71D000) and
// the 2327-byte tick (0x71EA00) are remaining stubs. The tick's return value
// (the next component, or 0) drives the shutdown pump; returning 0 ends the
// pump after the first iteration, as the original does once the shutdown
// chain is exhausted.
static int   CStartupComponentImplRelease2(void *impl)  { (void)impl; return 0; }   // 0x71D000
static void *CStartupComponentImplUpdate(void *impl)    { (void)impl; return 0; }   // 0x71EA00

// 0x71C690 -- CStartupComponent vtable slot 1 (release).
static int CStartupComponentRelease(CGameComponent *obj)
{
    // nullsub_3553: no-op
    return CStartupComponentImplRelease(obj->impl);
}

// 0x71C600 -- CStartupComponent vtable slot 2 (second release).
static int CStartupComponentRelease2(CGameComponent *obj)
{
    // nullsub_3544: no-op
    return CStartupComponentImplRelease2(obj->impl);
}

// 0x71C6B0 -- CStartupComponent vtable slot 3 (tick: run this step of the
// shutdown, return the next component or 0).
static void *CStartupComponentUpdate(CGameComponent *obj)
{
    return CStartupComponentImplUpdate(obj->impl);
}

// 0x71C430 -- CStartupComponent vtable slot 4 (impl +16 getter).
static void *CStartupComponentImplPtr16(CGameComponent *obj)
{
    return *(void **)((char *)obj->impl + 16);
}

// 0x71C440 -- CStartupComponent vtable slot 5 (impl +20 getter).
static void *CStartupComponentImplPtr20(CGameComponent *obj)
{
    return *(void **)((char *)obj->impl + 20);
}

// The CStartupComponent vtable array is defined after the dtor (the dtor
// stores it, so the two reference each other); the getter breaks the cycle.
static void *GetCStartupComponentVtable(void);

// ============================================================
//  CStartupComponentDtor  (0x71D150 - 0x71D1A9)  -- component dtor
//  [NOT byte-identical] placement-dependent (relative calls to the impl
//  vtable, the base dtor, and LHFree; writes dword_1DC2868).
//
//  void *CStartupComponentDtor(CGameComponent *comp, int freeIt)
//
//  Restores the CStartupComponent vtable, releases the implementation through
//  its vtable (twice -- the second read of comp->impl is already zero, so it
//  is a no-op), clears the global, runs the base dtor, and frees the wrapper
//  when freeIt is odd.
// ============================================================
static void *CStartupComponentDtor(CGameComponent *obj, int freeIt)
{
    obj->vtable = GetCStartupComponentVtable();
    if (obj->impl != 0)
        F3ReleaseOne(obj->impl);
    obj->impl = 0;
    g_startupComponent = 0;   // dword_1DC2868
    CBaseClassDtor(obj);
    if (freeIt & 1)
        LHFree(obj);
    return obj;
}

// CStartupComponent vftable (0x1AF4AB0).
static void *g_CStartupComponentVtable[6] = {
    CStartupComponentDtor,      // 0x71D150
    CStartupComponentRelease,   // 0x71C690
    CStartupComponentRelease2,  // 0x71C600
    CStartupComponentUpdate,    // 0x71C6B0
    CStartupComponentImplPtr16, // 0x71C430
    CStartupComponentImplPtr20  // 0x71C440
};

static void *GetCStartupComponentVtable(void)
{
    return g_CStartupComponentVtable;
}

// ============================================================
//  CGameComponentCtor  (0xBF86E0 - 0xBF8700)  -- the 16-byte wrapper ctor
//  [NOT byte-identical] placement-dependent (relative call to the base ctor
//  + the CGameComponent vtable store).
//
//  void *CGameComponentCtor(CGameComponent *comp, void *engine)
// ============================================================
static void *CGameComponentCtor(CGameComponent *comp, void *engine)
{
    CBaseClassNonCopyableCtor(comp);
    comp->flag04 = 0;
    comp->flag05 = 0;
    comp->engine = engine;
    comp->vtable = g_CGameComponentVtable;
    return comp;
}

// ============================================================
//  CStartupComponentImplCtor  (0x71E2F0 - 0x71F31F)  -- 152-byte impl ctor
//  [NOT byte-identical] placement-dependent (relative calls to the CRT
//  critical-section inits + the vtable store). The vtable slots and sub-object
//  pointers are zeroed, the engine pointer is copied from comp+8, the +0x50
//  and +0x70 critical sections are initialized, and the +0x69 byte is set to 1.
//
//  void *CStartupComponentImplCtor(void *obj, void *comp)
// ============================================================
static void *CStartupComponentImplCtor(void *impl, void *comp)
{
    char  *b = (char *)impl;
    void **d = (void **)impl;

    d[0]  = g_CStartupComponentImplVtable;
    d[1]  = 0;
    *(void **)(b + 8)  = 0;
    *(void **)(b + 12) = 0;
    d[5]  = 0;
    d[6]  = 0;
    d[7]  = 0;
    d[8]  = 0;
    *(void **)(b + 40) = 0;
    *(void **)(b + 44) = 0;
    d[12] = 0;
    d[13] = 0;
    d[14] = 0;
    d[15] = 0;
    d[16] = ((void **)comp)[2];    // *(comp+8) = the CGameEngine
    b[68] = 0;
    d[18] = 0;
    d[19] = 0;
    InitializeCriticalSection((CRITICAL_SECTION *)(b + 80));
    b[104] = 0;
    b[105] = 1;
    b[106] = 0;
    b[107] = 0;
    b[108] = 0;
    InitializeCriticalSection((CRITICAL_SECTION *)(b + 112));
    d[34] = 0;
    d[35] = 0;
    d[36] = 0;
    return impl;
}

// ============================================================
//  CStartupComponentCtor  (0x71C630 - 0x71C686)  -- build the startup component
//  [NOT byte-identical] placement-dependent (relative calls to the wrapper
//  ctor, LHAlloc, the impl ctor, the old-impl release, and the
//  CStartupComponent vtable store; writes dword_1DC2868).
//
//  CGameComponent *CStartupComponentCtor(CGameComponent *comp, void *engine)
//
//  Runs the 16-byte wrapper ctor (CGameComponent vtable first, then the
//  CStartupComponent vtable), allocates the 152-byte implementation on the
//  game heap and constructs it, releases the previous implementation through
//  its vtable (zero on first construction), stores the new one at +0x0C, and
//  publishes the wrapper into dword_1DC2868. Returns the wrapper.
// ============================================================
static CGameComponent *CStartupComponentCtor(CGameComponent *comp, void *engine)
{
    CGameComponentCtor(comp, engine);
    comp->vtable = g_CStartupComponentVtable;
    comp->impl   = 0;

    void *impl = LHAlloc(152);
    void *newImpl = 0;
    if (impl != 0)
        newImpl = CStartupComponentImplCtor(impl, comp);

    void *old = comp->impl;   // 0 here: the vtable store zeroed it above
    if (old != 0)
        F3ReleaseOne(old);
    comp->impl = newImpl;

    g_startupComponent = comp;   // dword_1DC2868
    return comp;
}

// ============================================================
//  ListCountInc  (0x624360 - 0x62446F)  -- the list size increment
//  [NOT byte-identical] placement-dependent and refs the std::length_error /
//  exception machinery in its overflow path.
//
//  void ListCountInc(CGameEngine *obj, int n)
//
//  Thiscall + `retn 4`. Adds n to the list count at +0x18; when the unsigned
//  remainder 0x3FFFFFFF - count is smaller than n, the original builds a
//  std::length_error("list<T> too long") and throws. That path is unreachable
//  with a list this size, so the throw is emulated with a plain C++ throw.
// ============================================================
static void ListCountInc(CGameEngine *obj, int n)
{
    DWORD *cnt = (DWORD *)&obj->listCount;
    if (0x3FFFFFFF - *cnt < (DWORD)n)
        throw 1;   // the original throws std::length_error("list<T> too long")
    *cnt += (DWORD)n;
}

// ============================================================
//  ListPushFront  (0x624BF0 - 0x624C45)  -- push a value onto the node list
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc and
//  ListCountInc).
//
//  void *ListPushFront(CGameEngine *obj, int unused, void *head, void *value)
//
//  Thiscall + `retn 0Ch` (obj in ECX, three ints on the stack; the first is
//  unused by the callee). Allocates a 12-byte node {head, first, *value} and
//  splices it in front of the old first node (head+4 = the first node,
//  head+0 = the last node: the new node's prev is the head, its next is the
//  old first, the old first's prev becomes the new node -- when the list is
//  empty the old first is the head block itself, so head+0 picks up the new
//  node), then increments the engine's list count via ListCountInc. Returns
//  the old first node (discarded by callers).
// ============================================================
static void *ListPushFront(CGameEngine *obj, int unused, void *head, void *value)
{
    (void)unused;
    void *first = *(void **)((char *)head + 4);
    void *node  = LHAlloc(12);
    if (node != 0)
        *(void **)node = head;
    if (node != 0)
        *(void **)((char *)node + 4) = first;
    if (node != 0)
        *(void **)((char *)node + 8) = *(void **)value;
    ListCountInc(obj, 1);
    *(void **)((char *)head + 4) = node;
    *(void **)first = node;   // old first's prev = the new node (head[0] when empty)
    return first;
}

// ============================================================
//  ListErase  (0x622D20 - 0x622DA0)  -- unlink one node from the list
//  [NOT byte-identical] placement-dependent (relative call to LHFree; the
//  original's debug-list iterator checks are no-op __invalid_parameter_noinfo
//  calls, so they are omitted).
//
//  void *ListErase(CGameEngine *obj, void *iter, void *last, void *node)
//
//  Thiscall + `retn 0Ch`. Unlinks `node` from the circular list rooted at
//  obj->listFirst (the head block) and LHFrees it (skipped when node is the
//  head itself), decrementing the count. The out `iter` (a 4-byte iterator
//  pair) is set to {obj->heapNode, node's prev link} and returned.
// ============================================================
static void *ListErase(CGameEngine *obj, void *iter, void *last, void *node)
{
    (void)last;
    void *prev = *(void **)node;
    if (node != obj->listFirst)
    {
        void *next = *(void **)((char *)node + 4);
        *(void **)next = prev;
        *(void **)((char *)prev + 4) = next;
        LHFree(node);
        *(DWORD *)&obj->listCount = (DWORD)*(DWORD *)&obj->listCount - 1;
    }
    *(void **)iter = obj->heapNode;
    *(void **)((char *)iter + 4) = prev;
    return iter;
}

// ============================================================
//  DestroyComponentsExcept  (0x61AA90 - 0x61ABA3)  -- drain the component list
//  [NOT byte-identical] placement-dependent (relative calls to the component
//  vtable slots, ListErase, and LHFree).
//
//  void DestroyComponentsExcept(CGameEngine *obj, void *keep)
//
//  Walks the node list from the last node toward the head. A node whose value
//  equals `keep` is skipped; every other node's component is released through
//  vtable slots 2 and 0(,1) and erased from the list. Once the walk reaches
//  the head, the list is reset to empty (head+0 = head+4 = head, count = 0,
//  every remaining node LHFreed) and the iterator pair is reset to
//  {heapNode, head}.
// ============================================================
static void DestroyComponentsExcept(CGameEngine *obj, void *keep)
{
    void *head = obj->listFirst;
    obj->listLast = obj->heapNode;
    void *cur = *(void **)head;

    for (;;)
    {
        if (obj->listLast == 0 || obj->listLast != obj->heapNode)
            F3InvalidParam();
        if (cur == head)
            break;
        void *val = *(void **)((char *)cur + 8);
        if (val == keep)
        {
            cur = *(void **)cur;
            continue;
        }
        void **vt = (void **)*(void **)val;
        ((void (*)(void *))vt[2])(val);
        F3ReleaseOne(val);
        void *iter[2];
        ListErase(obj, iter, obj->listLast, cur);
        obj->listLast = *(void **)iter;
        cur = *(void **)((char *)iter + 4);
    }

    head      = obj->listFirst;
    void *node = *(void **)head;
    *(void **)head = head;
    *(void **)((char *)head + 4) = head;
    obj->listCount = 0;
    for (;; node = *(void **)node)
    {
        if (node == head)
            break;
        LHFree(node);
    }
    obj->listLast    = obj->heapNode;
    obj->listSentinel = head;
}

// 0x14640C0 -- store a byte into byte_1DDC884 and return it (the 14-byte
// 0x145D630 thunk forwards a pushed int to it with ECX preserved).
static void SetDebugByte1DDC884(int v)
{
    g_byte_1DDC884 = (BYTE)v;
}

// ============================================================
//  CGameEngineShutdown  (0x61BE00 - 0x61BFD6)  -- the post-game shutdown pump
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc,
//  CStartupComponentCtor, the component vtable slots, ListPushFront,
//  ListCountInc, DestroyComponentsExcept, Sleep, and the heap-manager getters)
//  and it refs the high-VA debug flags byte_1DBD9E2 / byte_1DDC884.
//
//  void CGameEngineShutdown(CGameEngine *obj)
//
//  Called by GameThread when RunFrontEnd succeeds. It allocates the 16-byte
//  CStartupComponent wrapper on the game heap, constructs it (publishing it
//  into dword_1DC2868), runs its release step (vtable slot 1), and pushes it
//  onto the engine's node list. It then pumps while the +0x24 done flag is
//  clear: each iteration ticks the current node's component (vtable slot 3).
//  A non-null result drains the list except for the result (release the rest
//  through vtable slots 2/0, free the nodes), releases the result through
//  vtable slot 1, and re-pushes it as the sole list node (iterator reset to
//  {heapNode, last node}); a null result with the +0x25 flag set arms
//  byte_1DDC884, steps the iterator to the previous node (wrapping to the last
//  node at the head), releases that node's component through vtable slot 1,
//  and clears the flag; a null result without the flag sets the done flag and
//  returns. When byte_1DBD9E2 is set, the pump sleeps 0x2710 ms after each
//  tick. The original's __invalid_parameter_noinfo debug-list checks are kept:
//  they return normally, so the pump continues after each one.
// ============================================================
void CGameEngineShutdown(CGameEngine *obj)
{
    char  *base = (char *)obj;
    DWORD *dw   = (DWORD *)obj;

    // 1. Build the CStartupComponent and push it onto the node list.
    CGameComponent *comp = (CGameComponent *)LHAlloc(16);
    if (comp != 0)
    {
        comp = CStartupComponentCtor(comp, obj);
        if (comp != 0)
        {
            void **vt = (void **)comp->vtable;
            ((void (*)(void *))vt[1])(comp);
            void *head = (void *)dw[5];
            void *val  = comp;
            ListPushFront(obj, (int)obj->heapNode, head, &val);
            dw[7] = (DWORD)obj->heapNode;
            dw[8] = (DWORD)*(void **)head;
        }
    }

    // 2. Pump the current node until the done flag is set.
    while (base[0x24] == 0)
    {
        void *it = (void *)dw[7];
        if (it == 0)
            F3InvalidParam();
        void *val0 = (it != 0) ? *(void **)it : 0;
        if ((void *)dw[8] == (val0 != 0 ? *(void **)((char *)val0 + 20) : 0))
            F3InvalidParam();

        void *val  = *(void **)((char *)(void *)dw[8] + 8);   // cur's value (component)
        void **vt  = (void **)*(void **)val;
        void *next = ((void *(*)(void *))vt[3])(val);

        if (g_byte_1DBD9E2 != 0)
            Sleep(0x2710);   // debug stall (10 s)

        if (next != 0)
        {
            // New component: drain the list except for it, release it, and
            // re-push it as the sole node.
            DestroyComponentsExcept(obj, next);
            void **nvt = (void **)*(void **)next;
            ((void (*)(void *))nvt[1])(next);

            void *head = (void *)dw[5];
            void *oldFirst = *(void **)((char *)head + 4);
            void *node = LHAlloc(12);
            if (node != 0)
            {
                *(void **)node = head;
                *(void **)((char *)node + 4) = oldFirst;
                *(void **)((char *)node + 8) = next;
            }
            ListCountInc(obj, 1);
            *(void **)((char *)head + 4) = node;
            *(void **)oldFirst = node;   // old first's prev = the new node
            dw[7] = (DWORD)obj->heapNode;
            dw[8] = (DWORD)*(void **)head;   // head[0] = the new node (list was empty)
        }
        else if (base[0x25] != 0)
        {
            // Step: arm the debug flag, advance to the previous node (wrapping
            // to the last node at the head), release the node's component,
            // and clear the flag.
            void *hm = GetHeapManager();            // 0x18FA3E0: dword_2075ED8
            hm = GetHeapManagerSlot1C(hm);          // 0x18FA3D0: *(hm+0x1C)
            SetDebugByte1DDC884(1);                 // 0x145D630(1) -> 0x14640C0
            (void)hm;

            it = (void *)dw[7];
            if (it == 0)
                F3InvalidParam();
            void *val1 = (it != 0) ? *(void **)it : 0;
            if ((void *)dw[8] == (val1 != 0 ? *(void **)((char *)val1 + 20) : 0))
                F3InvalidParam();
            dw[8] = (DWORD)*(void **)(void *)dw[8];   // cur = cur's prev link
            if (it == 0 || it != obj->heapNode)       // debug checks after the step
                F3InvalidParam();
            if ((void *)dw[8] == (void *)dw[5])       // wrapped around to the head
            {
                dw[7] = (DWORD)obj->heapNode;
                dw[8] = (DWORD)*(void **)(void *)dw[5];
            }
            it = (void *)dw[7];
            if (it == 0)
                F3InvalidParam();
            void *val2 = (it != 0) ? *(void **)it : 0;
            if ((void *)dw[8] == (val2 != 0 ? *(void **)((char *)val2 + 20) : 0))
                F3InvalidParam();
            void *valN = *(void **)((char *)(void *)dw[8] + 8);   // the new cur's value
            void **svt = (void **)*(void **)valN;
            ((void (*)(void *))svt[1])(valN);
            base[0x25] = 0;
        }
        else
        {
            base[0x24] = 1;
        }
    }
}

// ---- the post-pump engine cleanup (CGameEngineCleanup, 0x61AE70) ---------
//
// Engine-service teardown + unimplemented callees of CGameEngineCleanup.
//
// The 0x18E-series engine-time / audio-queue teardown:
//  EngineTimeReset (sub_18EC3E0, implemented below) clears the two global
//               _Rb_tree collections (sentinel heads 0x20FD110 / 0x20FD0B4,
//               counts 0x20FD114 / 0x20FD0B8) through their collection-object
//               tree probes (sub_5711E0 / sub_570640, still stubs), re-loops
//               each sentinel, zeroes the counts, runs the collection-range
//               append (sub_570DA0, stub) and re-arms the one-shot global-init
//               flag (g_byte_2075F28); sub_18E7710  spin-waits (SwitchToThread)
//               for byte_2075F38 to clear under stru_20FD1B4 (arming
//               byte_2075F39 when it was set); sub_18E7830  drains four queue
//               lists (sub_584870 release + list reset each) and frees the
//               dword_1DB12E8 block through the heap table; sub_18E8B70  is
//               sub_57FDF0() + dword_20FD1AC = 0.

// Globals owned by other modules, declared here to stay local (their canonical
// declarations live in gamemain_internal.h / gamemain_gui.cpp).
extern BYTE  g_byte_2075F28;      // 0x2075F28 -- the one-shot global-init flag (gamemain.cpp)
extern DWORD g_dword_20FD164;     // 0x20FD164 -- the collection range begin (gamemain_gui.cpp)
extern DWORD g_dword_20FD168;     // 0x20FD168 -- the collection range end   (gamemain_gui.cpp)

// ---- EngineTimeReset (sub_18EC3E0) dependencies ---------------------------
//
// The two global _Rb_tree collections EngineTimeReset clears.  The MSVC
// _Rb_tree layout is documented in engine/banktree.h: a collection object
// carries a head at +0x00, a sentinel-node pointer at +0x18 and a node count
// at +0x1C.  Collection 1's object is at 0x20FD0F8 (sentinel ptr 0x20FD110,
// count 0x20FD114); collection 2's is at 0x20FD09C (sentinel ptr 0x20FD0B4,
// count 0x20FD0B8).  The sentinel nodes are file-scope statics so the head
// pointers stay valid even before the (stubbed) collection machinery runs; a
// reset re-loops the sentinel's three links (left / parent / right) at itself
// and zeroes the node count.
struct F3RbTreeSentinel { void *left; void *parent; void *right; };  // +0x00 / +0x04 / +0x08
static F3RbTreeSentinel g_coll1_sentinel = {0, 0, 0};
static F3RbTreeSentinel g_coll2_sentinel = {0, 0, 0};
static void *g_dword_20FD110 = &g_coll1_sentinel;   // 0x20FD110 -- collection 1 sentinel pointer
static DWORD g_dword_20FD114 = 0;                   // 0x20FD114 -- collection 1 node count
static void *g_dword_20FD0B4 = &g_coll2_sentinel;   // 0x20FD0B4 -- collection 2 sentinel pointer
static DWORD g_dword_20FD0B8 = 0;                   // 0x20FD0B8 -- collection 2 node count
// The collection objects dispatched through (the `this` of the two tree-probe
// stubs below): collection 1 at 0x20FD0F8, collection 2 at 0x20FD09C.  Opaque
// here -- the stubs ignore them; sized to cover the +0x00..+0x1C tree header.
static DWORD g_coll1_object[8] = {0};               // 0x20FD0F8 (32-byte tree object)
static DWORD g_coll2_object[8] = {0};               // 0x20FD09C

// The three callee stubs of EngineTimeReset (0x57xxxx collection machinery,
// not yet ported -- remaining stubs):
//  sub_5711E0 (0x5711E0)  thiscall (obj = the collection object, one stack arg
//               = the sentinel's +0x04 link) -- collection 1's tree-clear probe
//               (thunk -> sub_572740 / sub_1_572670, the lower-bound / insert).
//  sub_570640 (0x570640)  thiscall (same shape) -- collection 2's tree-clear
//               probe (thunk -> sub_5721B0 / sub_1_5721A0).
//  sub_570DA0  (0x570DB0)  __stdcall, five stack args (`retn 14h`) -- the
//               collection-range append over g_dword_20FD164 / g_dword_20FD168.
// (VS2008 disallows __thiscall on free-function definitions, so the two thiscall
//  stubs are naked -- `this` in ECX is ignored, the single stack arg is cleaned
//  with `retn 4` -- and are invoked through a __thiscall pointer cast below.)
static __declspec(naked) int sub_5711E0(void *obj, void *arg)
{
    __asm
    {
        xor eax, eax
        retn 4
    }
}
static __declspec(naked) int sub_570640(void *obj, void *arg)
{
    __asm
    {
        xor eax, eax
        retn 4
    }
}
static int __stdcall sub_570DA0(void *out, int a2, int a3, int a4, int a5)
{ (void)out; (void)a2; (void)a3; (void)a4; (void)a5; return 0; }

//  EngineTimeReset  (0x18EC3E0 - 0x18EC47D)  -- engine-cleanup collection reset
//  [NOT byte-identical] placement-dependent (the three E8 calls to the tree
//  probes / range append + the MSVC stack-realign `and esp, -8` prologue).
//
//  void EngineTimeReset(void)
//
//  Clears the two global _Rb_tree collections and re-arms the one-shot
//  global-init flag.  For each collection: dispatch the collection object's
//  tree-clear probe on the sentinel's +0x04 link (sub_5711E0 / sub_570640),
//  then re-point the sentinel's three links at itself and zero the node count.
//  Then runs the collection-range append (sub_570DA0; the result is discarded
//  by the caller) and clears g_byte_2075F28 so the global zero-init can run
//  again.  The sole caller (CGameEngineCleanup) discards the return value.
static void EngineTimeReset(void)
{
    void **h1 = (void **)g_dword_20FD110;
    ((int (__thiscall *)(void *, void *))sub_5711E0)(g_coll1_object, h1[1]);   // collection 1 tree-clear probe
    h1[1] = g_dword_20FD110;
    g_dword_20FD114 = 0;
    h1[0] = g_dword_20FD110;
    h1[2] = g_dword_20FD110;

    void **h2 = (void **)g_dword_20FD0B4;
    ((int (__thiscall *)(void *, void *))sub_570640)(g_coll2_object, h2[1]);   // collection 2 tree-clear probe
    h2[1] = g_dword_20FD0B4;
    g_dword_20FD0B8 = 0;
    h2[0] = g_dword_20FD0B4;
    h2[2] = g_dword_20FD0B4;

    BYTE rangeOut[8];
    sub_570DA0(rangeOut, 0, (int)g_dword_20FD164, 0, (int)g_dword_20FD168);

    g_byte_2075F28 = 0;   // re-arm the one-shot global-init flag
}
static void  EngineTimeWaitIdle(void) { }                                 // sub_18E7710
static void  EngineQueueDrain(void) { }                                   // sub_18E7830
static void  EngineServiceStop(void) { }                                  // sub_18E8B70
//  ReleaseLipSystem  (sub_718C50, 0x718C50 - 0x718C5A)  -- lip-subsystem stop
//  [NOT byte-identical] placement-dependent: the original's 10-byte body is
//  the relative E8 call to ReleaseLipCultures (sub_718140) followed by the
//  E9 tail-jump into ReleaseLipRuntime (sub_17CA260), both of which relocate
//  in this build.
//
//  void ReleaseLipSystem(void)   -- original: cdecl, plain `retn` (tail jmp)
//
//  Stops the lip subsystems: releases the leftover "lip%u" culture file
//  entries (ReleaseLipCultures, sub_718140, XLip.cpp), then releases the lip
//  culture runtime (ReleaseLipRuntime, sub_17CA260, XLip.cpp -- the
//  counterpart of InitLipRuntime).  Sole caller: CGameEngineCleanup.
static void ReleaseLipSystem(void)
{
    ReleaseLipCultures();      // sub_718140 (XLip.cpp)
    ReleaseLipRuntime();       // sub_17CA260 (XLip.cpp; tail-jumped in the original)
}
// sub_1926120 -> sub_1922420 thunk: engine-subsystem stop (remaining stub).
static int   sub_1926120(void) { return 0; }
// The +0xBC release chain: CNetLuaEventManagerListReset (0x6AA2C0,
// implemented in netinit.cpp) clears the net manager's +0x1C sub-object's
// internal list (sub_6AB810 + reset); DestroyLuaModule (sub_6281B0 ->
// sub_5EDFE0, implemented in gamemain.cpp / declared in gameengine.h) is the
// +0xBC object's release; and sub_717AB0 frees the dword_1DC26E4 global
// (sub_19FEA30 / sub_19FE510 releases + LHFree).
static void  sub_717AB0(void) { }
// nullsub_189 / nullsub_190: bare `retn` thunks (no-ops).
static void  nullsub_189(void) { }
static void  nullsub_190(void) { }

// 0x6A6900 -- thiscall getter for the CNetManager's +0x1C sub-object.
// (GetNetManager / sub_6A66C0 is canonical in netinit.cpp, extern via netinit.h.)
static void *CNetManagerSlot1C(void *obj) { return *(void **)((char *)obj + 0x1C); }

// ============================================================
//  CGameEngineCleanup  (0x61AE70 - 0x61AF33)  -- post-pump engine cleanup
//  [NOT byte-identical] placement-dependent (relative calls to
//  DestroyComponentsExcept, the engine-time teardowns, the net-manager
//  teardown, the Win32 IAT slots, and the shared 0x6A72F0 epilogue).
//
//  void CGameEngineCleanup(CGameEngine *obj)
//
//  Called by GameThread right after CGameEngineShutdown on the RunFrontEnd
//  success path. It drains the component list (DestroyComponentsExcept
//  (obj, 0)), closes the +0xE8 handle (CloseHandle when nonzero), runs the
//  engine-time / queue teardowns (sub_18EC3E0 / sub_18E7710 / sub_18E7830),
//  dispatches the manager's vtable slot 2 (sub_18F6F80 in the original: the
//  stop-worker step -- KillTimer 0x1000 on the worker window + pump state 3
//  under the worker CS), stops the engine services (sub_18E8B70 /
//  ReleaseLipSystem (sub_718C50) / sub_1926120), and
//  sleeps 10 ms. It then releases the +0xC0 object through its deleting
//  destructor (vtable[0](slot, 1), zeroed) and, when the +0xBC handle is
//  set, clears the net manager's +0x1C sub-object list (sub_6A66C0 /
//  sub_6A6900 / CNetLuaEventManagerListReset), releases the +0xBC object
//  and frees the dword_1DC26E4 global (sub_717AB0). The trailing no-op
//  thunks (nullsub_189 / nullsub_190) lead into the shared 0x6A72F0
//  epilogue: when the net-manager pair (dword_1DC2550 / dword_1DC2554) is
//  active, it stops the net manager (CNetManagerShutdown, 0x6A70F0),
//  releases the pair's SEH block (InterlockedDecrement; on zero the block's
//  handler is invoked with its arg + LHFree), and clears both globals.
//  The return register is discarded by the sole caller.
// ============================================================
void CGameEngineCleanup(CGameEngine *obj)
{
    DestroyComponentsExcept(obj, 0);

    if (obj->member0xE8 != 0)
    {
        CloseHandle((HANDLE)obj->member0xE8);
        obj->member0xE8 = 0;
    }

    EngineTimeReset();          // sub_18EC3E0
    EngineTimeWaitIdle();       // sub_18E7710
    EngineQueueDrain();         // sub_18E7830

    void *mgr = GetManager();
    if (mgr != 0)
    {
        void **vt = (void **)*(void **)mgr;
        ((void (*)(void *))vt[2])(mgr);   // vtable slot 2 (offset 8)
    }

    EngineServiceStop();        // sub_18E8B70
    ReleaseLipSystem();         // sub_718C50
    (void)sub_1926120();
    Sleep(10);

    if (obj->member0xC0 != 0)
        F3ReleaseOne(obj->member0xC0);   // vtable[0](slot, 1)
    obj->member0xC0 = 0;

    if (obj->member0xBC != 0)
    {
        CNetLuaEventManagerListReset(CNetManagerSlot1C(GetNetManager()));
        if (obj->member0xBC != 0)
        {
            DestroyLuaModule((int)obj->member0xBC);
            obj->member0xBC = 0;
        }
        sub_717AB0();
    }

    nullsub_189();
    nullsub_190();

    // The shared 0x6A72F0 epilogue: tear down the net-manager pair.
    if (g_dword_1DC2550 != 0)
    {
        CNetManagerShutdown((void *)g_dword_1DC2550);
        if (g_dword_1DC2554 != 0)
        {
            F3SehBlock *block = (F3SehBlock *)g_dword_1DC2554;
            if (InterlockedDecrement((volatile long *)&block->refcount) == 0)
            {
                block->handler(block->arg);
                LHFree(block);
            }
        }
        g_dword_1DC2554 = 0;
        g_dword_1DC2550 = 0;
    }
}

// sub_72F8E0 / sub_72F7E0 / sub_72F7D0 -- the CGameRenderer debug/log
//   family: the 0x72F8E0 flag getter (impl+136 byte), the 0x72F7E0 flush
//   (sub_72FC70 on the impl), and the 0x72F7D0 log flush (sub_19E1FA0).
//   The flag getter reads the impl's +0x88 byte for real (the 776-byte impl
//   is constructed by CGameRendererInnerCtor, so the getter is meaningful
//   now); the flushes remain stubs (their flag stays 0 in this build and
//   their targets -- sub_72FC70 / sub_19E1FA0 -- are unimplemented).
static int   sub_72F8E0(void *obj)
{
    void *inner = *(void **)((char *)obj + 4);
    return (inner != 0) ? (int)((BYTE *)inner + 136)[0] : 0;
}
static void  sub_72F7E0(void *obj) { (void)obj; }
static void  sub_72F7D0(void *obj) { (void)obj; }

// ============================================================
//  CNetSaveGameCtor  (0x754DE0 - 0x7550B2)  -- the 0x2E0-byte (736-byte)
//  CNetSaveGame frontend co-op net object's constructor
//  [NOT byte-identical] placement-dependent (E8 relative calls to
//  InitSharedSlot / InitDetailOptionMap / the map-container ctors /
//  GetNetManager / NetRegisterPacketCallback) and refs the high-VA data
//  (qword_1BF9468 (-infinity), the CExternalAppDataMap descriptor at
//  0x01AF5D54, the CNetPacketCallback vtable at 0x01AEE610).
//
//  void *CNetSaveGameCtor(void *obj)
//
//  thiscall on the 0x2E0-byte CNetSaveGame (RunFrontEnd's 0x61D3D0:
//  LHAlloc(0x2E0) + this ctor, stored at CGameEngine +0xA8 after the old
//  object's CNetSaveGameDtor + LHFree). Builds, in original order:
//    +0x00 / +0x04   the two shared slots (InitSharedSlot),
//    +0x08           the 32-byte detail-option map (InitDetailOptionMap,
//                    sub_40E830: the 4-byte head {&map} + 24-byte sentinel),
//    +0x28 / +0xC0   the two 149-byte vec-pair containers (NetSaveVecPairCtor,
//                    sub_74CBB0 -- {0, 3, 0.0f, 0.0f, 0} + two 24-byte zeroed
//                    heap blocks (the +0x98/+0xAC / +0x130/+0x144 12-byte
//                    conditional heap objects the dtor frees) + 0.0f at +0x90
//                    + flag 1 at +0x94 + 0x18..0x68 zeroed),
//    +0x158..+0x16B  { 0, 0, -inf (qword_1BF9468), -1 },
//    +0x16C          the 32-byte map (NetSaveMapCtor21, sub_75C710: the
//                    4-byte head + 40-byte sentinel, flag +0x21),
//    +0x18C / +0x1AC the two 32-byte maps (NetSaveMapCtor11, sub_533920:
//                    the 4-byte head + 20-byte sentinel, flag +0x11),
//    +0x1CC          the 32-byte map (NetSaveMapCtor19, sub_75C690: the
//                    4-byte head + 32-byte sentinel, flag +0x19),
//    +0x1EC          the 108-byte screen-params struct (NetSaveScreenParamsCtor,
//                    sub_747510),
//    +0x260 / +0x264 { 0, 0 },
//    +0x268 / +0x28C the two 36-byte CExternalAppDataMap objects (the
//                    descriptor pointer 0x01AF5D54 + NetSaveAppDataMapCtor,
//                    sub_75C790: the 4-byte head + 56-byte sentinel, flag
//                    +0x35, the 12-byte +0x28 payload the dtor frees),
//    +0x2B0..+0x2BC  the 13-byte flags {0,0,0,0,1,1,0,1,0,1,0,0,0} (+0x2B7 is
//                    the saving-as-allowed flag the 587 handler compares),
//    +0x2C0..+0x2DF  the 32-byte CNetPacketCallback (the DNameNode base ctor
//                    0x18984B0's {CBaseObject vtable, 0} + the derived
//                    overwrite: vtable 0x01AEE610, 0 at +0x04/+0x08, byte 0
//                    at +0x0C, 0.0 at +0x10, the NULL load-screen pointers
//                    at +0x18/+0x1C),
//  then runs the co-op packet group on the net manager's packet manager
//  (GetNetManager -> CNetManagerGetPacketManager, sub_6A6820) six times, each
//  time re-storing the +0x2C8 back-pointer (this), a fresh zeroed 8-byte
//  stack _ReaderWriterLock (F3ReaderWriterLockCtor, sub_77DB70), the +0x2C0
//  callback, and the {receive, serialize} pair:
//    518 CNetFakeLoadScreenPacket, 557 CNetACSLoadScreenPacket,
//    538 CNetSaveGamePacket, 539 CNetReceivedSaveGamePacket,
//    540 CNetSetLoadingScreenEnabledPacket, 587 CNetSetSavingAsAllowedPacket.
//  Returns obj.
// ============================================================

// sub_6A6820 (0x6A6820 - 0x6A6824) -- the CNetManager +0x04 (the packet
// manager) getter: mov eax, [ecx+4]; retn.  The original is a thiscall getter
// that reads the CNetManager's +0x04 slot from ECX (the caller stages the
// GetNetManager result into ECX first).  A C call cannot stage ECX, so read
// the slot directly on the passed argument (identical result) -- the same
// idiom as CNetManagerGetUserManager in netinit.cpp.  The net manager's
// +0x04 slot is 0 in this build (CNetManagerCtor's placeholder zero-fill),
// so this returns NULL until the real packet manager is implemented.
static void *CNetManagerGetPacketManager(void *obj)
{
    return (void *)*(DWORD *)((char *)obj + 4);
}

// sub_77DB70 (0x77DB70 - 0x77DB78) -- the 8-byte _ReaderWriterLock ctor:
// zero both words.  The original is thiscall (zero [ecx] and [ecx+4]); a C
// call cannot stage ECX, so zero the passed argument directly (identical
// result).
static void F3ReaderWriterLockCtor(void *lock)
{
    DWORD *dw = (DWORD *)lock;
    dw[0] = 0;
    dw[1] = 0;
}

// PauseDebugRegisterPacket (the original sub_A1AA30, 0xA1AA30, 299 bytes) -- the packet-
// callback registration on the net manager's packet manager (the CNetManager +0x04
// sub-object): validates the id (>= 0xFE) and the non-null handlers, allocates the
// entry, copies the {callback obj, lock, receive, serialize} tuple, and registers
// it in the packet manager's dispatch lists.
// [STUB] The body is out of scope for CNetSaveGameCtor; in this build the
// packet manager is 0 (CNetManagerGetPacketManager returns NULL) and no
// packets are ever delivered, so a no-op preserves all observable behavior
// (the PauseDebug instance's registration is implemented in gamemain.cpp).
static void NetRegisterPacketCallback(void *pm, int id, void *lock,
                                      void *cb, void *recv, void *ser)
{
    (void)pm; (void)id; (void)lock; (void)cb; (void)recv; (void)ser;
}

// ============================================================
//  NetFakeLoadScreenOnReceive  (sub_755FD0, 0x755FD0 - 0x755FF2, 34 B)
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  NetClientSideActive, whose target is this module's own static rather than
//  the original's 0x6A8760) and the original copies the double through the
//  x87 stack (`fld qword ptr [ecx+8]` / `fstp qword ptr [eax+2D0h]`) while
//  this build emits an SSE `movsd`.
//
//  void *NetFakeLoadScreenOnReceive(void *pkt, void *obj)
//
//  The CNetFakeLoadScreenPacket (id 518) receive handler that CNetSaveGameCtor
//  (0x754DE0) registers on the net manager's packet manager.  cdecl, two stack
//  args, plain `retn`:
//    a1 = the CNetFakeLoadScreenPacket -- the 0x1AF5AF8
//         `CNetFakeLoadScreenPacket'::`vftable' at +0x00 and the duration
//         double at +0x08 (the sender sub_1_74A800, 0x74A810, builds it with
//         `cvtps2pd` out of its float argument before NetManagerSendPacket);
//    a2 = the 0x2E0-byte CNetSaveGame -- the +0x2C0 CNetPacketCallback's +0x08
//         back-pointer, the value CNetSaveGameCtor re-stores with
//         `mov [this+0x2C8], this` before each registration, so the offsets
//         below are CNetSaveGame offsets (+0x2CC = callback +0x0C,
//         +0x2D0 = callback +0x10), not callback offsets.
//  Client-side only (the whole body is behind the NetClientSideActive
//  sub_6A8760 gate): on the client side, latch the +0x2CC "fake load screen
//  pending" byte of the +0x2C0 callback to 1 and copy the packet's +0x08
//  double into the callback's +0x10 double (+0x2D0).
//  The CNetSaveGame per-frame update sub_1_753EB0 (0x753EC0) consumes the
//  pair: while +0x2CC is set it runs the fake-load-screen pause/send
//  sub_1_74A800 over +0x2D0 and clears the byte again.
//  Returns the object on the taken path and the gate result otherwise (the
//  registration table's `void (*)(void *, void *)` slot discards it, hence the
//  cast at the table below).
static void *NetFakeLoadScreenOnReceive(void *pkt, void *obj)
{
    char *b = (char *)obj;
    int   active = NetClientSideActive();

    if (active == 0)
        return (void *)active;

    b[0x2CC] = 1;                                           // the pending byte
    *(double *)(b + 0x2D0) = *(double *)((char *)pkt + 8);   // the duration
    return obj;
}

// The six co-op packet receive handlers (sub_755FD0 / sub_7578A0 / sub_760CA0
// / sub_756000 / sub_756020 / sub_756030) and serializers (sub_75D130 /
// sub_75D210 / sub_75D300 / sub_75D3F0 / sub_75D4D0 / sub_75D5B0) that
// CNetSaveGameCtor registers.
// [STUB] Each body is out of scope; in this build the packet manager is 0 and
// no packets are ever delivered, so the handlers are never called (only their
// addresses are registered).  NetFakeLoadScreenOnReceive (sub_755FD0) above is
// implemented.
static void NetACSLoadScreenOnReceive(void *pkt, void *obj)        { (void)pkt; (void)obj; }
static void NetSaveGameOnReceive(void *pkt, void *obj)             { (void)pkt; (void)obj; }
static void NetReceivedSaveGameOnReceive(void *pkt, void *obj)     { (void)pkt; (void)obj; }
static void NetSetLoadingScreenEnabledOnReceive(void *pkt, void *obj) { (void)pkt; (void)obj; }
static void NetSetSavingAsAllowedOnReceive(void *pkt, void *obj)   { (void)pkt; (void)obj; }
static void NetFakeLoadScreenSerialize(void *out, void *in)        { (void)out; (void)in; }
static void NetACSLoadScreenSerialize(void *out, void *in)         { (void)out; (void)in; }
static void NetSaveGameSerialize(void *out, void *in)              { (void)out; (void)in; }
static void NetReceivedSaveGameSerialize(void *out, void *in)      { (void)out; (void)in; }
static void NetSetLoadingScreenEnabledSerialize(void *out, void *in) { (void)out; (void)in; }
static void NetSetSavingAsAllowedSerialize(void *out, void *in)    { (void)out; (void)in; }

// The six co-op packet registrations, in original order (packet id, receive
// handler, serializer).
typedef struct F3CNetSaveGameReg
{
    int   id;
    void (*recv)(void *, void *);
    void (*ser)(void *, void *);
} F3CNetSaveGameReg;

static const F3CNetSaveGameReg kCNetSaveGameRegs[6] =
{
    { 518, (void (*)(void *, void *))NetFakeLoadScreenOnReceive,
           NetFakeLoadScreenSerialize },
    { 557, NetACSLoadScreenOnReceive,           NetACSLoadScreenSerialize },
    { 538, NetSaveGameOnReceive,                NetSaveGameSerialize },
    { 539, NetReceivedSaveGameOnReceive,        NetReceivedSaveGameSerialize },
    { 540, NetSetLoadingScreenEnabledOnReceive, NetSetLoadingScreenEnabledSerialize },
    { 587, NetSetSavingAsAllowedOnReceive,      NetSetSavingAsAllowedSerialize },
};

// sub_74CBB0 (0x74CBB0 - 0x74CC92) -- the 149-byte vec-pair container ctor
// (CNetSaveGame +0x28 / +0xC0; the family cluster at 0x74DE00..0x750311 uses
// the same layout): { 0, 3, 0.0f, 0.0f, 0 } at +0x00..+0x14, two 24-byte
// zeroed heap blocks (stored at +0x70/+0x74/+0x78 and +0x84/+0x88/+0x8C as
// { block, block+24, block+24 } -- the +0x98/+0xAC / +0x130/+0x144 12-byte
// conditional heap objects CNetSaveGameDtor frees), 0.0f at +0x90, flag 1
// at +0x94, and 0x18..0x68 zeroed.  thiscall + retn 4 (no args).
static void NetSaveVecPairCtor(void *obj)
{
    DWORD *d = (DWORD *)obj;
    char  *b = (char *)obj;
    char  *blk;

    d[0] = 0;
    d[2] = 3;
    *(float *)(b + 0x0C) = 0.0f;
    *(float *)(b + 0x10) = 0.0f;
    d[5] = 0;

    blk = (char *)LHAlloc(24);
    memset(blk, 0, 24);
    d[0x70 / 4] = (DWORD)blk;          // the block
    d[0x78 / 4] = (DWORD)blk + 24;     // block+0x18
    d[0x74 / 4] = (DWORD)blk + 24;

    blk = (char *)LHAlloc(24);
    memset(blk, 0, 24);
    d[0x84 / 4] = (DWORD)blk;          // the block
    d[0x8C / 4] = (DWORD)blk + 24;     // block+0x18
    d[0x88 / 4] = (DWORD)blk + 24;

    *(float *)(b + 0x90) = 0.0f;
    *(BYTE *)(b + 0x94) = 1;
    memset(b + 0x18, 0, 0x50);         // 0x18..0x68 zeroed
}

// sub_533C40 (0x533C40 - 0x533CA0, and the same body inlined in
// sub_75C690 / sub_75C710 / sub_75C790) -- the map container's self-linked
// sentinel node: LHAlloc(nodeSize); zero +0/+4/+8; byte(flagOff-1) = 1;
// store it at obj+0x18; byte(flagOff) = 0 then 1; self-link +0/+4/+8; count
// 0 at obj+0x1C.  thiscall + retn 4 (no args).
static void NetSaveMapInitSentinel(void *obj, int nodeSize, int flagOff)
{
    char *b = (char *)obj;
    char *s = (char *)LHAlloc(nodeSize);

    if (s != 0)
    {
        *(DWORD *)s = 0;
        *(DWORD *)(s + 4) = 0;
        *(DWORD *)(s + 8) = 0;
    }
    *(BYTE *)(s + flagOff - 1) = 1;
    *(BYTE *)(s + flagOff) = 0;
    *(void **)(b + 0x18) = s;
    *(BYTE *)(s + flagOff) = 1;
    *(void **)(s + 4) = s;
    *(void **)s = s;
    *(void **)(s + 8) = s;
    *(DWORD *)(b + 0x1C) = 0;
}

// The shared head + sentinel body of the four 32-byte map-container ctors
// (sub_533920 / sub_75C690 / sub_75C710 / sub_75C790 -- each thiscall +
// retn 8 with two dead stack args, ignored here exactly as in the original):
// the 4-byte head { &obj } at obj+0, then the self-linked sentinel node.
static void NetSaveMapCtorCommon(void *obj, void *a2, void *a3,
                                 int nodeSize, int flagOff)
{
    char  *b = (char *)obj;
    DWORD *h;

    (void)a2;
    (void)a3;

    h = (DWORD *)LHAlloc(4);
    if (h != 0)
    {
        *h = (DWORD)obj;
        *(DWORD *)b = (DWORD)h;
    }
    else
    {
        *(DWORD *)b = 0;
    }
    NetSaveMapInitSentinel(obj, nodeSize, flagOff);
}

// sub_533920 (0x533920 - 0x533950) -- the 32-byte map ctor with the 20-byte
// sentinel (flag +0x11); the CNetSaveGame +0x18C / +0x1AC maps.  The shared
// sub_533C40 sentinel init is called through it in the original.
static void NetSaveMapCtor11(void *obj, void *a2, void *a3)
{ NetSaveMapCtorCommon(obj, a2, a3, 0x14, 0x11); }

// sub_75C690 (0x75C690 - 0x75C70F) -- the 32-byte map ctor with the 32-byte
// sentinel (flag +0x19); the CNetSaveGame +0x1CC map.
static void NetSaveMapCtor19(void *obj, void *a2, void *a3)
{ NetSaveMapCtorCommon(obj, a2, a3, 0x20, 0x19); }

// sub_75C710 (0x75C710 - 0x75C78F) -- the 32-byte map ctor with the 40-byte
// sentinel (flag +0x21); the CNetSaveGame +0x16C map.
static void NetSaveMapCtor21(void *obj, void *a2, void *a3)
{ NetSaveMapCtorCommon(obj, a2, a3, 0x28, 0x21); }

// sub_75C790 (0x75C790 - 0x75C82F) -- the 32-byte map ctor with the 56-byte
// sentinel (flag +0x35, the 12-byte +0x28 payload the dtor frees); the
// CNetSaveGame +0x26C / +0x290 CExternalAppDataMap maps.
static void NetSaveAppDataMapCtor(void *obj, void *a2, void *a3)
{ NetSaveMapCtorCommon(obj, a2, a3, 0x38, 0x35); }

// sub_747510 (0x747510 - 0x74760B) -- the 108-byte screen-params struct ctor
// (CNetSaveGame +0x1EC; the family cluster at 0x74DE00..0x750311 builds the
// same struct): { 0.0, 1.0, 1.0, 1.0, 1.5 } at +0x00..+0x14 (dword_1AEA1E0 =
// 1.0f, dword_1AE4618 = 1.5f), bytes {0,0,0,1,1,0} at +0x14..+0x19, { 1.5,
// 1.5, 1.4 } at +0x1C..+0x28 (dword_1AE9F0C = 0x3F666666 = 1.4f), { 0, 2, 3 }
// at +0x28..+0x34, and 0x44..0xAB zeroed.  thiscall + retn 4 (no args).
// Non-static: ScreenParamsCacheFlagGet (sub_74F4C0) in gamemain_gui.cpp builds
// the same stack block through the gamethread.h extern.
void NetSaveScreenParamsCtor(void *obj)
{
    char *b = (char *)obj;

    *(float *)b = 0.0f;
    *(float *)(b + 4)  = 1.0f;         // dword_1AEA1E0
    *(float *)(b + 8)  = 1.0f;
    *(float *)(b + 12) = 1.0f;
    *(float *)(b + 16) = 1.5f;         // dword_1AE4618
    b[0x14] = 0; b[0x15] = 0; b[0x16] = 0;
    b[0x17] = 1; b[0x18] = 1; b[0x19] = 0;
    *(float *)(b + 0x1C) = 1.5f;
    *(float *)(b + 0x20) = 1.5f;
    *(float *)(b + 0x24) = 1.4f;       // dword_1AE9F0C (0x3F666666)
    *(DWORD *)(b + 0x28) = 0;
    *(DWORD *)(b + 0x2C) = 2;
    *(DWORD *)(b + 0x30) = 3;
    b[0x44] = 0;
    memset(b + 0x48, 0, 0x24);         // 0x48..0xAB zeroed
}

// Placeholder for the NPacketCallback::CNetPacketCallback::`vftable'
// (0x01AEE610) stored in the +0x2C0 callback: nothing dispatches through it
// in this build (CNetPacketCallbackDtor does not virtual-call), so the
// zeroed 8-slot placeholder preserves the observable behavior (the
// netinit.cpp g_CNetPacketCallbackVtable pattern).
static void *g_CNetSaveGamePacketCallbackVtable[8] = { 0 };

// The CSaveLoadManager::CExternalAppDataMap::`vftable' descriptor
// (0x01AF5D54) stored in the two app-data map members (+0x268/+0x28C).  The
// original stores the literal (it is a data descriptor, not a plain vtable --
// slot 0 is a function pointer followed by ASCII strings); nothing
// dereferences it in this build.
static void *g_CNetSaveGameAppDataMapDesc = (void *)0x01AF5D54;

// qword_1BF9468 -- the -infinity (0x000000000000F0BF as a double) stored at
// CNetSaveGame +0x160.
static const BYTE kCNetSaveGameNegInf[8] = { 0, 0, 0, 0, 0, 0, 0xF0, 0xBF };

void *CNetSaveGameCtor(void *obj)
{
    char *b = (char *)obj;
    int   i;

    // The original's two uninitialized stack locals (a byte + an 8-byte
    // region at esp-9/esp-11), passed as the dead (a2, a3) args to the map
    // ctors -- every callee ignores them (zeroed here; their contents are
    // unobservable).
    unsigned char scratch8[8] = { 0 };
    unsigned char scratch1 = 0;

    InitSharedSlot((F3SharedBuffer **)b);                     // +0x00
    InitSharedSlot((F3SharedBuffer **)(b + 4));               // +0x04
    InitDetailOptionMap((F3OptionMap *)(b + 8), scratch8, &scratch1);   // +0x08

    NetSaveVecPairCtor(b + 0x28);                             // +0x28 (149 bytes)
    NetSaveVecPairCtor(b + 0xC0);                             // +0xC0 (149 bytes)

    *(DWORD *)(b + 0x158) = 0;
    *(DWORD *)(b + 0x15C) = 0;
    memcpy(b + 0x160, kCNetSaveGameNegInf, 8);                // qword_1BF9468 (-inf)
    *(DWORD *)(b + 0x168) = 0xFFFFFFFF;
    NetSaveMapCtor21(b + 0x16C, scratch8, &scratch1);         // +0x16C (0x20 bytes)

    NetSaveMapCtor11(b + 0x18C, scratch8, &scratch1);         // +0x18C (0x20 bytes)
    NetSaveMapCtor11(b + 0x1AC, scratch8, &scratch1);         // +0x1AC (0x20 bytes)
    NetSaveMapCtor19(b + 0x1CC, scratch8, &scratch1);         // +0x1CC (0x20 bytes)

    NetSaveScreenParamsCtor(b + 0x1EC);                       // +0x1EC (108 bytes)

    *(DWORD *)(b + 0x260) = 0;
    *(DWORD *)(b + 0x264) = 0;
    *(void **)(b + 0x268) = g_CNetSaveGameAppDataMapDesc;     // CExternalAppDataMap
    NetSaveAppDataMapCtor(b + 0x26C, scratch8, &scratch1);    // +0x26C (0x20 bytes)
    *(void **)(b + 0x28C) = g_CNetSaveGameAppDataMapDesc;     // CExternalAppDataMap
    NetSaveAppDataMapCtor(b + 0x290, scratch8, &scratch1);    // +0x290 (0x20 bytes)

    {
        static const BYTE kFlags[13] = { 0, 0, 0, 0, 1, 1, 0, 1, 0, 1, 0, 0, 0 };
        memcpy(b + 0x2B0, kFlags, 13);
    }

    // The +0x2C0 CNetPacketCallback: the DNameNode base ctor's {vtable, 0}
    // + the derived overwrite (vtable 0x01AEE610, zeros to +0x2DF).
    *(void **)(b + 0x2C0) = g_CNetSaveGamePacketCallbackVtable;
    *(DWORD *)(b + 0x2C4) = 0;
    *(DWORD *)(b + 0x2C8) = 0;
    *(BYTE *)(b + 0x2CC) = 0;
    memset(b + 0x2D0, 0, 0x10);                               // +0x2D0..+0x2DF

    // The six co-op packet registrations (original order; a fresh zeroed
    // 8-byte stack _ReaderWriterLock per registration).
    for (i = 0; i < 6; i++)
    {
        void *nm = GetNetManager();
        void *pm = CNetManagerGetPacketManager(nm);
        unsigned char lock[8];

        *(void **)(b + 0x2C8) = obj;                          // the callback back-pointer
        F3ReaderWriterLockCtor(lock);
        NetRegisterPacketCallback(pm, kCNetSaveGameRegs[i].id, lock,
                                  b + 0x2C0,
                                  kCNetSaveGameRegs[i].recv,
                                  kCNetSaveGameRegs[i].ser);
    }
    return obj;
}

// ============================================================
//  CNetSaveGameDtor  (0x627690 - 0x62791B)  -- the 0x2E0-byte (736-byte)
//  frontend co-op net object's destructor
//  [NOT byte-identical] placement-dependent (relative calls to the map
//  clear / node-dtor family, LHFree, ReleaseSharedSlot) and refs
//  CNetPacketCallbackDtor / LHFree / ReleaseSharedSlot at their original
//  high VAs (0x1898510 / 0x1A032C0 / 0x1A01320).
//
//  long CNetSaveGameDtor(void *obj)
//
//  thiscall on the 0x2E0-byte CNetSaveGame object (CGameEngine +0xA8,
//  built by CNetSaveGameCtor (sub_754DE0, above), registered on the
//  net manager for the co-op
//  save-game / loading-screen packet group: CNetFakeLoadScreenPacket 518,
//  CNetACSLoadScreenPacket 557, CNetSaveGamePacket 538,
//  CNetReceivedSaveGamePacket 539, CNetSetLoadingScreenEnabledPacket 540,
//  CNetSetSavingAsAllowedPacket 587). Tears down in reverse construction
//  order:
//   1. the two load-screen objects at +0x2DC / +0x2D8 (vtable slot 2 with
//      the object as the stdcall arg),
//   2. the +0x2C0 CNetPacketCallback (CNetPacketCallbackDtor),
//   3. the seven 32-byte map containers (+0x290 / +0x26C the two
//      CExternalAppDataMap objects, +0x1CC / +0x1AC / +0x18C / +0x16C
//      option maps, +0x008 the detail-option map): clear the tree, free
//      the sentinel (+0x18) then the head (+0x00), zero +0x18/+0x1C,
//   4. the four conditional 12-byte heap objects (+0x144 / +0x130 /
//      +0xAC / +0x98): free + zero all three words,
//   5. ReleaseSharedSlot(+0x04) and tail-return ReleaseSharedSlot(+0x00).
//
//  The original's clear calls (sub_6274A0 / sub_624730 / sub_533B50 /
//  sub_624820 / sub_40F100 -- five identical 226-227-byte thiscall
//  functions differing only in the node dtor) always receive the map's
//  live iterator state (a2/a4 = the map+0x00 head, a3 = *sentinel,
//  a5 = the +0x18 sentinel), so their iterator-invariant checks pass and
//  the fast path runs: destroy the tree from the sentinel's first
//  element, self-link the sentinel, zero the count, and write the
//  {head, sentinel} pair to an 8-byte out buffer (a dead store in the
//  dtor, dropped here). The `sentinel != 0` guard in F3NetSaveMapTearDown
//  keeps an unconstructed (zeroed) block a clean no-op in this build; a
//  constructed map always has both pointers allocated.
// ============================================================

// sub_411D90 (thiscall): release the two shared slots at +0 / +4 (a node's
// 8-byte key pair): for each non-null block, drop the block refcount (free
// the block via SharedBufferFree at 0, zero the slot) and drop the live-
// slot counter g_Addend -- +4 first, then +0.
static void F3ReleaseSlotPair(void *p)
{
    F3SharedBuffer **s = (F3SharedBuffer **)p;
    int i;
    for (i = 1; i >= 0; --i)
    {
        if (s[i] != 0)
        {
            if (InterlockedDecrement(&s[i]->refcount) <= 0 && s[i] != 0)
                SharedBufferFree(s[i]);
            s[i] = 0;
            InterlockedDecrement(&g_Addend);
        }
    }
}

// sub_534610 / sub_621760 / sub_6217A0 -- the three plain map-node tree
// dtors (identical shape; the non-sentinel flag byte at +0x11 / +0x19 /
// +0x21 respectively). Post-order walk over the +0 links while the flag
// byte is 0: recurse the right child (+8), free the node. thiscall on the
// map (ECX, unused) + the node as the stdcall arg.
static void NetSaveNodeDtorFlag(void *map, void *node, int flag)
{
    char *n = (char *)node;
    for (; *(BYTE *)(n + flag) == 0; )
    {
        char *next = (char *)*(void **)n;
        NetSaveNodeDtorFlag(map, *(void **)(n + 8), flag);
        LHFree(n);
        n = next;
    }
}
static void NetSaveNodeDtor11(void *map, void *node) { NetSaveNodeDtorFlag(map, node, 0x11); }
static void NetSaveNodeDtor19(void *map, void *node) { NetSaveNodeDtorFlag(map, node, 0x19); }
static void NetSaveNodeDtor21(void *map, void *node) { NetSaveNodeDtorFlag(map, node, 0x21); }

// sub_6273D0 -- the +0x290 / +0x26C external-app-data maps' node dtor: the
// plain post-order walk (flag +0x35) that also frees the node's 12-byte
// payload at +0x28 and zeroes +0x28/+0x2C/+0x30 before freeing the node.
static void NetSaveAppDataNodeDtor(void *map, void *node)
{
    (void)map;
    char *n = (char *)node;
    for (; *(BYTE *)(n + 0x35) == 0; )
    {
        char *next = (char *)*(void **)n;
        NetSaveAppDataNodeDtor(map, *(void **)(n + 8));
        if (*(void **)(n + 0x28) != 0)
            LHFree(*(void **)(n + 0x28));
        *(void **)(n + 0x28) = 0;
        *(void **)(n + 0x2C) = 0;
        *(void **)(n + 0x30) = 0;
        LHFree(n);
        n = next;
    }
}

// sub_410ED0 -- the +0x008 detail-option map's node dtor (DestroyDetail
// OptionSubtree): the plain post-order walk (flag +0x15) with the node's
// 8-byte key pair (+0x0C) released through F3ReleaseSlotPair (sub_411D90)
// before each node free.
static void NetSaveDetailOptionNodeDtor(void *map, void *node)
{
    (void)map;
    char *n = (char *)node;
    for (; *(BYTE *)(n + 0x15) == 0; )
    {
        char *next = (char *)*(void **)n;
        NetSaveDetailOptionNodeDtor(map, *(void **)(n + 8));
        F3ReleaseSlotPair(n + 0x0C);
        LHFree(n);
        n = next;
    }
}

typedef void (*F3NetSaveNodeDtorFn)(void *map, void *node);

// The common fast path of the five clear functions (see above): destroy
// the tree from the sentinel's first element (sentinel->link1, +0x04),
// self-link the sentinel (link0/link1/link2 := sentinel), zero the count
// (+0x1C), then free the sentinel (map+0x18), zero +0x18/+0x1C, and free
// the head (map+0x00) -- the head is deliberately left dangling, as in
// the original.
static void F3NetSaveMapTearDown(char *map, F3NetSaveNodeDtorFn nodeDtor)
{
    void *head = *(void **)map;
    void *root = *(void **)(map + 0x18);

    if (root != 0)
    {
        (*nodeDtor)(map, *(void **)((char *)root + 4));
        *(void **)root = root;
        *(void **)(map + 0x1C) = 0;
        *(void **)((char *)root + 4) = root;
        *(void **)((char *)root + 8) = root;
    }
    LHFree(root);
    *(void **)(map + 0x18) = 0;
    *(void **)(map + 0x1C) = 0;
    LHFree(head);
}

// The two load-screen objects' release (the original's
// `mov ecx, [obj]; mov edx, [ecx+8]; push obj; call edx`): vtable slot 2
// dispatched with the object as the stdcall arg (ECX carries the vtable
// pointer, which a stdcall callee does not read as input).
static void F3VtSlot2Release(void *p)
{
    void **vt = (void **)*(void **)p;
    ((void (WINAPI *)(void *))vt[2])(p);
}

long CNetSaveGameDtor(void *obj)
{
    char *b = (char *)obj;
    void *p;

    // 1-2. The two load-screen objects (+0x2DC first, then +0x2D8).
    p = *(void **)(b + 0x2DC);
    if (p != 0)
        F3VtSlot2Release(p);
    p = *(void **)(b + 0x2D8);
    if (p != 0)
        F3VtSlot2Release(p);

    // 3. The +0x2C0 CNetPacketCallback.
    CNetPacketCallbackDtor(b + 0x2C0);

    // 4. The seven 32-byte map containers (reverse construction order).
    F3NetSaveMapTearDown(b + 0x290, NetSaveAppDataNodeDtor);      // sub_6274A0
    F3NetSaveMapTearDown(b + 0x26C, NetSaveAppDataNodeDtor);      // sub_6274A0
    F3NetSaveMapTearDown(b + 0x1CC, NetSaveNodeDtor19);           // sub_624730
    F3NetSaveMapTearDown(b + 0x1AC, NetSaveNodeDtor11);           // sub_533B50
    F3NetSaveMapTearDown(b + 0x18C, NetSaveNodeDtor11);           // sub_533B50
    F3NetSaveMapTearDown(b + 0x16C, NetSaveNodeDtor21);           // sub_624820

    // 5. The four conditional 12-byte heap objects.
    if (*(void **)(b + 0x144) != 0)
    {
        LHFree(*(void **)(b + 0x144));
        *(void **)(b + 0x144) = 0;
        *(void **)(b + 0x148) = 0;
        *(void **)(b + 0x14C) = 0;
    }
    if (*(void **)(b + 0x130) != 0)
    {
        LHFree(*(void **)(b + 0x130));
        *(void **)(b + 0x130) = 0;
        *(void **)(b + 0x134) = 0;
        *(void **)(b + 0x138) = 0;
    }
    if (*(void **)(b + 0xAC) != 0)
    {
        LHFree(*(void **)(b + 0xAC));
        *(void **)(b + 0xAC) = 0;
        *(void **)(b + 0xB0) = 0;
        *(void **)(b + 0xB4) = 0;
    }
    if (*(void **)(b + 0x98) != 0)
    {
        LHFree(*(void **)(b + 0x98));
        *(void **)(b + 0x98) = 0;
        *(void **)(b + 0x9C) = 0;
        *(void **)(b + 0xA0) = 0;
    }

    // 6. The +0x008 detail-option map.
    F3NetSaveMapTearDown(b + 0x008, NetSaveDetailOptionNodeDtor); // sub_40F100

    // 7. The two shared slots (+0x04, then the tail-return +0x00).
    ReleaseSharedSlot((F3SharedBuffer **)(b + 4));
    return ReleaseSharedSlot((F3SharedBuffer **)b);
}

// ============================================================
//  SubNodeTreeDtor  (0x625BB0 - 0x625C2F)  -- recursive node-tree destructor
//  [NOT byte-identical] placement-dependent (relative recursive call, the
//  vtable slot 2 dispatch, and the LHFree calls).
//
//  void SubNodeTreeDtor(void *node)
//
//  stdcall. Walks the node list rooted at `node` (circular, +0 links) while
//  the node's +0x29 flag byte is 0 (the 12/44-byte sentinels carry 1 and stop
//  the walk): recurses into the child list (+8), releases every entry of the
//  +0x1C..+0x20 entry array through vtable slot 2 and frees the array, zeroes
//  +0x1C/+0x20/+0x24, frees the +0x10 pointer's object, and frees the node.
// ============================================================
//  [DEVIATION FIX, crash #43] the walk advances EXACTLY ONCE per iteration --
//  to the node's +0 left link, saved in `next` before the frees and assigned
//  at the bottom (the original's `mov ebp,[ebp+0]` at 0x625BD5, used directly).
//  An earlier form kept the advance in the FOR INCREMENT (`for (;; node =
//  *(void **)node)`) on top of the body's `node = next`, so the increment
//  dereferenced the already-advanced node: after destroying a subtree the walk
//  landed on the sentinel H and then jumped to *H = H->left = the leftmost
//  node, re-walking freed nodes and double-freeing their payload blocks
//  (c0000374 in CGameEngineDestroy step 5).  Any non-empty tree crashed; the
//  path only became live once the bank-cache node build was implemented.
static void SubNodeTreeDtor(void *node)
{
    for (;;)
    {
        char *b = (char *)node;
        if (*(BYTE *)(b + 0x29) != 0)
            break;

        SubNodeTreeDtor(*(void **)(b + 8));          // the child list

        void *arr  = *(void **)(b + 0x1C);
        void *next = *(void **)b;
        if (arr != 0)
        {
            for (void *j = *(void **)(b + 0x20); arr != j; j = (char *)j + 4)
            {
                void *v = *(void **)j;
                if (v != 0)
                    ((void (*)(void *))((void **)*(void **)v)[2])(v);
            }
            LHFree(arr);
        }

        *(void **)(b + 0x1C) = 0;
        *(void **)(b + 0x20) = 0;
        *(void **)(b + 0x24) = 0;
        LHFree(*(void **)(b + 0x10));
        LHFree(node);
        node = next;
    }
}

// ============================================================
//  SubListDtor  (0x626420 - 0x6266A3)  -- the +0xC8 sub-object list dtor
//  [NOT byte-identical] placement-dependent (relative calls to SubNodeTreeDtor).
//
//  void *SubListDtor(void *obj, void *out, void *a3, void *a4, void *a5, void *a6)
//
//  Thiscall on the +0xC8 sub-object. The iterator pair (a3/a5 = the 4-byte
//  heap node, a4/a6 = the 44-byte sentinel block) always satisfies the
//  empty-list checks as called from CGameEngineDestroy, so the live path is:
//  SubNodeTreeDtor on the last node, self-relink the sentinel, zero the count
//  (+0x1C), and set the out pair to {0, first} then {*this, first}.
// ============================================================
static void *SubListDtor(void *obj, void *out, void *a3, void *a4, void *a5, void *a6)
{
    (void)a4; (void)a6;
    char *b = (char *)obj;
    void *block = *(void **)(b + 0x18);

    SubNodeTreeDtor(*(void **)((char *)block + 4));
    *(void **)((char *)block + 4) = block;
    *(void **)(b + 0x1C)          = 0;
    *(void **)block               = block;
    *(void **)((char *)block + 8) = block;

    void **o = (void **)out;
    o[0] = 0;
    o[1] = *(void **)block;
    o[0] = *(void **)b;
    return out;
}

// ============================================================
//  SehBlockArrayDtor  (0x622C00 - 0x622C53)  -- release an SEH-block array
//  [NOT byte-identical] placement-dependent (relative calls to
//  InterlockedDecrement and LHFree).
//
//  void SehBlockArrayDtor(void *begin, void *end)
//
//  For every 8-byte entry in [begin, end): release the SEH block at +4
//  (refcount, handler, arg) when its refcount drops to zero, then zero both
//  words. The extra two arguments the original caller pushes are unused.
// ============================================================
static void SehBlockArrayDtor(void *begin, void *end)
{
    for (char *i = (char *)begin; i != (char *)end; i += 8)
    {
        void *block = *(void **)(i + 4);
        if (block != 0 && InterlockedDecrement((volatile LONG *)block) == 0)
        {
            void **b = (void **)block;
            ((void (*)(void *))b[1])(b[2]);
            LHFree(block);
        }
        *(void **)i       = 0;
        *(void **)(i + 4) = 0;
    }
}

// Release a direct F3SehBlock pointer ({refcount, handler, arg}): decrement
// the refcount, and at zero invoke the handler on the arg and free the block.
static void F3SehBlockRelease(void *p)
{
    if (p == 0)
        return;
    if (InterlockedDecrement((volatile LONG *)p) == 0)
    {
        void **b = (void **)p;
        ((void (*)(void *))b[1])(b[2]);
        LHFree(p);
    }
}

// Reset one CGameVersion node list (12-byte sentinel at `headSlot`, 4-byte
// heap node at `nodeSlot`, count at headSlot+1): self-relink the sentinel,
// zero the count, free every list node, free the sentinel, zero the head
// slot, and free the heap node.
static void VersionListDtor(void **headSlot, void **nodeSlot)
{
    void *head = *headSlot;
    void *node = *(void **)head;
    *(void **)head              = head;
    *(void **)((char *)head + 4) = head;
    headSlot[1]                 = 0;
    for (;; node = *(void **)node)
    {
        if (node == head)
            break;
        LHFree(node);
    }
    LHFree(head);
    *headSlot  = 0;
    LHFree(*nodeSlot);
}

// ============================================================
//  CGameEngineDestroy  (0x61C670 - 0x61CB62)  -- the game engine destructor
//  [NOT byte-identical] placement-dependent (relative calls to the component
//  vtable slot 0, LHFree, the CRT DeleteCriticalSection, and the remaining
//  stubs above) and it writes the high-VA global dword_1DBD9DC.
//
//  void CGameEngineDestroy(CGameEngine *obj)
//
//  Thiscall. The third and last of the post-game teardown trio (it runs
//  after CGameEngineCleanup on both the success and failure paths of
//  RunFrontEnd). It: flushes the CGameRenderer (+0x9C) through the 0x72F7xx
//  log family; releases every component on the node list through vtable slot
//  0 (freeIt = 1), walking the +0 links from the front node to the back;
//  resets the node list to empty and frees its nodes; clears the
//  current-instance global (dword_1DBD9DC) and deletes cs3 (+0x148); tears
//  down the three CGameVersion lists (+0x108/+0x124/+0x140); destroys the
//  +0xC8 sub-object's list and frees its 44-byte block and 4-byte heap node;
//  releases member0xC4/member0xC0/member0xB8 (vtable slot 0) and frees the
//  8-byte SEH wrapper at member0xB4; frees the member0xB0 (0x6234A0) and
//  member0xA8 CNetSaveGame objects (CNetSaveGameDtor, 0x627690); releases
//  the direct SEH-block members
//  member0xA4/member0x94/member0x8C, zeroing their +0xA0/+0x90/+0x88
//  partners; releases member0x9C (vtable slot 0) and frees the member0x98
//  object (0x18EB1A0); invokes vtable slot 2 on member0x7C/member0x78 (not
//  zeroed); deletes cs2 (+0x60) and cs1 (+0x48); destroys the +0x30
//  sub-object's SEH array (0x622C00) and frees sub0x30A and the 4-byte heap
//  node (+0x30), zeroing sub0x30A/B/C; releases member0x2C/member0x28
//  (vtable slot 0); resets the node list a second time, this time also
//  freeing the 12-byte sentinel and zeroing listFirst; and frees the 4-byte
//  heap node (+0x00).
// ============================================================
static void CGameEngineDestroy(CGameEngine *obj)
{
    // 1. The CGameRenderer (+0x9C): the 0x72F7xx debug/log family.
    if (obj->member0x9C != 0)
    {
        if (sub_72F8E0(obj->member0x9C) != 0)
            sub_72F7E0(obj->member0x9C);
        sub_72F7D0(obj->member0x9C);
    }

    // 2. Release every component on the node list (vtable slot 0, freeIt = 1),
    //    walking the +0 links from the front node to the back.
    void *head = obj->listFirst;
    obj->listLast = obj->heapNode;
    void *cur = *(void **)head;
    for (;; cur = *(void **)cur)
    {
        obj->listSentinel = cur;
        if (obj->listLast == 0 || obj->listLast != obj->heapNode)
            F3InvalidParam();
        if (cur == head)
            break;
        void *val = *(void **)((char *)cur + 8);
        if (val != 0)
            F3ReleaseOne(val);
    }

    // 3. Reset the list to empty (the sentinel is kept), free the nodes, and
    //    reset the iterator pair to {heapNode, head}.
    head = obj->listFirst;
    {
        void *node = *(void **)head;
        *(void **)head              = head;
        *(void **)((char *)head + 4) = head;
        obj->listCount = 0;
        for (;; node = *(void **)node)
        {
            if (node == head)
                break;
            LHFree(node);
        }
    }
    obj->listLast     = obj->heapNode;
    obj->listSentinel = head;

    SetGameEngineInstance(0);            // dword_1DBD9DC = 0
    DeleteCriticalSection(&obj->cs3);

    // 4. The three CGameVersion lists (+0x108/+0x124/+0x140).
    CGameVersion *v = &obj->version;
    VersionListDtor(&v->list1Head, &v->node1);
    VersionListDtor(&v->list2Head, &v->node2);
    VersionListDtor(&v->list3Head, &v->node3);

    // 5. The +0xC8 sub-object: reset its +0xE0 list, free the 44-byte block,
    //    zero +0xE0/+0xE4, free the 4-byte heap node.
    {
        void *out[2];
        void *block  = obj->sub0xE0Block;
        void *nodeC8 = obj->sub0xC8Node;
        SubListDtor((char *)obj + 0xC8, out, nodeC8, *(void **)block,
                    nodeC8, block);
        LHFree(block);
        obj->sub0xE0Block = 0;
        obj->sub0xE4Count = 0;
        LHFree(obj->sub0xC8Node);
    }

    // 6. The component members (vtable slot 0 releases, then zero).
    if (obj->member0xC4 != 0)
        F3ReleaseOne(obj->member0xC4);
    obj->member0xC4 = 0;
    if (obj->member0xC0 != 0)
        F3ReleaseOne(obj->member0xC0);
    obj->member0xC0 = 0;
    if (obj->member0xB8 != 0)
        F3ReleaseOne(obj->member0xB8);
    obj->member0xB8 = 0;

    // 7. member0xB4: the 8-byte {value, SEH block} wrapper (GameImplWrapperCtor, 0x712430).
    if (obj->member0xB4 != 0)
    {
        void *w     = obj->member0xB4;
        void *block = *(void **)((char *)w + 4);
        if (block != 0 && InterlockedDecrement((volatile LONG *)block) == 0)
        {
            void **b = (void **)block;
            ((void (*)(void *))b[1])(b[2]);
            LHFree(block);
        }
        *(void **)w       = 0;
        *(void **)((char *)w + 4) = 0;
        LHFree(w);
    }
    obj->member0xB4 = 0;

    // 8. member0xB0: the 0x120-byte CVersionTable (CVersionTableDtor,
    //    sub_6234A0) + free.
    if (obj->member0xB0 != 0)
    {
        CVersionTableDtor(obj->member0xB0);
        LHFree(obj->member0xB0);
    }
    obj->member0xB0 = 0;

    // 9. member0xAC: vtable slot 0 release + zero.
    if (obj->member0xAC != 0)
        F3ReleaseOne(obj->member0xAC);
    obj->member0xAC = 0;

    // 10. member0xA8: the 0x2E0-byte CNetSaveGame (CNetSaveGameDtor, 0x627690) + free.
    if (obj->member0xA8 != 0)
    {
        CNetSaveGameDtor(obj->member0xA8);
        LHFree(obj->member0xA8);
    }
    obj->member0xA8 = 0;

    // 11. The direct SEH-block members (refcount, handler, arg), zeroing
    //     their +0xA0/+0x90/+0x88 partners.
    F3SehBlockRelease(obj->member0xA4);
    obj->member0xA0 = 0;
    obj->member0xA4 = 0;
    F3SehBlockRelease(obj->member0x94);
    obj->member0x90 = 0;
    obj->member0x94 = 0;
    F3SehBlockRelease(obj->member0x8C);
    obj->member0x88 = 0;
    obj->member0x8C = 0;

    // 12. member0x9C: vtable slot 0 release + zero.
    if (obj->member0x9C != 0)
        F3ReleaseOne(obj->member0x9C);
    obj->member0x9C = 0;

    // 13. member0x98: the 0x38-byte sorted map (CSortedMapDtor, 0x18EB1A0) + free.
    if (obj->member0x98 != 0)
    {
        CSortedMapDtor(obj->member0x98);
        LHFree(obj->member0x98);
    }
    obj->member0x98 = 0;

    // 14. member0x7C / member0x78: vtable slot 2 (not zeroed).
    if (obj->member0x7C != 0)
        ((void (*)(void *))((void **)*(void **)obj->member0x7C)[2])(obj->member0x7C);
    if (obj->member0x78 != 0)
        ((void (*)(void *))((void **)*(void **)obj->member0x78)[2])(obj->member0x78);

    DeleteCriticalSection(&obj->cs2);
    DeleteCriticalSection(&obj->cs1);

    // 15. The +0x30 sub-object: the SEH array (0x622C00), free sub0x30A and
    //     the 4-byte heap node, zero sub0x30A/B/C.
    if (obj->sub0x30A != 0)
    {
        SehBlockArrayDtor(obj->sub0x30A, obj->sub0x30B);
        LHFree(obj->sub0x30A);
    }
    obj->sub0x30A = 0;
    obj->sub0x30B = 0;
    obj->sub0x30C = 0;
    LHFree(obj->sub0x30Node);

    // 16. member0x2C / member0x28: vtable slot 0 releases + zero.
    {
        void *m;
        m = *(void **)((char *)obj + 0x2C);
        if (m != 0)
            F3ReleaseOne(m);
        *(void **)((char *)obj + 0x2C) = 0;
        m = *(void **)((char *)obj + 0x28);
        if (m != 0)
            F3ReleaseOne(m);
        *(void **)((char *)obj + 0x28) = 0;
    }

    // 17. The final list reset: free the remaining nodes, then the 12-byte
    //     sentinel itself, and zero listFirst.
    head = obj->listFirst;
    {
        void *node = *(void **)head;
        *(void **)head              = head;
        *(void **)((char *)head + 4) = head;
        obj->listCount = 0;
        for (;; node = *(void **)node)
        {
            if (node == head)
                break;
            LHFree(node);
        }
    }
    LHFree(head);
    obj->listFirst = 0;

    // 18. Free the 4-byte heap node (not zeroed).
    LHFree(obj->heapNode);
}

// ============================================================
//  ReleaseDebugHandlerPair  (0x00401700 - 0x00401742)  -- release the debug
//  handler pair registration
//  [NOT byte-identical] references the high-VA InterlockedDecrement IAT slot
//  (0x01AD52FC) and the heap table (dword_2075B24, 0x02075B24) via absolute
//  memory ops.
//
//  void ReleaseDebugHandlerPair(F3ObjReg *reg)
//
//  Byte-for-byte identical body to ReleaseObjectPair (0x403220) / the pair
//  releasers at 0x55DB10 / 0x55D7C0: decrement the SEH block's refcount, and
//  when it reaches zero invoke handler(arg) and free the block via the game
//  heap, then clear both words of the pair. Its sole call is GameThread's
//  end-of-thread release of the CFableWindowsDebugHandler registration it
//  built locally (reg1); the global pair keeps owning its own reference.
//  Delegates to ReleaseObjectPair for the identical release sequence.
// ============================================================
static void ReleaseDebugHandlerPair(F3ObjReg *reg) { ReleaseObjectPair(reg); }

// ============================================================
//  HeapStressTest  (0x18986E0 - 0x189888C)  -- engine heap sanity check
//  [NOT byte-identical] placement-dependent (relative call to LHAlloc,
//  indirect heap frees, /GS stack cookie, 0x3E8-iteration loops).
//
//  void *HeapStressTest(void)
//
//  The engine's heap self-test: allocate 1000 (0x3E8) 16-byte blocks and free
//  them all again, stressing the allocator. The original builds an intrusive
//  doubly-linked list over the blocks (list head embedded at offset 4 of each
//  block, first block held in the global dword_20B5FC8) and tears it down by
//  removing the head and tail block each iteration, freeing the head before the
//  tail -- which yields the exact allocation/free sequence reproduced here.
//  The return value is discarded by the sole caller (GameThread).
// ============================================================
static void *HeapStressTest(void)
{
    static void *g_head = 0;        // dword_20B5FC8: first allocated block
    void        *blocks[0x3E8];     // the 1000 blocks (the list is internal)

    for (int i = 0; i < 0x3E8; i++)
        blocks[i] = LHAlloc(16);
    g_head = blocks[0];

    // Remove head + tail each iteration (head freed before tail): the free
    // order is N1, N1000, N2, N999, ..., N500, N501.
    for (int k = 1; k <= 0x1F4; k++)   // 0x1F4 = 500 iterations
    {
        LHFree(blocks[k - 1]);         // head block (Nk)
        LHFree(blocks[0x3E8 - k]);     // tail block (N(1001-k))
    }
    return g_head;
}

// ============================================================
//  GameThread  (0x00615380 - 0x00615740)  -- the game thread entry point
//  [NOT byte-identical] placement-dependent (many relative calls to engine
//  callees and Win32/CRT functions).
//
//  void GameThread(void *a1)
//
//  Called by _beginthread (RunGame) with a 0x40000-byte stack. It:
//    1. Names the thread "GameThread", sets heap info (class 1), FrameworkInit.
//    2. Creates a debug handler, a 48-byte object, and a CDebugTraceFable, each
//       with an SEH cleanup block. The debug handler's SEH block is kept
//       (released at the end by ReleaseDebugHandlerPair); the other two release their local
//       reference immediately (leaving the global as the owner).
//    3. Clears the game buffer and loads a shared-memory blob named after the
//       exe (-=[SMS_<exename>_SMS]=-). If the blob is missing, shows a message
//       box and ExitProcess(1).
//    4. Runs the game (CGameEngineCtor, RunFrontEnd) and sets the exit code
//       (dword_1DBD00C); on success it pumps the component shutdown
//       (CGameEngineShutdown, CGameEngineCleanup), then cleans up
//       (CGameEngineDestroy, ReleaseDebugHandlerPair).
// ============================================================
void GameThread(void *a1)
{
    int arg = (int)a1;

    // 1. Thread setup + framework init.
    HeapSetInformation(NULL, (HEAP_INFORMATION_CLASS)1, NULL, 0);
    SetThreadName("GameThread");   // announce the thread name (first-chance SEH raise)
    FrameworkInit();

    // 2. Debug handler (4-byte) + SEH block (LHFreeHandler). The SEH block is
    //    kept (released at the end by ReleaseDebugHandlerPair), not released here.
    F3ObjReg reg1;
    reg1.object = LHAlloc(4);
    if (reg1.object)
        *(void **)reg1.object = g_CFableWindowsDebugHandlerVtable;
    reg1.sehBlock = 0;
    if (reg1.object && (reg1.sehBlock = LHAlloc(12)) != 0)
    {
        F3SehBlock *sb = (F3SehBlock *)reg1.sehBlock;
        sb->refcount = 1;
        sb->handler  = LHFreeHandler;
        sb->arg      = (int)reg1.object;
    }
    SetDebugHandler(&reg1);   // register the CFableWindowsDebugHandler (0x1A02DD0)

    // 3. 48-byte object (CManagerWin32Ctor) + SEH block (DisposeManager); release local.
    F3ObjReg reg2;
    reg2.object = LHAlloc(48);
    reg2.object = reg2.object ? CManagerWin32Ctor(reg2.object) : 0;
    reg2.sehBlock = 0;
    if (reg2.object && (reg2.sehBlock = LHAlloc(12)) != 0)
    {
        F3SehBlock *sb = (F3SehBlock *)reg2.sehBlock;
        sb->refcount = 1;
        sb->handler  = DisposeManager;
        sb->arg      = (int)reg2.object;
    }
    SetManager(&reg2);
    F3ReleaseSehRef(reg2.sehBlock);

    // 4. CDebugTraceFable (8-byte) + SEH block (JmpLHFree); release local.
    F3ObjReg reg3;
    reg3.object = LHAlloc(8);
    if (reg3.object)
    {
        *(void **)reg3.object = g_CDebugTraceFableVtable;
        InitSharedSlot((F3SharedBuffer **)((char *)reg3.object + 4));   // construct the +4 string slot
        SetSaveGamePath((F3SharedBuffer **)(char *)reg3.object + 1, "FTRACE");
    }
    reg3.sehBlock = 0;
    if (reg3.object && (reg3.sehBlock = LHAlloc(12)) != 0)
    {
        F3SehBlock *sb = (F3SehBlock *)reg3.sehBlock;
        sb->refcount = 1;
        sb->handler  = JmpLHFree;
        sb->arg      = (int)reg3.object;
    }
    SetDebugTrace(&reg3);
    F3ReleaseSehRef(reg3.sehBlock);

    // 5. Heap sanity check + clear the game buffer.
    HeapStressTest();
    if (GetGameBuffer() != 0)
        memset(GetGameBuffer(), 0, 0x6C4);

    // 6. Load the shared-memory blob (named after the exe).
    WCHAR Filename[0x800];
    WCHAR Buffer[0x800];
    memset(Filename, 0, sizeof(Filename));
    memset(Buffer, 0, sizeof(Buffer));
    g_byte_1DBD008 = 0;
    if (GetGameBuffer() != 0)
    {
        HMODULE hMod = GetModuleHandleA(NULL);
        if (GetModuleFileNameW(hMod, Filename, 0x800) != 0)
        {
            const WCHAR *p = wcsrchr(Filename, L'\\');
            if (p == 0)
                p = wcsrchr(Filename, L'/');
            if (p != 0)
            {
                _snwprintf(Buffer, 0x800, L"-=[SMS_%s_SMS]=-", p + 1);
                HANDLE hMap = OpenFileMappingW(FILE_MAP_READ, FALSE, Buffer);
                if (hMap != 0)
                {
                    BYTE *view = (BYTE *)MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
                    if (view != 0)
                    {
                        if (GetGameBuffer() != 0)
                            memcpy(GetGameBuffer(), view, 0x6C4);
                        if (UnmapViewOfFile(view))
                            g_byte_1DBD008 = 1;
                    }
                    CloseHandle(hMap);
                }
            }
        }
    }

    // 7. If the blob was not loaded, show a message box and exit.
    if (g_byte_1DBD008 == 0)
    {
        int v19 = (int)GetManager();
        const WCHAR *title = GetLocalizedString((const WCHAR ***)GetLocaleEntry(g_dword_1DBD010));
        const WCHAR *body  = GetLocalizedString((const WCHAR ***)GetLocaleEntry(g_dword_1DBD014));
        HWND hwnd = 0;
        if (v19)
        {
            void **vtable = (void **)*(void ***)v19;
            int (__thiscall *getWindow)(int) =
                (int (__thiscall *)(int))vtable[8];   // vtable slot at offset 32
            hwnd = (HWND)getWindow(v19);
        }
        MessageBoxW(hwnd, body, title, MB_ICONERROR);   // 0x10
        ExitProcess(1);
    }

    // 8. Run the game. Zero the buffer so the freshly-constructed engine has
    //    well-defined (null) object slots; CGameEngineCtor re-initializes the
    //    rest in place.
    char ArgList[356];
    memset(ArgList, 0, sizeof(ArgList));
    CGameEngineCtor(ArgList);
    if (RunFrontEnd(ArgList, arg) != 0)   // success -> run the component shutdown
    {
        CGameEngineShutdown((CGameEngine *)ArgList);
        CGameEngineCleanup((CGameEngine *)ArgList);
        g_dword_1DBD00C = 0;   // process exit code (returned by RunGame)
    }
    else
    {
        g_dword_1DBD00C = 1;
    }

    // 8b. Join the "Permanent Bank Mounter" thread before tearing the engine
    //     down.  The original (0x615380) stores its handle at engine +0x80
    //     and never reads it again, so the thread is fire-and-forget -- but
    //     the CGameEngine it works on is ArgList, a local of THIS thread, and
    //     _threadstarte frees this stack the moment we return.  When the
    //     mounter is still early in its work (it does real file-subsystem I/O
    //     in MountAnimsBank) it then dereferences the dead stack: the
    //     first-chance c0000005 at MountVideoFile+0x6e reading [obj+0x3C].
    //     Waiting here -- while the engine is still fully constructed and
    //     before CGameEngineDestroy releases its members -- removes the race
    //     without changing what the mounter itself does.
    //
    //     crash #31: NO CloseHandle here.  `_beginthread` hands back a thread
    //     handle that the static CRT releases when the thread finishes, so by
    //     the time the wait returns the handle is already out of the process
    //     handle table: `!handle <h>` reports it as a Thread before the wait
    //     and "Could not duplicate handle <h>, error 6" (ERROR_INVALID_HANDLE)
    //     right after it.  Closing it therefore raised an unhandled second
    //     chance c0000008 in ntdll!ZwClose and killed the process right after
    //     the front end finished.  The wait alone is what the join needs.
    {
        HANDLE bankThread = (HANDLE)((DWORD *)ArgList)[0x80 / 4];
        if (bankThread != 0)
        {
            WaitForSingleObject(bankThread, INFINITE);
            ((DWORD *)ArgList)[0x80 / 4] = 0;
        }
    }

    CGameEngineDestroy((CGameEngine *)ArgList);

    // 9. Free the debug handler (release the local SEH-block reference).
    ReleaseDebugHandlerPair(&reg1);
}
