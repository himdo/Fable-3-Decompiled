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


// CreateMusicManager  (0x18F93E0 - 0x18F94F7)  -- the 552-byte (0x228)
//  NSound music manager ctor (usercall EDI): +0x1C count 7, the 72-byte
//  7-entry controller table (sub_401620), the CFMVMusicController /
//  CGuideMusicController slots, and the five 116-byte music controllers.
//  Remaining stub: the NSound controller objects are not implemented in
//  this build, so the record is zeroed and obj is returned (the original
//  returns the ctor result stored at +0x20 by CreateHeapManager).
static void *CreateMusicManager(void *obj)
{
    memset(obj, 0, 0x228);
    return obj;
}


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


//  CSetGameMixerExec  (0x14604B0 - 0x14604CB)  -- the ICommand command-exec
//  slot (slot 2 of the CSetGameMixer vftable, thiscall): the original loads the
//  object's three stored fields (a1 at +0x04, a2 float at +0x08, a3 at +0x0C)
//  and delegates to sub_146E0F0 -> sub_147F8D0 -> sub_150E250 (the process-
//  delegate invoke -- a deep unimplementable chain here).  [STUB] the delegate
//  invoke is unimplemented here, treated as its 0 return value (same
//  convention as CLoadMasteringProfilesExec / CApplyMasteringProfileExec).
static int CSetGameMixerExec(void *obj)
{ (void)obj; return 0; }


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
static void ApplyManagerFadeRates(void *obj)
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
