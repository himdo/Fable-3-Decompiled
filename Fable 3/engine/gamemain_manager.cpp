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



// SoundByteCtor  (0x145D500 - 0x145D503)  -- the 1-byte sound-system
//  object's null constructor: thiscall, `mov eax, ecx; retn`. Returns this.
static void *SoundByteCtor(void *obj) { return obj; }


// Vec4Set  (0x415350 - 0x41537C)  -- store one SSE vector: the SSE thiscall
//  `*this = {x, y, z, 0.0f}` for the 16-byte vector slot in ECX.
static void Vec4Set(void *out, float x, float y, float z)
{
    float *v = (float *)out;
    v[0] = x;
    v[1] = y;
    v[2] = z;
    v[3] = 0.0f;
}


//  StageAddEntity  (sub_1461530, 0x1461530 - 0x1461558)  -- the audio-comms
//  command stager (thiscall-in-ECX the cache, one stack arg a1): stage a
//  1-slot allocation in the main audio-comms cache (g_unk_1DDC830, 0x1DDC830)
//  via VfsAllocCacheAlloc (wait = 1) -- returns 0 pre-VFS-init (the cache
//  object is zero BSS in this build, so the stage is a no-op); on success
//  the staged object's +0x04 word = a1 and its +0x00 slot = the CAddEntity
//  vftable (0 until the NFramework vftables land), then the stage is
//  committed with VfsAllocCacheFinalize (which releases the critical section).
//  [NOT byte-identical] placement-dependent (relative calls to
//  VfsAllocCacheAlloc / VfsAllocCacheFinalize).
static void StageAddEntity(void *a1)
{
    DWORD *v1 = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDC830, 1);
    if (v1 != 0)
    {
        v1[1] = (DWORD)a1;
        v1[0] = 0;   // &CAddEntity vftable (0 until the NFramework vftables land)
        VfsAllocCacheFinalize(g_unk_1DDC830);
    }
}


//  SoundEntityCtor  (sub_146E8B0, 0x146E8B0 - 0x146E903)  -- the 20-byte
//  CAPIEntity-like object constructor (thiscall-in-ECX, plain retn): install
//  the CAPIEntity vftable (+0x00, 0 until the NFramework vftables land), the
//  CAutoDeleteMeManagement vftable (+0x04, 0 likewise), 0 at +0x0C, the
//  self-link at +0x08, then the 12-byte node: LHAlloc(0xC), +0x10 = the node
//  (or 0 on failure), then StageAddEntity(node). Returns this (the object).
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc /
//  StageAddEntity).
static void *SoundEntityCtor(void *obj)
{
    DWORD *t = (DWORD *)obj;
    t[0x00 / 4] = 0;   // &CAPIEntity vftable (0 until the NFramework vftables land)
    t[0x04 / 4] = 0;   // &CAutoDeleteMeManagement vftable (0 until the NFramework vftables land)
    t[0x0C / 4] = 0;
    t[0x08 / 4] = (DWORD)obj;   // the self-link
    void *v2 = LHAlloc(0xC);
    if (v2 != 0)
    {
        *(DWORD *)v2 = 0;
        *(DWORD *)((char *)v2 + 4) = 0;
        *(BYTE *)((char *)v2 + 8) = 0;
        *(DWORD *)((char *)obj + 0x10) = (DWORD)v2;
        StageAddEntity(v2);
    }
    else
    {
        *(DWORD *)((char *)obj + 0x10) = 0;
        StageAddEntity(0);
    }
    return obj;
}


//  BindSoundSlot  (sub_146EAA0, 0x146EAA0 - 0x146EB0A) -- the cdecl (one &a1
//  stack arg) sound-slot binding worker: LHAlloc(0x14) a 20-byte block,
//  construct the object in it (SoundEntityCtor), then bind the sound object
//  (a1): a1[0] = the constructed object, a1[1] = the +0x04 auto-delete slot
//  of that object, returning the input object.  [NOT byte-identical]
//  placement-dependent (relative calls to LHAlloc / SoundEntityCtor).
static void *BindSoundSlot(void *a1)
{
    DWORD *v1 = (DWORD *)LHAlloc(0x14);
    if (v1 != 0)
    {
        DWORD *v2 = (DWORD *)SoundEntityCtor(v1);
        if (v2 != 0)
        {
            DWORD *v5 = (DWORD *)((char *)v2 + 4);   // the +0x04 auto-delete slot
            DWORD *a = (DWORD *)a1;
            a[0] = 0;
            a[1] = 0;
            if ((DWORD)v2 + 4 != 0)                   // v2 != -4
                (void)0;   // (**v5)(v2 + 4) -- CAutoDeleteMeManagement vftable
                           // slot 0 on (v2 + 4).  [STUB] the audio subsystem is
                           // not implemented -- no-op.
            DWORD v6 = a[1];                          // the sound object's +0x04 word
            if (v6 != 0)
                (void)0;   // (*(void(__thiscall**)(int))(*(DWORD*)v6 + 4))(v6)
                           // -- the vftable slot 1 call on the +0x04 object.
                           // [STUB] the audio subsystem is not implemented --
                           // no-op.
            a[1] = (DWORD)v5;
            a[0] = (DWORD)v2;
            return a1;
        }
    }
    DWORD *a = (DWORD *)a1;
    a[0] = 0;
    a[1] = 0;
    return a1;
}


// QuerySoundSystem  (0x145DD40 - 0x145DD54)  -- the sound-system query
//  (a __stdcall wrapper: push the &soundObj arg, call BindSoundSlot
//  (cdecl), return the arg).  Faithful semantics: the worker constructs the
//  20-byte CAPIEntity-like object and binds it into the sound object.
//  [NOT byte-identical] placement-dependent (relative call to BindSoundSlot
//  -- the original's E8 is not reproduced).
static int __stdcall QuerySoundSystem(int soundObj)
{
    BindSoundSlot((void *)(DWORD)soundObj);
    return soundObj;
}


//  nullsub_122  (0x145D510 - 0x145D511)  -- the empty 1-byte destructor
//  (thiscall): the SoundByteCtor local's teardown -- writes nothing (the
//  shared no-op the CSimpleMusicControllerCtor / 0xB6B3xx / 0x18FB880
//  sites call).
static void nullsub_122(void *obj) { (void)obj; }


//  StageAddEmitter  (sub_1_14616C0, 0x14616D0 - 0x14616FF)  -- the audio-comms
//  emitter stager: stage a 1-slot allocation in the main audio-comms cache
//  (g_unk_1DDC830, 0x1DDC830) via VfsAllocCacheAlloc (wait = 1) -- returns 0
//  pre-VFS-init (the cache object is zero BSS in this build, so the stage is a
//  no-op); on success the staged object's +0x04 word = the entity node, its
//  +0x00 slot = the CAddEmitter vftable (0 until the NFramework vftables land)
//  and its +0x08 word = the emitter node, then VfsAllocCacheFinalize commits
//  the stage.  The two-payload-word emitter counterpart of StageAddEntity.
//  [NOT byte-identical] placement-dependent (relative calls to
//  VfsAllocCacheAlloc / VfsAllocCacheFinalize).
static void StageAddEmitter(void *entityNode, void *emitterNode)
{
    DWORD *v1 = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDC830, 1);
    if (v1 != 0)
    {
        v1[1] = (DWORD)entityNode;
        v1[0] = 0;   // &CAddEmitter vftable (0 until the NFramework vftables land)
        v1[2] = (DWORD)emitterNode;
        VfsAllocCacheFinalize(g_unk_1DDC830);
    }
}


//  SoundEmitterCtor  (sub_1_146E860, 0x146E860 - 0x146E8AE, 78 B)  -- the 20-byte
//  CAPIEmitter-like object constructor (thiscall-in-ECX, the entity node on
//  the stack): install the CAPIEmitter vftable (+0x00, 0 until the NFramework
//  vftables land), the CAutoDeleteMeManagement vftable (+0x04, 0 likewise), 0
//  at +0x0C, the self-link at +0x08, then the 16-byte node (LHAlloc(16),
//  zeroed, +0x10 = the node, 0 on failure), then StageAddEmitter(entityNode,
//  node).  Returns this.  The emitter counterpart of SoundEntityCtor.
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc /
//  StageAddEmitter).
static void *SoundEmitterCtor(void *obj, void *entityNode)
{
    DWORD *t = (DWORD *)obj;
    t[0x00 / 4] = 0;   // &CAPIEmitter vftable (0 until the NFramework vftables land)
    t[0x04 / 4] = 0;   // &CAutoDeleteMeManagement vftable (0 likewise)
    t[0x0C / 4] = 0;
    t[0x08 / 4] = (DWORD)obj;   // the self-link
    void *v3 = LHAlloc(16);
    if (v3 != 0)
    {
        *(DWORD *)v3 = 0;
        *(DWORD *)((char *)v3 + 4) = 0;
        *(DWORD *)((char *)v3 + 8) = 0;
        *(BYTE *)((char *)v3 + 12) = 0;
    }
    else
        v3 = 0;
    t[0x10 / 4] = (DWORD)v3;
    StageAddEmitter(entityNode, v3);
    return obj;
}


//  BindSoundEmitter  (sub_1_146E9F0, 0x146EA00 - 0x146EA6F)  -- the emitter
//  counterpart of BindSoundSlot (cdecl, the out pair + the entity node on the
//  stack): LHAlloc(20) a 20-byte block, construct the CAPIEmitter-like object
//  in it (SoundEmitterCtor), then bind the pair (a1): a1[0] = 0, a1[1] = 0,
//  the CAutoDeleteMeManagement vftable slot 0 call on the +0x04 slot is a
//  [STUB] no-op while the audio subsystem is stubbed, then a1[1] = the +0x04
//  slot address and a1[0] = the constructed object.  Returns the pair.
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc /
//  SoundEmitterCtor).
static void *BindSoundEmitter(void **a1, void *entityNode)
{
    void *p = LHAlloc(20);
    if (p != 0)
    {
        void *v2 = SoundEmitterCtor(p, entityNode);
        if (v2 != 0)
        {
            void **slot = (void **)((char *)v2 + 4);   // the +0x04 auto-delete slot
            a1[0] = 0;
            a1[1] = 0;
            if ((DWORD)v2 + 4 != 0)                    // v2 != -4
                (void)0;   // (**v5)(v2 + 4) -- CAutoDeleteMeManagement vftable
                           // slot 0 on (v2 + 4).  [STUB] the audio subsystem is
                           // not implemented -- no-op.
            if (a1[1] != 0)
                (void)0;   // the old +0x04 slot's vftable slot 1 release.
                           // [STUB] -- no-op.
            a1[1] = slot;
            a1[0] = v2;
            return a1;
        }
    }
    a1[0] = 0;
    a1[1] = 0;
    return a1;
}


//  CAPIEntityGetEmitterPair  (sub_1_146EB00, 0x146EB10 - 0x146EB28, 24 B)  -- the
//  CAPIEntity vftable slot 0 (the getPair method; the original dispatches it
//  through the entity's vftable, which is 0 in this build): build the fresh
//  emitter pair into the out param via BindSoundEmitter -- the entity's +0x10
//  node is the AddEmitter payload -- and return the out param.
//  [NOT byte-identical] placement-dependent (the relative call to
//  BindSoundEmitter).
static void *CAPIEntityGetEmitterPair(void *entity, void **outPair)
{
    BindSoundEmitter(outPair, *(void **)((char *)entity + 0x10));
    return outPair;
}


// ============================================================
//  CSimpleMusicControllerCtor  (sub_1_55CA30, 0x55CA40 - 0x55CB20)  -- the
//  116-byte (0x74) NSound::CSimpleMusicController constructor (usercall:
//  the object in ESI, the result in EAX -- the __security_cookie frame)
//
//  void *CSimpleMusicControllerCtor(void *obj)
//
//  +0x00 the CSimpleMusicController vftable (0x1BE72A4 -- 0 in this build
//  until NSound lands); PauseDebugRecordInit(obj+4) initialises the 72-byte
//  record; the +0x4C..+0x5C words are 0, +0x60 = 1, the +0x64 / +0x70 bytes
//  0, +0x68 = 0.  Then the sound-system query: QuerySoundSystem binds the
//  20-byte CAPIEntity-like object into the v9/v10 local pair (v9 = the
//  entity, v10 = its +0x04 auto-delete slot).  The CAPIEntity vftable slot 0
//  getPair call (CAPIEntityGetEmitterPair) builds the fresh 20-byte
//  CAPIEmitter (SoundEmitterCtor + the StageAddEmitter comm stage) and
//  returns the {emitter, emitter+4} pair, which is adopted into +0x4C/+0x50
//  (the old +0x50 released), the getter's own reference is released, +0x6C
//  = 5, the entity's +0x04 slot is released, the local pair is nulled, and
//  the 1-byte SoundByteCtor local is destroyed (nullsub_122, empty).  The
//  NFramework vftables are 0 in this build, so the AddRef / Release vtable
//  dispatches are [STUB] no-ops; the emitter itself is built exactly as the
//  original does.
//  [NOT byte-identical] placement-dependent (the relative calls + the
//  __security_cookie frame).
static void *CSimpleMusicControllerCtor(void *obj)
{
    char *o = (char *)obj;
    *(void **)o = 0;   // &NSound::CSimpleMusicController::`vftable' (0 until NSound lands)
    PauseDebugRecordInit((PauseDebugStatusRecord *)(o + 4));
    *(DWORD *)(o + 0x4C) = 0;
    *(DWORD *)(o + 0x50) = 0;
    *(DWORD *)(o + 0x54) = 0;
    *(DWORD *)(o + 0x58) = 0;
    *(DWORD *)(o + 0x5C) = 0;
    *(DWORD *)(o + 0x60) = 1;
    o[0x64] = 0;
    *(DWORD *)(o + 0x68) = 0;
    o[0x70] = 0;
    BYTE byteObj;                        // the 1-byte sound-system local (v8)
    SoundByteCtor(&byteObj);
    void *pair[2];                       // v9/v10 -- the QuerySoundSystem entity pair
    pair[0] = 0;
    pair[1] = 0;
    QuerySoundSystem((int)&pair[0]);
    void *outPair[2];                    // v6/v7 -- the getPair emitter pair
    outPair[0] = 0;
    outPair[1] = 0;
    void *v1 = CAPIEntityGetEmitterPair(pair[0], outPair);
    if (v1 != o + 0x4C)                  // the stack out param vs the heap slot
    {                                    // -- always true; adopt the pair:
        if (outPair[1] != 0)
            (void)0;   // vtable slot 0 AddRef on the new emitter handle.
                       // [STUB] the audio subsystem is not implemented -- no-op.
        if (*(void **)(o + 0x50) != 0)
            (void)0;   // vtable slot 1 release on the old +0x50.  [STUB] -- no-op.
        *(void **)(o + 0x50) = outPair[1];
        *(void **)(o + 0x4C) = outPair[0];
    }
    if (outPair[1] != 0)
        (void)0;   // vtable slot 1 release on the getter's own reference.
                   // [STUB] -- no-op.
    *(DWORD *)(o + 0x6C) = 5;
    if (pair[1] != 0)
        (void)0;   // vtable slot 1 release on the entity's +0x04 slot.  [STUB]
                   // -- no-op.
    pair[1] = 0;
    pair[0] = 0;
    nullsub_122(&byteObj);               // the empty byte-object destructor
    return obj;
}


// ============================================================
//  CreateMusicManager  (0x18F93E0 - 0x18F94F7)  -- the 552-byte (0x228)
//  NSound music-manager constructor (usercall: the object in EDI, the
//  result in EAX)
//
//  void *CreateMusicManager(void *obj)
//
//  +0x1C = 7 (the record count); the seven 72-byte pause-debug records at
//  +0x24 are initialised through PauseDebugRecordInit (see the deviation
//  note); the +0x21C..+0x222 per-record flag bytes and the +0x223 / +0x224
//  manager flag bytes are cleared; +0x00 = the 8-byte
//  NSound::CFMVMusicController (vftable 0x1BE72D8 -- 0 in this build until
//  NSound lands -- with the +0x04 byte 0), +0x04 = the 4-byte
//  NSound::CGuideMusicController (vftable 0x1BE730C, 0 likewise), and
//  +0x08..+0x18 the five 116-byte NSound::CSimpleMusicController objects
//  (CSimpleMusicControllerCtor; 0 on allocation failure).  +0x20 = 0.
//  Returns obj -- the ctor result InitManagerFields stores at the manager's
//  +0x20.
//  [NOT byte-identical] placement-dependent (the relative calls to
//  LHAlloc / PauseDebugRecordInit / CSimpleMusicControllerCtor).
static void *CreateMusicManager(void *obj)
{
    char *o = (char *)obj;
    *(DWORD *)(o + 0x1C) = 7;
    //  [DEVIATION] the original initialises the seven +0x24 records through
    //  ElementDtorLoop(o + 0x24, 72, 7, PauseDebugRecordInit) -- the thiscall
    //  dispatch passes the element pointer in ECX, but the rebuilt
    //  PauseDebugRecordInit is a plain cdecl function that reads its argument
    //  from the stack (under the dispatch it would read the loop's saved-ESI
    //  slot instead of the element -- the ReqBucketInit deviation documented
    //  in engine/gamemain_filesys.cpp), so a plain loop initialises every
    //  record, which is what the dispatch meant.
    for (int i = 0; i < 7; ++i)
        PauseDebugRecordInit((PauseDebugStatusRecord *)(o + 0x24 + 72 * i));
    o[0x223] = 0;
    o[0x224] = 0;
    for (int i = 0; i < 7; ++i)
    {
        *(DWORD *)(o + 4 * i) = 0;       // the controller-pointer slots
        o[0x21C + i] = 0;                // the per-record flag bytes
    }
    void *cfmv = LHAlloc(8);
    if (cfmv != 0)
    {
        *(void **)cfmv = 0;              // &NSound::CFMVMusicController::`vftable'
                                         // (0 until NSound lands)
        *(BYTE *)((char *)cfmv + 4) = 0;
    }
    *(void **)o = cfmv;
    void *guide = LHAlloc(4);
    if (guide != 0)
        *(void **)guide = 0;             // &NSound::CGuideMusicController::`vftable'
                                         // (0 likewise)
    *(void **)(o + 4) = guide;
    for (int i = 0; i < 5; ++i)
    {
        void *ctrl = LHAlloc(0x74);
        *(void **)(o + 8 + 4 * i) =
            (ctrl != 0) ? CSimpleMusicControllerCtor(ctrl) : 0;
    }
    *(DWORD *)(o + 0x20) = 0;
    return obj;
}


// ============================================================
//  SoundListClear  (sub_1_55C280, 0x55C290 - 0x55C2E2, 82 B)  -- drain the
//  sentinel-linked node list of an NSound::CSoundPlayer (__stdcall, the list
//  object on the stack)
//
//  void SoundListClear(void *list)
//
//  The list object's +0x14 word points at the 24-byte sentinel block and
//  +0x18 holds the node count -- for the CSoundPlayer that is exactly the
//  +0x44 / +0x48 pair its ctor builds (the +0x30 head word being the block's
//  back-reference).  Re-self-link the sentinel (sent[0] = sent[1] = sent) and
//  zero the count, then walk the *old* ring from the saved sent[0]: release
//  each node's +0x0C handle through its vftable slot 1, zero the node's
//  +0x08 / +0x0C words, free the node through the heap table's +0x10 free
//  slot (LHFreeCore) and follow node[0] until it wraps back to the
//  sentinel.  An empty list (sent[0] == sent) skips the walk entirely.
//  The NFramework vftables are 0 in this build, so the handle release is a
//  [STUB] no-op; the nodes themselves are always built and freed.
//  [NOT byte-identical] placement-dependent (the relative call to
//  LHFreeCore) and the free is dispatched through the high-VA heap-table
//  slot dword_4_2075AE4 + 0x10 instead of a direct call.
static void SoundListClear(void *list)
{
    char *l = (char *)list;
    void *sent = *(void **)(l + 0x14);   // the +0x14 sentinel block (obj+0x44)
    void *node = *(void **)sent;         // sent[0] -- the first node / the sentinel
    *(void **)sent = sent;
    *(void **)((char *)sent + 4) = sent;
    *(DWORD *)(l + 0x18) = 0;            // the node count
    while (node != sent)
    {
        void *handle = *(void **)((char *)node + 0x0C);
        void *next = *(void **)node;
        if (handle != 0)
            (void)0;   // the +0x0C handle's vftable slot 1 release.
                       // [STUB] the audio subsystem is not implemented -- no-op.
        *(void **)((char *)node + 0x0C) = 0;
        *(void **)((char *)node + 8) = 0;
        LHFreeCore(node);                // the [dword_4_2075AE4 + 0x10] free slot
        node = next;
    }
}


// ============================================================
//  CSoundPlayerDtor  (sub_1_18F9F80, 0x18F9F90 - 0x18FA015, 133 B)  -- the
//  80-byte NSound::CSoundPlayer destructor (thiscall: the object in ECX)
//
//  void CSoundPlayerDtor(void *obj)
//
//  This is the target of ??_7CSoundPlayer@NSound@@6B@ (0x1BE7228) slot 0 --
//  the 0x55BF30 conditional-deleting-destructor thunk calls it with the
//  object in ECX and then frees the object itself when its flag bit is set,
//  so the object memory is *not* released here.  Sequence: re-stamp the
//  CSoundPlayer vftable at +0x00; clear the +0x30 node list
//  (SoundListClear); release the +0x2C slot through its vftable slot 1 and
//  zero +0x2C / +0x28; clear the list again (draining whatever the release
//  left behind); free the +0x44 sentinel block, zero +0x44, then free the
//  +0x30 head block (the +0x30 word itself is left dangling, as the
//  original does); repeat the +0x2C / +0x28 clear; release the +0x24 slot
//  the same way, zeroing +0x24 / +0x20; finally re-stamp +0x00 with the
//  NTools::CBaseClass vftable (0x1AF6E74).  Both vftables and the
//  NFramework handle vftables are 0 in this build, so the three handle
//  releases are [STUB] no-ops.  Returns nothing: the original leaves an
//  indeterminate EAX and the 0x55BF30 thunk overwrites it with the object,
//  so every call path drops it.
//  [NOT byte-identical] placement-dependent (the relative calls to
//  SoundListClear / LHFreeCore) and the two vftable stores plus the heap-table
//  free slot are high-VA refs.
void CSoundPlayerDtor(void *obj)
{
    DWORD *o = (DWORD *)obj;
    o[0x00 / 4] = 0;   // &NSound::CSoundPlayer::`vftable' (0 until NSound lands)
    SoundListClear((char *)obj + 0x30);
    if (o[0x2C / 4] != 0)
        (void)0;   // the +0x2C slot's vftable slot 1 release.  [STUB] the audio
                   // subsystem is not implemented -- no-op.
    o[0x2C / 4] = 0;
    o[0x28 / 4] = 0;
    SoundListClear((char *)obj + 0x30);
    LHFreeCore((void *)o[0x44 / 4]);   // the +0x44 sentinel block
    o[0x44 / 4] = 0;
    LHFreeCore((void *)o[0x30 / 4]);   // the +0x30 head block
    if (o[0x2C / 4] != 0)
        (void)0;   // the second +0x2C slot release.  [STUB] -- no-op.
    o[0x2C / 4] = 0;
    o[0x28 / 4] = 0;
    if (o[0x24 / 4] != 0)
        (void)0;   // the +0x24 slot's vftable slot 1 release.  [STUB] -- no-op.
    o[0x24 / 4] = 0;
    o[0x20 / 4] = 0;
    o[0x00 / 4] = 0;   // &NTools::CBaseClass::`vftable' (0 until NTools lands)
}


// ============================================================
//  CSoundPlayerCtor  (0x18FA020 - 0x18FA0EE)  -- the 80-byte
//  NSound::CSoundPlayer constructor (usercall ESI, one &vec4 on the stack,
//  `retn 4`)
//
//  +0x00 the NSound::CSoundPlayer vtable (0 until NSound lands), +0x10..
//  +0x1C the four vec4 words (copied as raw 16-bit words -- the original
//  reads 4 DWORD slots from the stack-passed vec4, not float-truncated
//  values), +0x20..+0x2C 0, +0x30 a 4-byte heap node (*node = +0x30),
//  +0x44 a 24-byte self-linked head, +0x48 0. The +0x20/+0x24 sound slot
//  pair is then (re)bound from QuerySoundSystem on the 8-byte local slot it
//  leaves (+0x20 = the constructed CAPIEntity-like object, +0x24 = its
//  +0x04 auto-delete slot); the vftable-slot release calls are [STUB]
//  no-ops while the audio subsystem is stubbed. The original's dead load of
//  the manager's +0x1C object is discarded.
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc /
//  QuerySoundSystem) and the NSound::CSoundPlayer vtable refs high-VA data.
static void *CSoundPlayerCtor(void *obj, const float *vec)
{
    DWORD *o = (DWORD *)obj;
    o[0x00 / 4] = 0;   // &NSound::CSoundPlayer::`vftable' (0 until NSound lands)
    o[0x20 / 4] = 0;
    o[0x24 / 4] = 0;
    o[0x28 / 4] = 0;
    o[0x2C / 4] = 0;
    void *node = LHAlloc(4);
    if (node != 0)
        *(void **)node = (char *)obj + 0x30;
    o[0x30 / 4] = (DWORD)node;
    void *head = LHAlloc(24);
    if (head != 0)
        *(void **)head = head;
    if ((DWORD)head + 4 != 0)       // head != -4 -- the self-link guard
        *(void **)((char *)head + 4) = head;
    o[0x44 / 4] = (DWORD)head;
    o[0x48 / 4] = 0;
    memcpy((char *)obj + 0x10, vec, 16);   // the four vec4 words, raw bits
    DWORD localSlot[2];                    // the 8-byte local slot (v10/v11)
    void *soundSys = (void *)(DWORD)QuerySoundSystem((DWORD)&localSlot[0]);
    if (soundSys != (char *)obj + 0x20)
    {
        // (***...)(localSlot + 4) -- CAutoDeleteMeManagement vftable slot 0
        // on (localSlot + 4) (the new auto-delete slot).  [STUB] the audio
        // subsystem is not implemented -- no-op.
        if (localSlot[1] != 0)
            (void)0;   // [STUB] CAutoDeleteMeManagement vftable slot 0 -- no-op
        // release the previous +0x24 slot object (vftable slot 1).  [STUB]
        // the audio subsystem is not implemented -- no-op.
        if (o[0x24 / 4] != 0)
            (void)0;   // [STUB] previous +0x24 slot, vftable slot 1 -- no-op
        o[0x24 / 4] = localSlot[1];
        o[0x20 / 4] = localSlot[0];
    }
    if (localSlot[1] != 0)
        (void)0;   // release the new auto-delete slot (vftable slot 1).  [STUB]
                   // the audio subsystem is not implemented -- no-op
    return obj;
}


// ============================================================
//  RegisterManagerPlayer  (0x18FB9B0 - 0x18FBA1F)  -- build the 80-byte
//  NSound::CSoundPlayer for a vec4 and register it at the head of the
//  manager's 12-byte-node list (thiscall, one &vec4 on the stack)
//
//  void *RegisterManagerPlayer(void *mgr, const float *vec)
//
//  Under the manager critical section (stru_20FC8AC): allocate the player
//  (CSoundPlayerCtor), allocate a 12-byte node {head, old first, player},
//  increment the list count at mgr+0x18 (sub_55BC70, "list<T> too long" at
//  0x3FFFFFFF), and link the node in front of the old first (head[1] =
//  node, oldFirst[0] = node). Returns the new first node's value -- the
//  player (the original's sub_55B6D0 returns &firstNode[2], whose word is
//  the value; a null / empty list would trip __invalid_parameter_noinfo).
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc /
//  CSoundPlayerCtor / the KERNEL32 IAT) and refs the high-VA critical
//  section stru_20FC8AC (0x020FC8AC).
extern void *RegisterManagerPlayer(void *mgr, const float *vec)
{
    EnterCriticalSection(MgrCs());
    void *player = 0;
    void *mem = LHAlloc(80);
    if (mem != 0)
        player = CSoundPlayerCtor(mem, vec);
    DWORD *head = *(DWORD **)((char *)mgr + 0x14);
    DWORD oldFirst = head[1];
    DWORD *node = (DWORD *)LHAlloc(12);
    if (node != 0)
    {
        node[0] = (DWORD)head;
        node[1] = oldFirst;
        node[2] = (DWORD)player;
    }
    unsigned *count = (unsigned *)((char *)mgr + 0x18);   // sub_55BC70
    if (0x3FFFFFFFu - *count < 1u)
        throw std::length_error("list<T> too long");
    *count += 1u;
    head[1] = (DWORD)node;
    if (oldFirst != 0)
        *(DWORD *)oldFirst = (DWORD)node;
    LeaveCriticalSection(MgrCs());
    return player;   // *(firstNode + 8)
}


// ============================================================
//  PauseDebugRecordInitFields  (0x145FDA0 - 0x145FE22)  -- the 72-byte
//  pause-debug record field initializer (thiscall, no args)
//
//  void PauseDebugRecordInitFields(PauseDebugStatusRecord *rec)
//
//  Zeroes the whole record (the original's field-by-field zeroing of the
//  +0x08..+0x44 words, the +0x40/+0x41 bytes and the +0x14/+0x18/+0x1C
//  pair), SetSaveGamePath(&rec->nameSlot, "") -- the empty string, which
//  leaves the slot null -- then kind = 1 and the three 1.0f scalars
//  (+0x28 / +0x30 / +0x34, the dword_1AE4618 global).  [NOT byte-identical]
//  placement-dependent (relative call to SetSaveGamePath).
static void PauseDebugRecordInitFields(PauseDebugStatusRecord *rec)
{
    memset((void *)rec, 0, sizeof(*rec));
    SetSaveGamePath(&rec->nameSlot, "");
    rec->kind = 1;
    rec->field28 = 1.0f;   // dword_1AE4618
    rec->field30 = 1.0f;
    rec->field34 = 1.0f;
}


// ============================================================
//  PauseDebugRecordInit  (0x14600B0 - 0x14600C6)  -- the pause-debug record
//  constructor (thiscall; the original returns the record)
//
//  void PauseDebugRecordInit(PauseDebugStatusRecord *rec)
//
//  InitSharedSlot(&rec->nameSlot) (the null-slot ctor, g_Addend++) then
//  PauseDebugRecordInitFields.  [NOT byte-identical] placement-dependent
//  (relative calls).
void PauseDebugRecordInit(PauseDebugStatusRecord *rec)
{
    InitSharedSlot(&rec->nameSlot);
    PauseDebugRecordInitFields(rec);
}


// ============================================================
//  PauseDebugRecordInitFill  (sub_1460170, 0x1460170 - 0x1460194, 36 B)  --
//  the init+fill record constructor (thiscall, the source slot on the
//  stack, `retn 4`)
//
//  void PauseDebugRecordInitFill(PauseDebugStatusRecord *rec, F3SharedBuffer **srcSlot)
//
//  PauseDebugRecordInit(rec) (the InitSharedSlot(&rec->nameSlot) ctor + the
//  field defaults) then PauseDebugRecordFill(rec, srcSlot) (the name-slot
//  copy + the uppercase FNV-32 hash).  The ~70-call-site init+fill shape the
//  sub_947xxx sound-event publisher family and the context-sensitive prompt
//  publish (sub_7D59E0) build their record with.  [NOT byte-identical]
//  placement-dependent (relative calls).  IDA renamed sub_1_1460160 ->
//  PauseDebugRecordInitFill.
// ============================================================
void PauseDebugRecordInitFill(PauseDebugStatusRecord *rec, F3SharedBuffer **srcSlot)
{
    PauseDebugRecordInit(rec);
    PauseDebugRecordFill(rec, srcSlot);
}


// ============================================================
//  PauseDebugRecordAssign  (sub_1460010, 0x1460020 - 0x14600A3, 131 B)  --
//  the record-to-record assignment (thiscall, the source record on the
//  stack, `retn 4`)
//
//  void PauseDebugRecordAssign(PauseDebugStatusRecord *dst,
//                              const PauseDebugStatusRecord *src)
//
//  Field-by-field copy: the +0x00 word, the +0x04 name slot via
//  CopySharedSlot (the refcount bump), then the +0x08..+0x44 words / floats
//  (the original moves the +0x14 qword and the +0x40..+0x41 byte pair as
//  single moves).  Sole caller: the HeapManagerBucketLoad (0x18F90B0)
//  bucket-staging tail in engine/gamemain_gui.cpp, which copies the acquire
//  record into the manager's per-bucket +0x24 record slot.  [NOT
//  byte-identical] placement-dependent (the relative E8 call to
//  CopySharedSlot).  IDA renamed PauseDebugRecordInit_0 ->
//  PauseDebugRecordAssign.
// ============================================================
void PauseDebugRecordAssign(PauseDebugStatusRecord *dst,
                            const PauseDebugStatusRecord *src)
{
    dst->flags = src->flags;
    CopySharedSlot((F3SharedBuffer **)&dst->nameSlot,
                   (F3SharedBuffer **)&src->nameSlot);
    dst->nameHashUpper = src->nameHashUpper;
    dst->field0C = src->field0C;
    dst->field10 = src->field10;
    dst->field14 = src->field14;
    dst->field18 = src->field18;
    dst->field1C = src->field1C;
    dst->kind = src->kind;
    dst->field24 = src->field24;
    dst->field28 = src->field28;
    dst->field2C = src->field2C;
    dst->field30 = src->field30;
    dst->field34 = src->field34;
    dst->field38 = src->field38;
    dst->field3C = src->field3C;
    dst->field40 = src->field40;
    dst->field41 = src->field41;
    dst->field44 = src->field44;
}


// ============================================================
//  PauseDebugRecordHashUppercase  (0x1473A60 - 0x1473AA4)  -- FNV-32 of the
//  slot string's uppercased private copy (thiscall, the slot in ECX)
//
//  unsigned int PauseDebugRecordHashUppercase(F3SharedBuffer **slot)
//
//  DetachToUpperSharedSlot(slot, &upper) (the private upcase copy), the
//  FNV-32 hash (seed 0x811C9DC5, prime 0x1000193, multiply-then-xor per
//  byte) over GetSlotString(upper), ReleaseSharedSlot(&upper), return the
//  hash.  [NOT byte-identical] placement-dependent (relative calls).
static unsigned int PauseDebugRecordHashUppercase(F3SharedBuffer **slot)
{
    F3SharedBuffer *upper = 0;
    DetachToUpperSharedSlot(slot, &upper);
    unsigned int hash = 0x811C9DC5u;
    const char *s = GetSlotString(&upper);
    while (*s != 0)
    {
        hash = hash * 0x1000193u;
        hash ^= (unsigned char)*s;
        ++s;
    }
    ReleaseSharedSlot(&upper);
    return hash;
}


// ============================================================
//  PauseDebugRecordFill  (0x14600D0 - 0x14600D0 + 92)  -- fill the
//  pause-debug record from a source slot (thiscall, the source slot on the
//  stack, `retn 4`)
//
//  void PauseDebugRecordFill(PauseDebugStatusRecord *rec, F3SharedBuffer **srcSlot)
//
//  flags = (flags & ~4) | 3; CopySharedSlot(&rec->nameSlot, srcSlot); then
//  the private temp copy: the original overwrites its own argument slot with
//  SetSharedSlot(slot, block->data-or-"", -1) (a fresh refcount-1 block,
//  null when the string is empty), hashes the slot's uppercased private copy
//  into rec->nameHashUpper (PauseDebugRecordHashUppercase) and releases it.
//  The caller's own slot is left untouched (the original clobbers only its
//  argument copy).  field0C / field10 = 0.  [NOT byte-identical]
//  placement-dependent (relative calls to CopySharedSlot / SetSharedSlot /
//  PauseDebugRecordHashUppercase / ReleaseSharedSlot).
void PauseDebugRecordFill(PauseDebugStatusRecord *rec, F3SharedBuffer **srcSlot)
{
    rec->flags = (rec->flags & 0xFFFFFFFBu) | 3u;
    CopySharedSlot(&rec->nameSlot, srcSlot);

    F3SharedBuffer *block = *srcSlot;
    const char *tempStr = (block != 0) ? block->data : "";
    F3SharedBuffer *tempSlot = 0;
    SetSharedSlot(&tempSlot, tempStr, -1);
    rec->nameHashUpper = PauseDebugRecordHashUppercase(&tempSlot);
    ReleaseSharedSlot(&tempSlot);

    rec->field0C = 0;
    rec->field10 = 0;
}


// ============================================================
//  PauseDebugRecordSetKind  (0x145FE80 - 0x145FE8D)  -- stamp the record
//  kind (thiscall, the kind on the stack, `retn 4`)
//
//  void PauseDebugRecordSetKind(PauseDebugStatusRecord *rec, int kind)
//
//  flags |= 8; rec->kind = kind.  [NOT byte-identical] (relative code).
void PauseDebugRecordSetKind(PauseDebugStatusRecord *rec, int kind)
{
    rec->flags |= 8u;
    rec->kind = (unsigned int)kind;
}


// ============================================================
//  PauseDebugRecordRelease  (0x145FD90 - 0x145FD98)  -- the pause-debug
//  record destructor (thiscall; tail-jumps ReleaseSharedSlot(&rec->nameSlot))
//
//  void PauseDebugRecordRelease(PauseDebugStatusRecord *rec)
void PauseDebugRecordRelease(PauseDebugStatusRecord *rec)
{
    ReleaseSharedSlot(&rec->nameSlot);
}


// ============================================================
//  SoundListNodeAlloc  (0x55C680 - 0x55C6D9)  -- the 24-byte list-node
//  alloc for the CSoundPlayer's +0x30 list (cdecl, three stack args,
//  `retn 0Ch`)
//
//  DWORD *SoundListNodeAlloc(DWORD sentinel, DWORD oldLast, const DWORD *payload)
//
//  LHAlloc(24): node = {sentinel, oldLast, payload[0..3]} with payload[1]
//  AddRef'd through its vftable slot 0 (the original's `node+4` / `node+8`
//  tests are the MSVC overflow checks, dead on a live allocation).  Returns
//  0 on a failed allocation.  [NOT byte-identical] placement-dependent
//  (relative call to LHAlloc).
static DWORD *SoundListNodeAlloc(DWORD sentinel, DWORD oldLast, const DWORD *payload)
{
    DWORD *node = (DWORD *)LHAlloc(24);
    if (node != 0)
    {
        node[0] = sentinel;
        node[1] = oldLast;
        node[2] = payload[0];
        node[3] = payload[1];
        if (payload[1] != 0)
            F3CallVtable((void *)(DWORD)payload[1], 0);   // AddRef
        node[4] = payload[2];
        node[5] = payload[3];
    }
    return node;
}


// ============================================================
//  SoundPlayerDispatch  (0x18FA0F0 - 0x18FA29B)  -- the CSoundPlayer record
//  dispatch (thiscall, the player in ECX, `retn 10h`)
//
//  int SoundPlayerDispatch(void *player, int *buffer,
//                          const PauseDebugStatusRecord *rec,
//                          unsigned int hash, int queueFlag)
//
//  Under the manager critical section (stru_20FC8AC): when the player's
//  +0x28/+0x2C dispatch pair is empty, the +0x20 entity's vftable slot 0
//  returns the pair ({iface, handle}) -- the result is adopted into
//  +0x28/+0x2C (AddRef the new handle, release the old one, then release
//  the getter's own reference, leaving the cache with exactly one) and the
//  player's +0x10 vec4 (its first three words -- the SSE lane thunks
//  sub_412AB0 / sub_412B50 / sub_412B00 + sub_417C50 / sub_4129F0 /
//  VecLane2Set, folded per the worker.cpp precedent) is published to the
//  iface through vftable slot 1.  The cached pair is copied into a local
//  (the handle AddRef'd -- the original's dead `cmp player+0x28, &local`
//  branch never fires, heap vs stack addresses) and the iface's vftable
//  slot 0 fills the caller's buffer ({status record, dispatch handle}) from
//  the record.  When buffer[0] != 0, a 24-byte node
//  {sentinel, oldLast, buffer[0], handle, hash, flag} is pushed onto the
//  player's +0x30 list (the sentinel at +0x44, the count at +0x48,
//  "list<T> too long" at 0x3FFFFFFF -- sub_55C680 / sub_55C6E0) with the
//  handle AddRef'd for the node and the local's reference released (the node
//  keeps exactly one).  The local pair's handle is released and the section
//  left; the buffer is returned.  [NOT byte-identical] placement-dependent
//  (the relative E8 calls to the lane helpers / SoundListNodeAlloc / the
//  count bump, the __security_cookie prologue, the high-VA stru_20FC8AC).
extern int SoundPlayerDispatch(void *player, int *buffer,
                               const PauseDebugStatusRecord *rec,
                               unsigned int hash, int queueFlag)
{
    EnterCriticalSection(MgrCs());

    DWORD *o = (DWORD *)player;
    DWORD localPair[2];
    localPair[0] = 0;
    localPair[1] = 0;

    if (o[0x28 / 4] == 0)
    {
        // The getter path: the entity's vftable slot 0 returns the pair.
        int entity = (int)o[0x20 / 4];
        int outPair[2];
        typedef int (__thiscall *fn_getPair)(int, int *);
        int result = (int)((fn_getPair)(*(DWORD *)entity))(entity, outPair);
        if (result != (int)&o[0x28 / 4])
        {
            if (outPair[1] != 0)
                F3CallVtable((void *)(DWORD)outPair[1], 0);    // AddRef the new handle
            if (o[0x2C / 4] != 0)
                F3CallVtable((void *)(DWORD)o[0x2C / 4], 1);   // release the old +0x2C
            o[0x2C / 4] = (DWORD)outPair[1];
            o[0x28 / 4] = (DWORD)outPair[0];
        }
        if (outPair[1] != 0)
            F3CallVtable((void *)(DWORD)outPair[1], 1);        // release the getter's reference
        // Publish the player's +0x10 vec4 (three words) through vftable slot 1.
        const float *vec = (const float *)((char *)player + 0x10);
        float mix[3];
        mix[0] = vec[0];
        mix[1] = vec[1];
        mix[2] = vec[2];
        int iface = (int)o[0x28 / 4];
        typedef void (__thiscall *fn_setMix)(int, const float *);
        ((fn_setMix)(*(DWORD *)iface + 4))(iface, mix);
    }

    // Copy the cached pair into the local (the original's dead `cmp` branch:
    // heap vs stack addresses never match).
    localPair[0] = o[0x28 / 4];
    localPair[1] = o[0x2C / 4];
    if (localPair[1] != 0)
        F3CallVtable((void *)(DWORD)localPair[1], 0);          // AddRef the handle

    // The iface fills the caller's buffer from the record.
    int iface = (int)localPair[0];
    typedef void (__thiscall *fn_fill)(int, int *, const PauseDebugStatusRecord *);
    ((fn_fill)(*(DWORD *)iface))(iface, buffer, rec);

    if (buffer[0] != 0)
    {
        DWORD handle = (DWORD)buffer[1];
        DWORD payload[4];
        payload[0] = (DWORD)buffer[0];
        payload[1] = handle;
        if (handle != 0)
            F3CallVtable((void *)handle, 0);                   // AddRef (node payload copy)
        payload[2] = hash;
        payload[3] = (DWORD)queueFlag;

        DWORD *sentinel = *(DWORD **)((char *)player + 0x44);
        DWORD oldLast = sentinel[1];
        DWORD *node = SoundListNodeAlloc((DWORD)sentinel, oldLast, payload);
        unsigned *count = (unsigned *)((char *)player + 0x48);
        if (0x3FFFFFFFu - *count < 1u)
            throw std::length_error("list<T> too long");
        *count += 1u;
        sentinel[1] = (DWORD)node;
        *(DWORD *)oldLast = (DWORD)node;                       // oldLast->prev = node
        if (handle != 0)
            F3CallVtable((void *)handle, 1);                   // release the local's reference
    }

    if (localPair[1] != 0)
        F3CallVtable((void *)(DWORD)localPair[1], 1);          // release the local pair's handle

    LeaveCriticalSection(MgrCs());
    return (int)buffer;
}


// ============================================================
//  InitManagerFields  (0x18FBBA0 - 0x18FBCF5)  -- the 144-byte manager's
//  field initializer (reads the manager global, no arguments in the original)
//
//  void InitManagerFields(void)   -- reads g_dword_2075ED8 into ESI (ESI
//  survives into the callees in the original, i.e. it is the implicit this)
//
//  +0x1C: the 1-byte sound-system object (LHAlloc(1) + SoundByteCtor, 0 on
//  failure); +0x20: the 552-byte music manager (LHAlloc(0x228) +
//  CreateMusicManager, 0 on failure); +0x24: the vec4 {0,0,0,0} player
//  (RegisterManagerPlayer); +0x2C: the previous slot object released
//  (vtable slot 1) then 0; +0x28: 0; +0x30 the {0,1,0,0} axis, +0x40 the
//  {0,0,1,0} axis, +0x50 the {0,0,0,0} vec, +0x60..+0x7C the 1.0f scalars,
//  +0x78 / +0x79 0 bytes, +0x80 2, +0x84 / +0x88 0. The +0x6C level is left
//  1.0f here -- SetManagerLevel (sub_18FAA00) writes 0.9f right after.
//  [NOT byte-identical] placement-dependent (relative calls to LHAlloc and
//  the manager callees) and refs the high-VA global g_dword_2075ED8
//  (0x02075ED8) + the high-VA critical section stru_20FC8AC.
static void InitManagerFields(void)
{
    void *g = g_dword_2075ED8;
    void *mem = LHAlloc(1);
    void *sound = (mem != 0) ? SoundByteCtor(mem) : 0;
    *(void **)((char *)g + 0x1C) = sound;
    void *m2 = LHAlloc(0x228);
    void *music = (m2 != 0) ? CreateMusicManager(m2) : 0;
    *(void **)((char *)g + 0x20) = music;
    float v0[4];
    Vec4Set(v0, 0.0f, 0.0f, 0.0f);
    *(void **)((char *)g + 0x24) = RegisterManagerPlayer(g, v0);
    void *old2C = *(void **)((char *)g + 0x2C);
    if (old2C != 0)
        F3CallVtable(old2C, 1);
    *(void **)((char *)g + 0x2C) = 0;
    *(void **)((char *)g + 0x28) = 0;
    float va[4], vb[4], vc[4];
    Vec4Set(va, 0.0f, 1.0f, 0.0f);
    memcpy((char *)g + 0x30, va, 16);
    Vec4Set(vb, 0.0f, 0.0f, 1.0f);
    memcpy((char *)g + 0x40, vb, 16);
    Vec4Set(vc, 0.0f, 0.0f, 0.0f);
    memcpy((char *)g + 0x50, vc, 16);
    *(float *)((char *)g + 0x60) = 1.0f;
    *(float *)((char *)g + 0x64) = 1.0f;
    *(float *)((char *)g + 0x68) = 1.0f;
    *(float *)((char *)g + 0x6C) = 1.0f;
    *(float *)((char *)g + 0x70) = 1.0f;
    *(float *)((char *)g + 0x74) = 1.0f;
    *(float *)((char *)g + 0x7C) = 1.0f;
    *(BYTE *)((char *)g + 0x78) = 0;
    *(BYTE *)((char *)g + 0x79) = 0;
    *(DWORD *)((char *)g + 0x80) = 2;
    *(DWORD *)((char *)g + 0x84) = 0;
    *(DWORD *)((char *)g + 0x88) = 0;
}


// SetFadeRate  (0x469ED0 - 0x469EED)  -- audio fade-rate request (forwards to
//  sub_40DFC0). cdecl, two float stack args; the callee returns the double
//  pow(base, exponent) in st0 (the caller ApplyManagerFadeRates ignores the
//  result -- the fade computation is a no-op in this build). [NOT
//  byte-identical] placement-dependent (the relative E8 call to sub_40DFC0)
//  and the callee's custom x87 __CIpow routine is a remaining stub, so this
//  reimplements the effective semantics (power of two floats) via the CRT.
static double SetFadeRate(float a1, float a2)
{
    return pow((double)a1, (double)a2);
}


//  CSetGameMixerDtor  (0x14636D0 - 0x14636EF)  -- the CSetGameMixer
//  ICommand deleting-destructor slot (thiscall, retn 4: the object in ECX, the
//  free flag on the stack): overwrite the vtable with the ICommand one
//  (0x01B6F458), LHFree the object when the free flag is set, return this.
//  [NOT byte-identical] placement-dependent (the LHFree call).
static void *CSetGameMixerDtor(void *obj, int free)
{
    *(DWORD *)obj = 0x01B6F458;   // &NLHAudio::NThreading::ICommand::`vftable' (original VA)
    if (free & 1)
        LHFree(obj);
    return obj;
}


//  CSetGameMixerSize  (0x1462360 - 0x1462366)  -- the ICommand "size getter"
//  (slot 1 of the CSetGameMixer vftable): returns the object size (16).  No
//  args, no globals, no calls -- [BYTE-IDENTICAL] placement-independent.
static __declspec(naked) int CSetGameMixerSize(void)
{
    __asm {
        mov eax, 16
        retn
    }
}


// ============================================================
//  The CSetGameMixer exec chain (sub_146E0F0 -> sub_147F8D0 ->
//  sub_150E250 -> sub_1486C50): the process-delegate ramp invoke.
//
//  AudioFaderRampUpdate is the only shared helper of the four (the original
//  has 18 call sites for it); the three thunks above it each have exactly one
//  caller -- the previous link of this chain -- so they are folded here as
//  this family's private helpers.
// ============================================================


//  AudioFaderRampUpdate  (0x1486C50 - 0x1486CC7, 119 B)  -- the 16-byte fader
//  ramp-slot update (thiscall, retn 0x0C).  The slot layout is
//  {+0x00 int stamp, +0x04 int span, +0x08 float from, +0x0C float to}; with
//  the new stamp, the new target (a float * -- the callers pass the address of
//  a stack temp) and the new span:
//    delta = stamp - slot->stamp, taken UNSIGNED against the old span: when
//    delta < span the stored value is lerped --
//        from + (double)delta / (double)span * (to - from)
//    (double arithmetic, rounded to float on store) -- otherwise it snaps to
//    `to`.  The slot is then rewritten: from = the (lerped) value, span = the
//    new span, to = *target, and -- when the new span is 0 -- from = *target
//    too (the instant-snap case); finally stamp = the new stamp.  Returns the
//    new span.
//  [NOT byte-identical] placement-dependent (the x87 sequence + the relative
//  E8).  The original's `fild` + `test/jge` + `fadd FLT_MAX (0x01BF93A0)`
//  sign fix-up on each operand is folded away: near 3.4e38 a double ULP is
//  ~4e22, so the fix-up rounds back to the operand itself.
static int AudioFaderRampUpdate(void *obj, int stamp, const float *target, int span)
{
    int *o = (int *)obj;
    float *f = (float *)obj;
    int from_stamp = o[0];
    int from_span = o[1];
    float from_value = f[2];
    float to_value = f[3];
    int delta = stamp - from_stamp;

    if ((unsigned)delta < (unsigned)from_span)
        f[2] = (float)((double)from_value
                       + (double)delta / (double)from_span
                         * ((double)to_value - (double)from_value));
    else
        f[2] = to_value;

    o[1] = span;
    f[3] = *target;
    if (span == 0)
        f[2] = *target;
    o[0] = stamp;
    return span;
}


//  AudioFaderRampChannelSet  (0x150E250 - 0x150E277, 39 B)  -- the bounded
//  channel dispatch over a fader-ramp array (thiscall, retn 0x10: the array
//  base in ECX plus four stack args -- the stamp, the channel, the target
//  float * and the span).  Channels 0..2 are live: the slot is at
//  base + 0x1C + channel * 16 and is handed to AudioFaderRampUpdate with the
//  stamp / target / span; any other channel just returns the channel index.
//  [NOT byte-identical] placement-dependent (the relative E8 call).
static int AudioFaderRampChannelSet(void *obj, int stamp, int channel, const float *target, int span)
{
    if (channel >= 3)
        return channel;
    return AudioFaderRampUpdate((char *)obj + 0x1C + channel * 16, stamp, target, span);
}


//  AudioFaderRampChannelInvoke  (0x147F8D0 - 0x147F8F7, 39 B)  -- the fader
//  owner's channel-level setter (thiscall, retn 0x0C: the owner in ECX plus
//  the channel int / level float / span int).  The owner carries the ramp
//  array holder at +0x118 and the current stamp counter at +0x338: it reads
//  the stamp, addresses the ramp holder and forwards
//  (stamp, channel, &level, span) to AudioFaderRampChannelSet.
//  [NOT byte-identical] placement-dependent (the relative E8 call).
static int AudioFaderRampChannelInvoke(void *obj, int channel, float level, int span)
{
    int stamp = *(int *)((char *)obj + 0x338);
    return AudioFaderRampChannelSet((char *)obj + 0x118, stamp, channel, &level, span);
}


//  AudioProcessRampChannelSet  (0x146E0F0 - 0x146E10C, 29 B)  -- the process
//  delegate's ramp invoke (thiscall, retn 0x0C: the CProcessDelegate in ECX
//  plus the channel int / level float / span int): forwards to the delegate's
//  +0xC fader-owner node (the same node holder AudioDelegateFaderGate and
//  AudioDelegateInvoke use) with the arguments unchanged.
//  [NOT byte-identical] placement-dependent (the relative E8 call).
static int AudioProcessRampChannelSet(void *obj, int channel, float level, int span)
{
    return AudioFaderRampChannelInvoke(*(void **)((char *)obj + 0xC), channel, level, span);
}


//  CSetGameMixerExec  (0x14604B0 - 0x14604CB, 27 B)  -- the ICommand command-
//  exec slot (slot 2 of the CSetGameMixer vftable, thiscall): reads the
//  command's three staged fields -- the channel at +0x04, the level float at
//  +0x08 and the span at +0x0C -- and drives the process delegate
//  (g_dword_1DDC820) through the ramp chain, returning the chain's result.
//  [NOT byte-identical] placement-dependent (the relative E8 call to
//  AudioProcessRampChannelSet) and refs the high-VA global g_dword_1DDC820
//  (0x01DDC820).
static int CSetGameMixerExec(void *obj)
{
    DWORD *cmd = (DWORD *)obj;
    return AudioProcessRampChannelSet((void *)g_dword_1DDC820,
                                      (int)cmd[1], *(float *)(cmd + 2), (int)cmd[3]);
}


static const void *kCSetGameMixerVftable[] = {
    (const void *)CSetGameMixerDtor,   // 0x14636D0
    (const void *)CSetGameMixerSize,   // 0x1462360
    (const void *)CSetGameMixerExec,   // 0x14604B0
    (const void *)0x01C41534           // rdata entry, original VA
};


//  StageSetGameMixer  (0x14610F0 - 0x146112A)  -- the SetGameMixer command
//  staging worker (ecx cache + 3 stack args: a1 / a2 / a3): stage a 16-byte
//  slot from the main audio-comms command-wrapper allocation cache
//  (g_unk_1DDC830, 0x01DDC830) via VfsAllocCacheAlloc (wait = 1); when one is
//  staged, install the CSetGameMixer vftable, the a1 int (+0x04), the a2 float
//  (+0x08) and the a3 int (+0x0C), then finalize the cache (VfsAllocCacheFinalize
//  -- tail-call in the original) and return its result; on failure (cache not
//  initialised) returns 0 with no finalize.
//  [NOT byte-identical] placement-dependent (relative calls to
//  VfsAllocCacheAlloc / VfsAllocCacheFinalize) and refs the high-VA global
//  g_unk_1DDC830 (0x01DDC830).
static int StageSetGameMixer(int a1, float a2, int a3)
{
    DWORD *staged = (DWORD *)VfsAllocCacheAlloc(g_unk_1DDC830, 1);
    if (staged == 0)
        return 0;
    staged[0] = (DWORD)kCSetGameMixerVftable;
    staged[1] = (DWORD)a1;
    *(float *)(staged + 2) = a2;
    staged[3] = (DWORD)a3;
    return VfsAllocCacheFinalize(g_unk_1DDC830);
}


//  SoundSetChannelLevel  (0x145D810 - 0x145D82D)  -- the SetGameMixer stdcall
//  command-object wrapper (3 stack args, retn 0x0C): pushes the a1 int, the a2
//  float and the a3 int and forwards them to StageSetGameMixer (sub_14610F0),
//  returning its result.  [NOT byte-identical] placement-dependent (the
//  relative E8 call to StageSetGameMixer) and refs the high-VA global
//  g_unk_1DDC830 via StageSetGameMixer.
static int SoundSetChannelLevel(int a1, float a2, int a3)
{
    return StageSetGameMixer(a1, a2, a3);
}


// ============================================================
//  ApplyManagerFadeRates  (0x18FA8C0 - 0x18FA996)  -- the manager's
//  fade-rate recompute (usercall: the manager in ESI)
//
//  void ApplyManagerFadeRates(void *obj)
//
//  Under the manager critical section (stru_20FC8AC): for the two level
//  scalars at +0x70 and +0x6C, rate = (1.0 - level) * -60.0 / 20.0 (double
//  arithmetic, float rate argument) -> SetFadeRate(10.0f, rate); then
//  SoundSetChannelLevel(2, 100.0f, 0) (the trivial sub_145D7C0 / nullsub_124
//  stack-byte touchups are side-effect free and omitted). [NOT
//  byte-identical] placement-dependent (relative calls to the audio stubs /
//  the KERNEL32 IAT) and refs the high-VA critical section stru_20FC8AC.
//  Exported (non-static) for CGUIInputCallbackCounterRamp (0xC13FD0), which
//  runs it over the input-callback block.
extern void ApplyManagerFadeRates(void *obj)
{
    EnterCriticalSection(MgrCs());
    double r1 = (1.0 - (double)*(float *)((char *)obj + 0x70)) * -60.0;
    SetFadeRate(10.0f, (float)(r1 / 20.0));
    double r2 = (1.0 - (double)*(float *)((char *)obj + 0x6C)) * -60.0;
    SetFadeRate(10.0f, (float)(r2 / 20.0));
    SoundSetChannelLevel(2, 100.0f, 0);
    LeaveCriticalSection(MgrCs());
}


// ============================================================
//  SetManagerLevel  (0x18FAA00 - 0x18FAA59)  -- clamp + store the manager's
//  level scalar (thiscall + `retn 4` in the original: the manager in ECX,
//  one float on the stack)
//
//  void SetManagerLevel(void *obj, float level)
//
//  Under the manager critical section (stru_20FC8AC): clamp level to
//  [0.0f, 1.0f] (NaN passes the comparisons through unchanged), store it
//  at +0x6C, and recompute the fade rates (ApplyManagerFadeRates). [NOT
//  byte-identical] placement-dependent (relative calls to the KERNEL32 IAT /
//  ApplyManagerFadeRates) and refs the high-VA critical section stru_20FC8AC.
static void SetManagerLevel(void *obj, float level)
{
    EnterCriticalSection(MgrCs());
    if (level < 0.0f)
        level = 0.0f;
    else if (level > 1.0f)
        level = 1.0f;
    *(float *)((char *)obj + 0x6C) = level;
    ApplyManagerFadeRates(obj);
    LeaveCriticalSection(MgrCs());
}


// ============================================================
//  CreateHeapManager  (0x18FBD00 - 0x18FBE09)  -- (re)build the global 144-
//  byte manager object (g_dword_2075ED8, GetHeapManager) and re-create the
//  virtual filesystem
//
//  int CreateHeapManager(int flag)   -- cdecl, one byte on the stack
//
//  1.  Build the 80-byte VFS descriptor on the stack (VfsDescDefaultCtor,
//      sub_145DC20) with the overrides +0x08 = 5, +0x14 = the descriptor
//      vtable (unk_2000000), +0x24 = 0x38000, +0x2C = 8, +0x38 = 2, +0x3C
//      = the flag byte, +0x44 = 1, +0x48 = 0.
//  2.  Take the archive manager out of its slot (GetArchiveSlot, sub_180AC90
//      -- the dword_1E2D864 slot with a vtable-slot-1 reference), close it
//      (vtable slot 1), stash it in the descriptor's +0x00 object slot,
//      and drop the temporary reference (vtable slot 2).
//  3.  Create the virtual filesystem for the descriptor
//      (CreateVirtualFilesystem, sub_145DD80).
//  4.  LHAlloc(144) the manager and initialize its node list
//      (ManagerListCtor, sub_55B4F0) -> g_dword_2075ED8 (0 on failure).
//  5.  Initialize the manager's fields (InitManagerFields, sub_18FBBA0).
//  6.  Set the level scalar to 0.9f (SetManagerLevel, sub_18FAA00 -- the
//      original loads flt_1BD7E48, 0x01BD7E48).
//  Returns the vtable-slot-2 release result of the descriptor's +0x00 slot
//  (sub_145DC90; 0 while the archive slot is empty). Both callers
//  (RunFrontEnd and the 0x619AE0 vtable thunk that passes g_byte_1DBD030
//  != 0) discard the return value.
//  [NOT byte-identical] placement-dependent (relative calls to the manager
//  / VFS callees and the LHAlloc IAT thunk) and refs the high-VA globals
//  g_dword_2075ED8 (0x02075ED8) and flt_1BD7E48 (0x01BD7E48).
extern int CreateHeapManager(int flag)
{
    DWORD d[20];   // the 80-byte VFS descriptor
    VfsDescDefaultCtor(d);            // sub_145DC20
    d[0x08 / 4] = 5;
    d[0x14 / 4] = 0x2000000;          // &unk_2000000: the descriptor vtable
    d[0x2C / 4] = 8;
    d[0x24 / 4] = 0x38000;
    d[0x38 / 4] = 2;
    if (flag & 1)
        d[0x3C / 4] = 1;   // [esp+58h+var_14] = 1: DWORD at descriptor +0x3C
    DWORD old = 0;
    GetArchiveSlot((F3SharedBuffer **)&old);   // sub_180AC90: the archive manager slot
    if (old != 0)
        F3CallVtable((void *)old, 1);                       // vtable slot 1 (close)
    if (d[0x00 / 4] != 0)
        F3CallVtable((void *)d[0x00 / 4], 2);
    d[0x00 / 4] = old;
    if (old != 0)
        F3CallVtable((void *)old, 2);                       // vtable slot 2 (release)
    d[0x44 / 4] = 1;
    d[0x48 / 4] = 0;
    CreateVirtualFilesystem(d);       // sub_145DD80
    void *mem = LHAlloc(144);
    g_dword_2075ED8 = (mem != 0) ? ManagerListCtor(mem) : 0;   // sub_55B4F0
    InitManagerFields();              // sub_18FBBA0
    SetManagerLevel(g_dword_2075ED8, 0.9f);   // sub_18FAA00 (flt_1BD7E48 = 0.9f)
    int r = 0;
    if (d[0x00 / 4] != 0)             // sub_145DC90: release the +0x00 slot
        r = F3CallVtableRet((void *)d[0x00 / 4], 2);
    return r;
}

extern void  nullsub_7(void) {}
